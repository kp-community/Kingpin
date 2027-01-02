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
 * kpnptables.c: in a build with libkpnp, the server's tables as the host declares them. kphost is linked with
 * --wrap=MSG_KpnpTableDescs, so the server's call comes here: with the setting host_kpnp_widen "NAME ENTRIES" the
 * server declares the table NAME with ENTRIES entries from its next level on, more than the engine's client holds
 * (the scene kpnp_table_bound), or more than any client can state, which the library refuses to declare (the scene
 * kpnp_local_refused); without it, the engine's own tables. It is linked with --wrap=CM_NumAreas too: with
 * the setting host_areas N the loaded map is said to have N areas, so the client sizes its area bits for fewer areas
 * than the server writes, as a client whose map has fewer areas than the server's would (the scene kpnp_vis_long).
 * With --wrap=MSG_KpnpPlayerRow, the setting host_kpnp_far N adds N eighths to the x of the player's position the
 * server writes, beyond the 16 bits of a classic level (the scene kpnp_wide_classic_range); with
 * --wrap=kpnp_server_level_begin, the setting host_kpnp_movement NAME gives the server's levels that movement with no
 * identity, one the client does not know (the scene kpnp_wide_none). With --wrap=MSG_KpnpClasses, the setting
 * host_kpnp_nostate (non-zero) makes the server declare none of the player's movement state words, which its movement
 * module still keeps and sends nothing of (the scene kpnp_vehicle_withheld). With --wrap=kpnp_server_tick, the setting
 * host_kpnp_late "NAME ENTRIES" makes the server declare a further table of that name with that many entries, once, after
 * the tick that follows the setting, which reaches a client after READY (the scene kpnp_tables_late), and the setting
 * host_kpnp_nomarks (non-zero) gives the library each tick without the rows the server marked afresh, as a server that
 * marks none would (the scene kpnp_beam_retaken_nomarks). With --wrap=kpnp_server_snapshot_due, the setting
 * host_kpnp_every N makes a snapshot due for the client only in a server frame whose number N divides, as for a client
 * whose interval or rate leaves frames without one (the scenes kpnp_beam_retaken and kpnp_beam_retaken_nomarks). With
 * --wrap=MSG_KpnpEntityRow, the setting host_kpnp_part "N [M]" makes the server declare parts.wide from its next level
 * on and give part 0 of every entity row the model index N, which no honest server sends past its table (the scenes
 * kpnp_part_past_table and kpnp_part_int_max); M, when given, stands in for the players' model 255, which a level that
 * declares fewer than 256 models has no entry for (the scene kpnp_part_past_declared). With --wrap=MSG_KpnpDirectionRow, the server's staging of an entity's
 * direction comes here, and is passed on as it is; with the setting host_kpnp_dirreal (non-zero) a level declared after
 * it declares KP_direction.y and .x as reals, as a server may, and each snapshot of that level stages 1e30, 400 and
 * -400 in turn for every entity, with the direction set: values no angle holds, which the client reads as no direction
 * (the scene kpnp_direction_hostile). They are finite, as the library's server refuses NaN and infinities.
 * With --wrap=MSG_KpnpShapeRow, the server's staging of an entity's shape comes here, and is passed on as it is; with
 * the setting host_kpnp_shapereal 1 a level declared after it declares the shape's twelve lengths as reals, and each
 * snapshot of that level stages one of seven shapes in turn in place of the entity's own: a box of 1e30, a box of 5000,
 * a ball whose cube has unequal sides, a box with no thickness on one axis, kind 9, a capsule whose margins differ and
 * a capsule whose ends lie closer than 1/8, none of which the client takes as a shape (the scene kpnp_shape_hostile).
 * With host_kpnp_shapereal 2 the level declares the kind as a real, read from the row's alpha (a float KPNP does not
 * send), and each snapshot stages 300 in it while the setting is 2, a value no byte holds (the scene
 * kpnp_shape_hostile_kind); once the setting is changed it stages the entity's own kind.
 * With --wrap=PL_LayoutText, the server's text of each part layout comes here, and is passed on as it is; with the
 * setting host_kpnp_layout (non-zero) a layout whose first group's fixed frame is 1 to 8 is sent as a text no client may
 * take, the kind of fault the frame names: 1 upper case digits, 2 a length of 127 bytes, 3 a factor that is not a number,
 * 4 two groups that hold one part, 5 turn 2, 6 frame rule 2, 7 a factor of 17, 8 a minimum above its maximum (the scene
 * kpnp_part_layout_hostile); any other layout keeps its text. With --wrap=SV_KpnpUnit, the setting host_kpnp_sound
 * "START LOWPASS DRY FLAGS" gives every sound event those KP_sound values, out of range as no honest server sends them
 * (the scene kpnp_sound_bounds). With --wrap=kpnp_server_table_set, the setting host_kpnp_light (non-zero) sends light
 * number 2's entry of KP_lights with its first letter in upper case, which no client takes (the scene
 * kpnp_entity_light_refused); every other value is set as it is.
 */
