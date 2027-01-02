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
 * gl_rmgpu.h (include after gl_rmodel.h): the GPU side of the model draw path. Vertex animation (MD2 / MDX and
 * morph-target glTF) is posed in the vertex shader from per-frame vertex buffers; lighting, reflection texcoords, the
 * shell offset and the shadow projection are alternative parts of the model programs (shaders/model_*.glsl).
 * gl_rmdraw.c decides what to draw (culling, set-up, Kingpin 1.21's lighting rules) and hands the numbers to this file.
 */
#ifndef GL_RMGPU_H
#define GL_RMGPU_H

enum { RMG_LIGHT_BASE, RMG_LIGHT_CONST, RMG_LIGHT_DIR, RMG_LIGHT_SMOOTH };		// shadedots row / one constant colour / the 12-light loop / the shadedots formula on real normals

#define RMG_NUM_LIGHTS	12

// What a draw record draws: the model (its shell, reflection or planar shadow included), the scene lights added
// over that draw, or its depth into a shadow cell. A record cleared to zero is a base draw. rm_pass_t (gl_local.h)
// names an entity's draws instead: its reflection pass is a base record with refl set.
typedef enum { RMG_PASS_BASE, RMG_PASS_LIGHT, RMG_PASS_DEPTH } rmg_pass_t;

typedef struct
{
	rmodel_t	*rm;
	rmg_pass_t	pass;
	int			frame, oldframe;
	int			three_frames;				// a third frame stream (a pose fading into two others): pose = v*frame_scale + ov*old_frame_scale + v3*third_frame_scale + frame_offset
	int			frame3;
	float		third_frame_scale[3];
	float		normal_weights[3];			// three_frames: the weights of the three normals (frame, oldframe, frame3)
	int			light;						// RMG_LIGHT_*
	int			shell;						// RF_SHELL_*: constant colour, positions pushed out along the normal
	int			refl;						// the entity's reflection pass: texcoords from the reflection map
	int			refl_vlos;					// line of sight per vertex (entity nearer than 196 units) instead of per entity
	int			shadow;						// 0 = model, 1 = MD2 shadow, 2 = MDX shadow, 3 = MDX directional shadow
	int			notex;						// r_debug_lighting: no texturing
	float		frame_scale[3], old_frame_scale[3], frame_offset[3];	// pose: v*frame_scale + ov*old_frame_scale + frame_offset
	float		shade[3], alpha;			// shadelight (RMG_LIGHT_BASE / CONST: the colour; BASE multiplies it by the dot)
	const float	*shadedots;					// the shadedots row (256 floats), BASE
	float		backlerp;					// normal lerp (DIR, reflection)
	float		light_vectors[RMG_NUM_LIGHTS][3], light_colors[RMG_NUM_LIGHTS][3];	// DIR: model-space light vectors and shade colours, unused zero
	float		rotation[9], origin[3], view_origin[3], sight[3];			// entity transform (row-major), view origin, entity line of sight
	float		shadow_vector[3], height_above_floor, floor_z;			// shadow: its direction, the entity's height above the floor, the floor's z
	const rm_posed_t	*posed;				// an entity's posed points (gl_rpose.c): one stream of positions, normals (and tangents) of the draw, no frames (frame_scale 1, old_frame_scale 0, frame_offset 0); NULL: the frames
	float		smooth_light_direction[3];	// SMOOTH: the model-space direction of the light the shadedots row was made for
	int			highlight;					// glTF material with a specular term (not for shadows, shells, the reflection pass): 1 = highlight, 2 = highlight + environment
	struct image_s	*env;					// highlight 2: the environment image on texture unit 1: the engine's reflection map (textures/reflmap.tga) or the material's own
	float		material[4];				// metallic, shininess (exponent), strength, environment mix (with mr: shininess unused, the mix is multiplied by the pixel's metallic)
	struct image_s	*mr;					// glTF metallicRoughness image (texture unit 2) or NULL: metallic and roughness per pixel
	float		roughness_factor;			// roughnessFactor (multiplies the image's G)
	float		highlight_direction[3], highlight_color[3], eye[3];	// the highlight's light direction (model space, unit) and colour; the eye in model space
	const float	*shell_normals;				// shell with the same-frame pose, as the original game: [num_verts][3] normals to push out along, else NULL
	int			skin;						// skeletal replacement: the program skins every vertex with the joint matrices below
	const float	*joints;					// skin: num_joints * 12 floats (3 rows of 4 per joint, Quake axes): RM_SkelPose of the draw
	// property values that are not the compiled-in literals (the variant with property uniforms; a model whose values are all the defaults never sets this)
	int			props;
	float		prop_values[8];				// [0..2] directional ambient (lighting ambient * rgb), [3] unused, [4] shell offset, [5] reflection strength, [6] dlight divisor
	float		env_gain;					// .props env gain: scales the environment's reflection (1.4 when the model sets none)
	int			dlights;					// dlight response = vertex / world: dlight_position / dlight_color hold up to 8 lights (model space; w: intensity / mode 1 vertex, 2 world)
	float		dlight_position[8][4], dlight_color[8][4];
	// glTF material extras of the run (the glTF material variant; an entity's lit base draw only)
	int			gltf_material;
	float		transforms[3][6];			// texture transforms of the base colour, metallicRoughness and emissive textures (rows of three)
	float		emission[3];				// emission, display space (may exceed 1)
	struct image_s	*emission_map;			// emissiveTexture (texture unit 3) or NULL
	int			front_face;					// 1: GL's front-facing triangles are the model's front faces (culling GL_BACK), 0: GL's back-facing ones, 2: single-sided run
	float		post_floor[4], post_dlight[3], post_options[4];	// DIR: the extra rules of ml_post (floor colour and k, dynamic light, keep hue / glow on, pulse, floor fraction), all zero = off
	float		back_shade[3];				// LIGHT_CONST with a double-sided material: the back faces' colour (vertex 3 lit with the normal reversed)
	// a run of a material with shading = pbr (an entity's lit base draw only): the pbr program and these values instead of the ones above
	int			pbr;
	int			pbr_normal_map;				// the material has a normal map (tangent streams; the normal-map variant)
	struct image_s	*pbr_mr, *pbr_nrm, *pbr_emission_map;	// texture units 2, 4, 3 (the base colour is the run's image on unit 0)
	float		pbr_base_factor[4];			// baseColorFactor, linear, the vid_gamma curve applied (alpha as it is)
	float		pbr_factors[3];				// metallic, roughness, normalTexture.scale
	float		pbr_emission[3];			// emissiveFactor x strength, linear, the vid_gamma curve applied
	float		pbr_transforms[5][6];		// texture transforms: base colour, metallic-roughness, normal, emissive, occlusion
	struct image_s	*pbr_occ, *pbr_env;		// the occlusion texture (NULL: none; the metallic-roughness image when it is the same) and the
											// environment image (unit 1; the neutral image for env = none)
	float		pbr_env_params[4];			// env strength, 1 / the environment's mean linear luminance (0: env = none), its mip levels - 1, occlusion strength
	// the light mapping of the draw (RM_PbrLights, gl_rmdraw.c): one block of uniforms
	int			pbr_light_mode;				// 0 table (the ambient light per pixel, from pbr_peak and pbr_table_light_direction), 1 directional, 2 flat
	int			pbr_noceil;					// development (r_pbrlightalt): no 1999 ceiling
	float		pbr_peak[3];				// table: min (2 s, 1)
	float		pbr_ambient[3];				// directional / flat: the ambient light, linear
	float		pbr_terminator_ambient[3];	// the ambient light at the terminator, linear: the level of the environment term
	float		pbr_table_light_direction[3];	// table: the light's model-space direction
	float		pbr_light_directions[RMG_NUM_LIGHTS][3], pbr_light_radiances[RMG_NUM_LIGHTS][3];	// model-space light directions and linear radiances (unused: zero)
} rmg_draw_t;

// development (r_pbrtest): the light point and the light set of a test tile, forced for retail and pbr materials alike
typedef struct
{
	int		on;
	int		mode;							// 0 table, 1 directional (nl lights: model-space directions ld, shade colours lc), 2 flat (lighting = flat)
	float	s[3];							// the light point (shadelight)
	int		nl;
	float	ld[RMG_NUM_LIGHTS][3], lc[RMG_NUM_LIGHTS][3];
} rm_lightforce_t;
extern rm_lightforce_t	rm_lightforce;
int		RMG_HasTangents (const rmodel_t *rm);	// the model has a tangent stream
// programs and buffers made at load, and a counter of those made at a draw
void	RMG_Warm (const rmg_draw_t *d);			// builds the program of a run (and its three-frame twin for a model with an animation declaration)
void	RMG_Loading (int on);					// a model is loading: what is built now is not a draw's
void	RMG_LateReset (void);					// at a map load
extern int	rmg_late_progs, rmg_late_bufs;		// programs built / buffers created at a draw since the map load
void	RM_WarmModel (struct model_s *mod);		// gl_rmdraw.c: the dry draws at the end of a model's load

// per-model buffers (built when the model is loaded, freed with it); the normal stream is built when first needed
void	RMG_Upload (rmodel_t *rm);
void	RMG_Free (rmodel_t *rm);
int		RMG_Bytes (const rmodel_t *rm);
void	RMG_PrintTotals (void);			// one line: models, MB, uniform limit (end of registration)
void	RMG_Shutdown (void);			// before the GL layer goes: programs and the shell-normal stream
int		RMG_LightsFailed (void);		// whether a program of the scene lights' pass has failed to build since the renderer started

// one model draw: Begin sets up program and uniforms, DrawRun draws a run of indexes (rm->indexes order; streams are set per run),
// End unbinds the program and the vertex streams. Begin returns 0 when the model has no GPU data or no program draws
// the record's pass (nothing to draw).
int		RMG_Begin (const rmg_draw_t *d);
void	RMG_DrawRun (const rmodel_t *rm, int first_index, int num_indexes);
void	RMG_End (void);
// A run's alpha mask: fragments with alpha below cutoff are not drawn; a negative cutoff turns it off. It applies to
// the model program now bound and to each one RMG_Begin binds, until it is turned off.
void	RMG_SetAlphaMask (float cutoff);
void	RMG_SetPalette (const rmg_draw_t *d, int palette);		// skin: uploads the joint matrices of palette `palette` (after RMG_Begin, before the runs that index it)
// the stream the draws of posed entities read their points from, made at the first posed entity (once: a failure is not
// tried again). 0 when there is none: the entity is drawn from its frames
int		RMG_PosedStream (void);

// gl_rmdraw.c
float	*RM_PoseVert (int pv);			// CPU pose of one vertex of the current draw (emitters, muzzle flash, r_modeltest's dump)
extern void	(*rm_test_hook) (int what, const rmg_draw_t *g, int a, int b);	// r_modeltest record mode; see gl_rmdraw.c

// development: r_modeltest counts GL errors after every draw (glGetError) while this is set
extern int	rmg_check_errors, rmg_errors_seen;

#endif
