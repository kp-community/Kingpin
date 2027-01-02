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
msg_kpnp.c: the engine's state as KPNP (KP-RFC 0003) sends it (msg_kpnp.h). The classes: the four of a level run by a
game library of Kingpin 1.21's interface, with the tables of its configuration strings (14.3, 16), and the two of the
HUD elements a game sets (game/kp_hud.h). The rows: an entity and the player with their model parts and lights, a HUD
element and a slot of one. One list per class gives the server's declaration of each field and where both sides keep
it; the first four classes list their fields in the order section 16 recommends, except kp.entity, whose fields are in
the order a busy server changes them (7.2). Compiled only in a build with libkpnp.
*/
#include "qcommon.h"
#include "msg_kpnp.h"
#include "partlayout.h"
#include "kplight.h"
#include "kpnp/kpnp.h"
#include "kpnp/codec/gamebytes.h"
#include "../game/kp_sound.h"
#include "../game/kp_hud.h"

#define	MSGK_COUNT(a)	(sizeof(a) / sizeof((a)[0]))

/*
==============================================================================

THE TABLES

X (number, id, name, first string, strings, longest value, resource table)

==============================================================================
*/

#define MSGK_TABLES(X) \
	X (1, MODELS, "kp.models", CS_MODELS, MAX_MODELS, MAX_QPATH - 1, RT_MODELS) \
	X (2, SOUNDS, "kp.sounds", CS_SOUNDS, MAX_SOUNDS, MAX_QPATH - 1, RT_SOUNDS) \
	X (3, IMAGES, "kp.images", CS_IMAGES, MAX_IMAGES, MAX_QPATH - 1, RT_IMAGES) \
	X (4, MODELSKINS, "kp.modelskins", CS_MODELSKINS, MAX_MODELS, MAX_QPATH - 1, RT_MODELSKINS) \
	X (5, LIGHTSTYLES, "kp.lightstyles", CS_LIGHTS, MAX_LIGHTSTYLES, MAX_QPATH - 1, 0) \
	X (6, ITEMS, "kp.items", CS_ITEMS, MAX_ITEMS, MAX_QPATH - 1, 0) \
	X (7, PLAYERSKINS, "kp.playerskins", CS_PLAYERSKINS, MAX_CLIENTS, MAX_QPATH - 1, 0) \
	X (8, LIGHTFLARES, "kp.lightflares", CS_LIGHTFLARES, MAX_LIGHTFLARES, MAX_QPATH - 1, 0) \
	X (9, JUNIORS, "kp.juniors", CS_JUNIORS, MAX_JUNIOR_STRINGS, MAX_QPATH - 1, 0) \
	X (10, GENERAL, "kp.general", CS_GENERAL, MAX_GENERAL, MAX_QPATH - 1, 0) \
	X (11, LEVEL, "kp.level", 0, CS_MODELS, MSGK_LEVEL_LENGTH, 0)

#define	MSGK_TABLE_NUMBER(num, id, name, first, count, length, rt)	MSGK_T_##id = num,
#define	MSGK_TABLE(num, id, name, first, count, length, rt)			{num, name, first, count, length, rt},
#define	MSGK_TABLE_DESC(num, id, name, first, count, length, rt)	{sizeof(kpnp_table_desc), {num}, count, length, name},

enum {MSGK_TABLES (MSGK_TABLE_NUMBER)};

static const msgk_table_t msgk_tables[] = {MSGK_TABLES (MSGK_TABLE)};
static const kpnp_table_desc msgk_table_descs[] = {MSGK_TABLES (MSGK_TABLE_DESC)};

#define	MSGK_NUM_TABLES	((int)MSGK_COUNT (msgk_tables))

// the entity extension's tables (game/kp_entity.h): KP_part_layouts, entry L layout L's text, and KP_lights, entry L
// light number L's lights, whose longest value the level gives. They are no configuration string tables (first -1), so
// they are not among msgk_tables; a level declares each with the entries it takes
static const msgk_table_t msgk_layout_table =
	{MSGK_T_PART_LAYOUTS, MSGK_PART_LAYOUTS_NAME, -1, PL_TABLE_ENTRIES, PL_TEXT_MAX, 0};
static const msgk_table_t msgk_light_table =
	{MSGK_T_LIGHTS, MSGK_LIGHTS_NAME, -1, KL_TABLE_ENTRIES, 0, 0};
_Static_assert (MSGK_T_PART_LAYOUTS == MSGK_NUM_TABLES + 1, "KP_part_layouts' number follows the strings' tables");
_Static_assert (MSGK_T_LIGHTS == MSGK_T_PART_LAYOUTS + 1, "KP_lights' number follows KP_part_layouts'");

// KP_hud_binding (game/kp_hud.h): entry n holds the value of the level's stat binding n. Like the entity extension's,
// it holds no configuration strings
static const msgk_table_t msgk_binding_table =
	{MSGK_T_HUD_BINDINGS, MSGK_HUD_BINDING_NAME, -1, KP_HUD_BINDINGS, KP_HUD_BINDING_TEXT, 0};
_Static_assert (MSGK_T_HUD_BINDINGS == MSGK_T_LIGHTS + 1, "KP_hud_binding's number follows KP_lights'");

// the game tables, which hold no configuration strings. A level declares each with the entries it needs, or not at all
// (MSG_KpnpTableDescs)
static const msgk_table_t *const msgk_game_tables[] = {&msgk_layout_table, &msgk_light_table, &msgk_binding_table};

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
#define	MSGK_ROW_hudelem	msgk_hudelem_t
#define	MSGK_ROW_hudcontent	msgk_hudcontent_t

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
// a movement value (game/kp_move.h): exact, as every movement state is (7.4); the player class's last fields
#define	MSGK_VALUE(X, R, n)	X (R, values_##n, "pm.values." #n, KPNP_CT_I32, movevalues[n], MSGK_SINT, 0, \
	KPNP_FIELD_EXACT)
// a movement state word (game/kp_move.h): exact, any 32 bits; the player class's last fields, after the values
#define	MSGK_STATE(X, R, n)	X (R, state_##n, "pm.state." #n, KPNP_CT_I32, movestate[n], MSGK_SINT, 0, \
	KPNP_FIELD_EXACT)