#include <ctype.h>
#include <limits.h>
#include "../../qcommon/qcommon.h"
#include "kpnp/kpnp.h"
#include "../../qcommon/msg_kpnp.h"
#include "../../server/server.h"

const kpnp_table_desc *__real_MSG_KpnpTableDescs (const int sizes[RT_NUM], const msgk_game_sizes_t *extra,
	size_t *count);
const kpnp_table_desc *__wrap_MSG_KpnpTableDescs (const int sizes[RT_NUM], const msgk_game_sizes_t *extra,
	size_t *count);

const kpnp_table_desc *__wrap_MSG_KpnpTableDescs (const int sizes[RT_NUM], const msgk_game_sizes_t *extra,
	size_t *count)
{
	static kpnp_table_desc	wide[32];
	const kpnp_table_desc	*descs = __real_MSG_KpnpTableDescs (sizes, extra, count);
	char					name[64];
	unsigned long long		entries;
	size_t					i;

	if (sscanf (Cvar_VariableString ("host_kpnp_widen"), "%63s %llu", name, &entries) != 2
		|| *count > sizeof(wide) / sizeof(wide[0]))
		return descs;
	memcpy (wide, descs, *count * sizeof(*descs));
	for (i = 0; i < *count; i++)
		if (!strcmp (wide[i].name, name))
			wide[i].entries = entries;
	return wide;
}

int __real_CM_NumAreas (void);
int __wrap_CM_NumAreas (void);

// the server sizes its frames' area bits from the count when it spawns a level, so the setting must not be on across a
// level's start: only a count below the map's, set after the start, is safe (the server's check of the sizes passes,
// and it still writes the map's own length)
int __wrap_CM_NumAreas (void)
{
	int		areas = (int)Cvar_VariableValue ("host_areas");

	return areas > 0 ? areas : __real_CM_NumAreas ();
}

qboolean __real_MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw,
	const int sizes[RT_NUM]);
qboolean __wrap_MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw,
	const int sizes[RT_NUM]);

qboolean __wrap_MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw,
	const int sizes[RT_NUM])
{
	pmwide_t	far = *pmw;

	far.origin[0] += (int)Cvar_VariableValue ("host_kpnp_far");
	return __real_MSG_KpnpPlayerRow (row, ps, &far, sizes);
}

const struct kpnp_class_desc *__real_MSG_KpnpClasses (int numvalues, int numstate, int declare, size_t *count);
const struct kpnp_class_desc *__wrap_MSG_KpnpClasses (int numvalues, int numstate, int declare, size_t *count);

