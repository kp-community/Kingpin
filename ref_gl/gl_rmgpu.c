/*
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/

/*
 * gl_rmgpu.c: GPU posing and lighting of MD2 / MDX models and morph-target glTF replacements.
 *
 * Buffers per model (static, built at load):
 *   stat  per render vertex: float s, t, shadow_z                         (12 bytes)
 *   pos   per frame, per render vertex: x, y, z, normal index            (Q8: 4 unsigned bytes; glTF: 4 floats = 16 bytes)
 *   ibo   rmodel_t.indexes (GL_TRIANGLES, unsigned short)
 *   nrm   per frame, per render vertex: the normal as 4 normalised shorts (8 bytes), built when a draw first needs normals
 *         (directional lighting, reflection, shell); a model never drawn that way never pays for it
 * The frame and the old frame are the same buffer bound twice at two offsets (GLA_POSITION / GLA_POSITION_OLD).
 *
 * Programs: each stage of a variant is a list of part files (shaders/model_*.glsl), one alternative of one feature per file, chosen by
 * the variant key and ending with the main of its program kind. The kinds: a lit model, a shell, a planar shadow, the pbr
 * program; the scene lights' pass over a lit model and over a pbr one; a model's depth in a shadow cell. The draw record's
 * pass chooses between a base kind, a light kind and the depth kind. The programs are GLSL 3.30 and take the position,
 * the fog and the alpha test from the prelude's kp_ functions. Every kind poses with
 * the same part, so a pass drawn over a model at equal depth (the reflection pass, GL_LEQUAL) gets the position of the draw under
 * it; model_inputs.vert.glsl says how that is kept exact. Blending and depth state are GL state the caller sets (gl_rmdraw.c).
 * The draw sets a program's uniforms from an rmg_draw_t, one function per feature.
 */
#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include <stddef.h>
#include "gl_local.h"
#include "gl_glstate.h"
#include "gl_core.h"
#include "ref_shaders.h"
#include "gl_prof.h"
#include "gl_rmodel.h"
#include "gl_rmgpu.h"

typedef struct rm_gpu_s
{
	glbuf_t		stat, pos, nrm, ibo;
	glbuf_t		tan;				// tangents (4 normalised shorts: xyz, w) per render vertex, tan_frames sets; only for a pbr normal map
	int			tan_frames;			// 0: no tangent stream; 1: static (skeletal, or morph without tangent deltas); frames: per frame
	int			pos_stride;			// 4 (Q8) or 16 (float)
	int			bytes;				// allocated for the model, normal stream included
	int			frames, verts;
	int			skin;				// skeletal replacement: pos holds the bind-pose skin stream (28 bytes per vertex), no per-frame positions
} rm_gpu_t;

int				rmg_check_errors, rmg_errors_seen;
int				rmg_late_progs, rmg_late_bufs;		// built / created at a draw (not at a model's load) since the map load
static int		rmg_loading;
static glbuf_t	rmg_shellstream;			// (defined with the draw below)
static void RMG_Late (const char *what, const char *name)
{
	if (rmg_loading)
		return;
	if (*what == 'p')
		rmg_late_progs++;
	else
		rmg_late_bufs++;
	R_Printf (PRINT_ALL, "model %s %s made at a draw (frame %d)\n", what, name, r_framecount);
}

void RMG_Loading (int on)
{
	rmg_loading = on;
}

void RMG_LateReset (void)
{
	rmg_late_progs = rmg_late_bufs = 0;
}
static int		rmg_total_bytes, rmg_total_nrm_bytes, rmg_models, rmg_total_tan_bytes;

//=============================================================================
// the model programs: each variant is put together from part files (shaders/model_*.glsl) chosen by its key

typedef struct
{
	int			frame_scale, old_frame_scale, third_frame_scale, frame_offset, backlerp, normal_weights, joints;
} rmg_pose_handles_t;

// a handle field of a program's struct and the name of its uniform: "u_" and the field's name
typedef struct
{
	const char	*name;
	size_t		offset;
} rmg_handle_name_t;
#define RMG_HANDLE(type, field)		{ "u_" #field, offsetof (type, field) }

static const rmg_handle_name_t rmg_pose_names[] =
{
	RMG_HANDLE (rmg_pose_handles_t, frame_scale), RMG_HANDLE (rmg_pose_handles_t, old_frame_scale),
	RMG_HANDLE (rmg_pose_handles_t, third_frame_scale), RMG_HANDLE (rmg_pose_handles_t, frame_offset),
	RMG_HANDLE (rmg_pose_handles_t, backlerp), RMG_HANDLE (rmg_pose_handles_t, normal_weights),
	RMG_HANDLE (rmg_pose_handles_t, joints)
};

typedef struct
{
	glprog_t	prog;
	int			built, failed;
	rmg_pose_handles_t	pose;
	int			shade, alpha, use_texture, shadedots, light_vectors, light_colors, post_floor, post_dlight, post_options;
	int			smooth_light_direction, back_shade;
	int			shadow_vector, height_above_floor, floor_z;
	int			rotation, origin, view_origin, sight;
	int			highlight_direction, highlight_color, eye, material, roughness_factor;
	int			prop_values, env_gain, dlight_position, dlight_color;
	int			base_transform, metal_transform, emission_transform, emission, use_emission_map, front_face;
	const float	*dots_loaded;		// the shadedots row last uploaded (rows are static arrays)
} rmg_prog_t;

#define RMG_PROG_HANDLE(field)	RMG_HANDLE (rmg_prog_t, field)
static const rmg_handle_name_t rmg_prog_names[] =
{
	RMG_PROG_HANDLE (shade), RMG_PROG_HANDLE (alpha), RMG_PROG_HANDLE (use_texture),
	RMG_PROG_HANDLE (shadedots), RMG_PROG_HANDLE (light_vectors), RMG_PROG_HANDLE (light_colors),
	RMG_PROG_HANDLE (post_floor), RMG_PROG_HANDLE (post_dlight), RMG_PROG_HANDLE (post_options),
	RMG_PROG_HANDLE (smooth_light_direction), RMG_PROG_HANDLE (back_shade),
	RMG_PROG_HANDLE (shadow_vector), RMG_PROG_HANDLE (height_above_floor), RMG_PROG_HANDLE (floor_z),
	RMG_PROG_HANDLE (rotation), RMG_PROG_HANDLE (origin), RMG_PROG_HANDLE (view_origin), RMG_PROG_HANDLE (sight),
	RMG_PROG_HANDLE (highlight_direction), RMG_PROG_HANDLE (highlight_color), RMG_PROG_HANDLE (eye),
	RMG_PROG_HANDLE (material), RMG_PROG_HANDLE (roughness_factor),
	RMG_PROG_HANDLE (prop_values), RMG_PROG_HANDLE (env_gain), RMG_PROG_HANDLE (dlight_position), RMG_PROG_HANDLE (dlight_color),
	RMG_PROG_HANDLE (base_transform), RMG_PROG_HANDLE (metal_transform), RMG_PROG_HANDLE (emission_transform),
	RMG_PROG_HANDLE (emission), RMG_PROG_HANDLE (use_emission_map), RMG_PROG_HANDLE (front_face)
};

_Static_assert (GLA_POSITION == 0 && GLA_POSITION_OLD == 1 && GLA_NORMAL == 2 && GLA_NORMAL_OLD == 3 && GLA_TEXCOORD0 == 4
	&& GLA_JOINTS == 7 && GLA_WEIGHTS == 8 && GLA_MISC == 9 && GLA_POSITION_3 == 10 && GLA_NORMAL_3 == 11 && GLA_TANGENT == 12
	&& GLA_TANGENT_OLD == 13 && GLA_TANGENT_3 == 14, "the model part files give their inputs these locations");

#define RMG_NUM_VARIANTS	32768
static rmg_prog_t	*rmg_progs[RMG_NUM_VARIANTS];

// the variant key's bits
enum
{
	RMG_KEY_LIGHT = 3,					// RMG_LIGHT_*
	RMG_KEY_SHELL = 4, RMG_KEY_REFLECTION = 8, RMG_KEY_SIGHT_PER_VERTEX = 16,
	RMG_KEY_SHADOW_SHIFT = 5, RMG_KEY_SHADOW = 3 << RMG_KEY_SHADOW_SHIFT,	// 1 MD2, 2 MDX, 3 MDX directional
	RMG_KEY_HIGHLIGHT = 128, RMG_KEY_ENVIRONMENT = 256, RMG_KEY_METAL_TEXTURE = 512,
	RMG_KEY_SKIN = 1024, RMG_KEY_THREE_FRAMES = 2048, RMG_KEY_PROPS = 4096, RMG_KEY_DLIGHTS = 8192,
	RMG_KEY_GLTF_MATERIAL = 16384
};

// the variant a draw needs; a shadow draw takes no highlight, property values, dynamic lights or glTF material
static int RMG_Key (const rmg_draw_t *d)
{
	const int	surface = !d->shadow;

	return (d->light & RMG_KEY_LIGHT) | (d->shell ? RMG_KEY_SHELL : 0) | (d->refl ? RMG_KEY_REFLECTION : 0)
		| (d->refl_vlos ? RMG_KEY_SIGHT_PER_VERTEX : 0) | ((d->shadow << RMG_KEY_SHADOW_SHIFT) & RMG_KEY_SHADOW)
		| ((d->highlight && surface) ? RMG_KEY_HIGHLIGHT : 0) | ((d->highlight == 2 && surface) ? RMG_KEY_ENVIRONMENT : 0)
		| ((d->highlight && d->mr && surface) ? RMG_KEY_METAL_TEXTURE : 0) | (d->skin ? RMG_KEY_SKIN : 0)
		| ((d->three_frames && !d->skin) ? RMG_KEY_THREE_FRAMES : 0) | ((d->props && surface) ? RMG_KEY_PROPS : 0)
		| ((d->props && d->dlights && surface && !d->shell) ? RMG_KEY_DLIGHTS : 0)
		| ((d->gltf_material && surface && !d->shell && !d->refl) ? RMG_KEY_GLTF_MATERIAL : 0);
}