// kp.player: the movement state is exact and at the precision the game library holds it (14.3), the position and the
// velocity in 32 bits (pmw); the rest at the step protocol 32 sends it
#define MSGK_PLAYER_FIELDS(X, R) \
	X (R, gunframe, "gunframe", KPNP_CT_I32, ps.gunframe, MSGK_SINT, 0, 0) \
	X (R, viewangles_y, "viewangles.y", KPNP_CT_F32_DEG, ps.viewangles[1], MSGK_ANGLE, 16, 0) \
	X (R, viewoffset_z, "viewoffset.z", KPNP_CT_F32, ps.viewoffset[2], MSGK_SINT, 8192, 0) \
	X (R, pm_origin_x, "pm.origin.x", KPNP_CT_I32, pmw.origin[0], MSGK_DELTA, 8, KPNP_FIELD_EXACT) \
	X (R, pm_velocity_x, "pm.velocity.x", KPNP_CT_I32, pmw.velocity[0], MSGK_SINT, 8, KPNP_FIELD_EXACT) \
	X (R, pm_velocity_y, "pm.velocity.y", KPNP_CT_I32, pmw.velocity[1], MSGK_SINT, 8, KPNP_FIELD_EXACT) \
	X (R, pm_origin_y, "pm.origin.y", KPNP_CT_I32, pmw.origin[1], MSGK_DELTA, 8, KPNP_FIELD_EXACT) \
	X (R, viewangles_x, "viewangles.x", KPNP_CT_F32_DEG, ps.viewangles[0], MSGK_ANGLE, 16, 0) \
	X (R, pm_velocity_z, "pm.velocity.z", KPNP_CT_I32, pmw.velocity[2], MSGK_SINT, 8, KPNP_FIELD_EXACT) \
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
	X (R, pm_origin_z, "pm.origin.z", KPNP_CT_I32, pmw.origin[2], MSGK_DELTA, 8, KPNP_FIELD_EXACT) \
	X (R, parts, "parts", KPNP_CT_BYTES, parts, MSGK_BYTES, MSGK_PARTS_MAX, 0) \
	X (R, wparts, "parts.wide", KPNP_CT_BYTES, wparts, MSGK_BYTES, MSGK_PARTS_WIDE_MAX, 0) \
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
	MSGK_STAT (X, R, 29) \
	MSGK_VALUE (X, R, 0) \
	MSGK_VALUE (X, R, 1) \
	MSGK_VALUE (X, R, 2) \
	MSGK_VALUE (X, R, 3) \
	MSGK_VALUE (X, R, 4) \
	MSGK_VALUE (X, R, 5) \
	MSGK_VALUE (X, R, 6) \
	MSGK_VALUE (X, R, 7) \
	MSGK_VALUE (X, R, 8) \
	MSGK_VALUE (X, R, 9) \
	MSGK_VALUE (X, R, 10) \
	MSGK_VALUE (X, R, 11) \
	MSGK_VALUE (X, R, 12) \
	MSGK_VALUE (X, R, 13) \
	MSGK_VALUE (X, R, 14) \
	MSGK_VALUE (X, R, 15) \
	MSGK_STATE (X, R, 0) \
	MSGK_STATE (X, R, 1) \
	MSGK_STATE (X, R, 2) \
	MSGK_STATE (X, R, 3) \
	MSGK_STATE (X, R, 4) \
	MSGK_STATE (X, R, 5) \
	MSGK_STATE (X, R, 6) \
	MSGK_STATE (X, R, 7) \
	MSGK_STATE (X, R, 8) \
	MSGK_STATE (X, R, 9) \
	MSGK_STATE (X, R, 10) \
	MSGK_STATE (X, R, 11) \
	MSGK_STATE (X, R, 12) \
	MSGK_STATE (X, R, 13) \
	MSGK_STATE (X, R, 14) \
	MSGK_STATE (X, R, 15) \
	MSGK_STATE (X, R, 16) \
	MSGK_STATE (X, R, 17) \
	MSGK_STATE (X, R, 18) \
	MSGK_STATE (X, R, 19) \
	MSGK_STATE (X, R, 20) \
	MSGK_STATE (X, R, 21) \
	MSGK_STATE (X, R, 22) \
	MSGK_STATE (X, R, 23) \
	MSGK_STATE (X, R, 24) \
	MSGK_STATE (X, R, 25) \
	MSGK_STATE (X, R, 26) \
	MSGK_STATE (X, R, 27) \
	MSGK_STATE (X, R, 28) \
	MSGK_STATE (X, R, 29) \
	MSGK_STATE (X, R, 30) \
	MSGK_STATE (X, R, 31) \
	MSGK_STATE (X, R, 32) \
	MSGK_STATE (X, R, 33) \
	MSGK_STATE (X, R, 34) \
	MSGK_STATE (X, R, 35) \
	MSGK_STATE (X, R, 36) \
	MSGK_STATE (X, R, 37) \
	MSGK_STATE (X, R, 38) \
	MSGK_STATE (X, R, 39) \
	MSGK_STATE (X, R, 40) \
	MSGK_STATE (X, R, 41) \
	MSGK_STATE (X, R, 42) \
	MSGK_STATE (X, R, 43) \
	MSGK_STATE (X, R, 44) \
	MSGK_STATE (X, R, 45) \
	MSGK_STATE (X, R, 46) \
	MSGK_STATE (X, R, 47) \
	MSGK_STATE (X, R, 48) \
	MSGK_STATE (X, R, 49) \
	MSGK_STATE (X, R, 50) \
	MSGK_STATE (X, R, 51) \
	MSGK_STATE (X, R, 52) \
	MSGK_STATE (X, R, 53) \
	MSGK_STATE (X, R, 54) \
	MSGK_STATE (X, R, 55) \
	MSGK_STATE (X, R, 56) \
	MSGK_STATE (X, R, 57) \
	MSGK_STATE (X, R, 58) \
	MSGK_STATE (X, R, 59) \
	MSGK_STATE (X, R, 60) \
	MSGK_STATE (X, R, 61) \
	MSGK_STATE (X, R, 62) \
	MSGK_STATE (X, R, 63)

// kp.entity: each field at the step protocol 32 sends it, except the angles, which have 16 bits instead of 8. The
// origins and the frame are sent as differences from the record's start. alpha is not sent, as in protocol 32. The
// fields a busy server changes most often come first, since a record's head is as long as its highest changed field
// needs (7.2). The entity extension's groups (game/kp_entity.h) follow, each declared only on a level whose game
// library looked the extension up. old_origin is last and fresh (8.2): only a record that starts afresh carries it.
#define MSGK_ENTITY_FIELDS(X, R) \
	X (R, frame, "frame", KPNP_CT_I32, s.frame, MSGK_DELTA, 0, 0) \
	X (R, angles_y, "angles.y", KPNP_CT_F32_DEG, s.angles[1], MSGK_ANGLE, 16, 0) \
	X (R, origin_y, "origin.y", KPNP_CT_F32, s.origin[1], MSGK_DELTA, 8, 0) \
	X (R, origin_x, "origin.x", KPNP_CT_F32, s.origin[0], MSGK_DELTA, 8, 0) \
	X (R, origin_z, "origin.z", KPNP_CT_F32, s.origin[2], MSGK_DELTA, 8, 0) \
	X (R, event, "event", KPNP_CT_I32, s.event, MSGK_SINT, 0, 0) \
	X (R, angles_z, "angles.z", KPNP_CT_F32_DEG, s.angles[2], MSGK_ANGLE, 16, 0) \
	X (R, lighting, "lighting", KPNP_CT_BYTES, lighting, MSGK_BYTES, MSGK_LIGHTING_MAX, 0) \
	X (R, angles_x, "angles.x", KPNP_CT_F32_DEG, s.angles[0], MSGK_ANGLE, 16, 0) \
	X (R, effects, "effects", KPNP_CT_U32, s.effects, MSGK_UINT, 0, 0) \
	X (R, renderfx2, "renderfx2", KPNP_CT_U32, s.renderfx2, MSGK_UINT, 0, 0) \
	X (R, modelindex, "modelindex", KPNP_CT_I32, s.modelindex, MSGK_INDEX, MSGK_T_MODELS, 0) \
	X (R, parts, "parts", KPNP_CT_BYTES, parts, MSGK_BYTES, MSGK_PARTS_MAX, 0) \
	X (R, wparts, "parts.wide", KPNP_CT_BYTES, wparts, MSGK_BYTES, MSGK_PARTS_WIDE_MAX, 0) \
	X (R, solid, "solid", KPNP_CT_I32, s.solid, MSGK_SINT, 0, 0) \
	X (R, renderfx, "renderfx", KPNP_CT_U32, s.renderfx, MSGK_UINT, 0, 0) \
	X (R, skinnum, "skinnum", KPNP_CT_I32, s.skinnum, MSGK_SINT, 0, 0) \
	X (R, sound, "sound", KPNP_CT_I32, s.sound, MSGK_INDEX, MSGK_T_SOUNDS, 0) \
	X (R, scale, "scale", KPNP_CT_F32, s.scale, MSGK_REAL32, 0, 0) \
	X (R, direction_y, "KP_direction.y", KPNP_CT_F32_DEG, direction[1], MSGK_ANGLE, 16, 0) \
	X (R, direction_x, "KP_direction.x", KPNP_CT_F32_DEG, direction[0], MSGK_ANGLE, 16, 0) \
	X (R, direction_set, "KP_direction.set", KPNP_CT_U8, direction_set, MSGK_UINT, 0, 0) \
	X (R, shape_kind, "KP_shape.kind", KPNP_CT_U8, shape_kind, MSGK_UINT, 0, 0) \
	X (R, shape_mins_x, "KP_shape.mins.x", KPNP_CT_F32, shape_mins[0], MSGK_SINT, 8, 0) \
	X (R, shape_mins_y, "KP_shape.mins.y", KPNP_CT_F32, shape_mins[1], MSGK_SINT, 8, 0) \
	X (R, shape_mins_z, "KP_shape.mins.z", KPNP_CT_F32, shape_mins[2], MSGK_SINT, 8, 0) \
	X (R, shape_maxs_x, "KP_shape.maxs.x", KPNP_CT_F32, shape_maxs[0], MSGK_SINT, 8, 0) \
	X (R, shape_maxs_y, "KP_shape.maxs.y", KPNP_CT_F32, shape_maxs[1], MSGK_SINT, 8, 0) \
	X (R, shape_maxs_z, "KP_shape.maxs.z", KPNP_CT_F32, shape_maxs[2], MSGK_SINT, 8, 0) \
	X (R, shape_a_x, "KP_shape.a.x", KPNP_CT_F32, shape_a[0], MSGK_SINT, 8, 0) \
	X (R, shape_a_y, "KP_shape.a.y", KPNP_CT_F32, shape_a[1], MSGK_SINT, 8, 0) \
	X (R, shape_a_z, "KP_shape.a.z", KPNP_CT_F32, shape_a[2], MSGK_SINT, 8, 0) \
	X (R, shape_b_x, "KP_shape.b.x", KPNP_CT_F32, shape_b[0], MSGK_SINT, 8, 0) \
	X (R, shape_b_y, "KP_shape.b.y", KPNP_CT_F32, shape_b[1], MSGK_SINT, 8, 0) \
	X (R, shape_b_z, "KP_shape.b.z", KPNP_CT_F32, shape_b[2], MSGK_SINT, 8, 0) \
	X (R, part_layout, "KP_part_layout", KPNP_CT_U8, part_layout, MSGK_UINT, 0, 0) \
	X (R, light, "KP_light", KPNP_CT_U8, light, MSGK_UINT, 0, 0) \
	X (R, old_origin_x, "old_origin.x", KPNP_CT_F32, s.old_origin[0], MSGK_DELTA, 8, KPNP_FIELD_FRESH) \
	X (R, old_origin_y, "old_origin.y", KPNP_CT_F32, s.old_origin[1], MSGK_DELTA, 8, KPNP_FIELD_FRESH) \
	X (R, old_origin_z, "old_origin.z", KPNP_CT_F32, s.old_origin[2], MSGK_DELTA, 8, KPNP_FIELD_FRESH)