// the classes with the entity class's KP_direction.y and .x declared as reals (form 1, encoding 0) in place of angles
static const struct kpnp_class_desc *DirectionReals (const struct kpnp_class_desc *classes, size_t count)
{
	static kpnp_class_desc	copy[8];
	static kpnp_field_desc	fields[64];
	size_t					i, j;

	if (count > sizeof(copy) / sizeof(copy[0]))
		return classes;
	memcpy (copy, classes, count * sizeof(*classes));
	for (i = 0; i < count; i++)
	{
		if (strcmp (copy[i].name, "kp.entity") || copy[i].field_count > sizeof(fields) / sizeof(fields[0]))
			continue;
		memcpy (fields, copy[i].fields, copy[i].field_count * sizeof(*fields));
		for (j = 0; j < copy[i].field_count; j++)
			if (!strcmp (fields[j].bind->name, "KP_direction.y") || !strcmp (fields[j].bind->name, "KP_direction.x"))
			{
				fields[j].form = 1;
				fields[j].enc = 0;
				fields[j].param = 0;
			}
		copy[i].fields = fields;
	}
	return copy;
}

static qboolean	dir_real;		// the level's classes were declared with the direction as reals
static int		shape_real;		// host_kpnp_shapereal when the level's classes were declared

// KP_shape.kind read from the row's alpha, a float KPNP does not send, in place of its byte (no entity of that scene
// has an alpha)
static const kpnp_field_bind	kind_real = {sizeof(kpnp_field_bind), KPNP_CT_F32, 0, "KP_shape.kind",
	offsetof (msgk_entity_t, s.alpha), 1, sizeof(float), 0, 0};

// the classes with the entity class's shape declared as reals (form 1, encoding 0): the twelve lengths, and with kind
// the kind too, from the float of kind_real
static const struct kpnp_class_desc *ShapeReals (const struct kpnp_class_desc *classes, size_t count, qboolean kind)
{
	static kpnp_class_desc	copy[8];
	static kpnp_field_desc	fields[64];
	size_t					i, j;

	if (count > sizeof(copy) / sizeof(copy[0]))
		return classes;
	memcpy (copy, classes, count * sizeof(*classes));
	for (i = 0; i < count; i++)
	{
		if (strcmp (copy[i].name, "kp.entity") || copy[i].field_count > sizeof(fields) / sizeof(fields[0]))
			continue;
		memcpy (fields, copy[i].fields, copy[i].field_count * sizeof(*fields));
		for (j = 0; j < copy[i].field_count; j++)
		{
			const char	*name = fields[j].bind->name;

			if (!strcmp (name, "KP_shape.kind") ? !kind : strncmp (name, "KP_shape.", 9))
				continue;
			fields[j].form = 1;
			fields[j].enc = 0;
			fields[j].param = 0;
			if (kind && !strcmp (name, "KP_shape.kind"))
				fields[j].bind = &kind_real;
		}
		copy[i].fields = fields;
	}
	return copy;
}

const struct kpnp_class_desc *__wrap_MSG_KpnpClasses (int numvalues, int numstate, int declare, size_t *count)
{
	const struct kpnp_class_desc	*classes = __real_MSG_KpnpClasses (numvalues,
		Cvar_VariableValue ("host_kpnp_nostate") ? 0 : numstate,
		declare | (Cvar_VariableString ("host_kpnp_part")[0] ? MSGK_DECLARE_WIDEPARTS : 0), count);

	dir_real = Cvar_VariableValue ("host_kpnp_dirreal") != 0;
	shape_real = (int)Cvar_VariableValue ("host_kpnp_shapereal");
	if (dir_real)
		classes = DirectionReals (classes, *count);
	if (shape_real == 1 || shape_real == 2)
		classes = ShapeReals (classes, *count, shape_real == 2);
	return classes;
}

qboolean __real_MSG_KpnpEntityRow (msgk_entity_t *row, const entity_state_t *s, const int sizes[RT_NUM]);
qboolean __wrap_MSG_KpnpEntityRow (msgk_entity_t *row, const entity_state_t *s, const int sizes[RT_NUM]);

