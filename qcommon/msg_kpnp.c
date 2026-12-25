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
msg_kpnp.c: the engine's state as KPNP (KP-RFC 0003) sends it (msg_kpnp.h): the four classes of a level run by a game
library of Kingpin 1.21's interface and the tables of its configuration strings (14.3, 16), and the rows of an entity
and the player with their model parts and lights. One list per class gives the server's declaration of each field and
where both sides keep it; the fields are in the order section 16 recommends. Compiled only in a build with libkpnp.
*/
#include "qcommon.h"
#include "msg_kpnp.h"
#include "kpnp/kpnp.h"

#define	MSGK_COUNT(a)	(sizeof(a) / sizeof((a)[0]))

/*
==============================================================================

THE TABLES

X (number, id, name, first string, strings, longest value)

==============================================================================
*/

#define MSGK_TABLES(X) \
	X (1, MODELS, "kp.models", CS_MODELS, MAX_MODELS, MAX_QPATH - 1) \
	X (2, SOUNDS, "kp.sounds", CS_SOUNDS, MAX_SOUNDS, MAX_QPATH - 1) \
	X (3, IMAGES, "kp.images", CS_IMAGES, MAX_IMAGES, MAX_QPATH - 1) \
	X (4, MODELSKINS, "kp.modelskins", CS_MODELSKINS, MAX_MODELS, MAX_QPATH - 1) \
	X (5, LIGHTSTYLES, "kp.lightstyles", CS_LIGHTS, MAX_LIGHTSTYLES, MAX_QPATH - 1) \
	X (6, ITEMS, "kp.items", CS_ITEMS, MAX_ITEMS, MAX_QPATH - 1) \
	X (7, PLAYERSKINS, "kp.playerskins", CS_PLAYERSKINS, MAX_CLIENTS, MAX_QPATH - 1) \
	X (8, LIGHTFLARES, "kp.lightflares", CS_LIGHTFLARES, MAX_LIGHTFLARES, MAX_QPATH - 1) \
	X (9, JUNIORS, "kp.juniors", CS_JUNIORS, MAX_JUNIOR_STRINGS, MAX_QPATH - 1) \
	X (10, GENERAL, "kp.general", CS_GENERAL, MAX_GENERAL, MAX_QPATH - 1) \
	X (11, LEVEL, "kp.level", 0, CS_MODELS, MSGK_LEVEL_LENGTH)

#define	MSGK_TABLE_NUMBER(num, id, name, first, count, length)	MSGK_T_##id = num,
#define	MSGK_TABLE(num, id, name, first, count, length)			{num, name, first, count, length},
#define	MSGK_TABLE_DESC(num, id, name, first, count, length)	{sizeof(kpnp_table_desc), {num}, count, length, name},

enum {MSGK_TABLES (MSGK_TABLE_NUMBER)};

static const msgk_table_t msgk_tables[] = {MSGK_TABLES (MSGK_TABLE)};
static const kpnp_table_desc msgk_table_descs[] = {MSGK_TABLES (MSGK_TABLE_DESC)};

#define	MSGK_NUM_TABLES	((int)MSGK_COUNT (msgk_tables))

/*
==============================================================================

THE CLASSES

X (row, id, name, the member's C type, the member, how it is sent, param, flags)

row names the class's row type (MSGK_ROW_<row>), id the field in this file. How it is sent is the field's form and
encoding (7.3), param the encoding's: a divisor, the bits of an angle, a table's number or a byte run's greatest length.
An integer member holds its field as it is sent: its scale is the divisor or the bits. A byte run's room is its greatest
length.

==============================================================================
*/

// a field's form and encoding (7.3) in one value: form * 16 + encoding
enum
{
	MSGK_UINT = 0x00,
	MSGK_SINT = 0x01,
	MSGK_DELTA = 0x02,		// signed, sent as the difference from the field's start value
	MSGK_ANGLE = 0x03,
	MSGK_INDEX = 0x04,
	MSGK_ENTNUM = 0x05,
	MSGK_REAL32 = 0x10,
	MSGK_BYTES = 0x20
};

#define	MSGK_ROW_input	usercmd_t
#define	MSGK_ROW_player	msgk_player_t
#define	MSGK_ROW_entity	msgk_entity_t
#define	MSGK_ROW_sound	msgk_sound_t

