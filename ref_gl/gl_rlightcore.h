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
 * gl_rlightcore.h: the scene's lights (refexport_t.SetLights, rlights.h) as pure functions over plain records (no GL,
 * no host calls, no drawing). Their checks give the reason they refuse, so that the caller prints one line at the
 * developer level for each reason; nothing is clamped. RL_Prepare turns the lights in view into the passes, blocks and
 * shadow cells the renderer draws. gl_rlight.c calls them, and the unit tests call them directly.
 */
#ifndef GL_RLIGHTCORE_H
#define GL_RLIGHTCORE_H

#include <stddef.h>
#include "rlights.h"

typedef enum
{
	RL_OK,
	RL_SET_SIZE,			// rlights_t.size below the end of keys
	RL_SET_LIGHT_SIZE,		// light_size below the end of flare_origin
	RL_SET_COUNT,			// count or num_keys below 0
	RL_SET_BYTES,			// the light records or the keys pass 2^31 bytes
	RL_SET_NULL,			// lights or keys NULL with its count above 0
	RL_SET_KEY,				// a key below 0
	RL_LIGHT_KIND,			// a kind or a flag rlights.h does not define
	RL_LIGHT_NUMBER,		// a number not finite or outside its range
	RL_LIGHT_AXES,			// a spot's forward or up not of unit length, or not at right angles
	RL_LIGHT_HOLDER,		// holder below 0
	RL_LIGHT_FLARE,			// with a flare, its size or its origin outside its range
	RL_LIGHT_COOKIE,		// a cookie that is not a live image of this renderer (gl_rlight.c's own check)
	RL_NUM_REASONS
} rl_reason_t;

// set (not NULL) itself: its sizes, counts and arrays, and every key. When it refuses, none of the set is used
rl_reason_t	RL_Check (const rlights_t *set);
// whether one light of a set RL_Check passed obeys rlights.h's rules, its cookie aside: 1, or 0 with *reason (reason
// may be NULL) the first rule it breaks
int			RL_LightValid (const rlight_t *light, rl_reason_t *reason);
// copies record number index of a set RL_Check passed into *light; members the host's record does not have are 0
void		RL_LightAt (const rlights_t *set, int index, rlight_t *light);
// grows the array *array_pointer points to (NULL at first; *room entries of size bytes) to hold at least count
// entries, doubling its room; 0, with the array and *room as they were, when there is no memory
int			RL_Grow (void *array_pointer, int *room, int count, size_t size);


/* ---- the prepared frame: which lights are drawn, in how many passes, with which shadow cells --------------------- */

#define RL_PASS_LIGHTS		16		// the lights one pass's block holds: a set of more takes more passes
#define RL_PASS_COOKIES		7		// the cookies one pass binds (units RL_FIRST_UNIT + 1 on): a pass ends at either count
#define RL_FIRST_UNIT		8		// the atlas's texture unit; the pass's cookies follow on the next ones
#define RL_NEAR_LEAST		1.0f	// a shadow cell's nearest plane: a light's nearclip is held to at least this

// One light of the block KpLights, std140.
typedef struct
{
	float	origin_range[4];	// xyz the origin, w the range
	float	color_nearclip[4];	// rgb the colour, w the near plane as held
	float	forward_cone[4];	// xyz forward, w the cosine of half the cone (-2: a point light)
	float	up_inner[4];		// xyz up, w the cosine of half the inner cone
	float	shadow[4];			// x the first cell (-1: none), y, z and w a point light's face terms (below)
	float	cookie[4];			// x the texture unit of its cookie (-1: none)
	float	clip[16];			// a spot's shadow view (below)
} rlblocklight_t;

// The block KpLights of one pass, std140.
typedef struct
{
	float			counts[4];		// x the pass's lights, y the cells across the atlas, z a cell's side in texels, w the cells down
	rlblocklight_t	lights[RL_PASS_LIGHTS];
} rlblock_t;

_Static_assert (sizeof (rlblocklight_t) == 160 && sizeof (rlblock_t) == 2576, "rlblock_t is the std140 block KpLights");
_Static_assert (offsetof (rlblocklight_t, color_nearclip) == 16 && offsetof (rlblocklight_t, forward_cone) == 32
	&& offsetof (rlblocklight_t, up_inner) == 48 && offsetof (rlblocklight_t, shadow) == 64
	&& offsetof (rlblocklight_t, cookie) == 80 && offsetof (rlblocklight_t, clip) == 96
	&& offsetof (rlblock_t, lights) == 16, "rlblock_t members at their std140 offsets");