// with host_kpnp_part, the row is staged as on a wide level whose model table holds every index, and its parts.wide
// run is written here with part 0's model index as it is, so that any index reaches the client, INT_MAX too; a
// player's model 255 is staged as the setting's second number when it has one
qboolean __wrap_MSG_KpnpEntityRow (msgk_entity_t *row, const entity_state_t *s, const int sizes[RT_NUM])
{
	static const model_part_t	empty[MAX_MODEL_PARTS];
	const char		*part = Cvar_VariableString ("host_kpnp_part");
	entity_state_t	shown = *s;
	int				every[RT_NUM] = { [RT_MODELS] = INT_MAX, [RT_SOUNDS] = INT_MAX, [RT_IMAGES] = INT_MAX,
		[RT_MODELSKINS] = INT_MAX };
	int				index = 0, player = 0;
	qboolean		changed;
	sizebuf_t		sb;

	if (!part[0])
		return __real_MSG_KpnpEntityRow (row, s, sizes);
	sscanf (part, "%d %d", &index, &player);
	if (player && shown.modelindex == 255)
		shown.modelindex = player;
	changed = __real_MSG_KpnpEntityRow (row, &shown, every);
	shown.model_parts[0].modelindex = index;
	SZ_Init (&sb, row->wparts.data, sizeof(row->wparts.data));
	MSG_WriteByte (&sb, shown.num_parts);
	MSG_WriteModelParts (&sb, empty, shown.model_parts, true);
	row->wparts.len = (uint32_t)sb.cursize;
	return changed;
}

void __real_MSG_KpnpDirectionRow (msgk_entity_t *row, qboolean set, const float angles[2]);
void __wrap_MSG_KpnpDirectionRow (msgk_entity_t *row, qboolean set, const float angles[2]);

void __wrap_MSG_KpnpDirectionRow (msgk_entity_t *row, qboolean set, const float angles[2])
{
	static const float	hostile[3] = { 1e30f, 400, -400 };
	float				bad[2];

	if (!dir_real)
	{
		__real_MSG_KpnpDirectionRow (row, set, angles);
		return;
	}
	bad[0] = bad[1] = hostile[sv.framenum % 3];
	__real_MSG_KpnpDirectionRow (row, true, bad);
}

void __real_MSG_KpnpShapeRow (msgk_entity_t *row, const cmentshape_t *shape);
void __wrap_MSG_KpnpShapeRow (msgk_entity_t *row, const cmentshape_t *shape);

void __wrap_MSG_KpnpShapeRow (msgk_entity_t *row, const cmentshape_t *shape)
{
	static const cmentshape_t	hostile[] =
	{
		{ 1, { -1e30f, -1e30f, -1e30f }, { 1e30f, 1e30f, 1e30f } },	// past the bound
		{ 1, { -5000, -5000, -5000 }, { 5000, 5000, 5000 } },		// past the bound
		{ 2, { -10, -10, -10 }, { 10, 10, 20 } },					// a ball whose cube has unequal sides
		{ 1, { -8, -8, -8 }, { 8, 8, -8 } },						// no thickness in z
		{ 9, { -8, -8, -8 }, { 8, 8, 8 } },							// a kind no shape has
		// a capsule whose margins differ: 4 along x, 8 along y and z
		{ 3, { -8, -8, -8 }, { 8, 8, 8 }, { -4, 0, 0 }, { 4, 0, 0 } },
		// a capsule whose ends lie 1/16 apart on every axis, its margins all 8
		{ 3, { -8, -8, -8 }, { 8.0625f, 8.0625f, 8.0625f }, { 0, 0, 0 }, { 0.0625f, 0.0625f, 0.0625f } }
	};
	const int	setting = (int)Cvar_VariableValue ("host_kpnp_shapereal");
	int			turn = sv.framenum % (int)(sizeof(hostile) / sizeof(hostile[0]));

	if (shape_real == 1 && setting == 1)
	{
		__real_MSG_KpnpShapeRow (row, &hostile[turn]);
		return;
	}
	__real_MSG_KpnpShapeRow (row, shape);
	if (shape_real == 2)
		row->s.alpha = setting == 2 ? 300 : (float)shape->kind;
}