// kp.usercmd: every field of an input class is exact (7.4)
#define MSGK_INPUT_FIELDS(X, R) \
	X (R, msec, "msec", KPNP_CT_U8, msec, MSGK_UINT, 0, KPNP_FIELD_EXACT) \
	X (R, angles_y, "angles.y", KPNP_CT_I16, angles[1], MSGK_ANGLE, 16, KPNP_FIELD_EXACT) \
	X (R, angles_x, "angles.x", KPNP_CT_I16, angles[0], MSGK_ANGLE, 16, KPNP_FIELD_EXACT) \
	X (R, forwardmove, "forwardmove", KPNP_CT_I16, forwardmove, MSGK_SINT, 0, KPNP_FIELD_EXACT) \
	X (R, sidemove, "sidemove", KPNP_CT_I16, sidemove, MSGK_SINT, 0, KPNP_FIELD_EXACT) \
	X (R, buttons, "buttons", KPNP_CT_U8, buttons, MSGK_UINT, 0, KPNP_FIELD_EXACT) \
	X (R, upmove, "upmove", KPNP_CT_I16, upmove, MSGK_SINT, 0, KPNP_FIELD_EXACT) \
	X (R, angles_z, "angles.z", KPNP_CT_I16, angles[2], MSGK_ANGLE, 16, KPNP_FIELD_EXACT) \
	X (R, impulse, "impulse", KPNP_CT_U8, impulse, MSGK_UINT, 0, KPNP_FIELD_EXACT) \
	X (R, lightlevel, "lightlevel", KPNP_CT_U8, lightlevel, MSGK_UINT, 0, KPNP_FIELD_EXACT)

#define	MSGK_STAT(X, R, n)	X (R, stats_##n, "stats." #n, KPNP_CT_I16, ps.stats[n], MSGK_SINT, 0, 0)