// a part file's name (for the log) and its source
typedef struct
{
	const char	*name, *text;
} rmg_part_t;
#define RMG_PART(stem, stage)	{ #stem "." #stage ".glsl", glsl_##stem##_##stage }

// the parts of one stage in the order they are put together
typedef struct
{
	const char	*text[GLP_MAX_PARTS + 1];		// ends with NULL
	const char	*name[GLP_MAX_PARTS];
	int			count;
} rmg_partlist_t;

static void RMG_AddPart (rmg_partlist_t *list, const rmg_part_t *part)
{
	if (list->count == GLP_MAX_PARTS)
	{
		ri.Sys_Error (ERR_FATAL, "RMG_AddPart: more than %d parts in a stage (%s)", GLP_MAX_PARTS, part->name);
		return;
	}
	list->text[list->count] = part->text;
	list->name[list->count] = part->name;
	list->text[++list->count] = NULL;
}

// The tables below are in the order a stage needs its parts: a part calls only the ones before it.
static const rmg_part_t rmg_inputs_vs = RMG_PART (model_inputs, vert);
static const rmg_part_t rmg_pose_vs[] = { RMG_PART (model_pose_frames, vert), RMG_PART (model_pose_three_frames, vert), RMG_PART (model_pose_skin, vert) };
static const rmg_part_t rmg_props_vs[] = { RMG_PART (model_props_default, vert), RMG_PART (model_props_uniform, vert) };
static const rmg_part_t rmg_place_vs[] = { RMG_PART (model_place_none, vert), RMG_PART (model_place_shell, vert) };
static const rmg_part_t rmg_smooth_term_vs = RMG_PART (model_light_smooth_term, vert);
static const rmg_part_t rmg_light_vs[] = { RMG_PART (model_light_shadedots, vert), RMG_PART (model_light_constant, vert), RMG_PART (model_light_directional, vert), RMG_PART (model_light_smooth, vert) };
static const rmg_part_t rmg_dlights_vs[] = { RMG_PART (model_dlights_none, vert), RMG_PART (model_dlights_vertex, vert) };
static const rmg_part_t rmg_sight_vs[] = { RMG_PART (model_sight_entity, vert), RMG_PART (model_sight_vertex, vert) };
static const rmg_part_t rmg_texcoords_vs[] = { RMG_PART (model_texcoords_skin, vert), RMG_PART (model_texcoords_reflection, vert) };
static const rmg_part_t rmg_highlight_vs = RMG_PART (model_highlight, vert);
static const rmg_part_t rmg_surface_color_vs = RMG_PART (model_surface_color, vert);
static const rmg_part_t rmg_shadow_vs[] = { RMG_PART (model_shadow_md2, vert), RMG_PART (model_shadow_mdx, vert), RMG_PART (model_shadow_mdx_directional, vert) };

static const rmg_part_t rmg_texture_transform_fs = RMG_PART (model_texture_transform, frag);
static const rmg_part_t rmg_material_fs[] = { RMG_PART (model_material_plain, frag), RMG_PART (model_material_gltf, frag) };
static const rmg_part_t rmg_props_fs[] = { RMG_PART (model_props_default, frag), RMG_PART (model_props_uniform, frag) };
static const rmg_part_t rmg_metal_fs[] = { RMG_PART (model_metal_constant, frag), RMG_PART (model_metal_texture, frag) };
static const rmg_part_t rmg_highlight_fs = RMG_PART (model_highlight, frag);
static const rmg_part_t rmg_environment_fs[] = { RMG_PART (model_environment_none, frag), RMG_PART (model_environment_map, frag) };
static const rmg_part_t rmg_surface_color_fs = RMG_PART (model_surface_color, frag);

// the pose part: skeletal, three frames, or two frames
static const rmg_part_t *RMG_PosePart (int skin, int three_frames)
{
	return &rmg_pose_vs[skin ? 2 : three_frames ? 1 : 0];
}

// the parts that give a vertex its position, at the start of a surface, shell or shadow vertex stage: inputs, pose,
// property values and placement
static void RMG_PositionParts (int key, int props, rmg_partlist_t *vs)
{
	RMG_AddPart (vs, &rmg_inputs_vs);
	RMG_AddPart (vs, RMG_PosePart (key & RMG_KEY_SKIN, key & RMG_KEY_THREE_FRAMES));
	RMG_AddPart (vs, &rmg_props_vs[props]);
	RMG_AddPart (vs, &rmg_place_vs[(key & RMG_KEY_SHELL) != 0]);
}

static void RMG_SurfaceVertexParts (int key, rmg_partlist_t *vs)
{
	int		light = key & RMG_KEY_LIGHT;

	RMG_PositionParts (key, (key & RMG_KEY_PROPS) != 0, vs);
	if (light == RMG_LIGHT_BASE || light == RMG_LIGHT_SMOOTH)
		RMG_AddPart (vs, &rmg_smooth_term_vs);
	RMG_AddPart (vs, &rmg_light_vs[light]);
	RMG_AddPart (vs, &rmg_dlights_vs[(key & RMG_KEY_DLIGHTS) != 0]);
	if (key & RMG_KEY_REFLECTION)
		RMG_AddPart (vs, &rmg_sight_vs[(key & RMG_KEY_SIGHT_PER_VERTEX) != 0]);
	RMG_AddPart (vs, &rmg_texcoords_vs[(key & RMG_KEY_REFLECTION) != 0]);
	if (key & RMG_KEY_HIGHLIGHT)
		RMG_AddPart (vs, &rmg_highlight_vs);
	RMG_AddPart (vs, &rmg_surface_color_vs);
}

// a planar shadow takes the default property values, whatever the key says
static void RMG_ShadowVertexParts (int key, rmg_partlist_t *vs)
{
	RMG_PositionParts (key, 0, vs);
	RMG_AddPart (vs, &rmg_shadow_vs[((key & RMG_KEY_SHADOW) >> RMG_KEY_SHADOW_SHIFT) - 1]);
}

static void RMG_SurfaceFragmentParts (int key, rmg_partlist_t *fs)
{
	if (key & RMG_KEY_GLTF_MATERIAL)
		RMG_AddPart (fs, &rmg_texture_transform_fs);
	RMG_AddPart (fs, &rmg_material_fs[(key & RMG_KEY_GLTF_MATERIAL) != 0]);
	if (key & RMG_KEY_ENVIRONMENT)
		RMG_AddPart (fs, &rmg_props_fs[(key & RMG_KEY_PROPS) != 0]);
	if (key & RMG_KEY_HIGHLIGHT)
	{
		RMG_AddPart (fs, &rmg_metal_fs[(key & RMG_KEY_METAL_TEXTURE) != 0]);
		RMG_AddPart (fs, &rmg_highlight_fs);
		RMG_AddPart (fs, &rmg_environment_fs[(key & RMG_KEY_ENVIRONMENT) != 0]);
	}
	RMG_AddPart (fs, &rmg_surface_color_fs);
}

static void RMG_AddPaletteDefine (char *defs, size_t size)
{
	size_t	n = strlen (defs);

	Com_sprintf (defs + n, (int)(size - n), "#define PALETTE_SIZE %d\n", RM_PaletteSize ());
}

// the defines that change a stage's interface or an array's size
static void RMG_ProgramDefines (int key, char *defs, size_t size)
{
	defs[0] = 0;
	if (key & RMG_KEY_HIGHLIGHT)
		strcat (defs, "#define HIGHLIGHT\n");
	if (key & RMG_KEY_ENVIRONMENT)
		strcat (defs, "#define ENVIRONMENT\n");
	if (key & RMG_KEY_GLTF_MATERIAL)
		strcat (defs, "#define GLTF_MATERIAL\n");
	if (key & RMG_KEY_SKIN)
		RMG_AddPaletteDefine (defs, size);
}

// the scene lights' parts, listed by the light kinds
static const rmg_part_t rmg_scene_lights_fs[] = { RMG_PART (scene_lights, frag), RMG_PART (model_scene_lights, frag) };

// The light kind's key: the surface key's light bits, and its options from RMG_KEY_HIGHLIGHT up moved down beside
// them. The shell, reflection, line-of-sight and shadow bits between the two have no use in a light pass.
#define RMG_LIGHT_KEY_SHIFT	5
_Static_assert (RMG_KEY_HIGHLIGHT >> RMG_LIGHT_KEY_SHIFT == RMG_KEY_LIGHT + 1, "the options follow the light bits");
static int RMG_LightKey (const rmg_draw_t *d)
{
	const int	key = RMG_Key (d);

	return (key & RMG_KEY_LIGHT) | ((key >> RMG_LIGHT_KEY_SHIFT) & ~RMG_KEY_LIGHT);
}

// the surface key with the same options as a light key
static int RMG_LightSurfaceKey (int key)
{
	return (key & RMG_KEY_LIGHT) | ((key & ~RMG_KEY_LIGHT) << RMG_LIGHT_KEY_SHIFT);
}

static void RMG_LightVertexParts (int key, rmg_partlist_t *vs)
{
	RMG_SurfaceVertexParts (RMG_LightSurfaceKey (key), vs);
}

static void RMG_LightFragmentParts (int key, rmg_partlist_t *fs)
{
	RMG_SurfaceFragmentParts (RMG_LightSurfaceKey (key), fs);
	RMG_AddPart (fs, &rmg_scene_lights_fs[0]);
	RMG_AddPart (fs, &rmg_scene_lights_fs[1]);
}

// the depth kind's key bits
enum { RMG_DEPTH_SKIN = 1, RMG_DEPTH_THREE_FRAMES = 2, RMG_DEPTH_GLTF_MATERIAL = 4 };

