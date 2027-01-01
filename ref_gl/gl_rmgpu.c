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
 * Programs: a variant's stages are put together from the part files shaders/model_*.glsl, one alternative of one feature per file,
 * chosen by the variant key (no run-time branching on the entity, no dynamic loops; the only non-constant indexing is of uniform arrays).
 * A stage ends with the main of its program kind: a lit model, a shell, a planar shadow, or the pbr program. Every kind poses with the
 * same expressions, computes the position as written ("precise", where the driver has GL_ARB_gpu_shader5) and declares gl_Position
 * invariant, so the reflection pass and the skin pass of a reflective model draw at equal depth (GL_LEQUAL) and agree to the bit. Fog is done in the fragment shader; alpha test, blending and depth state stay fixed-function.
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

// a handle field of a struct and the uniform it holds: "u_" and the field's name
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
	int			fogon;
	int			shade, alpha, use_texture, shadedots, light_vectors, light_colors, post_floor, post_dlight, post_options;
	int			smooth_light_direction, back_shade;
	int			shadow_vector, height_above_floor, floor_z;
	int			rotation, origin, view_origin, sight;
	int			highlight_direction, highlight_color, eye, material, roughness_factor;
	int			props, env_gain, dlight_position, dlight_color;
	int			base_transform, metal_transform, emission_transform, emission, use_emission_map, front_face;
	const float	*dots_loaded;		// the shadedots row last uploaded (rows are static arrays)
} rmg_prog_t;

#define RMG_PROG_HANDLE(field)	RMG_HANDLE (rmg_prog_t, field)
static const rmg_handle_name_t rmg_prog_names[] =
{
	RMG_PROG_HANDLE (fogon), RMG_PROG_HANDLE (shade), RMG_PROG_HANDLE (alpha), RMG_PROG_HANDLE (use_texture),
	RMG_PROG_HANDLE (shadedots), RMG_PROG_HANDLE (light_vectors), RMG_PROG_HANDLE (light_colors),
	RMG_PROG_HANDLE (post_floor), RMG_PROG_HANDLE (post_dlight), RMG_PROG_HANDLE (post_options),
	RMG_PROG_HANDLE (smooth_light_direction), RMG_PROG_HANDLE (back_shade),
	RMG_PROG_HANDLE (shadow_vector), RMG_PROG_HANDLE (height_above_floor), RMG_PROG_HANDLE (floor_z),
	RMG_PROG_HANDLE (rotation), RMG_PROG_HANDLE (origin), RMG_PROG_HANDLE (view_origin), RMG_PROG_HANDLE (sight),
	RMG_PROG_HANDLE (highlight_direction), RMG_PROG_HANDLE (highlight_color), RMG_PROG_HANDLE (eye),
	RMG_PROG_HANDLE (material), RMG_PROG_HANDLE (roughness_factor),
	RMG_PROG_HANDLE (props), RMG_PROG_HANDLE (env_gain), RMG_PROG_HANDLE (dlight_position), RMG_PROG_HANDLE (dlight_color),
	RMG_PROG_HANDLE (base_transform), RMG_PROG_HANDLE (metal_transform), RMG_PROG_HANDLE (emission_transform),
	RMG_PROG_HANDLE (emission), RMG_PROG_HANDLE (use_emission_map), RMG_PROG_HANDLE (front_face)
};

#define RMG_NUM_VARIANTS	32768
static rmg_prog_t	*rmg_progs[RMG_NUM_VARIANTS];

// variant key: bits 0-1 light, 2 shell, 3 refl, 4 refl_vlos, 5-6 shadow, 7 spec, 8 env, 9 metallicRoughness texture, 10 skin, 11 blend3 (third frame stream),
// 12 props (property values that differ from the compiled-in literals, as uniforms), 13 per-vertex dynamic lights (with props),
// 14 glTF material extras (double-sided lighting, emission, texture transforms; lit pass-0 draws only)
static int RMG_Key (const rmg_draw_t *d)
{
	return (d->light & 3) | (d->shell ? 4 : 0) | (d->refl ? 8 : 0) | (d->refl_vlos ? 16 : 0) | ((d->shadow & 3) << 5) | ((d->spec && !d->shadow) ? 128 : 0) | ((d->spec == 2 && !d->shadow) ? 256 : 0) | ((d->spec && d->mr && !d->shadow) ? 512 : 0) | (d->skin ? 1024 : 0) | ((d->blend3 && !d->skin) ? 2048 : 0)
		| ((d->props && !d->shadow) ? 4096 : 0) | ((d->props && d->dlights && !d->shadow && !d->shell) ? 8192 : 0) | ((d->matx && !d->shadow && !d->shell && !d->refl) ? 16384 : 0);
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
		return;
	list->text[list->count] = part->text;
	list->name[list->count] = part->name;
	list->text[++list->count] = NULL;
}

