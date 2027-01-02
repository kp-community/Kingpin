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
 * msg_tent.h: the temporary entity, muzzle flash (1, 2, 3) and sound messages read into structures of the messages' own
 * values, without building the effect or starting the sound (the server reads a game's own sound message with the
 * same reader as the client). Also the room protocol 32's client gives a configuration string. Needs qcommon.h first.
 */
#ifndef MSG_TENT_H
#define MSG_TENT_H

#include "msg_kpnp.h"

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
// negative one, from a message that ends before its type, included); then only the type byte was read. Also false for a direction
// index out of range, or a message that ends before the direction; then the fields before it were read. A message that ends later gives -1
// for each byte and short, -0.125 for each coordinate and -1.40625 for each angle that is missing, as the MSG_Read functions do.
qboolean MSG_ReadTEnt (sizebuf_t *msg, tent_t *te);

// one muzzle flash (svc_muzzleflash, svc_muzzleflash2, svc_muzzleflash3) as the server sent it
typedef struct
{
	int		entity;		// 1 .. MAX_EDICTS-1
	int		weapon;		// the byte as sent: an MZ_ number with MZ_SILENCED, or the kind of svc_muzzleflash3
} mflash_t;

// Reads the entity and the weapon byte of one muzzle flash into mf. Returns false if the entity number is out of range, and then the
// weapon byte was not read. A message that ends early gives -1 for what is missing, as the MSG_Read functions do.
qboolean MSG_ReadMuzzleFlash (sizebuf_t *msg, mflash_t *mf);

// Reads a sound message's fields, after its number, as protocol 32's client reads them; a field the flags leave out
// gets its default. The entity is the channel short shifted right by 3 with its sign, so a short of 0x8000 or more
// gives a value far past MAX_EDICTS. Raises no error; false when the message ends early.
qboolean MSG_ReadSound (sizebuf_t *msg, msgk_sound_t *s);

// the bytes protocol 32's client keeps for configuration string cs, its ending zero included: MAX_QPATH, but a
// slot from CS_STATUSBAR to CS_AIRACCEL - 1 runs on up to CS_AIRACCEL
int MSG_ConfigstringRoom (int cs);

#endif