// kp.player: the movement state is exact and at the precision the game library holds it (14.3); the rest at the step
// protocol 32 sends it
#define MSGK_PLAYER_FIELDS(X, R) \
	X (R, gunframe, "gunframe", KPNP_CT_I32, ps.gunframe, MSGK_SINT, 0, 0) \
	X (R, viewangles_y, "viewangles.y", KPNP_CT_F32_DEG, ps.viewangles[1], MSGK_ANGLE, 16, 0) \
	X (R, viewoffset_z, "viewoffset.z", KPNP_CT_F32, ps.viewoffset[2], MSGK_SINT, 8192, 0) \
	X (R, pm_origin_x, "pm.origin.x", KPNP_CT_I16, ps.pmove.origin[0], MSGK_DELTA, 8, KPNP_FIELD_EXACT) \
	X (R, pm_velocity_x, "pm.velocity.x", KPNP_CT_I16, ps.pmove.velocity[0], MSGK_SINT, 8, KPNP_FIELD_EXACT) \
	X (R, pm_velocity_y, "pm.velocity.y", KPNP_CT_I16, ps.pmove.velocity[1], MSGK_SINT, 8, KPNP_FIELD_EXACT) \
	X (R, pm_origin_y, "pm.origin.y", KPNP_CT_I16, ps.pmove.origin[1], MSGK_DELTA, 8, KPNP_FIELD_EXACT) \
	X (R, viewangles_x, "viewangles.x", KPNP_CT_F32_DEG, ps.viewangles[0], MSGK_ANGLE, 16, 0) \
	X (R, pm_velocity_z, "pm.velocity.z", KPNP_CT_I16, ps.pmove.velocity[2], MSGK_SINT, 8, KPNP_FIELD_EXACT) \
	X (R, kick_angles_x, "kick_angles.x", KPNP_CT_F32, ps.kick_angles[0], MSGK_SINT, 4, 0) \
	X (R, kick_angles_z, "kick_angles.z", KPNP_CT_F32, ps.kick_angles[2], MSGK_SINT, 4, 0) \
	X (R, blend_a, "blend.a", KPNP_CT_F32, ps.blend[3], MSGK_UINT, 255, 0) \
	MSGK_STAT (X, R, 18) \
	X (R, viewoffset_x, "viewoffset.x", KPNP_CT_F32, ps.viewoffset[0], MSGK_SINT, 4, 0) \
	MSGK_STAT (X, R, 3) \
	MSGK_STAT (X, R, 23) \
	X (R, kick_angles_y, "kick_angles.y", KPNP_CT_F32, ps.kick_angles[1], MSGK_SINT, 4, 0) \
	X (R, viewoffset_y, "viewoffset.y", KPNP_CT_F32, ps.viewoffset[1], MSGK_SINT, 4, 0) \
	X (R, blend_r, "blend.r", KPNP_CT_F32, ps.blend[0], MSGK_UINT, 255, 0) \
	X (R, pm_origin_z, "pm.origin.z", KPNP_CT_I16, ps.pmove.origin[2], MSGK_DELTA, 8, KPNP_FIELD_EXACT) \
	X (R, parts, "parts", KPNP_CT_BYTES, parts, MSGK_BYTES, MSGK_PARTS_MAX, 0) \
	X (R, blend_g, "blend.g", KPNP_CT_F32, ps.blend[1], MSGK_UINT, 255, 0) \
	X (R, blend_b, "blend.b", KPNP_CT_F32, ps.blend[2], MSGK_UINT, 255, 0) \
	MSGK_STAT (X, R, 11) \
	X (R, pm_flags, "pm.flags", KPNP_CT_U8, ps.pmove.pm_flags, MSGK_UINT, 0, KPNP_FIELD_EXACT) \
	X (R, rdflags, "rdflags", KPNP_CT_U32, ps.rdflags, MSGK_UINT, 0, 0) \
	MSGK_STAT (X, R, 17) \
	X (R, gunindex, "gunindex", KPNP_CT_I32, ps.gunindex, MSGK_INDEX, MSGK_T_MODELS, 0) \
	MSGK_STAT (X, R, 2) \
	MSGK_STAT (X, R, 1) \
	MSGK_STAT (X, R, 12) \
	X (R, fov, "fov", KPNP_CT_F32, ps.fov, MSGK_SINT, 1, 0) \
	X (R, pm_gravity, "pm.gravity", KPNP_CT_I16, ps.pmove.gravity, MSGK_SINT, 0, KPNP_FIELD_EXACT) \
	X (R, pm_delta_y, "pm.delta_angles.y", KPNP_CT_I16, ps.pmove.delta_angles[1], MSGK_ANGLE, 16, KPNP_FIELD_EXACT) \
	MSGK_STAT (X, R, 21) \
	MSGK_STAT (X, R, 4) \
	MSGK_STAT (X, R, 15) \
	MSGK_STAT (X, R, 7) \
	MSGK_STAT (X, R, 8) \
	MSGK_STAT (X, R, 31) \
	X (R, pm_type, "pm.type", KPNP_CT_I32, ps.pmove.pm_type, MSGK_UINT, 0, KPNP_FIELD_EXACT) \
	MSGK_STAT (X, R, 0) \
	MSGK_STAT (X, R, 16) \
	MSGK_STAT (X, R, 30) \
	X (R, viewangles_z, "viewangles.z", KPNP_CT_F32_DEG, ps.viewangles[2], MSGK_ANGLE, 16, 0) \
	X (R, pm_time, "pm.time", KPNP_CT_U8, ps.pmove.pm_time, MSGK_UINT, 0, KPNP_FIELD_EXACT) \
	X (R, pm_delta_x, "pm.delta_angles.x", KPNP_CT_I16, ps.pmove.delta_angles[0], MSGK_ANGLE, 16, KPNP_FIELD_EXACT) \
	X (R, pm_delta_z, "pm.delta_angles.z", KPNP_CT_I16, ps.pmove.delta_angles[2], MSGK_ANGLE, 16, KPNP_FIELD_EXACT) \
	X (R, gunangles_x, "gunangles.x", KPNP_CT_F32, ps.gunangles[0], MSGK_SINT, 4, 0) \
	X (R, gunangles_y, "gunangles.y", KPNP_CT_F32, ps.gunangles[1], MSGK_SINT, 4, 0) \
	X (R, gunangles_z, "gunangles.z", KPNP_CT_F32, ps.gunangles[2], MSGK_SINT, 4, 0) \
	X (R, gunoffset_x, "gunoffset.x", KPNP_CT_F32, ps.gunoffset[0], MSGK_SINT, 4, 0) \
	X (R, gunoffset_y, "gunoffset.y", KPNP_CT_F32, ps.gunoffset[1], MSGK_SINT, 4, 0) \
	X (R, gunoffset_z, "gunoffset.z", KPNP_CT_F32, ps.gunoffset[2], MSGK_SINT, 4, 0) \
	MSGK_STAT (X, R, 5) \
	MSGK_STAT (X, R, 6) \
	MSGK_STAT (X, R, 9) \
	MSGK_STAT (X, R, 10) \
	MSGK_STAT (X, R, 13) \
	MSGK_STAT (X, R, 14) \
	MSGK_STAT (X, R, 19) \
	MSGK_STAT (X, R, 20) \
	MSGK_STAT (X, R, 22) \
	MSGK_STAT (X, R, 24) \
	MSGK_STAT (X, R, 25) \
	MSGK_STAT (X, R, 26) \
	MSGK_STAT (X, R, 27) \
	MSGK_STAT (X, R, 28) \
	MSGK_STAT (X, R, 29)