// The tables below are in the order a stage needs its parts: a part calls only the ones before it.
static const rmg_part_t rmg_inputs_vs = RMG_PART (model_inputs, vert);
static const rmg_part_t rmg_pose_vs[] = { RMG_PART (model_pose_frames, vert), RMG_PART (model_pose_three_frames, vert), RMG_PART (model_pose_skin, vert) };
static const rmg_part_t rmg_props_vs[] = { RMG_PART (model_props_default, vert), RMG_PART (model_props_uniform, vert) };
static const rmg_part_t rmg_place_vs[] = { RMG_PART (model_place_posed, vert), RMG_PART (model_place_shell, vert) };
static const rmg_part_t rmg_smooth_term_vs = RMG_PART (model_light_smooth_term, vert);
static const rmg_part_t rmg_light_vs[] = { RMG_PART (model_light_shadedots, vert), RMG_PART (model_light_constant, vert), RMG_PART (model_light_directional, vert), RMG_PART (model_light_smooth, vert) };
static const rmg_part_t rmg_dlights_vs[] = { RMG_PART (model_dlights_none, vert), RMG_PART (model_dlights_vertex, vert) };
static const rmg_part_t rmg_sight_vs[] = { RMG_PART (model_sight_entity, vert), RMG_PART (model_sight_vertex, vert) };
static const rmg_part_t rmg_texcoords_vs[] = { RMG_PART (model_texcoords_skin, vert), RMG_PART (model_texcoords_reflection, vert) };
static const rmg_part_t rmg_highlight_vs = RMG_PART (model_highlight, vert);
static const rmg_part_t rmg_shadow_vs[] = { RMG_PART (model_shadow_md2, vert), RMG_PART (model_shadow_mdx, vert), RMG_PART (model_shadow_mdx_directional, vert) };

static const rmg_part_t rmg_texture_transform_fs = RMG_PART (model_texture_transform, frag);
static const rmg_part_t rmg_material_fs[] = { RMG_PART (model_material_plain, frag), RMG_PART (model_material_gltf, frag) };
static const rmg_part_t rmg_props_fs[] = { RMG_PART (model_props_default, frag), RMG_PART (model_props_uniform, frag) };
static const rmg_part_t rmg_metal_fs[] = { RMG_PART (model_metal_constant, frag), RMG_PART (model_metal_texture, frag) };
static const rmg_part_t rmg_highlight_fs = RMG_PART (model_highlight, frag);

// the part of a pose table for a skeletal, three-frame or ordinary pose
static const rmg_part_t *RMG_PosePart (int skin, int three_frames)
{
	return &rmg_pose_vs[skin ? 2 : three_frames ? 1 : 0];
}

// inputs, pose, property values and placement: the start of every model vertex stage
static void RMG_PoseParts (int key, int props, rmg_partlist_t *vs)
{
	RMG_AddPart (vs, &rmg_inputs_vs);
	RMG_AddPart (vs, RMG_PosePart (key & 1024, key & 2048));
	RMG_AddPart (vs, &rmg_props_vs[props]);
	RMG_AddPart (vs, &rmg_place_vs[(key >> 2) & 1]);
}

static void RMG_SurfaceVertexParts (int key, rmg_partlist_t *vs)
{
	int		light = key & 3;

	RMG_PoseParts (key, (key >> 12) & 1, vs);
	if (light == RMG_LIGHT_BASE || light == RMG_LIGHT_SMOOTH)
		RMG_AddPart (vs, &rmg_smooth_term_vs);
	RMG_AddPart (vs, &rmg_light_vs[light]);
	RMG_AddPart (vs, &rmg_dlights_vs[(key >> 13) & 1]);
	if (key & 8)
		RMG_AddPart (vs, &rmg_sight_vs[(key >> 4) & 1]);
	RMG_AddPart (vs, &rmg_texcoords_vs[(key >> 3) & 1]);
	if (key & 128)
		RMG_AddPart (vs, &rmg_highlight_vs);
}

// a planar shadow takes the default property values, whatever the key says
static void RMG_ShadowVertexParts (int key, rmg_partlist_t *vs)
{
	RMG_PoseParts (key, 0, vs);
	RMG_AddPart (vs, &rmg_shadow_vs[((key >> 5) & 3) - 1]);
}

static void RMG_SurfaceFragmentParts (int key, rmg_partlist_t *fs)
{
	if (key & 16384)
		RMG_AddPart (fs, &rmg_texture_transform_fs);
	RMG_AddPart (fs, &rmg_material_fs[(key >> 14) & 1]);
	if (key & 256)
		RMG_AddPart (fs, &rmg_props_fs[(key >> 12) & 1]);
	if (key & 128)
	{
		RMG_AddPart (fs, &rmg_metal_fs[(key >> 9) & 1]);
		RMG_AddPart (fs, &rmg_highlight_fs);
	}
}

// The program kinds: each kind's stage mains and the features it puts before them. Key bits 5-6 make a shadow
// whatever bit 2 says (a shell entity's shadow is its shell's); otherwise bit 2 is a shell.
typedef enum { RMG_KIND_SHADOW, RMG_KIND_SHELL, RMG_KIND_SURFACE } rmg_kind_t;