// The depth kind's key: what changes a vertex's position (skin, three frames) and the glTF material, whose texture
// transform the alpha mask reads.
static int RMG_DepthKey (const rmg_draw_t *d)
{
	return (d->skin ? RMG_DEPTH_SKIN : 0) | ((d->three_frames && !d->skin) ? RMG_DEPTH_THREE_FRAMES : 0)
		| (d->gltf_material ? RMG_DEPTH_GLTF_MATERIAL : 0);
}

static void RMG_DepthVertexParts (int key, rmg_partlist_t *vs)
{
	RMG_PositionParts (((key & RMG_DEPTH_SKIN) ? RMG_KEY_SKIN : 0) | ((key & RMG_DEPTH_THREE_FRAMES) ? RMG_KEY_THREE_FRAMES : 0), 0, vs);
	RMG_AddPart (vs, &rmg_texcoords_vs[0]);
}

static void RMG_DepthFragmentParts (int key, rmg_partlist_t *fs)
{
	if (key & RMG_DEPTH_GLTF_MATERIAL)
		RMG_AddPart (fs, &rmg_texture_transform_fs);
	RMG_AddPart (fs, &rmg_material_fs[(key & RMG_DEPTH_GLTF_MATERIAL) != 0]);
}

static void RMG_LightDefines (int key, char *defs, size_t size)
{
	RMG_ProgramDefines (RMG_LightSurfaceKey (key), defs, size);
}

static void RMG_DepthDefines (int key, char *defs, size_t size)
{
	defs[0] = 0;
	if (key & RMG_DEPTH_SKIN)
		RMG_AddPaletteDefine (defs, size);
}

// The program kinds: each kind's stage mains and the features it puts before them. The shadow bits make a shadow
// whatever the shell bit says: with the shell bit the shadow is projected from the shell's pushed-out positions.
// Otherwise the shell bit makes a shell. The light and depth kinds have their own keys, and a draw record's pass
// chooses them.
typedef enum { RMG_KIND_SHADOW, RMG_KIND_SHELL, RMG_KIND_SURFACE, RMG_KIND_LIGHT, RMG_KIND_DEPTH } rmg_kind_t;

static const struct
{
	rmg_part_t	vertex_main, fragment_main;
	void		(*vertex_parts) (int key, rmg_partlist_t *vs);
	void		(*fragment_parts) (int key, rmg_partlist_t *fs);		// NULL: the main only
	void		(*defines) (int key, char *defs, size_t size);
	const char	*name;													// what a program's name starts with, before its key
	int			optional;												// the draw can go without this kind's program: a failed build is not fatal
} rmg_kinds[] =
{
	{ RMG_PART (model_shadow, vert), RMG_PART (model_shadow, frag), RMG_ShadowVertexParts, NULL, RMG_ProgramDefines, "rm_", 0 },
	{ RMG_PART (model_surface, vert), RMG_PART (model_shell, frag), RMG_SurfaceVertexParts, NULL, RMG_ProgramDefines, "rm_", 0 },
	{ RMG_PART (model_surface, vert), RMG_PART (model_surface, frag), RMG_SurfaceVertexParts, RMG_SurfaceFragmentParts, RMG_ProgramDefines, "rm_", 0 },
	{ RMG_PART (model_light_pass, vert), RMG_PART (model_light_pass, frag), RMG_LightVertexParts, RMG_LightFragmentParts, RMG_LightDefines, "rml_", 1 },
	{ RMG_PART (model_depth, vert), RMG_PART (model_depth, frag), RMG_DepthVertexParts, RMG_DepthFragmentParts, RMG_DepthDefines, "rmd_", 1 }
};

static rmg_kind_t RMG_KindOf (int key)
{
	return (key & RMG_KEY_SHADOW) ? RMG_KIND_SHADOW : (key & RMG_KEY_SHELL) ? RMG_KIND_SHELL : RMG_KIND_SURFACE;
}

static void RMG_ProgramParts (rmg_kind_t kind, int key, rmg_partlist_t *vs, rmg_partlist_t *fs)
{
	memset (vs, 0, sizeof (*vs));
	memset (fs, 0, sizeof (*fs));
	rmg_kinds[kind].vertex_parts (key, vs);
	RMG_AddPart (vs, &rmg_kinds[kind].vertex_main);
	if (rmg_kinds[kind].fragment_parts)
		rmg_kinds[kind].fragment_parts (key, fs);
	RMG_AddPart (fs, &rmg_kinds[kind].fragment_main);
}

static void RMG_PrintParts (const char *name, const char *stage, const rmg_partlist_t *list)
{
	char	line[1024];
	int		i;

	Com_sprintf (line, sizeof (line), "model shader %s, %s parts:", name, stage);
	for (i = 0; i < list->count; i++)
		Com_sprintf (line + strlen (line), (int)(sizeof (line) - strlen (line)), " %s", list->name[i]);
	R_Printf (PRINT_ALL, "%s\n", line);
}

// builds a program from its stages' parts; 0 when it fails to build
static int RMG_TryBuildProgram (glprog_t *gp, const char *name, const rmg_partlist_t *vs, const rmg_partlist_t *fs, const char *defs)
{
	RMG_Late ("program", name);
	return GLP_Build330Parts (gp, name, vs->text, fs->text, defs);
}

// builds a program the draw cannot go without. A failure prints the parts in order and is fatal
static void RMG_BuildProgram (glprog_t *gp, const char *name, const rmg_partlist_t *vs, const rmg_partlist_t *fs, const char *defs)
{
	if (RMG_TryBuildProgram (gp, name, vs, fs, defs))
		return;
	RMG_PrintParts (name, "vertex", vs);
	RMG_PrintParts (name, "fragment", fs);
	ri.Sys_Error (ERR_FATAL, "model shader variant %s failed to build (see the log above)", name);
}

// builds a program. A failed build is fatal, unless the draw can go without the program (optional: a scene lights'
// or depth pass): then the answer is 0
static int RMG_BuildPassProgram (glprog_t *gp, int optional, const char *name, const rmg_partlist_t *vs, const rmg_partlist_t *fs, const char *defs)
{
	if (!optional)
	{
		RMG_BuildProgram (gp, name, vs, fs, defs);
		return 1;
	}
	return RMG_TryBuildProgram (gp, name, vs, fs, defs);
}

// the handles of the uniforms the table names (-1: this variant has none by that name)
static void RMG_FillHandles (glprog_t *gp, void *handles, const rmg_handle_name_t *names, int count)
{
	int		i;

	for (i = 0; i < count; i++)
		*(int *)((byte *)handles + names[i].offset) = GLP_Uniform (gp, names[i].name);
}

static void RMG_ProgramHandles (rmg_prog_t *p)
{
	RMG_FillHandles (&p->prog, &p->pose, rmg_pose_names, (int)(sizeof (rmg_pose_names) / sizeof (rmg_pose_names[0])));
	RMG_FillHandles (&p->prog, p, rmg_prog_names, (int)(sizeof (rmg_prog_names) / sizeof (rmg_prog_names[0])));
}

// The program of a kind and key, built at first need and kept in *slot. NULL when an optional kind's program failed to
// build.
static rmg_prog_t *RMG_KindProgram (rmg_prog_t **slot, rmg_kind_t kind, int key)
{
	rmg_prog_t		*p = *slot;
	rmg_partlist_t	vs, fs;
	char			defs[128], name[48];

	if (!p)
		p = *slot = (rmg_prog_t *)R_Calloc (1, sizeof (*p), "RMG_KindProgram");
	if (p->built)
		return p;
	if (p->failed)
		return NULL;
	RMG_ProgramParts (kind, key, &vs, &fs);
	rmg_kinds[kind].defines (key, defs, sizeof (defs));
	Com_sprintf (name, sizeof (name), "%s%02x", rmg_kinds[kind].name, key);
	if (!RMG_BuildPassProgram (&p->prog, rmg_kinds[kind].optional, name, &vs, &fs, defs))
	{
		p->failed = 1;
		return NULL;
	}
	RMG_ProgramHandles (p);
	p->dots_loaded = NULL;
	p->built = 1;
	return p;
}

static rmg_prog_t *RMG_Program (int key)
{
	return RMG_KindProgram (&rmg_progs[key], RMG_KindOf (key), key);
}

#define RMG_NUM_LIGHT_VARIANTS	(RMG_NUM_VARIANTS >> RMG_LIGHT_KEY_SHIFT)
#define RMG_NUM_DEPTH_VARIANTS	8
static rmg_prog_t	*rmg_light_progs[RMG_NUM_LIGHT_VARIANTS], *rmg_depth_progs[RMG_NUM_DEPTH_VARIANTS];
static int			rmg_light_failed;		// a program of the scene lights' pass failed to build (RMG_LightsFailed)

int RMG_LightsFailed (void)
{
	return rmg_light_failed;
}

// the program that draws the record's pass, or NULL when it could not be built
static rmg_prog_t *RMG_PassProgram (const rmg_draw_t *d)
{
	rmg_prog_t	*p;
	int			key;

	switch (d->pass)
	{
	case RMG_PASS_LIGHT:
		key = RMG_LightKey (d);
		p = RMG_KindProgram (&rmg_light_progs[key], RMG_KIND_LIGHT, key);
		rmg_light_failed |= !p;
		return p;
	case RMG_PASS_DEPTH:
		key = RMG_DepthKey (d);
		return RMG_KindProgram (&rmg_depth_progs[key], RMG_KIND_DEPTH, key);
	default:
		return RMG_Program (RMG_Key (d));
	}
}

//=============================================================================
// per-model buffers

typedef struct { float s, t, z; } rmg_svert_t;

static void RMG_Normal16 (const float *n, short *out)
{
	out[0] = (short)(n[0] * 32767.0f + (n[0] < 0 ? -0.5f : 0.5f));
	out[1] = (short)(n[1] * 32767.0f + (n[1] < 0 ? -0.5f : 0.5f));
	out[2] = (short)(n[2] * 32767.0f + (n[2] < 0 ? -0.5f : 0.5f));
	out[3] = 0;
}