// kp.entity, at the step protocol 32 sends it, the origins as differences from the record's start. alpha is not sent:
// protocol 32 does not send it either.
#define MSGK_ENTITY_FIELDS(X, R) \
	X (R, frame, "frame", KPNP_CT_I32, s.frame, MSGK_SINT, 0, 0) \
	X (R, angles_y, "angles.y", KPNP_CT_F32_DEG, s.angles[1], MSGK_ANGLE, 8, 0) \
	X (R, origin_y, "origin.y", KPNP_CT_F32, s.origin[1], MSGK_DELTA, 8, 0) \
	X (R, origin_x, "origin.x", KPNP_CT_F32, s.origin[0], MSGK_DELTA, 8, 0) \
	X (R, effects, "effects", KPNP_CT_U32, s.effects, MSGK_UINT, 0, 0) \
	X (R, origin_z, "origin.z", KPNP_CT_F32, s.origin[2], MSGK_DELTA, 8, 0) \
	X (R, renderfx2, "renderfx2", KPNP_CT_U32, s.renderfx2, MSGK_UINT, 0, 0) \
	X (R, old_origin_x, "old_origin.x", KPNP_CT_F32, s.old_origin[0], MSGK_DELTA, 8, 0) \
	X (R, old_origin_y, "old_origin.y", KPNP_CT_F32, s.old_origin[1], MSGK_DELTA, 8, 0) \
	X (R, old_origin_z, "old_origin.z", KPNP_CT_F32, s.old_origin[2], MSGK_DELTA, 8, 0) \
	X (R, angles_z, "angles.z", KPNP_CT_F32_DEG, s.angles[2], MSGK_ANGLE, 8, 0) \
	X (R, lighting, "lighting", KPNP_CT_BYTES, lighting, MSGK_BYTES, MSGK_LIGHTING_MAX, 0) \
	X (R, angles_x, "angles.x", KPNP_CT_F32_DEG, s.angles[0], MSGK_ANGLE, 8, 0) \
	X (R, event, "event", KPNP_CT_I32, s.event, MSGK_SINT, 0, 0) \
	X (R, modelindex, "modelindex", KPNP_CT_I32, s.modelindex, MSGK_INDEX, MSGK_T_MODELS, 0) \
	X (R, parts, "parts", KPNP_CT_BYTES, parts, MSGK_BYTES, MSGK_PARTS_MAX, 0) \
	X (R, solid, "solid", KPNP_CT_I32, s.solid, MSGK_SINT, 0, 0) \
	X (R, renderfx, "renderfx", KPNP_CT_U32, s.renderfx, MSGK_UINT, 0, 0) \
	X (R, skinnum, "skinnum", KPNP_CT_I32, s.skinnum, MSGK_SINT, 0, 0) \
	X (R, sound, "sound", KPNP_CT_I32, s.sound, MSGK_INDEX, MSGK_T_SOUNDS, 0) \
	X (R, scale, "scale", KPNP_CT_F32, s.scale, MSGK_REAL32, 0, 0)