kpnp_result __real_kpnp_server_level_begin (kpnp_server *s, const kpnp_level_desc *d);
kpnp_result __wrap_kpnp_server_level_begin (kpnp_server *s, const kpnp_level_desc *d);

kpnp_result __wrap_kpnp_server_level_begin (kpnp_server *s, const kpnp_level_desc *d)
{
	const char		*movement = Cvar_VariableString ("host_kpnp_movement");
	kpnp_level_desc	other = *d;

	if (!movement[0])
		return __real_kpnp_server_level_begin (s, d);
	other.movement = movement;
	other.move_id = kpnp_span_of (NULL, 0);
	return __real_kpnp_server_level_begin (s, &other);
}

kpnp_result __real_kpnp_server_tick (kpnp_server *s, kpnp_tick t, const kpnp_rows *world);
kpnp_result __wrap_kpnp_server_tick (kpnp_server *s, kpnp_tick t, const kpnp_rows *world);

// the table's number: one the engine's own tables do not have
#define	LATE_TABLE_ID	90

kpnp_result __wrap_kpnp_server_tick (kpnp_server *s, kpnp_tick t, const kpnp_rows *world)
{
	kpnp_rows			rows = *world;
	kpnp_result			r;
	kpnp_table_desc		desc;
	char				name[64];
	unsigned long long	entries;

	if (Cvar_VariableValue ("host_kpnp_nomarks"))
		rows.afresh = NULL;
	r = __real_kpnp_server_tick (s, t, &rows);

	if (sscanf (Cvar_VariableString ("host_kpnp_late"), "%63s %llu", name, &entries) != 2)
		return r;
	Cvar_Set ("host_kpnp_late", "");
	memset (&desc, 0, sizeof(desc));
	desc.size = sizeof(desc);
	desc.id = kpnp_table_id_of (LATE_TABLE_ID);
	desc.entries = entries;
	desc.length = MAX_QPATH - 1;
	desc.name = name;
	if (kpnp_server_tables (s, &desc, 1) != KPNP_OK)
		Com_Printf ("host_kpnp_late: the library refused the table\n");
	return r;
}

kpnp_result __real_kpnp_server_snapshot_due (const kpnp_server *s, kpnp_conn_id c, bool *due);
kpnp_result __wrap_kpnp_server_snapshot_due (const kpnp_server *s, kpnp_conn_id c, bool *due);

kpnp_result __wrap_kpnp_server_snapshot_due (const kpnp_server *s, kpnp_conn_id c, bool *due)
{
	const int	every = (int)Cvar_VariableValue ("host_kpnp_every");
	kpnp_result	r = __real_kpnp_server_snapshot_due (s, c, due);

	if (r == KPNP_OK && every > 1 && sv.framenum % every)
		*due = false;
	return r;
}

int __real_PL_LayoutText (const partgroup_t *groups, int count, char *text, size_t size);
int __wrap_PL_LayoutText (const partgroup_t *groups, int count, char *text, size_t size);

// a group's text as PL_LayoutText writes it, eight digits a word: LT_WORD is word n's offset, the five names after it
// are word numbers
#define	LT_WORD(n)			((n) * 8)
#define	LT_TURN				1
#define	LT_YAW_FACTOR		2
#define	LT_YAW_MIN			4
#define	LT_YAW_MAX			5
#define	LT_FRAME_RULE		14
#define	LT_HOSTILE_KINDS	8		// the faults host_kpnp_layout makes, one for each fixed frame from 1

// word n of the text becomes the eight digits of value
static void LayoutWord (char *text, int n, const char *value)
{
	memcpy (text + LT_WORD (n), value, 8);
}