int RMG_HasTangents (const rmodel_t *rm)
{
	return rm->gpu && rm->gpu->tan.id;
}

int RMG_Bytes (const rmodel_t *rm)
{
	return rm->gpu ? rm->gpu->bytes : 0;
}

static void RMG_EnsureNormals (rmodel_t *rm);

// The variants an ordinary scene draws (the four lights, shells and the three shadow styles, each with and without the third frame stream) are built at
// the first model registration, not at the first draw (it was a 0.6-1 ms hitch per variant in the middle of a frame). Others (reflection,
// specular, props, skin) still build on first use: their keys depend on the entity and its properties.
static int	rmg_warmed;		// RMG_WarmPrograms has built the common variants for this context

static void RMG_WarmPrograms (void)
{
	static const int	keys[] = { 0, 1, 2, 3, 4, 5, 6, 7, 1 << RMG_KEY_SHADOW_SHIFT, 2 << RMG_KEY_SHADOW_SHIFT, 3 << RMG_KEY_SHADOW_SHIFT };
	int			i;

	if (rmg_warmed)
		return;
	rmg_warmed = 1;
	for (i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])); i++)
	{
		RMG_Program (keys[i]);
		RMG_Program (keys[i] | RMG_KEY_THREE_FRAMES);
	}
}

void RMG_Upload (rmodel_t *rm)
{
	rm_gpu_t	*g;
	int			nv = rm->num_verts, nf = rm->num_frames, np = rm->num_poseverts, f, v;
	size_t		stride = rm->fpos ? 16 : 4, bytes;
	byte		*buf;
	rmg_svert_t	*sv;

	if (rm->gpu || nv <= 0 || rm->num_indexes <= 0)
		return;
	bytes = rm->skel ? (size_t)nv * 28 : (size_t)nf * nv * stride;
	if (bytes > (size_t)256 << 20)
	{
		R_Printf (PRINT_ALL, "RMG_Upload: model too large for the GPU path (%u MB), not drawn\n", (unsigned)(bytes >> 20));
		return;
	}
	g = (rm_gpu_t *)R_Calloc (1, sizeof (*g), "RMG_Upload");
	g->pos_stride = rm->skel ? 28 : (int)stride;
	g->skin = rm->skel != NULL;
	g->frames = nf;
	g->verts = nv;

	sv = (rmg_svert_t *)R_Malloc ((size_t)nv * sizeof (*sv), "RMG_Upload");
	for (v = 0; v < nv; v++)
	{
		sv[v].s = rm->verts[v].st[0];
		sv[v].t = rm->verts[v].st[1];
		sv[v].z = (float)rm->verts[v].shadow_z;
	}
	GLB_CreateStatic (&g->stat, GLC_ARRAY_BUFFER, sv, nv * (int)sizeof (*sv));
	free (sv);

	buf = (byte *)R_Malloc (bytes, "RMG_Upload");
	if (rm->skel)
	{
		// the bind pose, normal, palette-local joints and weights of every vertex; the pose is in the joint matrices of each draw
		for (v = 0; v < nv; v++)
		{
			const rm_skinvert_t	*sv2 = &rm->skel->verts[rm->verts[v].posevert];
			byte				*o = buf + (size_t)v * 28;

			memcpy (o, sv2->pos, 12);
			RMG_Normal16 (sv2->nrm, (short *)(o + 12));
			memcpy (o + 20, sv2->lj, 4);
			memcpy (o + 24, sv2->w, 4);
		}
	}
	else if (!rm->fpos)
	{
		for (f = 0; f < nf; f++)
		{
			const dtrivertx_t	*fr = rm->vframes + (size_t)f * np;
			byte				*o = buf + (size_t)f * nv * 4;

			for (v = 0; v < nv; v++, o += 4)
			{
				const dtrivertx_t *t = &fr[rm->verts[v].posevert];

				o[0] = t->v[0]; o[1] = t->v[1]; o[2] = t->v[2]; o[3] = t->lightnormalindex;
			}
		}
	}
	else
	{
		for (f = 0; f < nf; f++)
		{
			const dtrivertx_t	*fr = rm->vframes + (size_t)f * np;
			const float			*fp = rm->fpos + (size_t)f * np * 3;
			float				*o = (float *)(buf + (size_t)f * nv * 16);

			for (v = 0; v < nv; v++, o += 4)
			{
				int pv = rm->verts[v].posevert;

				o[0] = fp[pv * 3]; o[1] = fp[pv * 3 + 1]; o[2] = fp[pv * 3 + 2];
				o[3] = (float)fr[pv].lightnormalindex;
			}
		}
	}
	GLB_CreateStatic (&g->pos, GLC_ARRAY_BUFFER, buf, (int)bytes);
	free (buf);
	GLB_CreateStatic (&g->ibo, GLC_ELEMENT_ARRAY_BUFFER, rm->indexes, rm->num_indexes * (int)sizeof (unsigned short));
	g->bytes = g->stat.size + g->pos.size + g->ibo.size;
	rm->gpu = g;
	rmg_loading = 1;
	if (!rmg_shellstream.id)
		GLB_CreateStream (&rmg_shellstream, GLC_ARRAY_BUFFER, 1 << 20);		// the shell stream at the first model's load, not at the first shell
	rmg_total_bytes += g->bytes;
	rmg_models++;
	RMG_WarmPrograms ();
	if (!g->skin)
		RMG_EnsureNormals (rm);		// the normal stream at load, not at the model's first lit draw (a 7-8 ms hitch for a large model)
	if (rm->ftan && RM_PbrNeedsTangents (rm))
	{
		// the tangent stream of a model with a pbr normal map (no stream, no memory, no attribute for any other model)
		int		tf = rm->tan_frames > 0 ? rm->tan_frames : 1;
		size_t	tb = (size_t)tf * nv * 8;
		short	*tbuf = (short *)malloc (tb);

		if (tbuf)
		{
			for (f = 0; f < tf; f++)
				for (v = 0; v < nv; v++)
				{
					const float	*t = rm->ftan + ((size_t)f * np + rm->verts[v].posevert) * 4;
					short		*o = tbuf + ((size_t)f * nv + v) * 4;

					RMG_Normal16 (t, o);
					o[3] = t[3] < 0 ? -32767 : 32767;
				}
			GLB_CreateStatic (&g->tan, GLC_ARRAY_BUFFER, tbuf, (int)tb);
			free (tbuf);
			g->tan_frames = tf;
			g->bytes += g->tan.size;
			rmg_total_bytes += g->tan.size;
			rmg_total_tan_bytes += g->tan.size;
		}
	}
	rmg_loading = 0;
	R_Printf (PRINT_DEVELOPER, "model buffers: %d vertices x %d frames, %.2f MB (%d bytes, tangent stream %d bytes)%s\n", nv, nf, g->bytes / 1048576.0,
		g->bytes, g->tan.size, rm->skel ?" (skinned: bind pose, joints, weights)" : (rm->fpos ? " (float positions)" : ""));
}

static void RMG_EnsureNormals_ (rmodel_t *rm);
static void RMG_EnsureNormals (rmodel_t *rm)
{
	PROF_BEGIN (PROF_AL_NORMALS);
	RMG_EnsureNormals_ (rm);
	PROF_END (PROF_AL_NORMALS);
}

static void RMG_EnsureNormals_ (rmodel_t *rm)
{
	rm_gpu_t	*g = rm->gpu;
	int			nv = g->verts, nf = g->frames, np = rm->num_poseverts, f, v;
	short		*buf;
	size_t		bytes = (size_t)nf * nv * 8;

	if (g->nrm.id)
		return;
	RMG_Late ("buffer", "normal stream");
	buf = (short *)R_Malloc (bytes, "RMG_EnsureNormals_");
	for (f = 0; f < nf; f++)
	{
		const dtrivertx_t	*fr = rm->vframes + (size_t)f * np;
		short				*o = buf + (size_t)f * nv * 4;

		for (v = 0; v < nv; v++, o += 4)
		{
			if (rm->fnorm && rm->props.normals != RMP_NORMALS_TABLE)
			{
				// normals = file / smooth: the real ones (a glTF replacement's, or computed at load)
				RMG_Normal16 (rm->fnorm + ((size_t)f * np + rm->verts[v].posevert) * 3, o);
			}
			else
			{
				int idx = fr[rm->verts[v].posevert].lightnormalindex;

				if (idx < NUMVERTEXNORMALS)
					RMG_Normal16 (r_avertexnormals[idx], o);
				else
					o[0] = o[1] = o[2] = o[3] = 0;
			}
		}
	}
	GLB_CreateStatic (&g->nrm, GLC_ARRAY_BUFFER, buf, (int)bytes);
	free (buf);
	g->bytes += g->nrm.size;
	rmg_total_bytes += g->nrm.size;
	rmg_total_nrm_bytes += g->nrm.size;
}

void RMG_Free (rmodel_t *rm)
{
	rm_gpu_t	*g = rm->gpu;

	if (!g)
		return;
	rmg_total_bytes -= g->bytes;
	if (g->nrm.id)
		rmg_total_nrm_bytes -= g->nrm.size;
	if (g->tan.id)
		rmg_total_tan_bytes -= g->tan.size;
	rmg_models--;
	GLB_Free (&g->stat);
	GLB_Free (&g->pos);
	GLB_Free (&g->nrm);
	GLB_Free (&g->tan);
	GLB_Free (&g->ibo);
	free (g);
	rm->gpu = NULL;
}

void RMG_PrintTotals (void)
{
	char	tan[64] = "";

	r_logstats.map.model_buffers = rmg_models;		// gl_logstats.c
	r_logstats.map.model_bytes = rmg_total_bytes;
	if (rmg_total_tan_bytes)
		Com_sprintf (tan, sizeof(tan), ", tangent streams %.2f MB", rmg_total_tan_bytes / 1048576.0);		// only when a model has one
	R_Printf (PRINT_DEVELOPER, "model buffers: %d models, %.2f MB (normal streams %.2f MB%s), vertex uniform limit %d components, %d joints per draw (skeletal models); made at a draw since the map load: %d programs, %d buffers\n",
		rmg_models, rmg_total_bytes / 1048576.0, rmg_total_nrm_bytes / 1048576.0, tan, glcaps.max_vertex_uniform_components, RM_PaletteSize (), rmg_late_progs, rmg_late_bufs);
}

