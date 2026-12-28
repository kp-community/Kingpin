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
 * sv_shapes.c: each entity's own shape (game/kp_entity_shape.h), by entity number: the store, its lifetime and which
 * entities collide as their shape. What collides with a shape is sv_world.c's.
 */
#include "server.h"

static cmentshape_t	sv_shapes[MAX_EDICTS];	// by entity number; kind CM_ENTSHAPE_NONE: none
static int			sv_shape_count;			// the entities that have one

void SV_EntityShapesClear (void)
{
	memset (sv_shapes, 0, sizeof(sv_shapes));
	sv_shape_count = 0;
}

static void SV_EntityShapeDrop (int number)
{
	if (sv_shapes[number].kind == CM_ENTSHAPE_NONE)
		return;
	memset (&sv_shapes[number], 0, sizeof(sv_shapes[number]));
	sv_shape_count--;
}

void SV_EntityShapeExpire (void)
{
	int		e, end;

	if (!sv_shape_count || !ge || !ge->edicts)
		return;
	end = ge->num_edicts < MAX_EDICTS ? ge->num_edicts : MAX_EDICTS;
	for (e = 0 ; e < end ; e++)
	{
		if (!EDICT_NUM (e)->inuse)
			SV_EntityShapeDrop (e);
	}
}

void SV_SetEntityShape (int number, const cmentshape_t *shape)
{
	if (number < 0 || number >= MAX_EDICTS)
		return;
	if (shape->kind == CM_ENTSHAPE_NONE)
	{
		SV_EntityShapeDrop (number);
		return;
	}
	if (sv_shapes[number].kind == CM_ENTSHAPE_NONE)
		sv_shape_count++;
	sv_shapes[number] = *shape;
}

const cmentshape_t *SV_EntityShapeRecord (int number)
{
	static const cmentshape_t	none;

	if (number < 0 || number >= MAX_EDICTS)
		return &none;
	return &sv_shapes[number];
}

const cmentshape_t *SV_EntityShape (const edict_t *ent)
{
	const cmentshape_t	*shape;

	if (!sv_shape_count || !ent->inuse || (ent->solid != SOLID_BBOX && ent->solid != SOLID_TRIGGER))
		return NULL;
	shape = SV_EntityShapeRecord ((int)NUM_FOR_EDICT (ent));
	if (shape->kind == CM_ENTSHAPE_NONE
		|| !isfinite (ent->s.angles[0]) || !isfinite (ent->s.angles[1]) || !isfinite (ent->s.angles[2]))
		return NULL;
	return shape;
}