static const struct
{
	rmg_part_t	vertex_main, fragment_main;
	void		(*vertex_parts) (int key, rmg_partlist_t *vs);
	void		(*fragment_parts) (int key, rmg_partlist_t *fs);		// NULL: the main only
} rmg_kinds[] =
{
	{ RMG_PART (model_shadow, vert), RMG_PART (model_shadow, frag), RMG_ShadowVertexParts, NULL },
	{ RMG_PART (model_surface, vert), RMG_PART (model_shell, frag), RMG_SurfaceVertexParts, NULL },
	{ RMG_PART (model_surface, vert), RMG_PART (model_surface, frag), RMG_SurfaceVertexParts, RMG_SurfaceFragmentParts }
};

static rmg_kind_t RMG_KindOf (int key)
{
	return (key & 0x60) ? RMG_KIND_SHADOW : (key & 4) ? RMG_KIND_SHELL : RMG_KIND_SURFACE;
}

static void RMG_ProgramParts (int key, rmg_partlist_t *vs, rmg_partlist_t *fs)
{
	const rmg_kind_t	kind = RMG_KindOf (key);

	memset (vs, 0, sizeof (*vs));
	memset (fs, 0, sizeof (*fs));
	rmg_kinds[kind].vertex_parts (key, vs);
	RMG_AddPart (vs, &rmg_kinds[kind].vertex_main);
	if (rmg_kinds[kind].fragment_parts)
		rmg_kinds[kind].fragment_parts (key, fs);
	RMG_AddPart (fs, &rmg_kinds[kind].fragment_main);
}

static void RMG_AddPaletteDefine (char *defs, size_t size)
{
	size_t	n = strlen (defs);

	Com_sprintf (defs + n, (int)(size - n), "#define PALETTE_SIZE %d\n", RM_PaletteSize ());
}

// the driver's fma lines, then the defines that change a stage's interface or an array's size
static void RMG_ProgramDefines (int key, char *defs, size_t size)
{
	Com_sprintf (defs, (int)size, "%s", GLP_FmaDefines ());
	if (key & 128)
		strcat (defs, "#define HIGHLIGHT\n");
	if (key & 256)
		strcat (defs, "#define ENVIRONMENT\n");
	if (key & 16384)
		strcat (defs, "#define GLTF_MATERIAL\n");
	if (key & 1024)
		RMG_AddPaletteDefine (defs, size);
}