//=============================================================================
// the draw: streams, the uniforms of a program from an rmg_draw_t, and the runs

static const glvattr_t rmg_a_stat[] = { { GLA_TEXCOORD0, 2, GL_FLOAT, 0, 0 }, { GLA_MISC, 1, GL_FLOAT, 0, 8 } };
static const glvformat_t rmg_f_stat = { rmg_a_stat, 2, 12 };
static const glvattr_t rmg_a_pos_q8[] = { { GLA_POSITION, 4, GL_UNSIGNED_BYTE, 0, 0 } };
static const glvattr_t rmg_a_old_q8[] = { { GLA_POSITION_OLD, 4, GL_UNSIGNED_BYTE, 0, 0 } };
static const glvformat_t rmg_f_pos_q8 = { rmg_a_pos_q8, 1, 4 }, rmg_f_old_q8 = { rmg_a_old_q8, 1, 4 };
static const glvattr_t rmg_a_pos_f[] = { { GLA_POSITION, 4, GL_FLOAT, 0, 0 } };
static const glvattr_t rmg_a_old_f[] = { { GLA_POSITION_OLD, 4, GL_FLOAT, 0, 0 } };
static const glvformat_t rmg_f_pos_f = { rmg_a_pos_f, 1, 16 }, rmg_f_old_f = { rmg_a_old_f, 1, 16 };
static const glvattr_t rmg_a_nrm[] = { { GLA_NORMAL, 4, GL_SHORT, 1, 0 } };
static const glvattr_t rmg_a_nrm_old[] = { { GLA_NORMAL_OLD, 4, GL_SHORT, 1, 0 } };
static const glvformat_t rmg_f_nrm = { rmg_a_nrm, 1, 8 }, rmg_f_nrm_old = { rmg_a_nrm_old, 1, 8 };
static const glvattr_t rmg_a_3_q8[] = { { GLA_POSITION_3, 4, GL_UNSIGNED_BYTE, 0, 0 } };
static const glvattr_t rmg_a_3_f[] = { { GLA_POSITION_3, 4, GL_FLOAT, 0, 0 } };
static const glvattr_t rmg_a_nrm_3[] = { { GLA_NORMAL_3, 4, GL_SHORT, 1, 0 } };
static const glvformat_t rmg_f_3_q8 = { rmg_a_3_q8, 1, 4 }, rmg_f_3_f = { rmg_a_3_f, 1, 16 }, rmg_f_nrm_3 = { rmg_a_nrm_3, 1, 8 };
static const glvattr_t rmg_a_skin[] = { { GLA_POSITION, 3, GL_FLOAT, 0, 0 }, { GLA_NORMAL, 4, GL_SHORT, 1, 12 }, { GLA_JOINTS, 4, GL_UNSIGNED_BYTE, 0, 20 }, { GLA_WEIGHTS, 4, GL_UNSIGNED_BYTE, 1, 24 } };
static const glvformat_t rmg_f_skin = { rmg_a_skin, 4, 28 };
static const glvattr_t rmg_a_snrm[] = { { GLA_NORMAL, 3, GL_FLOAT, 0, 0 } };
static const glvformat_t rmg_f_snrm = { rmg_a_snrm, 1, 12 };

static const glvattr_t rmg_a_tan[] = { { GLA_TANGENT, 4, GL_SHORT, 1, 0 } };
static const glvattr_t rmg_a_tan_old[] = { { GLA_TANGENT_OLD, 4, GL_SHORT, 1, 0 } };
static const glvattr_t rmg_a_tan_3[] = { { GLA_TANGENT_3, 4, GL_SHORT, 1, 0 } };
static const glvformat_t rmg_f_tan = { rmg_a_tan, 1, 8 }, rmg_f_tan_old = { rmg_a_tan_old, 1, 8 }, rmg_f_tan_3 = { rmg_a_tan_3, 1, 8 };

static glbuf_t	rmg_shellstream;

#define RMG_POSEDSTREAM_BYTES	(4 << 20)	// a draw needs at most RM_MAX_RENDERVERTS x 32 bytes

static glbuf_t	rmg_posedstream;			// the posed points of the entities' draws (made at the first posed entity)
static int		rmg_posedtried;				// rmg_posedstream was asked for: it is not asked for again after a failure

// the posed points last streamed: the entity's later runs and passes of the same frame draw from them again
static struct
{
	const rm_posed_t	*posed;
	int					framecount, orphans;
	int					pos, nrm, tan;		// offsets in rmg_posedstream; tan -1 without tangents
} rmg_posedlast;

// what the current draw's streams are (GLV_Draw consumes the recorded streams, so every run records them again)
static struct
{
	rm_gpu_t	*g;
	rmg_prog_t	*prog;
	struct rmg_pbrprog_s	*pbrprog;		// a pbr run (prog NULL then)
	int			frame, oldframe, frame3, three_frames;
	int			use_nrm, use_snrm, snrm_off;
	int			use_tan;					// the tangent streams (a pbr normal map)
	int			posed;						// the positions, normals and tangents come from rmg_posedstream (rmg_posedlast)
} rmg_cur;

int RMG_PosedStream (void)
{
	if (!rmg_posedtried)
	{
		rmg_posedtried = 1;
		RMG_Late ("buffer", "posed stream");
		GLB_CreateStream (&rmg_posedstream, GLC_ARRAY_BUFFER, RMG_POSEDSTREAM_BYTES);
		if (!rmg_posedstream.id)
			R_Printf (PRINT_DEVELOPER, "no posed stream: posed entities are drawn from their frames\n");
	}
	return rmg_posedstream.id != 0;
}

// the posed points of the draw into the stream once per entity and frame, per render vertex: positions as four floats (the
// shader's float format), then normals and tangents as four normalised shorts. 0 when the stream cannot hold them.
static int RMG_StreamPosed (const rmg_draw_t *d)
{
	const rmodel_t		*rm = d->rm;
	const rm_posed_t	*p = d->posed;
	const int			nv = rm->gpu->verts, tan_bytes = p->tan ? nv * 8 : 0;
	float				*pos;
	short				*nrm, *tan;
	int					off, v;

	if (rmg_posedlast.posed == p && rmg_posedlast.framecount == r_framecount && rmg_posedlast.orphans == glb_stats.orphans)
		return 1;
	pos = (float *)GLB_StreamAlloc (&rmg_posedstream, nv * 24 + tan_bytes, 4, &off);
	if (!pos)
		return 0;
	nrm = (short *)(pos + nv * 4);
	tan = nrm + nv * 4;
	for (v = 0; v < nv; v++)
	{
		const int	pv = rm->verts[v].posevert;
		float		*at = pos + v * 4;

		VectorCopy (p->pos[pv], at);
		at[3] = 0;
		RMG_Normal16 (p->nrm[pv], nrm + v * 4);
		if (tan_bytes)
		{
			RMG_Normal16 (p->tan[pv], tan + v * 4);
			tan[v * 4 + 3] = p->tan[pv][3] < 0 ? -32767 : 32767;
		}
	}
	GLB_StreamCommit (&rmg_posedstream);
	rmg_posedlast.posed = p;
	rmg_posedlast.framecount = r_framecount;
	rmg_posedlast.orphans = glb_stats.orphans;
	rmg_posedlast.pos = off;
	rmg_posedlast.nrm = off + nv * 16;
	rmg_posedlast.tan = tan_bytes ? off + nv * 24 : -1;
	return 1;
}

// the draw's posed points, when it has some. 0 when they cannot be streamed (RMG_PosedStream said the stream is there, so
// this does not happen): the run is not drawn and nothing is left bound
static int RMG_BeginPosed (const rmg_draw_t *d)
{
	rmg_cur.posed = d->posed != NULL;
	if (!d->posed || RMG_StreamPosed (d))
		return 1;
	RMG_End ();
	return 0;
}

// the posed points as the streams of the frame path: one position, the old position the same, the normals and tangents likewise
// (a model with a tangent stream has its tangents posed: both come from the same tangents)
static void RMG_SetPosedStreams (void)
{
	GLV_SetStream (&rmg_f_pos_f, &rmg_posedstream, rmg_posedlast.pos);
	GLV_SetStream (&rmg_f_old_f, &rmg_posedstream, rmg_posedlast.pos);
	if (rmg_cur.use_nrm)
	{
		GLV_SetStream (&rmg_f_nrm, &rmg_posedstream, rmg_posedlast.nrm);
		GLV_SetStream (&rmg_f_nrm_old, &rmg_posedstream, rmg_posedlast.nrm);
	}
	if (rmg_cur.use_tan && rmg_posedlast.tan >= 0)
	{
		GLV_SetStream (&rmg_f_tan, &rmg_posedstream, rmg_posedlast.tan);
		GLV_SetStream (&rmg_f_tan_old, &rmg_posedstream, rmg_posedlast.tan);
	}
}

// the draw reads normals: the model's own (made now, if they were not made at load), or the posed ones
static void RMG_UseNormals (const rmg_draw_t *d)
{
	if (!d->posed)
		RMG_EnsureNormals (d->rm);
	rmg_cur.use_nrm = 1;
}

