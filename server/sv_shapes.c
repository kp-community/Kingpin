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

// stub: no entity has a shape until the store is written
void SV_EntityShapesClear (void)
{
}

void SV_EntityShapeExpire (void)
{
}

void SV_SetEntityShape (int number, const cmentshape_t *shape)
{
}

const cmentshape_t *SV_EntityShapeRecord (int number)
{
	static const cmentshape_t	none;

	return &none;
}

const cmentshape_t *SV_EntityShape (const edict_t *ent)
{
	return NULL;
}
