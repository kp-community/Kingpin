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
 * rlights.h: the scene's lights (refexport_t.SetLights).
 *
 * Plain data only, no engine types, so that the renderer (ref_gl.dll) and the client (kingpin.exe) include this one
 * file (the engine's ref.h includes it by relative path). The client sends the scene's lights before each RenderFrame,
 * as it sends the scene's poses. Members are only ever appended: the set begins with its size and gives the size of
 * its light records (light_size), so a host built before a member sends records without it. The sizes are asserted in
 * ref_ex.h. Frozen with the slot that carries it, from the release that has it.
 *
 * A light shines from its origin to its range: a point light every way, a spot light inside its cone. A colour of 1
 * lights a surface as the map's brightest light does. Shadows go to the lights that ask, in the set's order, while
 * the renderer has shadow cells left: a spot takes one cell, a point light six. A light with a flare shows a glow at
 * flare_origin, which anything drawn in front of it hides. How a light falls off, how soft its shadows are and what
 * it lights are the renderer's own.
 */
#ifndef RLIGHTS_H
#define RLIGHTS_H

#define RLIGHT_POINT		1			// shines every way
#define RLIGHT_SPOT			2			// shines inside a cone about forward

#define RLIGHT_SHADOWS		0x00000001	// what it shines on casts shadows from it

#define RLIGHT_MAX_COORD	1048576.0f	// an origin's coordinates lie within this of 0
#define RLIGHT_MAX_COLOR	16.0f		// each of color from 0 to this
#define RLIGHT_MAX_RANGE	65536.0f	// range from 1 to this
#define RLIGHT_MAX_CONE		170.0f		// cone from 1 to this, in degrees
#define RLIGHT_MAX_BEAM		16.0f		// beam from 0 to this
#define RLIGHT_MAX_FLARE	16.0f		// flare from 0 to this
#define RLIGHT_MAX_FLARE_SIZE	1024.0f	// flare_size from 1 to this, in units

typedef struct rlight_s
{
	int				kind;			// RLIGHT_POINT or RLIGHT_SPOT
	unsigned		flags;			// RLIGHT_*
	struct image_s	*cookie;		// a spot's picture, a live image of this renderer: its colours multiply the light,
									// its middle lies on forward, its top towards up, and the cone's circle touches
									// its four sides. NULL: a round spot with a soft edge. A point light's is not read
	float			origin[3];		// in the world
	float			forward[3];		// a spot's axis: unit length within 0.001 (a point light's is not read)
	float			up[3];			// a spot's up: unit length and at right angles to forward, both within 0.001
	float			color[3];		// 0 to RLIGHT_MAX_COLOR each
	float			range;			// 1 to RLIGHT_MAX_RANGE units: the light reaches no further
	float			cone;			// a spot's full angle in degrees, 1 to RLIGHT_MAX_CONE
	float			cone_inner;		// the full angle inside which a spot is at its brightest, 0 to cone
	float			nearclip;		// 0 to range: nothing nearer the origin than this casts a shadow from it
	float			beam;			// 0 to RLIGHT_MAX_BEAM: how bright a spot's cone shows in the air (0 not at all)
	int				holder;			// 0, or a key (rlights_t.keys): the entries with that key cast no shadow from
									// this light
	float			flare;			// 0 to RLIGHT_MAX_FLARE: how bright the glow at flare_origin shows (0 not at all);
									// a spot's fades as the eye leaves its cone
	float			flare_size;		// the glow's width, 1 to RLIGHT_MAX_FLARE_SIZE units (not read without a flare)
	float			flare_origin[3];	// where the glow is, in the world (not read without a flare)
} rlight_t;

typedef struct
{
	int				size;			// sizeof as the host built it; members past it are absent
	int				light_size;		// sizeof (rlight_t) as the host built it: the step from one record to the next
	int				count;			// lights at lights, 0 or more
	int				num_keys;		// keys given, 0 or more; an entry at or past it has key 0
	const rlight_t	*lights;
	const int		*keys;			// [num_keys]: the key of each entry of the next RenderFrame's entity list, in
									// its order (0: none). The client gives a server entity's entries, and its own
									// player's view weapon, the entity's number + 1
} rlights_t;

// what SetLights answers
#define RLIGHTS_REFUSED		0	// the set is not kept
#define RLIGHTS_KEPT		1	// kept, but this renderer draws no lights now
#define RLIGHTS_DRAWN		2	// kept, and this renderer draws the scene's lights

#endif	// RLIGHTS_H