// kp.sound: protocol 32's sound message, its delays as one offset (16): the volume and the attenuation at protocol 32's
// steps, the offset in 64000ths of a second (both its thousandths and Kingpin's sixty-fourths), all signed, since the
// registered default of 1 is added to the volume and the attenuation sent. The KP_sound fields come last: a level that
// does not declare them (MSGK_DECLARE_SOUND) declares the class without them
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
	X (R, offset, "offset", KPNP_CT_F32, offset, MSGK_SINT, 64000, 0) \
	X (R, start_ms, "KP_sound.start", KPNP_CT_U32, start_ms, MSGK_UINT, 0, 0) \
	X (R, lowpass_hz, "KP_sound.lowpass", KPNP_CT_U32, lowpass_hz, MSGK_UINT, 0, 0) \
	X (R, dry, "KP_sound.dry", KPNP_CT_U32, dry, MSGK_UINT, 0, 0) \
	X (R, play_flags, "KP_sound.flags", KPNP_CT_U32, play_flags, MSGK_UINT, 0, 0)

// one of a table's column stops, and one column's alignment
#define	MSGK_COLUMN(X, R, n)	X (R, column_##n, "KP_hud.column." #n, KPNP_CT_I16, column_x[n], MSGK_SINT, 0, 0)
#define	MSGK_COLUMN_ALIGN(X, R, n)	X (R, column_align_##n, "KP_hud.column_align." #n, KPNP_CT_U8, column_align[n], \
	MSGK_UINT, 0, 0)

// KP_hud_element (game/kp_hud.h): an element as the game set it; kind 0 removes it
#define MSGK_HUDELEM_FIELDS(X, R) \
	X (R, id, "KP_hud.id", KPNP_CT_U32, id, MSGK_UINT, 0, 0) \
	X (R, kind, "KP_hud.kind", KPNP_CT_U8, kind, MSGK_UINT, 0, 0) \
	X (R, anchor, "KP_hud.anchor", KPNP_CT_U8, anchor, MSGK_UINT, 0, 0) \
	X (R, x, "KP_hud.x", KPNP_CT_I32, x, MSGK_SINT, 0, 0) \
	X (R, y, "KP_hud.y", KPNP_CT_I32, y, MSGK_SINT, 0, 0) \
	X (R, width, "KP_hud.width", KPNP_CT_U32, width, MSGK_UINT, 0, 0) \
	X (R, height, "KP_hud.height", KPNP_CT_U32, height, MSGK_UINT, 0, 0) \
	X (R, depth, "KP_hud.depth", KPNP_CT_U32, depth, MSGK_UINT, 0, 0) \
	X (R, colour, "KP_hud.colour", KPNP_CT_U32, colour, MSGK_UINT, 0, 0) \
	X (R, align, "KP_hud.align", KPNP_CT_U8, align, MSGK_UINT, 0, 0) \
	X (R, text_scale, "KP_hud.text_scale", KPNP_CT_U32, text_scale, MSGK_UINT, 0, 0) \
	X (R, flags, "KP_hud.flags", KPNP_CT_U32, flags, MSGK_UINT, 0, 0) \
	X (R, picture, "KP_hud.picture", KPNP_CT_U32, picture, MSGK_INDEX, MSGK_T_IMAGES, 0) \
	MSGK_COLUMN (X, R, 0) \
	MSGK_COLUMN (X, R, 1) \
	MSGK_COLUMN (X, R, 2) \
	MSGK_COLUMN (X, R, 3) \
	MSGK_COLUMN (X, R, 4) \
	MSGK_COLUMN (X, R, 5) \
	MSGK_COLUMN (X, R, 6) \
	MSGK_COLUMN (X, R, 7) \
	MSGK_COLUMN_ALIGN (X, R, 0) \
	MSGK_COLUMN_ALIGN (X, R, 1) \
	MSGK_COLUMN_ALIGN (X, R, 2) \
	MSGK_COLUMN_ALIGN (X, R, 3) \
	MSGK_COLUMN_ALIGN (X, R, 4) \
	MSGK_COLUMN_ALIGN (X, R, 5) \
	MSGK_COLUMN_ALIGN (X, R, 6) \
	MSGK_COLUMN_ALIGN (X, R, 7)

// KP_hud_content: a slot of an element, its text and its number as the server holds them
#define MSGK_HUDCONTENT_FIELDS(X, R) \
	X (R, id, "KP_hud.id", KPNP_CT_U32, id, MSGK_UINT, 0, 0) \
	X (R, slot, "KP_hud.slot", KPNP_CT_U32, slot, MSGK_UINT, 0, 0) \
	X (R, source, "KP_hud.source", KPNP_CT_U32, source, MSGK_UINT, 0, 0) \
	X (R, number, "KP_hud.number", KPNP_CT_I32, number, MSGK_SINT, 0, 0) \
	X (R, text, "KP_hud.text", KPNP_CT_BYTES, text, MSGK_BYTES, KP_HUD_TEXT_MAX, 0)

