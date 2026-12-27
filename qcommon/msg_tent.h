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
 * msg_tent.h: the temporary entity message (svc_temp_entity), the muzzle flash messages (svc_muzzleflash, svc_muzzleflash2,
 * svc_muzzleflash3) and the sound message (svc_sound) read into structures of the messages' own values, without building
 * the effect or starting the sound. The effect of each event is built from its structure. Also the room protocol 32's
 * client gives a configuration string. The client and the server read with the same functions. Needs qcommon.h first.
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
// negative one, from a message that ends before its type, included); then only the type byte was read. A direction index out
// of range, or a message that ends before the direction, raises ERR_DROP as MSG_ReadDir does. A message that ends later gives -1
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

// Reads one sound message into s, from its flags byte on (the message number read already), as protocol 32's client reads
// it: s starts from zero, a value the flags leave out is the default, and the channel short gives the entity (its top 13
// bits, signed: a short of 0x8000 or more gives a negative entity, far above MAX_EDICTS in s->entity) and the channel.
// Raises no error. Returns false when the message ends before its last field (msg->readcount is then past msg->cursize).
qboolean MSG_ReadSound (sizebuf_t *msg, msgk_sound_t *s);

// the bytes protocol 32's client keeps of configuration string cs, its ending zero included: the status bar runs on
// through the slots up to CS_AIRACCEL, each slot after it has its own MAX_QPATH
int MSG_ConfigstringRoom (int cs);

#endif
