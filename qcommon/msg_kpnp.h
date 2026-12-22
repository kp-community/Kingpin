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
 * msg_kpnp.h: the rows KPNP (KP-RFC 0003) sends of the engine's state, its four classes and its configuration string
 * tables. The entity and player rows hold the engine's own structures; only what no engine structure holds is staged
 * beside them: the model parts and the lights, as runs of protocol 32's bytes. Engine types only. Needs game/q_shared.h
 * first.
 */
#ifndef MSG_KPNP_H
#define MSG_KPNP_H

// a part run: the part count, the part mask and each part as protocol 32 writes them against an empty base
#define	MSGK_PARTS_MAX		(2 + MAX_MODEL_PARTS * (4 + MAX_MODELPART_OBJECTS))
#define	MSGK_LIGHTING_MAX	4		// a light run: the light bits, little-endian, or nothing for no lights

typedef struct
{
	uint32_t	len;
	byte		data[MSGK_PARTS_MAX];
} msgk_parts_t;

typedef struct
{
	uint32_t	len;
	byte		data[MSGK_LIGHTING_MAX];
} msgk_lighting_t;

// a row of kp.entity
typedef struct
{
	entity_state_t	s;
	msgk_parts_t	parts;
	msgk_lighting_t	lighting;
} msgk_entity_t;

// a row of kp.player
typedef struct
{
	player_state_t	ps;
	msgk_parts_t	parts;
} msgk_player_t;

#define	MSGK_SOUND_POSITIONED	1	// msgk_sound_t.flags: the sound plays at origin, not at its entity

// a row of kp.sound: one sound, as the server starts it and the client plays it
typedef struct msgk_sound_s
{
	uint32_t	index;			// the sound's configuration string, from CS_SOUNDS
	uint32_t	entity;
	byte		channel;		// 0 to 7
	byte		flags;			// MSGK_SOUND_POSITIONED
	float		origin[3];
	float		volume;			// 0 to 1
	float		attenuation;
	float		offset;			// seconds after the frame's start; below 0, Kingpin's voice pitch
} msgk_sound_t;

// the class numbers
#define	MSGK_INPUT		1		// kp.usercmd: a usercmd_t
#define	MSGK_PLAYER		2		// kp.player: an msgk_player_t
#define	MSGK_ENTITY		3		// kp.entity: an msgk_entity_t
#define	MSGK_SOUND		4		// kp.sound: an msgk_sound_t

// a configuration string table: the strings first to first + count - 1, each at most length bytes
typedef struct
{
	uint32_t	table;			// the table's number
	const char	*name;
	int			first, count, length;
} msgk_table_t;

#endif
