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
	qboolean	has_direction;
	float		direction[2];		// [PITCH], [YAW], read with has_direction
	// where each part a light can hang from (KL_ATTACH_PART: 0 to KL_MAX_PART) is drawn, as CL_PartPose lays it out
	vec3_t		part_origin[KL_MAX_PART + 1], part_angles[KL_MAX_PART + 1];
	qboolean	in_view;			// the view is from this entity
	vec3_t		view_origin, view_angles;	// read with in_view
	int			left_handed;		// the player's hand is 1
} cllightframe_t;

// places light for an entity drawn as frame says: the light in the world into out, its colour times style (rgb, 0 to
// 2 each), and into anchor the origin of the frame it hangs from. converge_distance: how far along its aim line a
// KL_AIM_CONVERGE light's point lies. False for a dark light or a result that is not finite
qboolean	CL_LightResolve (const kplight_t *light, const cllightframe_t *frame, float converge_distance,
				const float *style, rlight_t *out, vec3_t anchor);
// a map's light: the same for KL_ATTACH_WORLD
qboolean	CL_LightResolveWorld (const kplight_t *light, const float *style, rlight_t *out);
// the line a KL_AIM_CONVERGE light aims along, for a frame that has a direction: from the view along the view's
// forward when the frame is in the view, else from the entity's origin along its direction
void	CL_LightAimLine (const cllightframe_t *frame, vec3_t start, vec3_t forward);
// the kp_light entities of a map's entity text into out (room for max; NULL: counts only), each entity's target turned
// into angles and its angle or mangle read: their count. A refused block is left out and reported to refused (NULL:
// not reported): its place among the text's blocks, and the key, NULL for the block itself
int		CL_MapLightsParse (const char *entities, kplight_t *out, int max, void (*refused) (int block, const char *key));

#endif