// kp.sound: protocol 32's sound message, its delays as one offset (16): the volume and the attenuation at protocol 32's
// steps, the offset in 64000ths of a second (both its thousandths and Kingpin's sixty-fourths), all signed, since the
// registered default of 1 is added to the volume and the attenuation sent
#define MSGK_SOUND_FIELDS(X, R) \
	X (R, entity, "entity", KPNP_CT_U32, entity, MSGK_ENTNUM, 0, 0) \
	X (R, index, "index", KPNP_CT_U32, index, MSGK_INDEX, MSGK_T_SOUNDS, 0) \
	X (R, channel, "channel", KPNP_CT_U8, channel, MSGK_UINT, 0, 0) \
	X (R, flags, "flags", KPNP_CT_U8, flags, MSGK_UINT, 0, 0) \
	X (R, origin_x, "origin.x", KPNP_CT_F32, origin[0], MSGK_SINT, 8, 0) \
	X (R, origin_y, "origin.y", KPNP_CT_F32, origin[1], MSGK_SINT, 8, 0) \
	X (R, origin_z, "origin.z", KPNP_CT_F32, origin[2], MSGK_SINT, 8, 0) \
	X (R, volume, "volume", KPNP_CT_F32, volume, MSGK_SINT, 255, 0) \
	X (R, attenuation, "attenuation", KPNP_CT_F32, attenuation, MSGK_SINT, 64, 0) \
	X (R, offset, "offset", KPNP_CT_F32, offset, MSGK_SINT, 64000, 0)

// X (row, the class's number, kind, name)
#define MSGK_CLASSES(X) \
	X (input, MSGK_INPUT, KPNP_KIND_INPUT, "kp.usercmd") \
	X (player, MSGK_PLAYER, KPNP_KIND_PLAYER, "kp.player") \
	X (entity, MSGK_ENTITY, KPNP_KIND_ENTITY, "kp.entity") \
	X (sound, MSGK_SOUND, KPNP_KIND_EVENT, "kp.sound")

// the bytes a member of a library C type (KPNP_CT_*) takes; a byte run's are its length and its room
#define	MSGK_CTSIZE(ctype, param)	((ctype) == KPNP_CT_BYTES ? 4 + (param) : (ctype) <= KPNP_CT_U8 ? 1 \
	: (ctype) <= KPNP_CT_U16 ? 2 : (ctype) <= KPNP_CT_U32 ? 4 : (ctype) <= KPNP_CT_U64 ? 8 : 4)
#define	MSGK_SCALE(ctype, how, param)	((ctype) <= KPNP_CT_U64 && (how) <= MSGK_ANGLE ? (param) : 0)
#define	MSGK_MEMBER(R, member)	(((MSGK_ROW_##R *)0)->member)

