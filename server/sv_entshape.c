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
// sv_entshape.c: an entity's own collision shape for game modules, the extension KP_DRAFT_ENTITY_SHAPE_1
// (game/kp_entity_shape.h, whose comments are its rules).
//
// The table checks what the library passes in the header's order and hands checked values to the world (sv_world:
// SV_SetEntityShape, SV_EntitiesTouch, SV_SweepEntity), which keeps each entity's shape and collides with it. Nothing
// here calls the error routine: every failure is a status.

#include "server.h"
#include "../game/kp_entity_shape.h"

// stub: every call is refused until the table's checks are written
static int32_t KP_EXT_CALL ES_SetBox (int32_t entity, const float *mins, const float *maxs)
{
	return KP_ENTITY_SHAPE_BAD_ENTITY;
}

static int32_t KP_EXT_CALL ES_SetBall (int32_t entity, const float *centre, float radius)
{
	return KP_ENTITY_SHAPE_BAD_ENTITY;
}

static int32_t KP_EXT_CALL ES_Clear (int32_t entity)
{
	return KP_ENTITY_SHAPE_BAD_ENTITY;
}

static int32_t KP_EXT_CALL ES_Touching (int32_t entity, int32_t other, int32_t *touching)
{
	if (touching)
		*touching = 0;
	return KP_ENTITY_SHAPE_BAD_ENTITY;
}

static int32_t KP_EXT_CALL ES_Sweep (int32_t entity, const float *end, int32_t contentmask, kp_trace_draft1_t *out)
{
	if (!out)
		return KP_ENTITY_SHAPE_BAD_ENTITY;
	memset (out, 0, sizeof(*out));
	out->fraction = 1;
	if (end && isfinite (end[0]) && isfinite (end[1]) && isfinite (end[2]))
		VectorCopy (end, out->endpos);
	out->entity = -1;
	return KP_ENTITY_SHAPE_BAD_ENTITY;
}

static const kp_entity_shape_draft1_t	es_table = { ES_SetBox, ES_SetBall, ES_Clear, ES_Touching, ES_Sweep };

/*
===============
SV_EntityShapeRegister
===============
*/
void SV_EntityShapeRegister (void)
{
	SV_RegisterExtension (KP_ENTITY_SHAPE_DRAFT1, &es_table);
}

qboolean SV_EntityShapeUsed (void)
{
	return false;
}