// joins a stage's parts after its prefix into one string
static char *RMG_JoinParts (const char *prefix, const rmg_partlist_t *list)
{
	size_t	size = strlen (prefix) + 1;
	char	*text, *at;
	int		i;

	for (i = 0; i < list->count; i++)
		size += strlen (list->text[i]);
	text = (char *)R_Malloc (size, "RMG_JoinParts");
	at = text + sprintf (text, "%s", prefix);
	for (i = 0; i < list->count; i++)
		at += sprintf (at, "%s", list->text[i]);
	return text;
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

// builds a program from its stages' parts; on failure the log names the parts in order
static qboolean RMG_BuildProgram (glprog_t *gp, const char *name, const rmg_partlist_t *vs, const rmg_partlist_t *fs, const char *defs)
{
	char		*vtext = RMG_JoinParts (glsl_fog_vertex, vs), *ftext = RMG_JoinParts (glsl_fog_fragment, fs);
	qboolean	ok = GLP_Build (gp, name, vtext, ftext, defs, glp_attrib_names, GLA_COUNT);

	free (vtext);
	free (ftext);
	if (!ok)
	{
		RMG_PrintParts (name, "vertex", vs);
		RMG_PrintParts (name, "fragment", fs);
	}
	return ok;
}

// the handles of the uniforms the table names (-1: this variant has none by that name)
static void RMG_FillHandles (glprog_t *gp, void *handles, const rmg_handle_name_t *names, int count)
{
	int		i;

	for (i = 0; i < count; i++)
		*(int *)((byte *)handles + names[i].offset) = GLP_Uniform (gp, names[i].name);
}

// the samplers s_tex0 .. s_tex5 on units 0 .. 5
static void RMG_SetSamplers (glprog_t *gp)
{
	char	name[16];
	int		i;

	for (i = 0; i < 6; i++)
	{
		Com_sprintf (name, sizeof (name), "s_tex%d", i);
		GLP_Set1i (gp, GLP_Uniform (gp, name), i);
	}
}

static void RMG_ProgramHandles (rmg_prog_t *p)
{
	RMG_FillHandles (&p->prog, &p->pose, rmg_pose_names, (int)(sizeof (rmg_pose_names) / sizeof (rmg_pose_names[0])));
	RMG_FillHandles (&p->prog, p, rmg_prog_names, (int)(sizeof (rmg_prog_names) / sizeof (rmg_prog_names[0])));
	RMG_SetSamplers (&p->prog);
}

static rmg_prog_t *RMG_Program (int key)
{
	rmg_prog_t		*p = rmg_progs[key];
	rmg_partlist_t	vs, fs;
	char			defs[256], name[48];
	unsigned		prev_prog = GLP_Current ();

	if (!p)
		p = rmg_progs[key] = (rmg_prog_t *)R_Calloc (1, sizeof (*p), "RMG_Program");
	if (p->built)
		return p;
	if (p->failed)
		return NULL;
	RMG_ProgramParts (key, &vs, &fs);
	RMG_ProgramDefines (key, defs, sizeof (defs));
	sprintf (name, "rm_%02x", key);
	RMG_Late ("program", name);
	if (!RMG_BuildProgram (&p->prog, name, &vs, &fs, defs))
	{
		p->failed = 1;
		ri.Sys_Error (ERR_FATAL, "model shader variant %s failed to build (see the log above)", name);
		return NULL;
	}
	RMG_ProgramHandles (p);
	GLP_UseId (prev_prog);		// the sampler setup bound it; a build at load must not leave it bound for the loading screen
	p->dots_loaded = NULL;
	p->built = 1;
	return p;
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
static void RMG_WarmPrograms (void)
{
	static int	done;
	static const int	keys[] = { 0, 1, 2, 3, 4, 5, 6, 7, 0x20, 0x40, 0x60 };
	int			i;

	if (done)
		return;
	done = 1;
	for (i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])); i++)
	{
		RMG_Program (keys[i]);
		RMG_Program (keys[i] | 2048);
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
	int			frame, oldframe, frame3, blend3;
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
			if (rmg_cur.blend3)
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
		if (rmg_cur.blend3)
			GLV_SetStream (&rmg_f_3_q8, &g->pos, rmg_cur.frame3 * g->verts * 4);
	}
	else
	{
		GLV_SetStream (&rmg_f_pos_f, &g->pos, rmg_cur.frame * g->verts * 16);
		GLV_SetStream (&rmg_f_old_f, &g->pos, rmg_cur.oldframe * g->verts * 16);
		if (rmg_cur.blend3)
			GLV_SetStream (&rmg_f_3_f, &g->pos, rmg_cur.frame3 * g->verts * 16);
	}
	if (rmg_cur.use_nrm)
	{
		GLV_SetStream (&rmg_f_nrm, &g->nrm, rmg_cur.frame * g->verts * 8);
		GLV_SetStream (&rmg_f_nrm_old, &g->nrm, rmg_cur.oldframe * g->verts * 8);
		if (rmg_cur.blend3)
			GLV_SetStream (&rmg_f_nrm_3, &g->nrm, rmg_cur.frame3 * g->verts * 8);
	}
	else if (rmg_cur.use_snrm)
		GLV_SetStream (&rmg_f_snrm, &rmg_shellstream, rmg_cur.snrm_off);
}

//=============================================================================
// the pbr programs (materials with shading = pbr): their own table of part lists, since the model key's 15 bits are all used. Their lights
// arrive as uniforms from RM_PbrLights (gl_rmdraw.c). They shade per pixel in linear light, encode the result to sRGB and apply the
// shared fog; blending stays fixed-function.

typedef struct rmg_pbrprog_s
{
	glprog_t	prog;
	int			built, failed;
	rmg_pose_handles_t	pose;
	int			fogon;
	int			alpha, front_face, eye, base_factor, pbr_factors, emission, use_emission_map;
	int			base_transform, metal_transform, normal_transform, emission_transform, occlusion_transform;
	int			light_mode, peak, ambient, table_light_direction, light_directions, light_radiances;
	int			dlight_position, dlight_color, dlight_divisor;
	int			env_params, terminator_ambient, rotation;
	int			occlusion_sampler;		// s_tex5: the occlusion image's unit
} rmg_pbrprog_t;

#define RMG_PBR_HANDLE(field)	RMG_HANDLE (rmg_pbrprog_t, field)
static const rmg_handle_name_t rmg_pbr_names[] =
{
	RMG_PBR_HANDLE (fogon), RMG_PBR_HANDLE (alpha), RMG_PBR_HANDLE (front_face), RMG_PBR_HANDLE (eye),
	RMG_PBR_HANDLE (base_factor), RMG_PBR_HANDLE (pbr_factors), RMG_PBR_HANDLE (emission), RMG_PBR_HANDLE (use_emission_map),
	RMG_PBR_HANDLE (base_transform), RMG_PBR_HANDLE (metal_transform), RMG_PBR_HANDLE (normal_transform),
	RMG_PBR_HANDLE (emission_transform), RMG_PBR_HANDLE (occlusion_transform),
	RMG_PBR_HANDLE (light_mode), RMG_PBR_HANDLE (peak), RMG_PBR_HANDLE (ambient), RMG_PBR_HANDLE (table_light_direction),
	RMG_PBR_HANDLE (light_directions), RMG_PBR_HANDLE (light_radiances),
	RMG_PBR_HANDLE (dlight_position), RMG_PBR_HANDLE (dlight_color), RMG_PBR_HANDLE (dlight_divisor),
	RMG_PBR_HANDLE (env_params), RMG_PBR_HANDLE (terminator_ambient), RMG_PBR_HANDLE (rotation)
};

