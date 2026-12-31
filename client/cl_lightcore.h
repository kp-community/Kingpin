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
 * cl_lightcore.h: a light (qcommon/kplight.h) placed in the world as the scene draws it, and a map's kp_light entities
 * read into lights, without the client around them. cl_light.c is their caller in the client, and the unit tests call
 * them directly.
 *
 * The core has no engine state and calls only pure functions; everything a pointer names is borrowed for the call.
 * Angles are in degrees.
 */
#ifndef CLIENT_CL_LIGHTCORE_H
#define CLIENT_CL_LIGHTCORE_H

#include "../game/q_shared.h"
#include "../qcommon/kplight.h"
#include "../ref_gl/rlights.h"

// the entity a light hangs from, as the scene draws it this frame
typedef struct cllightframe_s
{
	vec3_t		origin, angles;		// the entity as drawn (lerped; the client's own: predicted)
	float		scale;				// the entity's scale value (0 normal; the model grown by 1 + scale)
	const float	*direction;			// [PITCH], [YAW] of its direction, or NULL
	// where each part a light can hang from (KL_ATTACH_PART: 0 to KL_MAX_PART) is drawn, as CL_PartPose lays it out
	vec3_t		part_origin[KL_MAX_PART + 1], part_angles[KL_MAX_PART + 1];
	const float	*view;				// the view, when it is from this entity: origin [3] then angles [3]; else NULL
	int			left_handed;		// the player's hand is 1
} cllightframe_t;

// light into out (world space) for an entity drawn as frame says (converge_distance: how far along the aim line a
// KL_AIM_CONVERGE light's point lies), its colour times style (rgb, 0 to 2 each), and into anchor the origin of the
// frame it hangs from: 1, or 0 when the light is dark (every component of the colour 0) or a number of the result is
// not finite
int		CL_LightResolve (const kplight_t *light, const cllightframe_t *frame, float converge_distance, const float *style,
			rlight_t *out, vec3_t anchor);
// a map's light: the same for KL_ATTACH_WORLD
int		CL_LightResolveWorld (const kplight_t *light, const float *style, rlight_t *out);
// the line a KL_AIM_CONVERGE light aims along, for a frame that has a direction: from the view along the view's
// forward when the frame has a view, else from the entity's origin along its direction
void	CL_LightAimLine (const cllightframe_t *frame, vec3_t start, vec3_t forward);
// the kp_light entities of a map's entity text into out (room for max; NULL: counts only), each entity's target turned
// into angles and its angle or mangle read: their count. A block that is refused is left out and named to refused
// (its place among the text's blocks, and the key, NULL for the block itself), which may be NULL
int		CL_MapLightsParse (const char *entities, kplight_t *out, int max, void (*refused) (int block, const char *key));

#endif