/*
 * Where a cell is. Cell n is at column n % across and row n / across of the atlas, counted from its bottom left; the
 * atlas is across * side by down * side texels (counts[1], counts[2], counts[3]). A place in a cell is given below
 * as 0 to 1 across and up the cell.
 *
 * A spot has one cell. clip is its projection times its view, in OpenGL's column order. For clip times a world
 * point (x, y, z, w), the place is 0.5 + 0.5 * (x, y) / w and the stored depth is 0.5 + 0.5 * z / w. The cell is
 * drawn wider than the cone by shadow[1], which is already in clip.
 *
 * A point light has six cells, first to first + 5, in the order +x, -x, +y, -y, +z, -z. A face looks from the
 * light's origin along its axis (forward). Its up is +z for the four sideways faces and +x for the +z and -z faces;
 * its right is forward cross up. For a point at d from the origin, with z = d . forward, the place is
 * 0.5 + 0.5 * (d . right, d . up) / (z * shadow[1]), and the stored depth is shadow[2] + shadow[3] / z: 0 at the
 * held near plane, 1 at the range. shadow[1] is the tangent of half the face's angle: 1 for 90 degrees, a little
 * more to widen the face.
 */

// What one pass draws: lights first to first + count - 1 of the frame, and the pictures its block names.
typedef struct
{
	int					first, count;			// its lights, as indexes of rlframe_t.lights
	int					num_cookies;			// the cookies bound on the units after RL_FIRST_UNIT
	const struct image_s	*cookies[RL_PASS_COOKIES];
	unsigned			units[1 + RL_PASS_COOKIES];	// the renderer's texture names from RL_FIRST_UNIT on: the atlas, the cookies
	float				mins[3], maxs[3];		// the box of the pass's lights, for RL_BoxLit
} rlpass_t;

// One shadow cell: a face or a spot's whole view, its place in the atlas, and what it draws.
typedef struct
{
	int		light, face;					// the light (an index of rlframe_t.lights) and its face (0 for a spot)
	float	view[16], projection[16];
	int		x, y, size;						// the cell's rectangle in the atlas, in texels
	int		first_surface, num_surfaces;	// its slice of rlframe_t.surfaces
	int		first_entity, num_entities;		// its slice of rlframe_t.entities
} rlcell_t;

// The player's settings for the lights, checked once a frame (gl_rlight.c); the draws read them from the frame.
typedef struct
{
	int		lights, shadows, flares;	// each 0 or 1
	int		cell_size, max_cells;		// a shadow cell's side in texels, and how many cells a frame may use
	float	beams;						// every beam's strength is multiplied by this, 0 to 1
} rlsettings_t;

// The frame's prepared lights, as the renderer gives them to the draws. Valid until the frame ends.
typedef struct
{
	const rlight_t			*lights;		// the lights in view, in the set's order: passes and cells index them
	int						num_lights;
	const rlpass_t			*passes;
	const rlblock_t			*blocks;		// one block for each pass
	int						num_passes;
	const rlcell_t			*cells;
	int						num_cells, cells_across, cells_down;
	struct msurface_s *const	*surfaces;	// the surfaces of every cell, one slice each
	const int				*entities;		// the entities of every cell (indexes of the frame's entity list)
	rlsettings_t			settings;
} rlframe_t;

// An entity's world box, as the renderer gathered it; casts 0 for an entity that casts no shadow.
typedef struct
{
	float	mins[3], maxs[3];
	int		casts;
} rlbox_t;

// What RL_Prepare reads. keys[i] is the key of entry i of the frame's entity list (0 at or past num_keys); an entry
// whose key is a light's holder casts no shadow from that light.
typedef struct
{
	const rlight_t		*lights;
	int					num_lights;
	const int			*in_view;			// each light's box against the view
	const int			*keys;
	int					num_keys;
	const rlbox_t		*boxes;				// one for each entry of the frame's entity list
	int					num_entities;
	const struct model_s	*world;			// the map: its leaves, planes and vertices are read, and its walk stack is used
	int					atlas_across, atlas_down;	// the cells the atlas already made holds (0: none); the frame's grid is no smaller
	rlsettings_t		settings;
} rlprepare_t;

// The arrays RL_Prepare fills and grows, and how many each holds; gl_rlight.c owns them and frees them at shutdown.
typedef struct
{
	rlight_t			*lights;
	rlpass_t			*passes;
	rlblock_t			*blocks;
	rlcell_t			*cells;
	struct msurface_s	**surfaces;
	int					*entities;
	int					lights_room, passes_room, cells_room, surfaces_room, entities_room;	// blocks grow with passes
} rlscratch_t;

// fills *out for the lights in view (passes, blocks, cells and their surfaces and entities); 1, or 0 with *out empty
// when an array cannot grow
int			RL_Prepare (const rlprepare_t *in, rlframe_t *out, rlscratch_t *scratch);
// 1 when the box meets the box of the pass's lights
int			RL_BoxLit (const rlpass_t *pass, const float *mins, const float *maxs);
// the cells a frame may use: asked, held to what an atlas of texture size max_texture_size holds of cell_size cells
int			RL_MaxCells (int cell_size, int max_texture_size, int asked);
// 1 when the surface can cast a shadow: not sky, water, glass or a face the map hides
int			RL_SurfaceCasts (const struct msurface_s *surf);
// 1 when the surface faces the point, or is a fence (SURF_ALPHA), which casts from both sides
int			RL_SurfaceFaces (const struct msurface_s *surf, const float *point);

#endif