static void RMG_SetStreams (void)
{
	rm_gpu_t	*g = rmg_cur.g;

	GLV_SetStream (&rmg_f_stat, &g->stat, 0);
	if (rmg_cur.posed)
	{
		RMG_SetPosedStreams ();
		return;
	}
	if (rmg_cur.use_tan)
	{
		// the tangents; one static set (skeletal, morph without tangent deltas) or one per frame
		int		tf = g->tan_frames > 1;

		GLV_SetStream (&rmg_f_tan, &g->tan, tf ? rmg_cur.frame * g->verts * 8 : 0);
		if (!g->skin)
		{
			GLV_SetStream (&rmg_f_tan_old, &g->tan, tf ? rmg_cur.oldframe * g->verts * 8 : 0);
			if (rmg_cur.three_frames)
				GLV_SetStream (&rmg_f_tan_3, &g->tan, tf ? rmg_cur.frame3 * g->verts * 8 : 0);
		}
	}
	if (g->skin)
	{
		GLV_SetStream (&rmg_f_skin, &g->pos, 0);
		return;
	}
	if (g->pos_stride == 4)
	{
		GLV_SetStream (&rmg_f_pos_q8, &g->pos, rmg_cur.frame * g->verts * 4);
		GLV_SetStream (&rmg_f_old_q8, &g->pos, rmg_cur.oldframe * g->verts * 4);
		if (rmg_cur.three_frames)
			GLV_SetStream (&rmg_f_3_q8, &g->pos, rmg_cur.frame3 * g->verts * 4);
	}
	else
	{
		GLV_SetStream (&rmg_f_pos_f, &g->pos, rmg_cur.frame * g->verts * 16);
		GLV_SetStream (&rmg_f_old_f, &g->pos, rmg_cur.oldframe * g->verts * 16);
		if (rmg_cur.three_frames)
			GLV_SetStream (&rmg_f_3_f, &g->pos, rmg_cur.frame3 * g->verts * 16);
	}
	if (rmg_cur.use_nrm)
	{
		GLV_SetStream (&rmg_f_nrm, &g->nrm, rmg_cur.frame * g->verts * 8);
		GLV_SetStream (&rmg_f_nrm_old, &g->nrm, rmg_cur.oldframe * g->verts * 8);
		if (rmg_cur.three_frames)
			GLV_SetStream (&rmg_f_nrm_3, &g->nrm, rmg_cur.frame3 * g->verts * 8);
	}
	else if (rmg_cur.use_snrm)
		GLV_SetStream (&rmg_f_snrm, &rmg_shellstream, rmg_cur.snrm_off);
}

//=============================================================================
// the pbr programs (materials with shading = pbr): 16 variants with their own key and part lists. Their lights arrive as uniforms
// from RM_PbrLights (gl_rmdraw.c). They shade per pixel in linear light, encode the result to sRGB and apply the prelude's fog.

typedef struct rmg_pbrprog_s
{
	glprog_t	prog;
	int			built, failed;
	rmg_pose_handles_t	pose;
	int			alpha, front_face, eye, base_factor, pbr_factors, emission, use_emission_map;
	int			base_transform, metal_transform, normal_transform, emission_transform, occlusion_transform;
	int			light_mode, peak, ambient, table_light_direction, light_directions, light_radiances;
	int			dlight_position, dlight_color, dlight_divisor;
	int			env_params, terminator_ambient, rotation;
} rmg_pbrprog_t;

#define RMG_PBR_HANDLE(field)	RMG_HANDLE (rmg_pbrprog_t, field)
static const rmg_handle_name_t rmg_pbr_names[] =
{
	RMG_PBR_HANDLE (alpha), RMG_PBR_HANDLE (front_face), RMG_PBR_HANDLE (eye),
	RMG_PBR_HANDLE (base_factor), RMG_PBR_HANDLE (pbr_factors), RMG_PBR_HANDLE (emission), RMG_PBR_HANDLE (use_emission_map),
	RMG_PBR_HANDLE (base_transform), RMG_PBR_HANDLE (metal_transform), RMG_PBR_HANDLE (normal_transform),
	RMG_PBR_HANDLE (emission_transform), RMG_PBR_HANDLE (occlusion_transform),
	RMG_PBR_HANDLE (light_mode), RMG_PBR_HANDLE (peak), RMG_PBR_HANDLE (ambient), RMG_PBR_HANDLE (table_light_direction),
	RMG_PBR_HANDLE (light_directions), RMG_PBR_HANDLE (light_radiances),
	RMG_PBR_HANDLE (dlight_position), RMG_PBR_HANDLE (dlight_color), RMG_PBR_HANDLE (dlight_divisor),
	RMG_PBR_HANDLE (env_params), RMG_PBR_HANDLE (terminator_ambient), RMG_PBR_HANDLE (rotation)
};

// the pbr variant key's bits
enum { RMG_PBR_SKIN = 1, RMG_PBR_THREE_FRAMES = 2, RMG_PBR_NORMAL_MAP = 4, RMG_PBR_OCCLUSION = 8 };
#define RMG_PBR_VARIANTS	16
static rmg_pbrprog_t	rmg_pbr_progs[RMG_PBR_VARIANTS], rmg_pbr_light_progs[RMG_PBR_VARIANTS];		// the base programs and the scene lights' pass
int						rmg_pbr_builds;			// pbr programs built (r_profile, the model buffers line)

static int RMG_PbrKey (const rmg_draw_t *d)
{
	return (d->skin ? RMG_PBR_SKIN : 0) | ((d->three_frames && !d->skin) ? RMG_PBR_THREE_FRAMES : 0)
		| (d->pbr_normal_map ? RMG_PBR_NORMAL_MAP : 0) | (d->pbr_occ ? RMG_PBR_OCCLUSION : 0);
}

static const rmg_part_t rmg_pbr_normal_map_vs = RMG_PART (model_pbr_normal_map, vert);
static const rmg_part_t rmg_pbr_main_vs = RMG_PART (model_pbr, vert);
static const rmg_part_t rmg_color_space_fs = RMG_PART (model_color_space, frag);
static const rmg_part_t rmg_pbr_surface_fs = RMG_PART (model_pbr_surface, frag);
static const rmg_part_t rmg_pbr_normal_fs[] = { RMG_PART (model_pbr_normal_vertex, frag), RMG_PART (model_pbr_normal_map, frag) };
static const rmg_part_t rmg_pbr_brdf_fs = RMG_PART (model_pbr_brdf, frag);
static const rmg_part_t rmg_pbr_lights_fs = RMG_PART (model_pbr_lights, frag);
static const rmg_part_t rmg_pbr_finish_fs = RMG_PART (model_pbr_finish, frag);
static const rmg_part_t rmg_pbr_occlusion_fs[] = { RMG_PART (model_pbr_occlusion_none, frag), RMG_PART (model_pbr_occlusion_map, frag) };
static const rmg_part_t rmg_pbr_color_fs = RMG_PART (model_pbr_color, frag);
static const rmg_part_t rmg_pbr_main_fs = RMG_PART (model_pbr, frag);
static const rmg_part_t rmg_pbr_light_main_fs = RMG_PART (model_pbr_light_pass, frag);

// the end of a pbr fragment stage: the base main, or for the scene lights' pass the lights' parts and its own main
static void RMG_PbrMainParts (int light_pass, rmg_partlist_t *fs)
{
	if (light_pass)
	{
		RMG_AddPart (fs, &rmg_scene_lights_fs[0]);
		RMG_AddPart (fs, &rmg_scene_lights_fs[1]);
		RMG_AddPart (fs, &rmg_pbr_light_main_fs);
	}
	else
		RMG_AddPart (fs, &rmg_pbr_main_fs);
}

static void RMG_PbrProgramParts (int key, int light_pass, rmg_partlist_t *vs, rmg_partlist_t *fs)
{
	memset (vs, 0, sizeof (*vs));
	memset (fs, 0, sizeof (*fs));
	RMG_AddPart (vs, &rmg_inputs_vs);
	RMG_AddPart (vs, RMG_PosePart (key & RMG_PBR_SKIN, key & RMG_PBR_THREE_FRAMES));
	if (key & RMG_PBR_NORMAL_MAP)
		RMG_AddPart (vs, &rmg_pbr_normal_map_vs);
	RMG_AddPart (vs, &rmg_pbr_main_vs);

	RMG_AddPart (fs, &rmg_texture_transform_fs);
	RMG_AddPart (fs, &rmg_color_space_fs);
	RMG_AddPart (fs, &rmg_material_fs[1]);
	RMG_AddPart (fs, &rmg_pbr_surface_fs);
	RMG_AddPart (fs, &rmg_pbr_normal_fs[(key & RMG_PBR_NORMAL_MAP) != 0]);
	RMG_AddPart (fs, &rmg_pbr_brdf_fs);
	RMG_AddPart (fs, &rmg_pbr_lights_fs);
	RMG_AddPart (fs, &rmg_pbr_finish_fs);
	RMG_AddPart (fs, &rmg_pbr_occlusion_fs[(key & RMG_PBR_OCCLUSION) != 0]);
	RMG_AddPart (fs, &rmg_pbr_color_fs);
	RMG_PbrMainParts (light_pass, fs);
}

static void RMG_PbrProgramDefines (int key, char *defs, size_t size)
{
	defs[0] = 0;
	if (key & RMG_PBR_NORMAL_MAP)
		strcat (defs, "#define NORMAL_MAP\n");
	if (key & RMG_PBR_SKIN)
		RMG_AddPaletteDefine (defs, size);
}

static void RMG_PbrProgramHandles (rmg_pbrprog_t *p)
{
	RMG_FillHandles (&p->prog, &p->pose, rmg_pose_names, (int)(sizeof (rmg_pose_names) / sizeof (rmg_pose_names[0])));
	RMG_FillHandles (&p->prog, p, rmg_pbr_names, (int)(sizeof (rmg_pbr_names) / sizeof (rmg_pbr_names[0])));
}

