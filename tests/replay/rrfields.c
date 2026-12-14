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
// the field tables of the structures the network carries (rrfields.h)
#include <stddef.h>
#include "../../game/q_shared.h"
#include "rrtext.h"
#include "rrfields.h"

// a model part as the network carries it (object_bounds, baseskin, hitpoints and hit_scale stay on the server)
#define MODEL_PART(st, i) \
	RRN (st, "mp" #i ".modelindex", model_parts[i].modelindex, RR_I32, 1), \
	RRN (st, "mp" #i ".invisible_objects", model_parts[i].invisible_objects, RR_U8, 1), \
	RRN (st, "mp" #i ".skinnum", model_parts[i].skinnum, RR_U8, MAX_MODELPART_OBJECTS)
#define MODEL_PARTS(st) \
	MODEL_PART (st, 0), MODEL_PART (st, 1), MODEL_PART (st, 2), MODEL_PART (st, 3), \
	MODEL_PART (st, 4), MODEL_PART (st, 5), MODEL_PART (st, 6), MODEL_PART (st, 7)

// what the network carries and the model lighting the client takes from it; not the client's own scratch
// (flamejunc_head, flamejunc_head2, last_time, prev_last_time, broken_flag) nor the server's (last_lighting_*)
const rr_field_t rr_entstate_fields[] =
{
	RRF (entity_state_t, origin, RR_F32, 3),
	RRF (entity_state_t, angles, RR_F32, 3),
	RRF (entity_state_t, old_origin, RR_F32, 3),
	RRF (entity_state_t, modelindex, RR_I32, 1),
	RRF (entity_state_t, frame, RR_I32, 1),
	RRF (entity_state_t, skinnum, RR_I32, 1),
	RRF (entity_state_t, effects, RR_I32, 1),
	RRF (entity_state_t, renderfx, RR_I32, 1),
	RRF (entity_state_t, solid, RR_I32, 1),
	RRF (entity_state_t, sound, RR_I32, 1),
	RRF (entity_state_t, event, RR_I32, 1),
	RRF (entity_state_t, renderfx2, RR_I32, 1),
	RRF (entity_state_t, num_parts, RR_I32, 1),
	MODEL_PARTS (entity_state_t),
	RRN (entity_state_t, "ml.light_indexes", model_lighting.light_indexes, RR_I32, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_state_t, "ml.light_vecs", model_lighting.light_vecs, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRN (entity_state_t, "ml.light_colors", model_lighting.light_colors, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRN (entity_state_t, "ml.light_intensities", model_lighting.light_intensities, RR_F32, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_state_t, "ml.light_styles", model_lighting.light_styles, RR_U8, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_state_t, "ml.num_dir_lights", model_lighting.num_dir_lights, RR_I32, 1),
	RRN (entity_state_t, "ml.light_orgs", model_lighting.light_orgs, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRF (entity_state_t, alpha, RR_F32, 1),
	RRF (entity_state_t, scale, RR_F32, 1),
	{ NULL }
};

const rr_field_t rr_player_fields[] =
{
	RRN (player_state_t, "pm_type", pmove.pm_type, RR_I32, 1),
	RRN (player_state_t, "origin", pmove.origin, RR_I16, 3),
	RRN (player_state_t, "velocity", pmove.velocity, RR_I16, 3),
	RRN (player_state_t, "pm_flags", pmove.pm_flags, RR_U8, 1),
	RRN (player_state_t, "pm_time", pmove.pm_time, RR_U8, 1),
	RRN (player_state_t, "gravity", pmove.gravity, RR_I16, 1),
	RRN (player_state_t, "delta_angles", pmove.delta_angles, RR_I16, 3),
	RRN (player_state_t, "runscale", pmove.runscale, RR_U8, 1),
	RRF (player_state_t, viewangles, RR_F32, 3),
	RRF (player_state_t, viewoffset, RR_F32, 3),
	RRF (player_state_t, kick_angles, RR_F32, 3),
	RRF (player_state_t, gunangles, RR_F32, 3),
	RRF (player_state_t, gunoffset, RR_F32, 3),
	RRF (player_state_t, gunindex, RR_I32, 1),
	RRF (player_state_t, gunframe, RR_I32, 1),
	RRF (player_state_t, blend, RR_F32, 4),
	RRF (player_state_t, fov, RR_F32, 1),
	RRF (player_state_t, rdflags, RR_I32, 1),
	RRF (player_state_t, stats, RR_I16, MAX_STATS),
	RRF (player_state_t, num_parts, RR_I32, 1),
	MODEL_PARTS (player_state_t),
	RRF (player_state_t, weapon_usage, RR_I32, 1),
	{ NULL }
};

const rr_field_t rr_usercmd_fields[] =
{
	RRF (usercmd_t, msec, RR_U8, 1),
	RRF (usercmd_t, buttons, RR_U8, 1),
	RRF (usercmd_t, angles, RR_I16, 3),
	RRF (usercmd_t, forwardmove, RR_I16, 1),
	RRF (usercmd_t, sidemove, RR_I16, 1),
	RRF (usercmd_t, upmove, RR_I16, 1),
	RRF (usercmd_t, impulse, RR_U8, 1),
	RRF (usercmd_t, lightlevel, RR_U8, 1),
	{ NULL }
};