// X (row, the class's number, kind, name)
#define MSGK_CLASSES(X) \
	X (input, MSGK_INPUT, KPNP_KIND_INPUT, "kp.usercmd") \
	X (player, MSGK_PLAYER, KPNP_KIND_PLAYER, "kp.player") \
	X (entity, MSGK_ENTITY, KPNP_KIND_ENTITY, "kp.entity") \
	X (sound, MSGK_SOUND, KPNP_KIND_EVENT, "kp.sound") \
	X (hudelem, MSGK_HUD_ELEMENT, KPNP_KIND_EVENT, "KP_hud_element") \
	X (hudcontent, MSGK_HUD_CONTENT, KPNP_KIND_EVENT, "KP_hud_content")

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
MSGK_HUDELEM_FIELDS (MSGK_CHECK, hudelem)
MSGK_HUDCONTENT_FIELDS (MSGK_CHECK, hudcontent)

enum {MSGK_INPUT_FIELDS (MSGK_FIELD_NUMBER, input)};
enum {MSGK_PLAYER_FIELDS (MSGK_FIELD_NUMBER, player)};
enum {MSGK_ENTITY_FIELDS (MSGK_FIELD_NUMBER, entity)};
enum {MSGK_SOUND_FIELDS (MSGK_FIELD_NUMBER, sound)};
enum {MSGK_HUDELEM_FIELDS (MSGK_FIELD_NUMBER, hudelem)};
enum {MSGK_HUDCONTENT_FIELDS (MSGK_FIELD_NUMBER, hudcontent)};

static const kpnp_field_bind msgk_input_binds[] = {MSGK_INPUT_FIELDS (MSGK_BIND, input)};
static const kpnp_field_bind msgk_player_binds[] = {MSGK_PLAYER_FIELDS (MSGK_BIND, player)};
static const kpnp_field_bind msgk_entity_binds[] = {MSGK_ENTITY_FIELDS (MSGK_BIND, entity)};
static const kpnp_field_bind msgk_sound_binds[] = {MSGK_SOUND_FIELDS (MSGK_BIND, sound)};
static const kpnp_field_bind msgk_hudelem_binds[] = {MSGK_HUDELEM_FIELDS (MSGK_BIND, hudelem)};
static const kpnp_field_bind msgk_hudcontent_binds[] = {MSGK_HUDCONTENT_FIELDS (MSGK_BIND, hudcontent)};

static const kpnp_field_desc msgk_input_descs[] = {MSGK_INPUT_FIELDS (MSGK_DESC, input)};
static const kpnp_field_desc msgk_player_descs[] = {MSGK_PLAYER_FIELDS (MSGK_DESC, player)};
static const kpnp_field_desc msgk_entity_descs[] = {MSGK_ENTITY_FIELDS (MSGK_DESC, entity)};
static const kpnp_field_desc msgk_sound_descs[] = {MSGK_SOUND_FIELDS (MSGK_DESC, sound)};
static const kpnp_field_desc msgk_hudelem_descs[] = {MSGK_HUDELEM_FIELDS (MSGK_DESC, hudelem)};
static const kpnp_field_desc msgk_hudcontent_descs[] = {MSGK_HUDCONTENT_FIELDS (MSGK_DESC, hudcontent)};