// makes the layout text (length bytes, in a buffer of size bytes) faulty in the way kind names; returns its new length
static int LayoutHostile (char *text, int length, size_t size, int kind)
{
	int		i;

	switch (kind)
	{
	case 1:		// the digits in upper case
		for (i = 0; i < length; i++)
			text[i] = (char)toupper ((unsigned char)text[i]);
		break;
	case 2:		// a length that is not a whole number of groups
		length = PL_GROUP_TEXT - 1;
		break;
	case 3:		// a factor that is not a number
		LayoutWord (text, LT_YAW_FACTOR, "7fc00000");
		break;
	case 4:		// the group twice: its parts are in two groups
		if (length != PL_GROUP_TEXT || size < 2 * PL_GROUP_TEXT + 1)
			break;
		memcpy (text + PL_GROUP_TEXT, text, PL_GROUP_TEXT);
		length = 2 * PL_GROUP_TEXT;
		break;
	case 5:		// a turn there is not
		LayoutWord (text, LT_TURN, "00000002");
		break;
	case 6:		// a frame rule there is not
		LayoutWord (text, LT_FRAME_RULE, "00000002");
		break;
	case 7:		// a factor of 17 (the most is 16)
		LayoutWord (text, LT_YAW_FACTOR, "41880000");
		break;
	case 8:		// a yaw minimum of 90 above its maximum, -90
		LayoutWord (text, LT_YAW_MIN, "42b40000");
		LayoutWord (text, LT_YAW_MAX, "c2b40000");
		break;
	}
	text[length] = 0;
	return length;
}

int __wrap_PL_LayoutText (const partgroup_t *groups, int count, char *text, size_t size)
{
	int		length = __real_PL_LayoutText (groups, count, text, size);

	if (length < PL_GROUP_TEXT || !Cvar_VariableValue ("host_kpnp_layout")
		|| groups[0].frame < 1 || groups[0].frame > LT_HOSTILE_KINDS)
		return length;
	return LayoutHostile (text, length, size, (int)groups[0].frame);
}

struct client_s;
void __real_SV_KpnpUnit (struct client_s *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound);
void __wrap_SV_KpnpUnit (struct client_s *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound);

// with host_kpnp_sound "START LOWPASS DRY FLAGS", every sound event carries those four KP_sound values in place of its
// own, out of range as no honest server sends them
void __wrap_SV_KpnpUnit (struct client_s *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound)
{
	msgk_sound_t	hostile;
	unsigned		start, lowpass, dry, flags;

	if (!sound || sscanf (Cvar_VariableString ("host_kpnp_sound"), "%u %u %u %u", &start, &lowpass, &dry, &flags) != 4)
	{
		__real_SV_KpnpUnit (cl, unit, reliable, sound);
		return;
	}
	hostile = *sound;
	hostile.start_ms = start;
	hostile.lowpass_hz = lowpass;
	hostile.dry = dry;
	hostile.play_flags = flags;
	__real_SV_KpnpUnit (cl, unit, reliable, &hostile);
}

kpnp_result __real_kpnp_server_table_set (kpnp_server *s, kpnp_table_id t, kpnp_table_ix i, kpnp_span value);
kpnp_result __wrap_kpnp_server_table_set (kpnp_server *s, kpnp_table_id t, kpnp_table_ix i, kpnp_span value);

// with host_kpnp_light set, light number 2's entry goes with its first letter in upper case
kpnp_result __wrap_kpnp_server_table_set (kpnp_server *s, kpnp_table_id t, kpnp_table_ix i, kpnp_span value)
{
	const msgk_table_t	*lights = MSG_KpnpTableNamed (MSGK_LIGHTS_NAME);
	char				*text;
	size_t				n;
	kpnp_result			r;

	if (!Cvar_VariableValue ("host_kpnp_light") || !lights || t.v != (uint32_t)lights->table || i.v != 2 || !value.n)
		return __real_kpnp_server_table_set (s, t, i, value);
	text = Z_Malloc ((int)value.n);
	memcpy (text, value.p, value.n);
	for (n = 0; n < value.n; n++)
		if (text[n] >= 'a' && text[n] <= 'f')
		{
			text[n] = (char)toupper ((unsigned char)text[n]);
			break;
		}
	r = __real_kpnp_server_table_set (s, t, i, kpnp_span_of (text, value.n));
	Z_Free (text);
	return r;
}