// the pbr variants: bit 0 skin, 1 three frames, 2 normal map, 3 occlusion map
#define RMG_PBR_VARIANTS	16
static rmg_pbrprog_t	rmg_pbr_progs[RMG_PBR_VARIANTS];
int						rmg_pbr_builds;			// pbr programs built (r_profile, the model buffers line)

static int RMG_PbrKey (const rmg_draw_t *d)
{
	return (d->skin ? 1 : 0) | ((d->blend3 && !d->skin) ? 2 : 0) | (d->pbr_nmap ? 4 : 0) | (d->pbr_occ ? 8 : 0);
}

static const rmg_part_t rmg_pbr_tangent_vs = RMG_PART (model_pbr_tangent, vert);
static const rmg_part_t rmg_pbr_main_vs = RMG_PART (model_pbr, vert);
static const rmg_part_t rmg_color_space_fs = RMG_PART (model_color_space, frag);
static const rmg_part_t rmg_pbr_surface_fs = RMG_PART (model_pbr_surface, frag);
static const rmg_part_t rmg_pbr_normal_fs[] = { RMG_PART (model_pbr_normal_vertex, frag), RMG_PART (model_pbr_normal_map, frag) };
static const rmg_part_t rmg_pbr_brdf_fs = RMG_PART (model_pbr_brdf, frag);
static const rmg_part_t rmg_pbr_lights_fs = RMG_PART (model_pbr_lights, frag);
static const rmg_part_t rmg_pbr_finish_fs = RMG_PART (model_pbr_finish, frag);
static const rmg_part_t rmg_pbr_occlusion_fs[] = { RMG_PART (model_pbr_occlusion_none, frag), RMG_PART (model_pbr_occlusion_map, frag) };
static const rmg_part_t rmg_pbr_main_fs = RMG_PART (model_pbr, frag);

static void RMG_PbrProgramParts (int key, rmg_partlist_t *vs, rmg_partlist_t *fs)
{
	memset (vs, 0, sizeof (*vs));
	memset (fs, 0, sizeof (*fs));
	RMG_AddPart (vs, &rmg_inputs_vs);
	RMG_AddPart (vs, RMG_PosePart (key & 1, key & 2));
	if (key & 4)
		RMG_AddPart (vs, &rmg_pbr_tangent_vs);
	RMG_AddPart (vs, &rmg_pbr_main_vs);

	RMG_AddPart (fs, &rmg_texture_transform_fs);
	RMG_AddPart (fs, &rmg_color_space_fs);
	RMG_AddPart (fs, &rmg_material_fs[1]);
	RMG_AddPart (fs, &rmg_pbr_surface_fs);
	RMG_AddPart (fs, &rmg_pbr_normal_fs[(key >> 2) & 1]);
	RMG_AddPart (fs, &rmg_pbr_brdf_fs);
	RMG_AddPart (fs, &rmg_pbr_lights_fs);
	RMG_AddPart (fs, &rmg_pbr_finish_fs);
	RMG_AddPart (fs, &rmg_pbr_occlusion_fs[(key >> 3) & 1]);
	RMG_AddPart (fs, &rmg_pbr_main_fs);
}

static void RMG_PbrProgramDefines (int key, char *defs, size_t size)
{
	Com_sprintf (defs, (int)size, "%s", GLP_FmaDefines ());
	if (key & 4)
		strcat (defs, "#define NORMAL_MAP\n");
	if (key & 1)
		RMG_AddPaletteDefine (defs, size);
}

static rmg_pbrprog_t *RMG_PbrProgram (int key)
{
	rmg_pbrprog_t	*p = &rmg_pbr_progs[key & (RMG_PBR_VARIANTS - 1)];
	rmg_partlist_t	vs, fs;
	char			defs[256], name[48];
	unsigned		prev_prog = GLP_Current ();

	if (p->built)
		return p;
	if (p->failed)
		return NULL;
	RMG_PbrProgramParts (key, &vs, &fs);
	RMG_PbrProgramDefines (key, defs, sizeof (defs));
	sprintf (name, "rm_pbr_%x", key);
	RMG_Late ("program", name);
	if (!RMG_BuildProgram (&p->prog, name, &vs, &fs, defs))
	{
		p->failed = 1;
		ri.Sys_Error (ERR_FATAL, "model shader variant %s failed to build (see the log above)", name);
		return NULL;
	}
	RMG_FillHandles (&p->prog, &p->pose, rmg_pose_names, (int)(sizeof (rmg_pose_names) / sizeof (rmg_pose_names[0])));
	RMG_FillHandles (&p->prog, p, rmg_pbr_names, (int)(sizeof (rmg_pbr_names) / sizeof (rmg_pbr_names[0])));
	p->occlusion_sampler = GLP_Uniform (&p->prog, "s_tex5");
	RMG_SetSamplers (&p->prog);
	GLP_UseId (prev_prog);		// as RMG_Program
	p->built = 1;
	rmg_pbr_builds++;
	return p;
}