// The pbr program of a key in the base table or the scene lights' one, built at first need. NULL when a scene lights'
// program failed to build.
static rmg_pbrprog_t *RMG_PbrTableProgram (rmg_pbrprog_t *table, int key, int light_pass)
{
	rmg_pbrprog_t	*p = &table[key & (RMG_PBR_VARIANTS - 1)];
	rmg_partlist_t	vs, fs;
	char			defs[128], name[48];

	if (p->built)
		return p;
	if (p->failed)
		return NULL;
	RMG_PbrProgramParts (key, light_pass, &vs, &fs);
	RMG_PbrProgramDefines (key, defs, sizeof (defs));
	Com_sprintf (name, sizeof (name), light_pass ? "rm_pbr_light_%x" : "rm_pbr_%x", key);
	if (!RMG_BuildPassProgram (&p->prog, light_pass, name, &vs, &fs, defs))
	{
		p->failed = 1;
		return NULL;
	}
	RMG_PbrProgramHandles (p);
	p->built = 1;
	rmg_pbr_builds++;
	return p;
}

static rmg_pbrprog_t *RMG_PbrProgram (int key)
{
	return RMG_PbrTableProgram (rmg_pbr_progs, key, 0);
}

// the pbr program that draws the record's pass, or NULL: the depth pass never takes the pbr path
static rmg_pbrprog_t *RMG_PbrPassProgram (const rmg_draw_t *d)
{
	if (d->pass == RMG_PASS_BASE)
		return RMG_PbrProgram (RMG_PbrKey (d));
	if (d->pass == RMG_PASS_LIGHT)
	{
		rmg_pbrprog_t	*p = RMG_PbrTableProgram (rmg_pbr_light_progs, RMG_PbrKey (d), 1);

		rmg_light_failed |= !p;
		return p;
	}
	return NULL;
}

static float	rmg_alpha_cutoff = -1;		// RMG_SetAlphaMask's value; negative: no alpha mask

// the program the current draw bound, or NULL
static glprog_t *RMG_BoundProgram (void)
{
	return rmg_cur.pbrprog ? &rmg_cur.pbrprog->prog : rmg_cur.prog ? &rmg_cur.prog->prog : NULL;
}

// the pose handles of the program the current draw bound, or NULL
static const rmg_pose_handles_t *RMG_BoundPose (void)
{
	return rmg_cur.pbrprog ? &rmg_cur.pbrprog->pose : rmg_cur.prog ? &rmg_cur.prog->pose : NULL;
}

// puts the alpha mask on the program the current draw bound
static void RMG_ApplyAlphaMask (void)
{
	GLE_AlphaTest (RMG_BoundProgram (), rmg_alpha_cutoff >= 0 ? GL_GEQUAL : 0, rmg_alpha_cutoff);
}

void RMG_SetAlphaMask (float cutoff)
{
	if (cutoff == rmg_alpha_cutoff)
		return;
	rmg_alpha_cutoff = cutoff;
	if (rmg_cur.g)
		RMG_ApplyAlphaMask ();
}

// the pose, for every model program
static void RMG_PoseUniforms (glprog_t *gp, const rmg_pose_handles_t *h, const rmg_draw_t *d)
{
	GLP_Set3fv (gp, h->frame_scale, d->frame_scale);
	GLP_Set3fv (gp, h->old_frame_scale, d->old_frame_scale);
	GLP_Set3fv (gp, h->frame_offset, d->frame_offset);
	GLP_Set1f (gp, h->backlerp, d->backlerp);
	if (d->three_frames && !d->skin)
	{
		GLP_Set3fv (gp, h->third_frame_scale, d->third_frame_scale);
		GLP_Set3fv (gp, h->normal_weights, d->normal_weights);
	}
}

static void RMG_LightUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set3fv (gp, p->shade, d->shade);
	if (d->light == RMG_LIGHT_BASE && p->shadedots >= 0 && p->dots_loaded != d->shadedots)
	{
		GLP_Set4fvN (gp, p->shadedots, 64, d->shadedots);
		p->dots_loaded = d->shadedots;
	}
	if (d->light == RMG_LIGHT_DIR)
	{
		GLP_Set3fvN (gp, p->light_vectors, RMG_NUM_LIGHTS, &d->light_vectors[0][0]);
		GLP_Set3fvN (gp, p->light_colors, RMG_NUM_LIGHTS, &d->light_colors[0][0]);
		GLP_Set4fv (gp, p->post_floor, d->post_floor);
		GLP_Set3fv (gp, p->post_dlight, d->post_dlight);
		GLP_Set4fv (gp, p->post_options, d->post_options);
	}
	if (d->light == RMG_LIGHT_SMOOTH || (p->smooth_light_direction >= 0 && d->gltf_material))
		GLP_Set3fv (gp, p->smooth_light_direction, d->smooth_light_direction);
	if (d->gltf_material && p->back_shade >= 0)
		GLP_Set3fv (gp, p->back_shade, d->back_shade);
}

static void RMG_ShadowUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set3fv (gp, p->shadow_vector, d->shadow_vector);
	GLP_Set1f (gp, p->height_above_floor, d->height_above_floor);
	GLP_Set1f (gp, p->floor_z, d->floor_z);
	GLP_Set1f (gp, p->alpha, d->alpha);
	if (d->shadow == 3)
	{
		GLP_Set3fvN (gp, p->rotation, 3, d->rotation);
		GLP_Set3fv (gp, p->origin, d->origin);
	}
}

static void RMG_ReflectionUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	GLP_Set3fvN (&p->prog, p->rotation, 3, d->rotation);
	GLP_Set3fv (&p->prog, p->origin, d->origin);
	GLP_Set3fv (&p->prog, p->view_origin, d->view_origin);
	GLP_Set3fv (&p->prog, p->sight, d->sight);
}

// the highlight, its metal-roughness image and its environment image
static void RMG_HighlightUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set3fv (gp, p->highlight_direction, d->highlight_direction);
	GLP_Set3fv (gp, p->highlight_color, d->highlight_color);
	GLP_Set3fv (gp, p->eye, d->eye);
	GLP_Set4fv (gp, p->material, d->material);
	if (d->mr)
	{
		GLP_Set1f (gp, p->roughness_factor, d->roughness_factor);
		GL_BindUnit (2, d->mr->texnum);
	}
	if (d->highlight == 2 && d->env)
		GL_BindUnit (1, d->env->texnum);
}

// the draw's alpha and whether it samples the skin; then a glTF material's texture transforms, emission and front face
static void RMG_MaterialUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set1f (gp, p->alpha, d->alpha);
	GLP_Set1f (gp, p->use_texture, (d->notex || d->shell) ? 0.0f : 1.0f);
	if (!d->gltf_material || p->base_transform < 0)
		return;
	GLP_Set3fvN (gp, p->base_transform, 2, d->transforms[0]);
	GLP_Set3fvN (gp, p->metal_transform, 2, d->transforms[1]);
	GLP_Set3fvN (gp, p->emission_transform, 2, d->transforms[2]);
	GLP_Set3fv (gp, p->emission, d->emission);
	GLP_Set1f (gp, p->use_emission_map, d->emission_map ? 1.0f : 0.0f);
	GLP_Set1f (gp, p->front_face, (float)d->front_face);
	if (d->emission_map)
		GL_BindUnit (3, d->emission_map->texnum);
}

// the model's property values (the programs that read them are the ones with RMG_KEY_PROPS)
static void RMG_PropsUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	if (!d->props)
		return;
	GLP_Set4fvN (gp, p->prop_values, 2, d->prop_values);
	if (p->env_gain >= 0)
		GLP_Set1f (gp, p->env_gain, d->env_gain);
	if (d->dlights && p->dlight_position >= 0)
	{
		GLP_Set4fvN (gp, p->dlight_position, 8, &d->dlight_position[0][0]);
		GLP_Set4fvN (gp, p->dlight_color, 8, &d->dlight_color[0][0]);
	}
}

// the uniforms of a lit model's program, of its light pass and of a depth pass
static void RMG_SurfaceUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	if (d->pass == RMG_PASS_DEPTH)
	{
		RMG_MaterialUniforms (p, d);		// the base colour texture's transform, for the alpha mask
		return;
	}
	RMG_LightUniforms (p, d);
	RMG_MaterialUniforms (p, d);
	RMG_PropsUniforms (p, d);
	if (d->highlight)
		RMG_HighlightUniforms (p, d);
	if (d->refl)
		RMG_ReflectionUniforms (p, d);
}

// the glTF material of a pbr run: factors, texture transforms, emission, the images of units 2 to 4
static void RMG_PbrMaterialUniforms (rmg_pbrprog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set1f (gp, p->alpha, d->alpha);
	GLP_Set1f (gp, p->front_face, (float)d->front_face);
	GLP_Set3fv (gp, p->eye, d->eye);
	GLP_Set4fv (gp, p->base_factor, d->pbr_base_factor);
	GLP_Set3fv (gp, p->pbr_factors, d->pbr_factors);
	GLP_Set3fv (gp, p->emission, d->pbr_emission);
	GLP_Set1f (gp, p->use_emission_map, d->pbr_emission_map ? 1.0f : 0.0f);
	GLP_Set3fvN (gp, p->base_transform, 2, d->pbr_transforms[0]);
	GLP_Set3fvN (gp, p->metal_transform, 2, d->pbr_transforms[1]);
	GLP_Set3fvN (gp, p->normal_transform, 2, d->pbr_transforms[2]);
	GLP_Set3fvN (gp, p->emission_transform, 2, d->pbr_transforms[3]);
	GL_BindUnit (2, d->pbr_mr->texnum);
	if (d->pbr_emission_map)
		GL_BindUnit (3, d->pbr_emission_map->texnum);
	if (d->pbr_normal_map)
		GL_BindUnit (4, d->pbr_nrm->texnum);
}

