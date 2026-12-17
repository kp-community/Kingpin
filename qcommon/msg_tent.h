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
 * msg_tent.h: the temporary entity message (svc_temp_entity) read into a structure of the message's own values, without building
 * the effect. The effect of each event is built from it. Needs qcommon.h first.
 */
#ifndef MSG_TENT_H
#define MSG_TENT_H

// one temporary entity as the server sent it: the message's own values, nothing worked out from them
typedef struct
{
	int		type;			// temp_event_t
	vec3_t	pos[3];			// its positions, in message order
	vec3_t	dir;			// its direction (from the normal table)
	float	angles[2];		// TE_SURFACE_SPRITE_ENTITY's pitch and yaw
	int		arg[5];			// its bytes and shorts, in message order
} tent_t;

// Reads one temporary entity from msg, from its type byte on, into te: the raw values the message holds, in the types the MSG_Read
// functions return, and zero for every slot the type does not use. Returns false only for a type the table has no row for (a
// negative one, from a message that ends before its type, included); then only the type byte was read. A direction index out
// of range, or a message that ends before the direction, raises ERR_DROP as MSG_ReadDir does. A message that ends later gives -1
// for each byte and short, -0.125 for each coordinate and -1.40625 for each angle that is missing, as the MSG_Read functions do.
qboolean MSG_ReadTEnt (sizebuf_t *msg, tent_t *te);

#endif