static float	rmg_alpha_cutoff = -1;		// RMG_SetAlphaMask's value; negative: no alpha mask

// puts the alpha mask on the program the current draw bound
static void RMG_ApplyAlphaMask (void)
{
	glprog_t *gp = rmg_cur.pbrprog ? &rmg_cur.pbrprog->prog : rmg_cur.prog ? &rmg_cur.prog->prog : NULL;

	if (gp)
		GLE_AlphaTest (gp, rmg_alpha_cutoff >= 0 ? GL_GEQUAL : 0, rmg_alpha_cutoff);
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
	GLP_Set3fv (gp, h->frame_scale, d->frontv);
	GLP_Set3fv (gp, h->old_frame_scale, d->backv);
	GLP_Set3fv (gp, h->frame_offset, d->move);
	GLP_Set1f (gp, h->backlerp, d->backlerp);
	if (d->blend3 && !d->skin)
	{
		GLP_Set3fv (gp, h->third_frame_scale, d->thirdv);
		GLP_Set3fv (gp, h->normal_weights, d->nw);
	}
}

static void RMG_LightUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set3fv (gp, p->shade, d->shade);
	if (d->light == RMG_LIGHT_BASE && p->shadedots >= 0 && p->dots_loaded != d->dots)
	{
		GLP_Set4fvN (gp, p->shadedots, 64, d->dots);
		p->dots_loaded = d->dots;
	}
	if (d->light == RMG_LIGHT_DIR)
	{
		GLP_Set3fvN (gp, p->light_vectors, RMG_NUM_LIGHTS, &d->lightvec[0][0]);
		GLP_Set3fvN (gp, p->light_colors, RMG_NUM_LIGHTS, &d->lightcol[0][0]);
		GLP_Set4fv (gp, p->post_floor, d->post_floor);
		GLP_Set3fv (gp, p->post_dlight, d->post_dlight);
		GLP_Set4fv (gp, p->post_options, d->post_opt);
	}
	if (d->light == RMG_LIGHT_SMOOTH || (p->smooth_light_direction >= 0 && d->matx))
		GLP_Set3fv (gp, p->smooth_light_direction, d->ldir);
	if (d->matx && p->back_shade >= 0)
		GLP_Set3fv (gp, p->back_shade, d->shade_b);
}

static void RMG_ShadowUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set3fv (gp, p->shadow_vector, d->shadevec);
	GLP_Set1f (gp, p->height_above_floor, d->lheight);
	GLP_Set1f (gp, p->floor_z, d->height);
	GLP_Set1f (gp, p->alpha, d->alpha);
	if (d->shadow == 3)
	{
		GLP_Set3fvN (gp, p->rotation, 3, d->rot);
		GLP_Set3fv (gp, p->origin, d->trans);
	}
}

static void RMG_ReflectionUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	GLP_Set3fvN (&p->prog, p->rotation, 3, d->rot);
	GLP_Set3fv (&p->prog, p->origin, d->trans);
	GLP_Set3fv (&p->prog, p->view_origin, d->vieworg);
	GLP_Set3fv (&p->prog, p->sight, d->los);
}

// the highlight, its metal-roughness image and its environment image
static void RMG_HighlightUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set3fv (gp, p->highlight_direction, d->sdir);
	GLP_Set3fv (gp, p->highlight_color, d->scol);
	GLP_Set3fv (gp, p->eye, d->eye);
	GLP_Set4fv (gp, p->material, d->spec_mat);
	if (d->mr)
	{
		GLP_Set1f (gp, p->roughness_factor, d->mr_rough);
		GL_BindUnit (2, d->mr->texnum);
	}
	if (d->spec == 2 && d->env)
	{
		GL_SelectTexture (GL_TEXTURE1_SGIS);
		GL_Bind (d->env->texnum);
		GL_SelectTexture (GL_TEXTURE0_SGIS);
	}
}

// the skin texture, and a glTF material's texture transforms and emission
static void RMG_MaterialUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set1f (gp, p->alpha, d->alpha);
	GLP_Set1f (gp, p->use_texture, (d->notex || d->shell) ? 0.0f : 1.0f);
	if (!d->matx || p->base_transform < 0)
		return;
	GLP_Set3fvN (gp, p->base_transform, 2, d->xf[0]);
	GLP_Set3fvN (gp, p->metal_transform, 2, d->xf[1]);
	GLP_Set3fvN (gp, p->emission_transform, 2, d->xf[2]);
	GLP_Set3fv (gp, p->emission, d->emis);
	GLP_Set1f (gp, p->use_emission_map, d->emis_tex ? 1.0f : 0.0f);
	GLP_Set1f (gp, p->front_face, (float)d->ffront);
	if (d->emis_tex)
		GL_BindUnit (3, d->emis_tex->texnum);
}