// the light mapping of the draw, the dynamic lights, and the ambient terms with the environment and the occlusion image
static void RMG_PbrLightUniforms (rmg_pbrprog_t *p, const rmg_draw_t *d)
{
	glprog_t		*gp = &p->prog;
	float			light_mode[4] = { 0, 0, 0, 0 };
	static const float	zero[8][4] = { { 0 } };

	light_mode[0] = d->pbr_light_mode == 0 ? 1.0f : 0.0f;
	light_mode[1] = d->pbr_noceil ? 1.0f : 0.0f;
	GLP_Set4fv (gp, p->light_mode, light_mode);
	GLP_Set3fv (gp, p->peak, d->pbr_peak);
	GLP_Set3fv (gp, p->ambient, d->pbr_ambient);
	GLP_Set3fv (gp, p->table_light_direction, d->pbr_table_light_direction);
	GLP_Set3fvN (gp, p->light_directions, RMG_NUM_LIGHTS, &d->pbr_light_directions[0][0]);
	GLP_Set3fvN (gp, p->light_radiances, RMG_NUM_LIGHTS, &d->pbr_light_radiances[0][0]);
	// the dynamic lights (RM_PropsDraw: model space, w the intensity / the formula); none: zero intensity
	GLP_Set4fvN (gp, p->dlight_position, 8, d->dlights ? &d->dlight_position[0][0] : &zero[0][0]);
	GLP_Set4fvN (gp, p->dlight_color, 8, d->dlights ? &d->dlight_color[0][0] : &zero[0][0]);
	GLP_Set1f (gp, p->dlight_divisor, d->prop_values[6] > 0 ? d->prop_values[6] : 256.0f);
	GLP_Set4fv (gp, p->env_params, d->pbr_env_params);
	GLP_Set3fv (gp, p->terminator_ambient, d->pbr_terminator_ambient);
	GLP_Set3fvN (gp, p->rotation, 3, d->rotation);
	GL_BindUnit (1, d->pbr_env->texnum);
	if (d->pbr_occ)
	{
		GLP_Set3fvN (gp, p->occlusion_transform, 2, d->pbr_transforms[4]);
		GL_BindUnit (5, d->pbr_occ->texnum);		// often the metallic-roughness image (unit 2) again
	}
}

static int RMG_BeginPbr (const rmg_draw_t *d)
{
	rmodel_t		*rm = d->rm;
	rm_gpu_t		*g = rm->gpu;
	rmg_pbrprog_t	*p = RMG_PbrPassProgram (d);

	if (!p)
		return 0;
	GLP_Use (&p->prog);
	RMG_PoseUniforms (&p->prog, &p->pose, d);
	RMG_PbrMaterialUniforms (p, d);
	RMG_PbrLightUniforms (p, d);

	rmg_cur.g = g;
	rmg_cur.prog = NULL;
	rmg_cur.pbrprog = p;
	rmg_cur.frame = d->frame;
	rmg_cur.oldframe = d->oldframe;
	rmg_cur.frame3 = d->frame3;
	rmg_cur.three_frames = d->three_frames && !d->skin;
	rmg_cur.use_snrm = 0;
	rmg_cur.use_nrm = 0;
	rmg_cur.use_tan = d->pbr_normal_map && g->tan.id;
	RMG_ApplyAlphaMask ();
	if (!g->skin)
		RMG_UseNormals (d);
	return RMG_BeginPosed (d);
}

// the program a run selects, built without drawing (RM_WarmModel); with an animation declaration also its third-stream twin
void RMG_Warm (const rmg_draw_t *d)
{
	if (!d->rm->gpu)
		return;
	if (d->pbr)
	{
		RMG_PbrProgram (RMG_PbrKey (d));
		if (d->rm->anim && !d->skin)
			RMG_PbrProgram (RMG_PbrKey (d) | RMG_PBR_THREE_FRAMES);
		return;
	}
	RMG_Program (RMG_Key (d));
	if (d->rm->anim && !d->skin)
		RMG_Program (RMG_Key (d) | RMG_KEY_THREE_FRAMES);
}

// the shell of a pose whose frame and old frame are the same, as Kingpin 1.21 draws it: each vertex is pushed out
// along another vertex's normal; those normals, one per render vertex, go into the shell stream
static void RMG_UseShellNormals (const rmg_draw_t *d, const rm_gpu_t *g)
{
	int		off, n = g->verts * 12;
	float	*dst;

	if (!rmg_shellstream.id)
	{
		RMG_Late ("buffer", "shell stream");
		GLB_CreateStream (&rmg_shellstream, GLC_ARRAY_BUFFER, 1 << 20);
	}
	dst = (float *)GLB_StreamAlloc (&rmg_shellstream, n, 4, &off);
	if (dst)
	{
		memcpy (dst, d->shell_normals, n);
		GLB_StreamCommit (&rmg_shellstream);
		rmg_cur.use_snrm = 1;
		rmg_cur.snrm_off = off;
	}
}

// whether the draw reads the model's normals: lighting, reflection, highlight, dynamic lights, a glTF material or a light pass
static qboolean RMG_ReadsNormals (const rmg_draw_t *d)
{
	return d->pass == RMG_PASS_LIGHT || d->light == RMG_LIGHT_DIR || d->light == RMG_LIGHT_SMOOTH || d->refl || d->highlight
		|| (d->props && d->dlights && !d->shell) || (d->gltf_material && !d->shell);
}

// the normals the draw reads: the model's, the skin's own, or a shell's
static void RMG_SelectNormals (const rmg_draw_t *d, const rm_gpu_t *g)
{
	if (g->skin || d->pass == RMG_PASS_DEPTH)
		return;		// normals come from the skin stream, or a depth pass reads none
	if (!d->shadow && RMG_ReadsNormals (d))
		RMG_UseNormals (d);
	else if (d->shell && d->shell_normals)
		RMG_UseShellNormals (d, g);
	else if (d->shell)
		RMG_UseNormals (d);
}

int RMG_Begin (const rmg_draw_t *d)
{
	rm_gpu_t	*g = d->rm->gpu;
	rmg_prog_t	*p;

	if (!g)
		return 0;
	if (d->pbr)
		return RMG_BeginPbr (d);
	p = RMG_PassProgram (d);
	if (!p)
		return 0;

	GLP_Use (&p->prog);
	RMG_PoseUniforms (&p->prog, &p->pose, d);
	if (d->shadow)
		RMG_ShadowUniforms (p, d);
	else
		RMG_SurfaceUniforms (p, d);

	rmg_cur.g = g;
	rmg_cur.prog = p;
	rmg_cur.pbrprog = NULL;
	rmg_cur.use_tan = 0;
	rmg_cur.frame = d->frame;
	rmg_cur.oldframe = d->oldframe;
	rmg_cur.frame3 = d->frame3;
	rmg_cur.three_frames = d->three_frames && !d->skin;
	rmg_cur.use_nrm = rmg_cur.use_snrm = 0;
	RMG_ApplyAlphaMask ();
	RMG_SelectNormals (d, g);
	return RMG_BeginPosed (d);
}

// the joint matrices of one palette of the skeletal model of the current draw (d->joints: all joints; the palette picks and orders its own)
void RMG_SetPalette (const rmg_draw_t *d, int palette)
{
	const rm_skel_t				*sk = d->rm->skel;
	glprog_t					*gp = RMG_BoundProgram ();
	const rmg_pose_handles_t	*pose = RMG_BoundPose ();
	float						rows[128 * 12];
	int							i, n;

	if (!sk || !gp || !pose || pose->joints < 0 || palette < 0 || palette >= sk->num_palettes)
		return;
	n = sk->pal_count[palette];
	if (n > RM_PaletteSize ())			// the size u_joints was built with
		n = RM_PaletteSize ();
	for (i = 0; i < n; i++)
		memcpy (rows + i * 12, d->joints + sk->pal_joints[sk->pal_first[palette] + i] * 12, 12 * sizeof(float));
	GLP_Set4fvN (gp, pose->joints, n * 3, rows);
}

void RMG_DrawRun (const rmodel_t *rm, int first_index, int num_indexes)
{
	RMG_SetStreams ();
	GLV_Draw (GL_TRIANGLES, num_indexes, GL_UNSIGNED_SHORT, &rm->gpu->ibo, first_index * 2);
	if (rmg_check_errors)
	{
		GLenum e = qglGetError ();

		if (e != GL_NO_ERROR)
		{
			if (rmg_errors_seen++ < 8)
				R_Printf (PRINT_ALL, "RMG_DrawRun: glGetError 0x%x\n", e);
		}
	}
}

void RMG_End (void)
{
	memset (&rmg_cur, 0, sizeof (rmg_cur));
	GLV_Reset ();
}

// frees a table's programs and empties it
static void RMG_FreePrograms (rmg_prog_t **table, int count)
{
	int		i;

	for (i = 0; i < count; i++)
	{
		if (table[i] && table[i]->built)
			GLP_Free (&table[i]->prog);
		free (table[i]);
		table[i] = NULL;
	}
}

void RMG_Shutdown (void)
{
	int i;

	memset (&rmg_cur, 0, sizeof (rmg_cur));
	rmg_warmed = 0;
	rmg_alpha_cutoff = -1;
	RMG_FreePrograms (rmg_progs, RMG_NUM_VARIANTS);
	for (i = 0; i < RMG_PBR_VARIANTS; i++)
	{
		if (rmg_pbr_progs[i].built)
			GLP_Free (&rmg_pbr_progs[i].prog);
		memset (&rmg_pbr_progs[i], 0, sizeof(rmg_pbr_progs[i]));
		if (rmg_pbr_light_progs[i].built)
			GLP_Free (&rmg_pbr_light_progs[i].prog);
		memset (&rmg_pbr_light_progs[i], 0, sizeof(rmg_pbr_light_progs[i]));
	}
	RMG_FreePrograms (rmg_light_progs, RMG_NUM_LIGHT_VARIANTS);
	RMG_FreePrograms (rmg_depth_progs, RMG_NUM_DEPTH_VARIANTS);
	rmg_light_failed = 0;
	GLB_Free (&rmg_shellstream);
	memset (&rmg_shellstream, 0, sizeof (rmg_shellstream));
	GLB_Free (&rmg_posedstream);
	memset (&rmg_posedstream, 0, sizeof (rmg_posedstream));
	rmg_posedtried = 0;
	memset (&rmg_posedlast, 0, sizeof (rmg_posedlast));
}