// each member has the size of its C type; a byte run's holds its length and its room
#define MSGK_CHECK(R, id, name, ctype, member, how, param, flags) \
	_Static_assert ((ctype) == KPNP_CT_BYTES ? sizeof(MSGK_MEMBER (R, member)) >= MSGK_CTSIZE (ctype, param) \
		: sizeof(MSGK_MEMBER (R, member)) == MSGK_CTSIZE (ctype, param), \
		#R " " name ": the binding does not fit its member");
#define	MSGK_FIELD_NUMBER(R, id, name, ctype, member, how, param, flags)	MSGK_F_##R##_##id,
#define MSGK_BIND(R, id, name, ctype, member, how, param, flags) \
	{sizeof(kpnp_field_bind), ctype, MSGK_SCALE (ctype, how, param), name, offsetof (MSGK_ROW_##R, member), 1, \
		sizeof(MSGK_MEMBER (R, member)), (how) == MSGK_BYTES ? (param) : 0, 0},
#define MSGK_DESC(R, id, name, ctype, member, how, param, flags) \
	{sizeof(kpnp_field_desc), 0, (how) >> 4, (how) & 15, param, flags, &msgk_##R##_binds[MSGK_F_##R##_##id], 0},

MSGK_INPUT_FIELDS (MSGK_CHECK, input)
MSGK_PLAYER_FIELDS (MSGK_CHECK, player)
MSGK_ENTITY_FIELDS (MSGK_CHECK, entity)
MSGK_SOUND_FIELDS (MSGK_CHECK, sound)

enum {MSGK_INPUT_FIELDS (MSGK_FIELD_NUMBER, input)};
enum {MSGK_PLAYER_FIELDS (MSGK_FIELD_NUMBER, player)};
enum {MSGK_ENTITY_FIELDS (MSGK_FIELD_NUMBER, entity)};
enum {MSGK_SOUND_FIELDS (MSGK_FIELD_NUMBER, sound)};

static const kpnp_field_bind msgk_input_binds[] = {MSGK_INPUT_FIELDS (MSGK_BIND, input)};
static const kpnp_field_bind msgk_player_binds[] = {MSGK_PLAYER_FIELDS (MSGK_BIND, player)};
static const kpnp_field_bind msgk_entity_binds[] = {MSGK_ENTITY_FIELDS (MSGK_BIND, entity)};
static const kpnp_field_bind msgk_sound_binds[] = {MSGK_SOUND_FIELDS (MSGK_BIND, sound)};

static const kpnp_field_desc msgk_input_descs[] = {MSGK_INPUT_FIELDS (MSGK_DESC, input)};
static const kpnp_field_desc msgk_player_descs[] = {MSGK_PLAYER_FIELDS (MSGK_DESC, player)};
static const kpnp_field_desc msgk_entity_descs[] = {MSGK_ENTITY_FIELDS (MSGK_DESC, entity)};
static const kpnp_field_desc msgk_sound_descs[] = {MSGK_SOUND_FIELDS (MSGK_DESC, sound)};

#define MSGK_CLASS_DESC(R, num, kind, name) \
	{sizeof(kpnp_class_desc), {num}, kind, 0, name, sizeof(MSGK_ROW_##R), msgk_##R##_descs, \
		MSGK_COUNT (msgk_##R##_descs)},
#define MSGK_CLASS_BIND(R, num, kind, name) \
	{sizeof(kpnp_class_bind), 0, kind, name, sizeof(MSGK_ROW_##R), msgk_##R##_binds, MSGK_COUNT (msgk_##R##_binds)},

static const kpnp_class_desc msgk_classes[] = {MSGK_CLASSES (MSGK_CLASS_DESC)};
static const kpnp_class_bind msgk_class_binds[] = {MSGK_CLASSES (MSGK_CLASS_BIND)};

const struct kpnp_class_desc *MSG_KpnpClasses (size_t *count)
{
	*count = MSGK_COUNT (msgk_classes);
	return msgk_classes;
}

const struct kpnp_class_bind *MSG_KpnpBinds (size_t *count)
{
	*count = MSGK_COUNT (msgk_class_binds);
	return msgk_class_binds;
}

// "name:form.encoding.param" for each field, ":exact" after an exact one, joined by commas; a text longer than size
// ends after the last field that fits whole, with "..." when that fits
void MSG_KpnpClassText (const struct kpnp_class_desc *c, char *text, size_t size)
{
	const kpnp_field_desc	*f;
	size_t					i, len = 0;
	int						n;

	if (!size)
		return;
	text[0] = 0;
	for (i = 0; i < c->field_count; i++)
	{
		f = &c->fields[i];
		n = snprintf (text + len, size - len, "%s%s:%llu.%llu.%llu%s", i ? "," : "", f->bind->name,
			(unsigned long long)f->form, (unsigned long long)f->enc, (unsigned long long)f->param,
			(f->flags & KPNP_FIELD_EXACT) ? ":exact" : "");
		if (n < 0 || (size_t)n >= size - len)
		{
			text[len] = 0;
			if (size - len > 3)
				memcpy (text + len, "...", 4);
			return;
		}
		len += (size_t)n;
	}
}

const struct kpnp_table_desc *MSG_KpnpTableDescs (size_t *count)
{
	*count = MSGK_COUNT (msgk_table_descs);
	return msgk_table_descs;
}

const msgk_table_t *MSG_KpnpTables (int *count)
{
	*count = MSGK_NUM_TABLES;
	return msgk_tables;
}

const msgk_table_t *MSG_KpnpTableOf (int cs, int *index)
{
	const msgk_table_t	*t;

	if (cs > CS_STATUSBAR && cs < CS_AIRACCEL)
		return NULL;
	for (t = msgk_tables; t < msgk_tables + MSGK_NUM_TABLES; t++)
	{
		if (cs >= t->first && cs < t->first + t->count)
		{
			*index = cs - t->first;
			return t;
		}
	}
	return NULL;
}

const msgk_table_t *MSG_KpnpTableNamed (const char *name)
{
	const msgk_table_t	*t;

	for (t = msgk_tables; t < msgk_tables + MSGK_NUM_TABLES; t++)
		if (!strcmp (t->name, name))
			return t;
	return NULL;
}

/*
==============================================================================

THE ROWS

==============================================================================
*/

// a part run: the count when there is one (an entity's; protocol 32 sends none for the player), then the parts as
// protocol 32 writes them against empty ones (MSG_WriteModelParts). Empty for no count and no part.
static void MSGK_WriteParts (msgk_parts_t *run, const int *count, const model_part_t *parts)
{
	static const model_part_t	empty[MAX_MODEL_PARTS];
	sizebuf_t	sb;
	int			head;

	SZ_Init (&sb, run->data, sizeof(run->data));
	if (count)
		MSG_WriteByte (&sb, *count);
	head = sb.cursize;
	MSG_WriteModelParts (&sb, empty, parts);
	if (sb.cursize == head + 1 && !(count && *count))	// the part mask alone, and it is 0
		sb.cursize = 0;
	run->len = sb.cursize;
}

// reads what MSGK_WriteParts writes
static qboolean MSGK_ReadParts (const msgk_parts_t *run, int *count, model_part_t *parts)
{
	sizebuf_t	sb;

	memset (parts, 0, sizeof(model_part_t) * MAX_MODEL_PARTS);
	if (count)
		*count = 0;
	if (!run->len)
		return true;
	if (run->len > sizeof(run->data))
		return false;
	SZ_Init (&sb, (byte *)run->data, sizeof(run->data));	// read, never written
	sb.cursize = run->len;
	if (count)
		*count = MSG_ReadByte (&sb);
	MSG_ReadModelParts (&sb, parts);
	return sb.readcount == sb.cursize && (!count || *count <= MAX_MODEL_PARTS);
}

// a light run: the light bits (MSG_ModelLightingBits), little-endian; empty for no lights
static void MSGK_WriteLighting (msgk_lighting_t *run, const model_lighting_t *lighting)
{
	unsigned	bits = (unsigned)MSG_ModelLightingBits (lighting);
	int			i;

	run->len = bits ? sizeof(run->data) : 0;
	for (i = 0; i < (int)run->len; i++)
		run->data[i] = (byte)(bits >> (i * 8));
}

static qboolean MSGK_ReadLighting (const msgk_lighting_t *run, unsigned *bits)
{
	int		i;

	*bits = 0;
	if (run->len != 0 && run->len != sizeof(run->data))
		return false;
	for (i = 0; i < (int)run->len; i++)
		*bits |= (unsigned)run->data[i] << (i * 8);
	return true;
}

// angles from 0 to 360 as protocol 32's reads give them, from -180 to 180
static void MSGK_SignedAngles (vec3_t angles)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (angles[i] >= 180)
			angles[i] -= 360;
}

void MSG_KpnpEntityRow (msgk_entity_t *row, const entity_state_t *s)
{
	row->s = *s;
	MSGK_WriteParts (&row->parts, &s->num_parts, s->model_parts);
	MSGK_WriteLighting (&row->lighting, &s->model_lighting);
}

qboolean MSG_KpnpRowEntity (const msgk_entity_t *row, entity_state_t *s, unsigned *lightbits)
{
	*s = row->s;
	MSGK_SignedAngles (s->angles);
	return MSGK_ReadParts (&row->parts, &s->num_parts, s->model_parts) && MSGK_ReadLighting (&row->lighting, lightbits);
}

// the player list binds ps's 16-bit position and velocity: pmw goes through them
void MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw)
{
	int		i;

	row->ps = *ps;
	row->pmw = *pmw;
	for (i = 0; i < 3; i++)
	{
		row->ps.pmove.origin[i] = (short)pmw->origin[i];
		row->ps.pmove.velocity[i] = (short)pmw->velocity[i];
	}
	MSGK_WriteParts (&row->parts, NULL, ps->model_parts);
}

qboolean MSG_KpnpRowPlayer (const msgk_player_t *row, player_state_t *ps, pmwide_t *pmw)
{
	int		i;

	*ps = row->ps;
	for (i = 0; i < 3; i++)
	{
		pmw->origin[i] = ps->pmove.origin[i];
		pmw->velocity[i] = ps->pmove.velocity[i];
	}
	MSGK_SignedAngles (ps->viewangles);
	return MSGK_ReadParts (&row->parts, NULL, ps->model_parts);
}

/*
==============================================================================

GAMEDATA

==============================================================================
*/

int MSG_KpnpGameData (const msglog_t *log, byte *out, int size)
{
	return -1;		// not sent as GAMEDATA
}

qboolean MSG_KpnpGameDataItem (sizebuf_t *msg, msgitem_t *out)
{
	return false;
}