// the model's property values (the programs that read them are the ones with key bit 12)
static void RMG_PropsUniforms (rmg_prog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	if (!d->props)
		return;
	GLP_Set4fvN (gp, p->props, 2, d->pvec);
	if (p->env_gain >= 0)
		GLP_Set1f (gp, p->env_gain, d->penv);
	if (d->dlights && p->dlight_position >= 0)
	{
		GLP_Set4fvN (gp, p->dlight_position, 8, &d->dlpos[0][0]);
		GLP_Set4fvN (gp, p->dlight_color, 8, &d->dlcol[0][0]);
	}
}

// the glTF material of a pbr run: factors, texture transforms, emission, the images of units 2 to 4
static void RMG_PbrMaterialUniforms (rmg_pbrprog_t *p, const rmg_draw_t *d)
{
	glprog_t	*gp = &p->prog;

	GLP_Set1f (gp, p->alpha, d->alpha);
	GLP_Set1f (gp, p->front_face, (float)d->ffront);
	GLP_Set3fv (gp, p->eye, d->eye);
	GLP_Set4fv (gp, p->base_factor, d->pbr_basef);
	GLP_Set3fv (gp, p->pbr_factors, d->pbr_mrf);
	GLP_Set3fv (gp, p->emission, d->pbr_emisf);
	GLP_Set1f (gp, p->use_emission_map, d->pbr_emis ? 1.0f : 0.0f);
	GLP_Set3fvN (gp, p->base_transform, 2, d->pbr_xf[0]);
	GLP_Set3fvN (gp, p->metal_transform, 2, d->pbr_xf[1]);
	GLP_Set3fvN (gp, p->normal_transform, 2, d->pbr_xf[2]);
	GLP_Set3fvN (gp, p->emission_transform, 2, d->pbr_xf[3]);
	GL_BindUnit (2, d->pbr_mr->texnum);
	if (d->pbr_emis)
		GL_BindUnit (3, d->pbr_emis->texnum);
	if (d->pbr_nmap)
		GL_BindUnit (4, d->pbr_nrm->texnum);
}

// the light mapping of the draw, the dynamic lights, and the ambient terms with the environment and the occlusion image
static void RMG_PbrLightUniforms (rmg_pbrprog_t *p, const rmg_draw_t *d)
{
	glprog_t		*gp = &p->prog;
	float			light_mode[4] = { 0, 0, 0, 0 };
	static const float	zero[8][4] = { { 0 } };

	light_mode[0] = d->pbr_lmode == 0 ? 1.0f : 0.0f;
	light_mode[1] = d->pbr_noceil ? 1.0f : 0.0f;
	GLP_Set4fv (gp, p->light_mode, light_mode);
	GLP_Set3fv (gp, p->peak, d->pbr_peak);
	GLP_Set3fv (gp, p->ambient, d->pbr_amb);
	GLP_Set3fv (gp, p->table_light_direction, d->pbr_ldir0);
	GLP_Set3fvN (gp, p->light_directions, RMG_NUM_LIGHTS, &d->pbr_ld[0][0]);
	GLP_Set3fvN (gp, p->light_radiances, RMG_NUM_LIGHTS, &d->pbr_lr[0][0]);
	// the dynamic lights (RM_PropsDraw: model space, w the intensity / the formula); none: zero intensity
	GLP_Set4fvN (gp, p->dlight_position, 8, d->dlights ? &d->dlpos[0][0] : &zero[0][0]);
	GLP_Set4fvN (gp, p->dlight_color, 8, d->dlights ? &d->dlcol[0][0] : &zero[0][0]);
	GLP_Set1f (gp, p->dlight_divisor, d->pvec[6] > 0 ? d->pvec[6] : 256.0f);
	GLP_Set4fv (gp, p->env_params, d->pbr_envp);
	GLP_Set3fv (gp, p->terminator_ambient, d->pbr_aside);
	GLP_Set3fvN (gp, p->rotation, 3, d->rot);
	GL_BindUnit (1, d->pbr_env->texnum);
	if (d->pbr_occ)
	{
		GLP_Set3fvN (gp, p->occlusion_transform, 2, d->pbr_xf[4]);
		GLP_Set1i (gp, p->occlusion_sampler, d->pbr_occ == d->pbr_mr ? 2 : 5);		// the same image as the metallic-roughness texture: its unit
		if (d->pbr_occ != d->pbr_mr)
			GL_BindUnit (5, d->pbr_occ->texnum);
	}
}