#define MSGK_CLASS_DESC(R, num, kind, name) \
	{sizeof(kpnp_class_desc), {num}, kind, 0, name, sizeof(MSGK_ROW_##R), msgk_##R##_descs, \
		MSGK_COUNT (msgk_##R##_descs)},
#define MSGK_CLASS_BIND(R, num, kind, name) \
	{sizeof(kpnp_class_bind), 0, kind, name, sizeof(MSGK_ROW_##R), msgk_##R##_binds, MSGK_COUNT (msgk_##R##_binds)},

static const kpnp_class_desc msgk_classes[] = {MSGK_CLASSES (MSGK_CLASS_DESC)};
static const kpnp_class_bind msgk_class_binds[] = {MSGK_CLASSES (MSGK_CLASS_BIND)};

_Static_assert (PM_STATE_WORDS == 64, "the player's fields list pm.state.0 to pm.state.63");
_Static_assert (MSGK_F_player_state_0 == MSGK_F_player_values_0 + PM_NUM_VALUES
	&& MSGK_F_player_state_0 == MSGK_COUNT (msgk_player_descs) - PM_STATE_WORDS,
	"the values are followed by the state words, the player's last fields");

_Static_assert (MSGK_F_player_wparts == MSGK_F_player_parts + 1 && MSGK_F_entity_wparts == MSGK_F_entity_parts + 1,
	"parts.wide follows parts in both lists");

#define	MSGK_DIRECTION_FIELDS	3		// KP_direction.y, .x and .set
#define	MSGK_SHAPE_FIELDS		13		// KP_shape.kind, .mins.x to .z, .maxs.x to .z, .a.x to .z, .b.x to .z
#define	MSGK_LAYOUT_FIELDS		1		// KP_part_layout
#define	MSGK_LIGHT_FIELDS		1		// KP_light
#define	MSGK_FRESH_FIELDS		3		// old_origin.x, .y and .z
_Static_assert (MSGK_F_entity_direction_y
	== MSGK_COUNT (msgk_entity_descs) - MSGK_DIRECTION_FIELDS - MSGK_SHAPE_FIELDS - MSGK_LAYOUT_FIELDS
		- MSGK_LIGHT_FIELDS - MSGK_FRESH_FIELDS
	&& MSGK_F_entity_direction_x == MSGK_F_entity_direction_y + 1
	&& MSGK_F_entity_direction_set == MSGK_F_entity_direction_x + 1
	&& MSGK_F_entity_shape_kind == MSGK_F_entity_direction_set + 1
	&& MSGK_F_entity_shape_mins_x == MSGK_F_entity_shape_kind + 1
	&& MSGK_F_entity_shape_mins_y == MSGK_F_entity_shape_kind + 2
	&& MSGK_F_entity_shape_mins_z == MSGK_F_entity_shape_kind + 3
	&& MSGK_F_entity_shape_maxs_x == MSGK_F_entity_shape_kind + 4
	&& MSGK_F_entity_shape_maxs_y == MSGK_F_entity_shape_kind + 5
	&& MSGK_F_entity_shape_maxs_z == MSGK_F_entity_shape_kind + 6
	&& MSGK_F_entity_shape_a_x == MSGK_F_entity_shape_kind + 7
	&& MSGK_F_entity_shape_a_y == MSGK_F_entity_shape_kind + 8
	&& MSGK_F_entity_shape_a_z == MSGK_F_entity_shape_kind + 9
	&& MSGK_F_entity_shape_b_x == MSGK_F_entity_shape_kind + 10
	&& MSGK_F_entity_shape_b_y == MSGK_F_entity_shape_kind + 11
	&& MSGK_F_entity_shape_b_z == MSGK_F_entity_shape_kind + 12
	&& MSGK_F_entity_part_layout == MSGK_F_entity_shape_b_z + 1
	&& MSGK_F_entity_light == MSGK_F_entity_part_layout + 1
	&& MSGK_F_entity_old_origin_x == MSGK_F_entity_light + 1
	&& MSGK_F_entity_old_origin_y == MSGK_F_entity_old_origin_x + 1
	&& MSGK_F_entity_old_origin_z == MSGK_F_entity_old_origin_y + 1,
	"the direction's three fields, the shape's thirteen, the layout's one, the light's one, then the old origin's "
	"three, are the entity's last");

// the entity's groups a level may declare, each whole, between the other fields and the fresh fields, in this order
static const struct
{
	int		flag;			// MSGK_DECLARE_*
	size_t	first, count;	// its fields in msgk_entity_descs
} msgk_entity_groups[] =
{
	{ MSGK_DECLARE_DIRECTION, MSGK_F_entity_direction_y, MSGK_DIRECTION_FIELDS },
	{ MSGK_DECLARE_SHAPE, MSGK_F_entity_shape_kind, MSGK_SHAPE_FIELDS },
	{ MSGK_DECLARE_LAYOUT, MSGK_F_entity_part_layout, MSGK_LAYOUT_FIELDS },
	{ MSGK_DECLARE_LIGHT, MSGK_F_entity_light, MSGK_LIGHT_FIELDS }
};

// how many fields the sound class has without its KP_sound fields, which are its last
#define	MSGK_SOUND_BASE_FIELDS	((size_t)MSGK_F_sound_start_ms)
_Static_assert (MSGK_F_sound_play_flags == MSGK_COUNT (msgk_sound_descs) - 1
	&& MSGK_F_sound_start_ms == MSGK_F_sound_play_flags - 3, "the four KP_sound fields are the sound class's last");

// the classes MSG_KpnpClasses built last, and their entity and player fields
static kpnp_class_desc msgk_declared[MSGK_COUNT (msgk_classes)];
static kpnp_field_desc msgk_entity_declared[MSGK_COUNT (msgk_entity_descs) - 1];
static kpnp_field_desc msgk_player_declared[MSGK_COUNT (msgk_player_descs) - 1];

// copies the first n fields of list to out without the one of parts and parts.wide the level does not declare (parts
// when wide, else parts.wide); parts is the index of the parts field, and parts.wide follows it. Returns how many it copied
static size_t MSGK_PartsField (kpnp_field_desc *out, const kpnp_field_desc *list, size_t n, size_t parts, qboolean wide)
{
	size_t	skip = wide ? parts : parts + 1;

	memcpy (out, list, skip * sizeof(*out));
	memcpy (out + skip, list + skip + 1, (n - skip - 1) * sizeof(*out));
	return n - 1;
}

// builds msgk_entity_declared, the entity's fields a level declares: the fields before the groups, with one of parts
// and parts.wide, then each group whose flag is in declare, then the fresh fields. Returns how many
static size_t MSGK_EntityDeclared (int declare)
{
	size_t	n, g;

	n = MSGK_PartsField (msgk_entity_declared, msgk_entity_descs, MSGK_F_entity_direction_y, MSGK_F_entity_parts,
		(declare & MSGK_DECLARE_WIDEPARTS) != 0);
	for (g = 0 ; g < MSGK_COUNT (msgk_entity_groups) ; g++)
	{
		if (!(declare & msgk_entity_groups[g].flag))
			continue;
		memcpy (&msgk_entity_declared[n], &msgk_entity_descs[msgk_entity_groups[g].first],
			msgk_entity_groups[g].count * sizeof(msgk_entity_declared[0]));
		n += msgk_entity_groups[g].count;
	}
	memcpy (&msgk_entity_declared[n], &msgk_entity_descs[MSGK_F_entity_old_origin_x],
		MSGK_FRESH_FIELDS * sizeof(msgk_entity_declared[0]));
	return n + MSGK_FRESH_FIELDS;
}

// the greatest record of an event class by 9.1's rule: 3 bytes of class number, 37 of head, 10 of "cmd", 10 for each
// field of form 0, and for a byte run its greatest length and the 2 bytes of that length (below 16384)
#define	MSGK_EVENT_RECORD_MAX(form0, run)	(3 + 37 + 10 + 10 * (form0) + ((run) ? (run) + 2 : 0))
// the bytes an EVENT of 4096 bytes, the least max_message 4.5 allows, leaves for records
#define	MSGK_EVENT_RECORD_BYTES	(4096 - 32)

_Static_assert (KP_HUD_TEXT_MAX < 16384, "the HUD text's length is a varint of two bytes");
_Static_assert (MSGK_EVENT_RECORD_MAX (MSGK_COUNT (msgk_hudelem_descs), 0) <= MSGK_EVENT_RECORD_BYTES,
	"a KP_hud_element record fits any connection's message");
_Static_assert (MSGK_EVENT_RECORD_MAX (MSGK_COUNT (msgk_hudcontent_descs) - 1, KP_HUD_TEXT_MAX)
	<= MSGK_EVENT_RECORD_BYTES,
	"a KP_hud_content record fits any connection's message");

// whether a level declares class c: the HUD's two only when declare has MSGK_DECLARE_HUD
static qboolean MSGK_ClassDeclared (const kpnp_class_desc *c, int declare)
{
	if (c->id.v == MSGK_HUD_ELEMENT || c->id.v == MSGK_HUD_CONTENT)
		return (declare & MSGK_DECLARE_HUD) != 0;
	return true;
}

const struct kpnp_class_desc *MSG_KpnpClasses (int numvalues, int numstate, int declare, size_t *count)
{
	const kpnp_field_desc	*values = &msgk_player_descs[MSGK_F_player_values_0];
	const kpnp_field_desc	*state = &msgk_player_descs[MSGK_F_player_state_0];
	size_t					n, ne, i;

	numvalues = numvalues < 0 ? 0 : numvalues > PM_NUM_VALUES ? PM_NUM_VALUES : numvalues;
	numstate = numstate < 0 ? 0 : numstate > PM_STATE_WORDS ? PM_STATE_WORDS : numstate;
	n = MSGK_PartsField (msgk_player_declared, msgk_player_descs, MSGK_F_player_values_0, MSGK_F_player_parts,
		(declare & MSGK_DECLARE_WIDEPARTS) != 0);
	memcpy (&msgk_player_declared[n], values, numvalues * sizeof(msgk_player_declared[0]));
	n += numvalues;
	memcpy (&msgk_player_declared[n], state, numstate * sizeof(msgk_player_declared[0]));
	n += numstate;

	ne = MSGK_EntityDeclared (declare);

	for (i = 0, *count = 0 ; i < MSGK_COUNT (msgk_classes) ; i++)
		if (MSGK_ClassDeclared (&msgk_classes[i], declare))
			msgk_declared[(*count)++] = msgk_classes[i];
	for (i = 0 ; i < *count ; i++)
	{
		if (msgk_declared[i].fields == msgk_player_descs)
		{
			msgk_declared[i].fields = msgk_player_declared;
			msgk_declared[i].field_count = n;
		}
		else if (msgk_declared[i].fields == msgk_entity_descs)
		{
			msgk_declared[i].fields = msgk_entity_declared;
			msgk_declared[i].field_count = ne;
		}
		else if (msgk_declared[i].fields == msgk_sound_descs && !(declare & MSGK_DECLARE_SOUND))
			msgk_declared[i].field_count = MSGK_SOUND_BASE_FIELDS;
	}
	return msgk_declared;
}

const struct kpnp_class_bind *MSG_KpnpBinds (size_t *count)
{
	*count = MSGK_COUNT (msgk_class_binds);
	return msgk_class_binds;
}

qboolean MSG_KpnpSoundAdditions (msgk_sound_t *s)
{
	qboolean	dropped = false;

	s->play_flags &= KP_SOUND_FLAGS_ALL;
	if (s->start_ms > KP_SOUND_START_MAX_MS)
	{
		s->start_ms = 0;
		dropped = true;
	}
	if (s->lowpass_hz && (s->lowpass_hz < KP_SOUND_LOWPASS_MIN || s->lowpass_hz > KP_SOUND_LOWPASS_MAX))
	{
		s->lowpass_hz = 0;
		dropped = true;
	}
	if (s->dry > KP_SOUND_DRY_MAX)
	{
		s->dry = 0;
		dropped = true;
	}
	return dropped;
}

int MSG_KpnpClassNumber (const char *name)
{
	size_t	i;

	for (i = 0; i < MSGK_COUNT (msgk_classes); i++)
		if (!strcmp (msgk_classes[i].name, name))
			return (int)msgk_classes[i].id.v;
	return 0;
}

// "name:form.encoding.param" for each field, ":exact" after an exact one and ":fresh" after a fresh one, joined by
// commas; a text longer than size ends after the last field that fits whole, with "..." when that fits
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
		n = snprintf (text + len, size - len, "%s%s:%llu.%llu.%llu%s%s", i ? "," : "", f->bind->name,
			(unsigned long long)f->form, (unsigned long long)f->enc, (unsigned long long)f->param,
			(f->flags & KPNP_FIELD_EXACT) ? ":exact" : "", (f->flags & KPNP_FIELD_FRESH) ? ":fresh" : "");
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

// the descriptions MSG_KpnpTableDescs built last: the strings' tables, then room for each game table
static kpnp_table_desc msgk_table_sized[MSGK_COUNT (msgk_table_descs) + MSGK_COUNT (msgk_game_tables)];

// appends table's description to msgk_table_sized when entries is above 0: its values at most length bytes
static void MSGK_AddGameTable (const msgk_table_t *table, int entries, int length, size_t *count)
{
	if (entries > 0)
		msgk_table_sized[(*count)++] = (kpnp_table_desc){sizeof(kpnp_table_desc), {table->table}, (uint64_t)entries,
			(uint64_t)length, table->name};
}

// the entries table t has on a level of sizes (NULL: protocol 32's): never fewer than protocol 32's
static int MSGK_TableEntries (const int sizes[RT_NUM], restable_t t)
{
	const int	classic = RT_ClassicSize (t);

	return sizes && sizes[t] > classic ? sizes[t] : classic;
}

const struct kpnp_table_desc *MSG_KpnpTableDescs (const int sizes[RT_NUM], const msgk_game_sizes_t *game,
	size_t *count)
{
	size_t	i;
	int		size;

	*count = MSGK_COUNT (msgk_table_descs);
	if (!sizes && !game)
		return msgk_table_descs;
	memcpy (msgk_table_sized, msgk_table_descs, sizeof(msgk_table_descs));
	for (i = 0 ; sizes && i < MSGK_COUNT (msgk_table_descs) ; i++)
	{
		if (!msgk_tables[i].rt)
			continue;
		// the skins have the models' entries
		size = MSGK_TableEntries (sizes, msgk_tables[i].rt == RT_MODELSKINS ? RT_MODELS : msgk_tables[i].rt);
		if (size > msgk_tables[i].count)
			msgk_table_sized[i].entries = (uint64_t)size;
	}
	if (game)
	{
		MSGK_AddGameTable (&msgk_layout_table, game->layout_entries, msgk_layout_table.length, count);
		MSGK_AddGameTable (&msgk_light_table, game->light_entries, game->light_length, count);
		MSGK_AddGameTable (&msgk_binding_table, game->binding_entries, msgk_binding_table.length, count);
	}
	return msgk_table_sized;
}

// the bytes v takes as a varint: seven bits a byte
static int64_t MSGK_VarintBytes (uint64_t v)
{
	int64_t	n = 1;

	while (v >= 0x80)
	{
		v >>= 7;
		n++;
	}
	return n;
}

// a message of type with body bytes, framed
static int64_t MSGK_Framed (uint32_t type, int64_t body)
{
	return MSGK_VarintBytes (type) + MSGK_VarintBytes ((uint64_t)body) + body;
}

int64_t MSG_KpnpTableDefBytes (const struct kpnp_table_desc *desc)
{
	const int64_t	name = (int64_t)strlen (desc->name);

	return MSGK_Framed (KPNP_MSG_TABLEDEF, MSGK_VarintBytes (desc->id.v) + MSGK_VarintBytes ((uint64_t)name) + name
		+ MSGK_VarintBytes (desc->entries) + MSGK_VarintBytes (desc->length));
}

int64_t MSG_KpnpTableSetBytes (int table, uint32_t index, int64_t length)
{
	return MSGK_Framed (KPNP_MSG_TABLESET, MSGK_VarintBytes ((uint64_t)table) + MSGK_VarintBytes (index) + length);
}

const msgk_table_t *MSG_KpnpTables (int *count)
{
	*count = MSGK_NUM_TABLES;
	return msgk_tables;
}

const msgk_table_t *MSG_KpnpTableOf (int cs, int *index)
{
	const msgk_table_t	*t;

	if (MSG_KpnpEntryOf (cs) != cs)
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

int MSG_KpnpEntryOf (int cs)
{
	return cs > CS_STATUSBAR && cs < CS_AIRACCEL ? CS_STATUSBAR : cs;
}

const msgk_table_t *MSG_KpnpTableNamed (const char *name)
{
	const msgk_table_t	*t;
	size_t				i;

	for (t = msgk_tables; t < msgk_tables + MSGK_NUM_TABLES; t++)
		if (!strcmp (t->name, name))
			return t;
	for (i = 0; i < MSGK_COUNT (msgk_game_tables); i++)
		if (!strcmp (msgk_game_tables[i]->name, name))
			return msgk_game_tables[i];
	return NULL;
}

/*
==============================================================================

THE ROWS

==============================================================================
*/

// the most bytes a part run takes: a parts.wide field's when wide, else a parts field's
static int MSGK_PartsRoom (qboolean wide)
{
	return wide ? MSGK_PARTS_WIDE_MAX : MSGK_PARTS_MAX;
}

// writes a part run into data and returns its length, 0 for no count and no part: the count when there is one (an
// entity's; protocol 32 sends none for the player), then the parts as MSG_WriteModelParts writes them against empty
// ones. wide writes the run of a parts.wide field, with the model indexes as varints.
static uint32_t MSGK_WriteParts (byte *data, qboolean wide, const int *count, const model_part_t *parts)
{
	static const model_part_t	empty[MAX_MODEL_PARTS];
	sizebuf_t	sb;
	int			head;

	SZ_Init (&sb, data, MSGK_PartsRoom (wide));
	if (count)
		MSG_WriteByte (&sb, *count);
	head = sb.cursize;
	MSG_WriteModelParts (&sb, empty, parts, wide);
	if (sb.cursize == head + 1 && !(count && *count))	// the part mask alone, and it is 0
		return 0;
	return (uint32_t)sb.cursize;
}

// reads what MSGK_WriteParts writes. The part count may be any byte: the client never reads more than MAX_MODEL_PARTS
// parts
static qboolean MSGK_ReadParts (uint32_t len, const byte *data, qboolean wide, int *count, model_part_t *parts)
{
	sizebuf_t	sb;

	memset (parts, 0, sizeof(model_part_t) * MAX_MODEL_PARTS);
	if (count)
		*count = 0;
	if (!len)
		return true;
	if (len > (uint32_t)MSGK_PartsRoom (wide))
		return false;
	SZ_Init (&sb, (byte *)data, MSGK_PartsRoom (wide));	// read, never written
	sb.cursize = (int)len;
	if (count)
		*count = MSG_ReadByte (&sb);
	MSG_ReadModelParts (&sb, parts, wide);
	return sb.readcount == sb.cursize;
}

// fills a row's two part runs: the one the level declares (parts.wide when wide) gets the parts, the other is left empty
static void MSGK_StageParts (msgk_parts_t *run, msgk_wparts_t *wrun, qboolean wide, const int *count,
	const model_part_t *parts)
{
	if (wide)
	{
		run->len = 0;
		wrun->len = MSGK_WriteParts (wrun->data, true, count, parts);
	}
	else
	{
		wrun->len = 0;
		run->len = MSGK_WriteParts (run->data, false, count, parts);
	}
}

// whether index names an entry of a table of size entries: 0 (none) always does
static qboolean MSGK_IndexHeld (int index, int size)
{
	return index == 0 || (index > 0 && index < size);
}

// index when it names an entry of a table of size entries, else 0 (none) with *changed set
static int MSGK_IndexOrNone (int index, int size, qboolean *changed)
{
	if (MSGK_IndexHeld (index, size))
		return index;
	*changed = true;
	return 0;
}

// parts as a level whose model table has models entries stages them. On a wide level a part whose model is
// outside the table is given none (in copy, with *changed set); a narrow level's parts go as they are, since
// protocol 32's byte always names an entry
static const model_part_t *MSGK_PartsOrNone (const model_part_t *parts, int models, model_part_t *copy, qboolean *changed)
{
	int		i;

	if (models <= MAX_MODELS)
		return parts;
	memcpy (copy, parts, sizeof(model_part_t) * MAX_MODEL_PARTS);
	for (i = 0; i < MAX_MODEL_PARTS; i++)
		copy[i].modelindex = MSGK_IndexOrNone (copy[i].modelindex, models, changed);
	return copy;
}

qboolean MSG_KpnpPartsHeld (const model_part_t *parts, int models)
{
	int		i;

	for (i = 0; i < MAX_MODEL_PARTS; i++)
		if (!MSGK_IndexHeld (parts[i].modelindex, models))
			return false;
	return true;
}

// reads whichever run is not empty; a row that holds both is refused
static qboolean MSGK_UnstageParts (const msgk_parts_t *run, const msgk_wparts_t *wrun, int *count, model_part_t *parts)
{
	if (run->len && wrun->len)
		return false;
	if (wrun->len)
		return MSGK_ReadParts (wrun->len, wrun->data, true, count, parts);
	return MSGK_ReadParts (run->len, run->data, false, count, parts);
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

static const cmentshape_t	msgk_no_shape = { .kind = CM_ENTSHAPE_NONE };	// an entity row's shape when it has none

static void MSGK_SetShapeRow (msgk_entity_t *row, const cmentshape_t *shape)
{
	row->shape_kind = (byte)shape->kind;
	VectorCopy (shape->mins, row->shape_mins);
	VectorCopy (shape->maxs, row->shape_maxs);
	VectorCopy (shape->a, row->shape_a);
	VectorCopy (shape->b, row->shape_b);
}

qboolean MSG_KpnpEntityRow (msgk_entity_t *row, const entity_state_t *s, const int sizes[RT_NUM])
{
	const int		models = MSGK_TableEntries (sizes, RT_MODELS), sounds = MSGK_TableEntries (sizes, RT_SOUNDS);
	model_part_t	held[MAX_MODEL_PARTS];
	qboolean		changed = false;

	row->s = *s;
	row->s.modelindex = MSGK_IndexOrNone (s->modelindex, models, &changed);
	row->s.sound = MSGK_IndexOrNone (s->sound, sounds, &changed);
	MSGK_StageParts (&row->parts, &row->wparts, models > MAX_MODELS, &s->num_parts,
		MSGK_PartsOrNone (s->model_parts, models, held, &changed));
	MSGK_WriteLighting (&row->lighting, &s->model_lighting);
	row->direction[0] = row->direction[1] = 0;
	row->direction_set = 0;
	MSGK_SetShapeRow (row, &msgk_no_shape);
	row->part_layout = 0;
	row->light = 0;
	return changed;
}

qboolean MSG_KpnpEntityAfresh (const entity_state_t *before, const entity_state_t *now)
{
	if (!(now->renderfx & RF_BEAM))
		return false;
	if (!before || !(before->renderfx & RF_BEAM))
		return true;
	return before->old_origin[0] != now->old_origin[0] || before->old_origin[1] != now->old_origin[1]
		|| before->old_origin[2] != now->old_origin[2];
}

void MSG_KpnpDirectionRow (msgk_entity_t *row, qboolean set, const float angles[2])
{
	row->direction[0] = angles[0];
	row->direction[1] = angles[1];
	row->direction_set = set ? 1 : 0;
}

// a conforming server sends 0 to 360; one that declares the angles as reals can send any 32 bits
qboolean MSG_KpnpRowDirection (const msgk_entity_t *row, float angles[2])
{
	int		i;

	angles[0] = angles[1] = 0;
	if (!(row->direction_set & 1))
		return false;
	for (i = 0; i < 2; i++)
		if (!isfinite (row->direction[i]) || row->direction[i] < -360 || row->direction[i] > 360)
			return false;
	for (i = 0; i < 2; i++)
	{
		angles[i] = row->direction[i];
		if (angles[i] >= 180)
			angles[i] -= 360;
		else if (angles[i] < -180)
			angles[i] += 360;
	}
	return true;
}

void MSG_KpnpShapeRow (msgk_entity_t *row, const cmentshape_t *shape)
{
	MSGK_SetShapeRow (row, shape);
}

// whether the three lengths of p and the three of q are each finite and within CM_ENTSHAPE_MAX of 0
static qboolean MSGK_ShapeLengths (const float *p, const float *q)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (!isfinite (p[i]) || !isfinite (q[i]) || fabsf (p[i]) > CM_ENTSHAPE_MAX || fabsf (q[i]) > CM_ENTSHAPE_MAX)
			return false;
	return true;
}

// whether a capsule row's ends are finite, within CM_ENTSHAPE_MAX of 0 and 1/8 or more apart along an axis, and its
// box lies the same distance, 1/8 or more, beyond them on all six sides
static qboolean MSGK_CapsuleMargins (const msgk_entity_t *row)
{
	const float	*a = row->shape_a, *b = row->shape_b;
	float		radius;
	qboolean	apart = false;
	int			i;

	if (!MSGK_ShapeLengths (a, b))
		return false;
	radius = fminf (a[0], b[0]) - row->shape_mins[0];
	if (!(radius >= CM_ENTSHAPE_STEP))
		return false;
	for (i = 0; i < 3; i++)
	{
		if (fminf (a[i], b[i]) - row->shape_mins[i] != radius || row->shape_maxs[i] - fmaxf (a[i], b[i]) != radius)
			return false;
		apart = apart || fabsf (a[i] - b[i]) >= CM_ENTSHAPE_STEP;
	}
	return apart;
}

// whether the row's mins and maxs are valid bounds: finite, within CM_ENTSHAPE_MAX of 0, each max 1/8 or more above
// its min, and for a ball three equal sides
static qboolean MSGK_ShapeBounds (const msgk_entity_t *row)
{
	float	size[3];
	int		i;

	if (!MSGK_ShapeLengths (row->shape_mins, row->shape_maxs))
		return false;
	for (i = 0; i < 3; i++)
	{
		size[i] = row->shape_maxs[i] - row->shape_mins[i];
		if (size[i] < CM_ENTSHAPE_STEP)
			return false;
	}
	return row->shape_kind != CM_ENTSHAPE_BALL || (size[1] == size[0] && size[2] == size[0]);
}

// a conforming server sends lengths in eighths within the bound; one that declares them as reals can send any 32 bits
qboolean MSG_KpnpRowShape (const msgk_entity_t *row, cmentshape_t *shape)
{
	const int	kind = row->shape_kind;

	*shape = msgk_no_shape;
	if (kind < CM_ENTSHAPE_BOX || kind > CM_ENTSHAPE_CAPSULE || !MSGK_ShapeBounds (row))
		return false;
	if (kind == CM_ENTSHAPE_CAPSULE)
	{
		if (!MSGK_CapsuleMargins (row))
			return false;
		VectorCopy (row->shape_a, shape->a);
		VectorCopy (row->shape_b, shape->b);
	}
	shape->kind = kind;
	VectorCopy (row->shape_mins, shape->mins);
	VectorCopy (row->shape_maxs, shape->maxs);
	return true;
}

qboolean MSG_KpnpRowEntity (const msgk_entity_t *row, entity_state_t *s, unsigned *lightbits)
{
	*s = row->s;
	MSGK_SignedAngles (s->angles);
	return MSGK_UnstageParts (&row->parts, &row->wparts, &s->num_parts, s->model_parts) && MSGK_ReadLighting (&row->lighting, lightbits);
}

qboolean MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw, const int sizes[RT_NUM])
{
	const int		models = MSGK_TableEntries (sizes, RT_MODELS);
	model_part_t	held[MAX_MODEL_PARTS];
	qboolean		changed = false;

	row->ps = *ps;
	row->ps.gunindex = MSGK_IndexOrNone (ps->gunindex, models, &changed);
	row->pmw = *pmw;
	MSGK_StageParts (&row->parts, &row->wparts, models > MAX_MODELS, NULL,
		MSGK_PartsOrNone (ps->model_parts, models, held, &changed));
	return changed;
}

qboolean MSG_KpnpRowPlayer (const msgk_player_t *row, player_state_t *ps, pmwide_t *pmw)
{
	int		i;

	*ps = row->ps;
	*pmw = row->pmw;
	for (i = 0; i < 3; i++)
	{
		ps->pmove.origin[i] = (short)pmw->origin[i];
		ps->pmove.velocity[i] = (short)pmw->velocity[i];
	}
	MSGK_SignedAngles (ps->viewangles);
	return MSGK_UnstageParts (&row->parts, &row->wparts, NULL, ps->model_parts);
}

void MSG_KpnpHudElementRow (msgk_hudelem_t *row, int32_t id, const kp_hud_element_t *e)
{
	memset (row, 0, sizeof(*row));
	row->id = (uint32_t)id;
	row->kind = (uint8_t)e->kind;
	row->anchor = (uint8_t)e->anchor;
	row->align = (uint8_t)e->align;
	row->x = e->x;
	row->y = e->y;
	row->width = (uint32_t)e->width;
	row->height = (uint32_t)e->height;
	row->depth = (uint32_t)e->depth;
	row->text_scale = (uint32_t)e->text_scale;
	row->flags = e->flags;
	row->colour = e->colour;
	row->picture = (uint32_t)e->picture;
	memcpy (row->column_x, e->column_x, sizeof(row->column_x));
	memcpy (row->column_align, e->column_align, sizeof(row->column_align));
}

// copies an unsigned field to the engine's signed one; false when it is past INT32_MAX
static qboolean MSGK_Signed (uint32_t field, int32_t *out)
{
	if (field > INT32_MAX)
		return false;
	*out = (int32_t)field;
	return true;
}

qboolean MSG_KpnpRowHudElement (const msgk_hudelem_t *row, int32_t *id, kp_hud_element_t *e)
{
	memset (e, 0, sizeof(*e));
	e->size = (int32_t)sizeof(*e);
	e->kind = row->kind;
	e->anchor = row->anchor;
	e->align = row->align;
	e->x = row->x;
	e->y = row->y;
	e->flags = row->flags;
	e->colour = row->colour;
	memcpy (e->column_x, row->column_x, sizeof(e->column_x));
	memcpy (e->column_align, row->column_align, sizeof(e->column_align));
	return MSGK_Signed (row->id, id) && MSGK_Signed (row->width, &e->width) && MSGK_Signed (row->height, &e->height)
		&& MSGK_Signed (row->depth, &e->depth) && MSGK_Signed (row->text_scale, &e->text_scale)
		&& MSGK_Signed (row->picture, &e->picture);
}

void MSG_KpnpHudContentRow (msgk_hudcontent_t *row, int32_t id, int slot, const hudslot_t *s)
{
	row->id = (uint32_t)id;
	row->slot = (uint32_t)slot;
	row->source = (uint32_t)s->source;
	row->number = s->number;
	row->text.len = s->len;
	if (s->len)
		memcpy (row->text.data, s->text, s->len);
}

qboolean MSG_KpnpRowHudContent (const msgk_hudcontent_t *row, int32_t *id, int *slot, int *source, int32_t *number,
	const char **text, uint32_t *len)
{
	int32_t		n, s;

	if (!MSGK_Signed (row->id, id) || !MSGK_Signed (row->slot, &n) || !MSGK_Signed (row->source, &s)
		|| row->text.len > KP_HUD_TEXT_MAX)
		return false;
	*slot = n;
	*source = s;
	*number = row->number;
	*text = (const char *)row->text.data;
	*len = row->text.len;
	return true;
}

/*
==============================================================================

GAMEDATA

==============================================================================
*/

// the MI_* kinds and libkpnp's are both 9.3's numbers, 1 to 8 in the same order (each pinned to the numbers: comparing
// the two enums with each other draws a warning from MSVC)
_Static_assert (MI_BYTE == 1 && MI_SHORT == 2 && MI_LONG == 3 && MI_FLOAT == 4 && MI_STRING == 5 && MI_POS == 6
	&& MI_DIR == 7 && MI_ANGLE == 8, "MI_* are 9.3's item kinds");
_Static_assert (KPNP_GD_BYTE == 1 && KPNP_GD_SHORT == 2 && KPNP_GD_LONG == 3 && KPNP_GD_FLOAT == 4
	&& KPNP_GD_STRING == 5 && KPNP_GD_POSITION == 6 && KPNP_GD_DIRECTION == 7 && KPNP_GD_ANGLE == 8,
	"KPNP_GD_* are 9.3's item kinds");

// a logged write call as libkpnp's item; false for a position with a coordinate
// outside the 32-bit range, which a server must not send
static qboolean MSGK_ItemOut (const msgitem_t *in, kpnp_gamedata_item *g)
{
	int		i;

	memset (g, 0, sizeof(*g));
	g->size = sizeof(*g);
	g->kind = (uint32_t)in->kind;
	switch (in->kind)
	{
	case MI_FLOAT:
		g->f32 = in->u.f32;
		break;
	case MI_STRING:
		g->text.p = (const uint8_t *)in->u.str.text;
		g->text.n = (size_t)in->u.str.len;
		break;
	case MI_POS:
		for (i = 0; i < 3; i++)
		{
			if (in->u.pos[i] < INT32_MIN || in->u.pos[i] > INT32_MAX)
				return false;
			g->pos[i] = in->u.pos[i];
		}
		break;
	default:
		g->num = in->u.num;
		break;
	}
	return true;
}

int MSG_KpnpGameData (const msglog_t *log, byte *out, int size)
{
	kpnp_gamedata_item	g;
	kpnp_mspan			rest;
	size_t				used, len;
	int					i;

	if (log->unusable || size < 0)
		return -1;
	len = 0;
	for (i = 0; i < log->count; i++)
	{
		rest.p = out + len;
		rest.n = (size_t)size - len;
		if (!MSGK_ItemOut (&log->item[i], &g) || kpnp_gamedata_write (&g, rest, &used) != KPNP_OK)
			return -1;
		len += used;
	}
	return (int)len;
}

// libkpnp's item as the engine's; a string's bytes stay in the body
static void MSGK_ItemIn (const kpnp_gamedata_item *g, msgitem_t *out)
{
	out->kind = (int)g->kind;
	if (g->kind == KPNP_GD_FLOAT)
		out->u.f32 = g->f32;
	else if (g->kind == KPNP_GD_STRING)
	{
		out->u.str.text = (const char *)g->text.p;
		out->u.str.len = (int)g->text.n;		// within the body, whose length is an int
	}
	else if (g->kind == KPNP_GD_POSITION)
		memcpy (out->u.pos, g->pos, sizeof(out->u.pos));
	else
		out->u.num = g->num;
}

qboolean MSG_KpnpGameDataItem (sizebuf_t *msg, msgitem_t *out)
{
	kpnp_gamedata_item	g;
	kpnp_span			in;
	kpnp_result			r = KPNP_E_SHORT;
	size_t				used;

	memset (&g, 0, sizeof(g));
	g.size = sizeof(g);
	if (msg->readcount >= 0 && msg->readcount < msg->cursize)
	{
		in.p = msg->data + msg->readcount;
		in.n = (size_t)(msg->cursize - msg->readcount);
		r = kpnp_gamedata_read (in, &g, &used);
	}
	if (r != KPNP_OK)
		return false;
	MSGK_ItemIn (&g, out);
	msg->readcount += (int)used;
	return true;
}