static int RMG_BeginPbr (const rmg_draw_t *d)
{
	rmodel_t		*rm = d->rm;
	rm_gpu_t		*g = rm->gpu;
	rmg_pbrprog_t	*p = RMG_PbrProgram (RMG_PbrKey (d));

	if (!p)
		return 0;
	GLP_Use (&p->prog);
	RMG_PoseUniforms (&p->prog, &p->pose, d);
	GLP_Set1f (&p->prog, p->fogon, GLS_FogOn () ? 1.0f : 0.0f);
	RMG_PbrMaterialUniforms (p, d);
	RMG_PbrLightUniforms (p, d);

	rmg_cur.g = g;
	rmg_cur.prog = NULL;
	rmg_cur.pbrprog = p;
	rmg_cur.frame = d->frame;
	rmg_cur.oldframe = d->oldframe;
	rmg_cur.frame3 = d->frame3;
	rmg_cur.blend3 = d->blend3 && !d->skin;
	rmg_cur.use_snrm = 0;
	rmg_cur.use_nrm = 0;
	rmg_cur.use_tan = d->pbr_nmap && g->tan.id;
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
			RMG_PbrProgram (RMG_PbrKey (d) | 2);
		return;
	}
	RMG_Program (RMG_Key (d));
	if (d->rm->anim && !d->skin)
		RMG_Program (RMG_Key (d) | 2048);
}

// retail's same-frame shell offset (U6): normals of other vertices than the drawn one, supplied per render vertex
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

// the normals the draw reads: the model's, the skin's own, or a shell's
static void RMG_SelectNormals (const rmg_draw_t *d, const rm_gpu_t *g)
{
	if (g->skin)
		return;		// normals come from the skin stream
	if (!d->shadow && (d->light == RMG_LIGHT_DIR || d->light == RMG_LIGHT_SMOOTH || d->refl || d->spec || (d->props && d->dlights && !d->shell) || (d->matx && !d->shell)))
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
	p = RMG_Program (RMG_Key (d));
	if (!p)
		return 0;

	GLP_Use (&p->prog);
	RMG_PoseUniforms (&p->prog, &p->pose, d);
	GLP_Set1f (&p->prog, p->fogon, GLS_FogOn () ? 1.0f : 0.0f);
	if (d->shadow)
		RMG_ShadowUniforms (p, d);
	else
	{
		RMG_LightUniforms (p, d);
		RMG_MaterialUniforms (p, d);
		RMG_PropsUniforms (p, d);
		if (d->spec)
			RMG_HighlightUniforms (p, d);
		if (d->refl)
			RMG_ReflectionUniforms (p, d);
	}

	rmg_cur.g = g;
	rmg_cur.prog = p;
	rmg_cur.pbrprog = NULL;
	rmg_cur.use_tan = 0;
	rmg_cur.frame = d->frame;
	rmg_cur.oldframe = d->oldframe;
	rmg_cur.frame3 = d->frame3;
	rmg_cur.blend3 = d->blend3 && !d->skin;
	rmg_cur.use_nrm = rmg_cur.use_snrm = 0;
	RMG_ApplyAlphaMask ();
	RMG_SelectNormals (d, g);
	return RMG_BeginPosed (d);
}

// the joint matrices of one palette of the skeletal model of the current draw (d->mats: all joints; the palette picks and orders its own)
void RMG_SetPalette (const rmg_draw_t *d, int palette)
{
	const rm_skel_t	*sk = d->rm->skel;
	float			rows[128 * 12];
	int				i, n;

	glprog_t		*gp = rmg_cur.pbrprog ? &rmg_cur.pbrprog->prog : rmg_cur.prog ? &rmg_cur.prog->prog : NULL;
	int				bones = rmg_cur.pbrprog ? rmg_cur.pbrprog->pose.joints : rmg_cur.prog ? rmg_cur.prog->pose.joints : -1;

	if (!sk || !gp || bones < 0 || palette < 0 || palette >= sk->num_palettes)
		return;
	n = sk->pal_count[palette];
	if (n > RM_PaletteSize ())			// the size u_joints was built with
		n = RM_PaletteSize ();
	for (i = 0; i < n; i++)
		memcpy (rows + i * 12, d->mats + sk->pal_joints[sk->pal_first[palette] + i] * 12, 12 * sizeof(float));
	GLP_Set4fvN (gp, bones, n * 3, rows);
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
	rmg_cur.g = NULL;
	rmg_cur.pbrprog = NULL;
	rmg_cur.use_tan = 0;
	rmg_cur.posed = 0;
	GLV_Reset ();
}

void RMG_Shutdown (void)
{
	int i;

	rmg_alpha_cutoff = -1;
	for (i = 0; i < RMG_NUM_VARIANTS; i++)
	{
		if (rmg_progs[i] && rmg_progs[i]->built)
			GLP_Free (&rmg_progs[i]->prog);
		free (rmg_progs[i]);
		rmg_progs[i] = NULL;
	}
	for (i = 0; i < RMG_PBR_VARIANTS; i++)
	{
		if (rmg_pbr_progs[i].built)
			GLP_Free (&rmg_pbr_progs[i].prog);
		memset (&rmg_pbr_progs[i], 0, sizeof(rmg_pbr_progs[i]));
	}
	GLB_Free (&rmg_shellstream);
	memset (&rmg_shellstream, 0, sizeof (rmg_shellstream));
	GLB_Free (&rmg_posedstream);
	memset (&rmg_posedstream, 0, sizeof (rmg_posedstream));
	rmg_posedtried = 0;
	memset (&rmg_posedlast, 0, sizeof (rmg_posedlast));
}
