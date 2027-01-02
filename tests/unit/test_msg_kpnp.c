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
// unit tests of KPNP's classes, tables and rows (qcommon/msg_kpnp.c, with qcommon/msg.c), against libkpnp: the server's
// declarations and the client's bindings name the same fields, as libkpnp's registry has them, libkpnp takes both, the
// tables hold every configuration string once, and the part and light runs come back as written. The expected bytes of
// protocol 32's part write are written here by hand.
//
// Partitions of the player class's movement fields (what, partition, case):
//
//   MSG_KpnpClasses   (0, 0), (PM_NUM_VALUES, 0), (3, 16), (PM_NUM_VALUES, PM_STATE_WORDS)     classes_counts
//                     counts below 0 and past the fields, each alone and both                  classes_counts_held
//   MSG_KpnpBinds     pm.state.0 to 63 after the values, in movestate                          state_fields_bound
//   msgk_row_t        holds the player's row and an entity's                                   row_stride
//   libkpnp           main's classes and the bindings taken                                    library_takes
//                     the classes with parts.wide and the tables at wide sizes taken           library_takes_wide
//   MSG_KpnpClasses   a classic level's entity and player text; MSGK_DECLARE_WIDEPARTS:        entity_text, wide_classes
//                     parts.wide in the place of parts, the rest as on a classic level
//                     the entity's old origin fresh and last with no group, each group, all    fresh_fields
//                     and parts.wide; no other field fresh
//                     MSGK_DECLARE_DIRECTION: the direction's three fields last but the old    direction_classes
//                     origin's, alone and with parts.wide; without it none of the three is
//                     declared
//                     MSGK_DECLARE_SHAPE: the shape's thirteen fields after the direction's,   shape_classes
//                     four declarations (none, direction, shape, both) in that order
//   libkpnp           the classes with the direction taken; a row's direction over a           library_takes_wide,
//                     connection; the bindings without the direction's and the shape's fields  direction_wire,
//                     (1.23.0's) reading a level that declares either or both read the rows of  old_client_same_rows
//                     a level that declares neither
//                     a row's shape over a connection, with the shape alone and with both       shape_wire
//                     a capsule over a connection, its ends exact; a ball sent with ends read   shape_wire_capsule
//                     with zero ends; a class that declares the group's first seven fields
//                     only (a box and a ball arrive, a capsule is none)
//                     the kind declared as a real: taken with its fraction dropped (2.0, 2.9   shape_kind_real
//                     a ball, 1.5 a box), one past a byte not held (CANNOT_HOLD)
//   MSG_KpnpEntityAfresh  no beam (no row before, far end moved); a beam with no row before,   entity_afresh
//                     that was no beam, whose far end moved on each axis, that stayed, whose
//                     origin and frame alone changed
//   MSG_KpnpEntityRow, MSG_KpnpShapeRow  none staged; the kind, lengths and ends as given      shape_row
//   MSG_KpnpRowShape  kind 0, 4, 255; a length NaN, an infinity, 1e30, 4096.125; a max at or    row_shape
//                     below its min, above it by less than 1/8, by exactly 1/8; a ball's cube
//                     with sides that differ; a box and a ball at the bound; a capsule (ends in
//                     either order, at the bound, 1/8 apart on one axis only, radius 1/8);
//                     refused: ends 1/16 apart, unequal or too small margins, a NaN, an
//                     infinity or 4096.125 in an end; a box and a ball with ends that are not
//                     numbers (taken, ends zero); every refusal writes the whole record as none
//   MSG_KpnpEntityRow, MSG_KpnpDirectionRow  none staged; the angles as given, bit 0 from set   direction_row
//   MSG_KpnpRowDirection  bit 0 clear; other bits ignored (0xFF, 0x03, 0xFE); not finite (NaN,   row_direction
//                     both infinities); 1e30, 360.5, -360.5; edges 0, 180, 359.9, -360, 360
//   MSG_KpnpTableDescs  classic sizes, given or NULL; sizes past them; sizes below; at         table_descs
//                     the bound; the entries' sum is RT_LevelEntries                            table_descs_sum
//                     KP_part_layouts appended only for layouts above 0 (1, 256), at classic   layout_tables
//                     and wide sizes: number 12, those entries, length PL_TEXT_MAX; found by
//                     MSG_KpnpTableNamed with first -1, not one of MSG_KpnpTables
//   MSG_KpnpTableDescs  KP_hud_binding appended only for bindings above 0 (1, 1024), at classic  binding_tables
//                     and wide sizes, alone and after KP_part_layouts: number 14, those entries,
//                     length KP_HUD_BINDING_TEXT; found by MSG_KpnpTableNamed with first -1, not
//                     one of MSG_KpnpTables; bindings 0 gives the descriptions as without it
//   MSG_KpnpClasses   MSGK_DECLARE_LAYOUT: KP_part_layout last but the old origin's, alone     layout_classes
//                     and after each of the other groups and parts.wide; without it as before
//   libkpnp           the tables with KP_part_layouts and the field taken; a row's layout      layout_wire
//                     number over a connection (255, and 0 for none); 1.23.0's bindings        old_client_same_rows
//                     reading a level that declares it read the same rows
//   MSG_KpnpEntityRow  stages layout number 0                                                  layout_wire
//   part runs         a wide run's bytes; an index of 0, 127, 128, 300, INT_MAX; the longest     wide_parts_bytes, wide_rows
//                     run; refused: a sixth varint byte, a value above INT_MAX, one not in     wide_refusals
//                     its fewest bytes, a cut run, both runs in a row, a run longer than its room
//                     (PM_NUM_VALUES, PM_STATE_WORDS) and (3, 16) taken, and over a connection  library_takes_state
//                     the client holds the player class and reads the declared values and
//                     words of any bits, zeros for the rest
//   MSG_KpnpPartsHeld  kp.models of 300: indexes 0, 1, 255, 299 held; 300, -1, INT_MAX,         parts_held
//                     INT_MIN refused, in each part; none declared: only 0 held
//   MSG_KpnpEntityRow,  300 models: a part's, the entity's and the gun's index of -1, 300,       index_held
//   MSG_KpnpPlayerRow   INT_MAX staged as 0 with true; 0, 255, 299 as they are; a narrow level's
//                     part as protocol 32's byte, its sound past the table as 0
//   MSG_KpnpTableDescs  KP_lights appended only for lights above 0 (1, 256), after the strings'   light_tables
//                     tables and KP_part_layouts as they are without it: number 13, those
//                     entries, the length given (KL_TEXT_MIN, KL_ENTRY_MAX); none for 0 lights
//                     whatever the length; found by MSG_KpnpTableNamed with first -1
//   MSG_KpnpClasses   MSGK_DECLARE_LIGHT: KP_light last but the old origin's, after            light_classes
//                     KP_part_layout and alone and after each of the other groups and
//                     parts.wide; without it as before
//   libkpnp           a row's light number over a connection (255, and 0 for none); 1.23.0's   light_wire
//                     bindings reading a level that declares it read the same rows
//   MSG_KpnpEntityRow  stages light number 0                                                   light_wire
//   kp.sound          without MSGK_DECLARE_SOUND: the class without its KP_sound fields;      sound_fields
//                     with it: the four fields last, unsigned integers of form 0, bound to
//                     32-bit members
//                     a row with the four members over a connection: whole when declared,   sound_round_trip
//                     zeros when not; values past a byte and every bit of the flags
//                     an origin at KP_SOUND_ORIGIN_MAX, each sign on each axis: exact          sound_origin_bound
//   MSG_KpnpSoundAdditions  each value at its range's ends, alone; one bad value among good       sound_additions
//                     ones; every flag bit: the bits not defined cleared, not counted
#include <limits.h>
#include <stddef.h>

#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/kplight.h"
#include "../../qcommon/msg_kpnp.h"
#include "../../qcommon/partlayout.h"
#include "../../qcommon/net_kpnp.h"
#include "../../game/kp_sound.h"
#include "../../game/kp_hud.h"
#include "kpnp/kpnp.h"
#include "kpnp/registry.h"

// qcommon/net_kpnp.c's random source, which no test here reads
void Sys_RandomBytes (void *buffer, size_t size)
{
	memset (buffer, 0, size);
}

/*
==============================================================================

libkpnp's ports, as a test needs them

==============================================================================
*/

// malloc, aligned by hand; the byte before the block holds its offset
static void *test_allocate (void *ctx, size_t bytes, size_t align)
{
	byte	*block, *p;

	block = malloc (bytes + align);
	if (!block)
		return NULL;
	p = block + align - ((uintptr_t)block & (align - 1));
	p[-1] = (byte)(p - block);
	return p;
}

static void test_release (void *ctx, void *p, size_t bytes)
{
	byte	*b = p;

	free (b - b[-1]);
}

static kpnp_result test_fill (void *ctx, kpnp_mspan out)
{
	static unsigned	next = 1;
	size_t			i;

	for (i = 0; i < out.n; i++)
		out.p[i] = (uint8_t)(next++ * 151u);
	return KPNP_OK;
}

static void test_ports (kpnp_allocator *alloc, kpnp_random *rnd)
{
	memset (alloc, 0, sizeof(*alloc));
	alloc->size = sizeof(*alloc);
	alloc->allocate = test_allocate;
	alloc->release = test_release;
	memset (rnd, 0, sizeof(*rnd));
	rnd->size = sizeof(*rnd);
	rnd->fill = test_fill;
}

/*
==============================================================================

the classes

==============================================================================
*/

// the table sizes of a wide level whose tables hold every index the tests stage (up to INT_MAX - 1), so that a part's
// index is written as it is
static const int	every_index[RT_NUM] = { [RT_MODELS] = INT_MAX, [RT_SOUNDS] = INT_MAX, [RT_IMAGES] = INT_MAX,
	[RT_MODELSKINS] = INT_MAX };

// the index of the binding of parts.wide in a class's, or the count of its bindings when it has none
static size_t wide_parts_bind (const kpnp_class_bind *bind)
{
	size_t	i;

	for (i = 0; i < bind->field_count; i++)
		if (!strcmp (bind->fields[i].name, "parts.wide"))
			break;
	return i;
}

// the server's description of each class is the client's binding of it: the same name, kind and row, each field
// pointing at the binding of the same place, no name twice. A level declares one of parts and parts.wide; the classes
// here also declare the entity extension's and the sound extension's fields and the HUD's two classes, which a client
// binds always
static void test_fields_match (void)
{
	const kpnp_class_desc	*desc;
	const kpnp_class_bind	*bind;
	size_t					num_desc, num_bind, c, i, j, wide;

	desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE
		| MSGK_DECLARE_LAYOUT | MSGK_DECLARE_LIGHT | MSGK_DECLARE_SOUND | MSGK_DECLARE_HUD, &num_desc);
	bind = MSG_KpnpBinds (&num_bind);
	TEST_CHECK (num_desc == 6 && num_bind == 6);
	for (c = 0; c < num_desc && c < num_bind; c++)
	{
		TEST_CASE (desc[c].name);
		TEST_CHECK (desc[c].id.v == c + 1);
		TEST_CHECK (!strcmp (desc[c].name, bind[c].class_name));
		TEST_CHECK (desc[c].kind == bind[c].kind);
		TEST_CHECK (desc[c].row_size == bind[c].row_size);
		wide = wide_parts_bind (&bind[c]);
		TEST_CHECK (desc[c].field_count + (wide < bind[c].field_count) == bind[c].field_count
			&& desc[c].field_count <= KPNP_CLASS_MAX_FIELDS);
		for (i = 0; i < desc[c].field_count; i++)
		{
			TEST_CHECK_ (desc[c].fields[i].bind == &bind[c].fields[i + (i >= wide)], "field %d", (int)i);
			for (j = 0; j < i; j++)
				TEST_CHECK_ (strcmp (bind[c].fields[i].name, bind[c].fields[j].name), "%s twice",
					bind[c].fields[i].name);
		}
	}
	TEST_CHECK (desc[0].kind == KPNP_KIND_INPUT && desc[1].kind == KPNP_KIND_PLAYER);
	TEST_CHECK (desc[2].kind == KPNP_KIND_ENTITY && desc[3].kind == KPNP_KIND_EVENT);
	TEST_CHECK (desc[4].kind == KPNP_KIND_EVENT && desc[5].kind == KPNP_KIND_EVENT);
	TEST_CHECK (desc[0].row_size == sizeof(usercmd_t));
}

// whether name is one of the first count fields of the class
static bool declared_among (const kpnp_class_desc *desc, size_t count, const char *name)
{
	size_t	i;

	for (i = 0; i < count && i < desc->field_count; i++)
		if (!strcmp (desc->fields[i].bind->name, name))
			return true;
	return false;
}

// each class and field is one the registry holds (16), declared as its type allows (7.4), an index field naming the
// registry's table; the fields come in the registry's recommended order (7.2), except kp.entity's, which are its
// recommended fields in the order a busy server changes them. The classes of a level without a movement module: the
// movement values are not in the registry yet (player_values checks them)
static void test_registry (void)
{
	const kpnp_class_desc	*desc;
	const kpnp_reg_name		*reg;
	const kpnp_field_desc	*f;
	const char *const		*order;
	const msgk_table_t		*tables;
	size_t					num, c, i, ordered;
	bool					rest, own_order;
	int						num_tables;

	desc = MSG_KpnpClasses (0, 0, 0, &num);
	tables = MSG_KpnpTables (&num_tables);
	for (c = 0; c < num; c++)
	{
		TEST_CASE (desc[c].name);
		TEST_CHECK (kpnp_reg_class_kind (desc[c].name) == (kpnp_class_kind)desc[c].kind);
		order = kpnp_reg_order (desc[c].name, &ordered, &rest);
		TEST_CHECK (order && ordered <= desc[c].field_count && (rest || ordered == desc[c].field_count));
		own_order = !strcmp (desc[c].name, "kp.entity");
		for (i = 0; i < desc[c].field_count; i++)
		{
			f = &desc[c].fields[i];
			reg = kpnp_reg_name_find (KPNP_NAME_FIELD, (kpnp_class_kind)desc[c].kind, desc[c].name, f->bind->name);
			TEST_CHECK_ (reg != NULL, "%s registered", f->bind->name);
			if (!reg)
				continue;
			TEST_CHECK_ (kpnp_reg_type_accepts (reg->type, f->form, f->enc, f->param), "%s declared as its type allows",
				f->bind->name);
			if (reg->type == KPNP_FT_INDEX)
				TEST_CHECK_ (f->param >= 1 && f->param <= (uint64_t)num_tables
					&& !strcmp (tables[f->param - 1].name, reg->table), "%s names %s", f->bind->name, reg->table);
			if (order && i < ordered && own_order)
				TEST_CHECK_ (declared_among (&desc[c], ordered, order[i]), "%s is among the first %d fields", order[i],
					(int)ordered);
			else if (order && i < ordered)
				TEST_CHECK_ (!strcmp (order[i], f->bind->name), "field %d is %s, recommended %s", (int)i, f->bind->name,
					order[i]);
		}
	}
}

// the player class with numvalues movement values and numstate state words declared, as the counts are held to their
// ranges: the client's player fields before the values, then pm.values.0 on, then pm.state.0 on, each declared with
// the client's own binding of it; each value and word signed 32-bit and exact
static void check_player_class (const kpnp_class_desc *player, int numvalues, int numstate)
{
	const kpnp_class_bind	*bind;
	const kpnp_field_desc	*f;
	size_t					num, base, i, at, wide;
	int						n;
	char					name[32];

	bind = MSG_KpnpBinds (&num);
	wide = wide_parts_bind (&bind[1]);
	base = bind[1].field_count - 1 - PM_NUM_VALUES - PM_STATE_WORDS;		// parts.wide is not declared
	TEST_CHECK_ (player->field_count == base + numvalues + numstate, "%d fields", (int)player->field_count);
	if (player->field_count != base + numvalues + numstate)
		return;
	for (i = 0; i < player->field_count; i++)
	{
		f = &player->fields[i];
		at = i < base + numvalues ? i : i - numvalues + PM_NUM_VALUES;
		TEST_CHECK_ (f->bind == &bind[1].fields[at + (at >= wide)], "field %d is %s", (int)i, f->bind->name);
		if (i < base)
			continue;
		n = (int)(i - base);
		if (n < numvalues)
			snprintf (name, sizeof(name), "pm.values.%d", n);
		else
			snprintf (name, sizeof(name), "pm.state.%d", n - numvalues);
		TEST_CHECK_ (!strcmp (f->bind->name, name) && f->bind->ctype == KPNP_CT_I32, "field %d is %s", (int)i, name);
		TEST_CHECK_ (f->form == 0 && f->enc == 1 && f->param == 0 && (f->flags & KPNP_FIELD_EXACT), "%s signed, exact",
			name);
	}
}

// main's classes without a movement module (0, 0) and with one (all the values, no words), a module's few values and
// words (3, 16), and every value and word: the player class as check_player_class has it, the other classes the same
// in every case (each result is checked before the next call, which rebuilds it)
static void test_classes_counts (void)
{
	static const int		counts[][2] = {{0, 0}, {PM_NUM_VALUES, 0}, {3, 16}, {PM_NUM_VALUES, PM_STATE_WORDS}};
	const kpnp_class_desc	*desc;
	kpnp_class_desc			first[4];
	size_t					num, c, k;

	for (k = 0; k < sizeof(counts) / sizeof(counts[0]); k++)
	{
		TEST_CASE_ ("%d values, %d words", counts[k][0], counts[k][1]);
		desc = MSG_KpnpClasses (counts[k][0], counts[k][1], 0, &num);
		TEST_ASSERT (num == 4);
		check_player_class (&desc[1], counts[k][0], counts[k][1]);
		if (!k)
			memcpy (first, desc, sizeof(first));
		for (c = 0; c < num; c++)
			TEST_CHECK_ (desc[c].id.v == first[c].id.v && desc[c].kind == first[c].kind && desc[c].rate == first[c].rate
				&& desc[c].name == first[c].name && desc[c].row_size == first[c].row_size
				&& desc[c].fields == first[c].fields && (c == 1 || desc[c].field_count == first[c].field_count),
				"%s as before", desc[c].name);
	}
}

// counts below 0 are held at 0 and counts past the fields at all of them
static void test_classes_counts_held (void)
{
	static const int		counts[][4] =
	{
		{-1, -1, 0, 0},
		{INT_MIN, INT_MIN, 0, 0},
		{PM_NUM_VALUES + 1, PM_STATE_WORDS + 1, PM_NUM_VALUES, PM_STATE_WORDS},
		{INT_MAX, INT_MAX, PM_NUM_VALUES, PM_STATE_WORDS},
		{-1, PM_STATE_WORDS + 1, 0, PM_STATE_WORDS},
		{PM_NUM_VALUES + 1, -1, PM_NUM_VALUES, 0}
	};
	const kpnp_class_desc	*desc;
	size_t					num, k;

	for (k = 0; k < sizeof(counts) / sizeof(counts[0]); k++)
	{
		TEST_CASE_ ("%d values, %d words", counts[k][0], counts[k][1]);
		desc = MSG_KpnpClasses (counts[k][0], counts[k][1], 0, &num);
		TEST_ASSERT (num == 4);
		check_player_class (&desc[1], counts[k][2], counts[k][3]);
	}
}

// the client binds pm.state.0 to 63 after the values, the player's last fields: each signed 32-bit, in the row's
// movestate
static void test_state_fields_bound (void)
{
	const kpnp_class_bind	*bind;
	const kpnp_field_bind	*f;
	size_t					num, first, i;
	char					name[32];

	bind = MSG_KpnpBinds (&num);
	TEST_ASSERT (num == 6 && bind[1].field_count > PM_NUM_VALUES + PM_STATE_WORDS);
	first = bind[1].field_count - PM_STATE_WORDS;
	snprintf (name, sizeof(name), "pm.values.%d", PM_NUM_VALUES - 1);
	TEST_CHECK_ (!strcmp (bind[1].fields[first - 1].name, name), "%s before the words", bind[1].fields[first - 1].name);
	for (i = 0; i < PM_STATE_WORDS; i++)
	{
		f = &bind[1].fields[first + i];
		snprintf (name, sizeof(name), "pm.state.%d", (int)i);
		TEST_CASE (name);
		TEST_CHECK (!strcmp (f->name, name) && f->ctype == KPNP_CT_I32 && f->scale == 0);
		TEST_CHECK (f->offset == offsetof (msgk_player_t, movestate) + i * sizeof(int));
		TEST_CHECK (f->count == 1 && f->stride == sizeof(int));
	}
}

// a client reads a snapshot's rows at msgk_row_t's stride, which holds a row of either class
static void test_row_stride (void)
{
	const kpnp_class_bind	*bind;
	size_t					num, c;

	TEST_CHECK (sizeof(msgk_row_t) >= sizeof(msgk_player_t) && sizeof(msgk_row_t) >= sizeof(msgk_entity_t));
	bind = MSG_KpnpBinds (&num);
	for (c = 0; c < num; c++)
		if (bind[c].kind == KPNP_KIND_PLAYER || bind[c].kind == KPNP_KIND_ENTITY)
			TEST_CHECK_ (bind[c].row_size <= sizeof(msgk_row_t), "%s", bind[c].class_name);
}

/*
==============================================================================

the library

==============================================================================
*/

static kpnp_allocator		lib_alloc;
static kpnp_random			lib_rnd;
static kpnp_limits			lib_server_limits, lib_client_limits;
static const kpnp_proto_ver	lib_version = {1};

// the ports, and the limits a server and a client state: a client states every limit
static void lib_setup (void)
{
	test_ports (&lib_alloc, &lib_rnd);
	memset (&lib_server_limits, 0, sizeof(lib_server_limits));
	lib_server_limits.size = sizeof(lib_server_limits);
	lib_server_limits.mtu = 1200;
	lib_server_limits.rate = kpnp_rate_of (25000);
	lib_server_limits.window = 65536;
	lib_server_limits.max_message = 65536;
	lib_server_limits.ack_delay = kpnp_dur_of_ms (25);
	lib_server_limits.max_table_bytes = 1048576;
	lib_server_limits.max_manifest = 1048576;

	lib_client_limits = lib_server_limits;
	lib_client_limits.max_entities = MAX_EDICTS;
	lib_client_limits.max_classes = 64;
	lib_client_limits.max_tables = 64;
	lib_client_limits.max_table_entries = 8192;
	lib_client_limits.history = 32;
	lib_client_limits.max_parts = 32;
}

// a server with a level begun and its tables and classes declared, numvalues movement values and numstate state
// words in the player class; NULL when the library refuses one of them
static const int	*lib_sizes;			// the table sizes a server declares (NULL: protocol 32's)
static int			lib_layouts;		// the entries of KP_part_layouts it declares (0: none)
static int			lib_declare;		// what the classes declare beyond protocol 32's fields (MSGK_DECLARE_*)
// the bindings a client takes (NULL: the engine's, MSG_KpnpBinds)
static const kpnp_class_bind	*lib_binds;
static size_t					lib_num_binds;
// the classes a server declares (NULL: the engine's, MSG_KpnpClasses)
static const kpnp_class_desc	*lib_classes;
static size_t					lib_num_classes;

static kpnp_server *lib_server (int numvalues, int numstate)
{
	kpnp_server_config		cfg;
	kpnp_level_desc			level;
	kpnp_server				*server = NULL;
	const kpnp_table_desc	*tables;
	const kpnp_class_desc	*classes;
	const char				*call = "kpnp_server_create";
	kpnp_result				r;
	size_t					n;

	lib_setup ();
	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &lib_server_limits;
	cfg.alloc = &lib_alloc;
	cfg.random = &lib_rnd;
	cfg.max_connections = 4;
	r = kpnp_server_create (&cfg, &server);

	memset (&level, 0, sizeof(level));
	level.size = sizeof(level);
	level.flags = KPNP_LEVEL_OPEN;
	level.tick_len = kpnp_dur_of_ms (100);
	level.game = "main";
	level.map = "test";
	level.title = "the test level";
	level.movement = "kp.pmove";
	if (r == KPNP_OK)
	{
		call = "kpnp_server_level_begin";
		r = kpnp_server_level_begin (server, &level);
	}
	if (r == KPNP_OK)
	{
		call = "kpnp_server_tables";
		tables = MSG_KpnpTableDescs (lib_sizes, &(msgk_game_sizes_t){lib_layouts, 0, 0, 0}, &n);
		r = kpnp_server_tables (server, tables, n);
	}
	if (r == KPNP_OK)
	{
		call = "kpnp_server_classes";
		classes = MSG_KpnpClasses (numvalues, numstate, lib_declare, &n);
		if (lib_classes)
		{
			classes = lib_classes;
			n = lib_num_classes;
		}
		r = kpnp_server_classes (server, classes, n);
	}
	TEST_CHECK_ (r == KPNP_OK, "%s: %s", call, kpnp_result_name (r));
	if (r == KPNP_OK)
		return server;
	kpnp_server_destroy (server);
	return NULL;
}

// a client with the bindings; NULL when the library refuses them
static kpnp_client *lib_client (void)
{
	kpnp_client_config		cfg;
	kpnp_client				*client = NULL;
	const kpnp_class_bind	*binds;
	kpnp_result				r;
	size_t					n;

	lib_setup ();
	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &lib_client_limits;
	cfg.alloc = &lib_alloc;
	cfg.random = &lib_rnd;
	cfg.versions = &lib_version;
	cfg.version_count = 1;
	r = kpnp_client_create (&cfg, &client);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_client_create: %s", kpnp_result_name (r));
	if (r != KPNP_OK)
		return NULL;
	binds = lib_binds;
	n = lib_num_binds;
	if (!binds)
		binds = MSG_KpnpBinds (&n);
	r = kpnp_client_bind (client, binds, n);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_client_bind: %s", kpnp_result_name (r));
	if (r == KPNP_OK)
		return client;
	kpnp_client_destroy (client);
	return NULL;
}

// a server takes the tables and then main's classes of a level, without a movement module and with one, and with the
// HUD's two classes, and a client takes the bindings
static void test_library_takes (void)
{
	kpnp_server	*server;
	kpnp_client	*client;

	server = lib_server (0, 0);
	kpnp_server_destroy (server);
	server = lib_server (PM_NUM_VALUES, 0);
	kpnp_server_destroy (server);
	lib_declare = MSGK_DECLARE_HUD;
	server = lib_server (0, 0);
	kpnp_server_destroy (server);
	lib_declare = 0;
	client = lib_client ();
	kpnp_client_destroy (client);
}

// a server takes a level with wide tables: the tables at sizes past protocol 32's, and the classes with parts.wide,
// with the entity's direction and without it
static void test_library_takes_wide (void)
{
	static const int	sizes[RT_NUM] = {0, 1000, 600, 400, 1000};
	kpnp_server			*server;

	lib_sizes = sizes;
	lib_declare = MSGK_DECLARE_WIDEPARTS;
	server = lib_server (PM_NUM_VALUES, PM_STATE_WORDS);
	if (server)
		kpnp_server_destroy (server);
	lib_declare = MSGK_DECLARE_WIDEPARTS | MSGK_DECLARE_DIRECTION;
	server = lib_server (PM_NUM_VALUES, PM_STATE_WORDS);
	if (server)
		kpnp_server_destroy (server);
	lib_sizes = NULL;
	lib_declare = 0;
}

/*
==============================================================================

a server and a client of the library joined in memory

Every datagram one side sends is given to the other at once; the time moves on by 10 milliseconds a round.

==============================================================================
*/

#define	WIRE_ROUNDS		2000
#define	WIRE_PLAYER		1		// the player's entity
#define	WIRE_ENTITY		2		// the entity of wire_entity

static const msgk_entity_t	*wire_entity;	// the row the server sends of entity WIRE_ENTITY (NULL: the player alone)

static const kpnp_addr	wire_addr = {sizeof(kpnp_addr), KPNP_AF_IPV4, 0, 27901, 0, {127, 0, 0, 1}};

// what the client took of a level: whether its binding holds the player class, and the player's row and entity
// WIRE_ENTITY's as it read them from the first snapshot; on a level that declares the HUD's classes, the two HUD
// records the server sends after it
typedef struct
{
	kpnp_conn_id	conn;
	qboolean		bound;
	qboolean		entered;		// the server has the client's ENTER
	qboolean		sent;			// the server made the snapshot
	qboolean		read;
	kpnp_result		read_result;	// what the last snapshot's read gave
	qboolean		closed;			// either side ended the connection
	uint64_t		tick;
	msgk_player_t	row;
	qboolean		entity_read;	// the snapshot held entity WIRE_ENTITY
	msgk_entity_t	entity;
	qboolean		sound_sent;		// the server sent wire_sound, after the snapshot
	qboolean		heard;			// the client read a kp.sound event, into sound
	msgk_sound_t	sound;
	const msgk_hudelem_t	*hud_elem;		// what the server sends; NULL: no HUD record
	const msgk_hudcontent_t	*hud_content;
	int				hud_read;		// the HUD records the client read, into these
	msgk_hudelem_t	elem;
	msgk_hudcontent_t	content;
} wire_t;

static const msgk_sound_t	*wire_sound;	// the sound the server sends after the snapshot (NULL: none)

static kpnp_time_us wire_time (int round)
{
	return kpnp_time_of (1000000 + (uint64_t)round * 10000);
}

// the client's connect request with its word, the server's answer and the client's reading of it; false when the
// server does not accept the client for KPNP
static qboolean wire_connect (kpnp_server *server, kpnp_client *client, wire_t *wire)
{
	static const char	line[] = "\xff\xff\xff\xff" "connect 32 1234 5678 \"\\name\\x\"\n";
	char				request[sizeof(line) + KPNP_WORD_MAX + 1];
	char				answer[sizeof("client_connect") + KPNP_ANSWER_TEXT_MAX];
	size_t				n = sizeof(line) - 1;
	kpnp_word			word;
	kpnp_connect_req	req;
	kpnp_connect_ans	ans;
	kpnp_answer_in		in;
	kpnp_answer_out		out;

	memset (&word, 0, sizeof(word));
	word.size = sizeof(word);
	if (kpnp_client_connect_word (client, n, &word) != KPNP_OK || !word.len)
		return false;
	memcpy (request, line, n - 1);
	request[n - 1] = ' ';
	memcpy (request + n, word.text, word.len);
	n += word.len;
	request[n++] = '\n';

	memset (&req, 0, sizeof(req));
	req.size = sizeof(req);
	req.request = kpnp_span_of (request, n);
	req.from = &wire_addr;
	memset (&ans, 0, sizeof(ans));
	ans.size = sizeof(ans);
	if (kpnp_server_connect (server, &req, wire_time (0), &ans) != KPNP_OK || ans.kind != KPNP_ANS_ACCEPT)
		return false;
	wire->conn = ans.conn;

	snprintf (answer, sizeof(answer), "client_connect%s", ans.text);
	memset (&in, 0, sizeof(in));
	in.size = sizeof(in);
	in.kind = KPNP_AIN_CLIENT_CONNECT;
	in.line = answer;
	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	return kpnp_client_answer (client, &in, wire_time (0), &out) == KPNP_OK && out.kind == KPNP_AOUT_KPNP;
}

// each side's datagrams to the other
static void wire_carry (kpnp_server *server, kpnp_client *client, const wire_t *wire, kpnp_time_us now)
{
	static byte		buf[KPNP_MTU_MAX];
	kpnp_outgoing	out;
	kpnp_addr		to;

	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	out.buf = kpnp_mspan_of (buf, sizeof(buf));
	memset (&to, 0, sizeof(to));
	to.size = sizeof(to);
	while (kpnp_client_poll (client, now, &out) == KPNP_OK)
		kpnp_server_datagram (server, &wire_addr, kpnp_span_of (buf, out.len), now);
	while (kpnp_server_poll (server, wire->conn, now, &out, &to) == KPNP_OK)
		kpnp_client_datagram (client, kpnp_span_of (buf, out.len), now);
}

// the server sends wire_sound as a reliable kp.sound event of the snapshot's tick
static void wire_send_sound (kpnp_server *server, wire_t *wire)
{
	kpnp_event_out	ev;

	memset (&ev, 0, sizeof(ev));
	ev.size = sizeof(ev);
	ev.cls = kpnp_class_id_of (MSGK_SOUND);
	ev.tick = kpnp_tick_of (wire->tick);
	ev.row = wire_sound;
	ev.reliable = 1;
	wire->sound_sent = kpnp_server_send_event (server, wire->conn, &ev) == KPNP_OK;
	TEST_CHECK (wire->sound_sent);
}

// a HUD record to the client, reliable, at the snapshot's tick
static kpnp_result wire_hud_send (kpnp_server *server, const wire_t *wire, int cls, const void *row)
{
	kpnp_event_out	ev;

	memset (&ev, 0, sizeof(ev));
	ev.size = sizeof(ev);
	ev.cls = kpnp_class_id_of (cls);
	ev.tick = kpnp_tick_of (wire->tick);
	ev.row = row;
	ev.reliable = true;
	return kpnp_server_send_event (server, wire->conn, &ev);
}

// the server's events: once connected the client is sent the level; once it has entered, the server makes snapshots
// until one succeeds, each holding the player's row (player) and, when wire_entity is set, that entity's row; then
// wire_sound, when there is one, and the HUD records, when there are any
static void wire_server (kpnp_server *server, wire_t *wire, const msgk_player_t *player)
{
	static msgk_entity_t	rows[WIRE_ENTITY + 1];
	static kpnp_class_id	class_of[WIRE_ENTITY + 1];
	const kpnp_entity		visible = kpnp_entity_of (WIRE_ENTITY);
	kpnp_server_event		ev;
	kpnp_rows				world;
	kpnp_view				view;

	memset (&ev, 0, sizeof(ev));
	ev.size = sizeof(ev);
	while (kpnp_server_next_event (server, &ev) == KPNP_OK)
	{
		if (ev.kind == KPNP_SEV_CONNECTED)
			TEST_CHECK (kpnp_server_level (server, wire->conn, kpnp_entity_of (WIRE_PLAYER)) == KPNP_OK);
		wire->entered |= ev.kind == KPNP_SEV_ENTER;
		wire->closed |= ev.kind == KPNP_SEV_CLOSED;
	}
	if (wire->sent && wire_sound && !wire->sound_sent)
		wire_send_sound (server, wire);
	if (!wire->entered || wire->sent)
		return;

	memset (&world, 0, sizeof(world));
	world.size = sizeof(world);
	world.base = rows;
	world.stride = sizeof(rows[0]);
	world.class_of = class_of;
	world.count = 1;
	if (wire_entity)
	{
		rows[WIRE_ENTITY] = *wire_entity;
		class_of[WIRE_ENTITY] = kpnp_class_id_of (MSGK_ENTITY);
		world.count = WIRE_ENTITY + 1;
	}
	if (kpnp_server_tick (server, kpnp_tick_of (++wire->tick), &world) != KPNP_OK)
		return;
	memset (&view, 0, sizeof(view));
	view.size = sizeof(view);
	view.player_class = kpnp_class_id_of (MSGK_PLAYER);
	view.player_row = player;
	if (wire_entity)
	{
		view.visible = &visible;
		view.visible_count = 1;
	}
	wire->sent = kpnp_server_snapshot (server, wire->conn, &view) == KPNP_OK;
	if (wire->sent && wire->hud_elem)
	{
		TEST_CHECK (wire_hud_send (server, wire, MSGK_HUD_ELEMENT, wire->hud_elem) == KPNP_OK);
		TEST_CHECK (wire_hud_send (server, wire, MSGK_HUD_CONTENT, wire->hud_content) == KPNP_OK);
	}
}

// a HUD record the client was given, copied out of the library's row (which is not aligned); false for another event
static qboolean wire_hud_take (wire_t *wire, const kpnp_client_event *ev)
{
	const kpnp_span	row = ev->u.event.row;

	if (ev->u.event.cls.v == MSGK_HUD_ELEMENT && row.n == sizeof(wire->elem))
		memcpy (&wire->elem, row.p, row.n);
	else if (ev->u.event.cls.v == MSGK_HUD_CONTENT && row.n == sizeof(wire->content))
		memcpy (&wire->content, row.p, row.n);
	else
		return false;
	return true;
}

// the client's events: whether its binding holds the player class; it enters when the level is ready, and reads the
// first snapshot's player row and entity WIRE_ENTITY's at the stride the client reads rows at, into rows of zeros
static void wire_client (kpnp_client *client, wire_t *wire)
{
	static msgk_row_t		rows[4];
	static kpnp_entity		entities[4];
	static kpnp_class_id	class_of[4];
	kpnp_client_event		ev;
	kpnp_rows_out			out;
	size_t					i;

	memset (&ev, 0, sizeof(ev));
	ev.size = sizeof(ev);
	while (kpnp_client_next_event (client, &ev) == KPNP_OK)
	{
		if (ev.kind == KPNP_CEV_CLASS && ev.u.cls.kind == KPNP_KIND_PLAYER)
			wire->bound = ev.u.cls.bound;
		if (ev.kind == KPNP_CEV_READY)
			TEST_CHECK (kpnp_client_enter (client, ev.u.ready.serial) == KPNP_OK);
		wire->closed |= ev.kind == KPNP_CEV_CLOSED;
		if (ev.kind == KPNP_CEV_EVENT && ev.u.event.cls.v == MSGK_SOUND && ev.u.event.row.n >= sizeof(wire->sound))
		{
			memcpy (&wire->sound, ev.u.event.row.p, sizeof(wire->sound));		// a row is not aligned
			wire->heard = true;
		}
		if (ev.kind == KPNP_CEV_EVENT && wire_hud_take (wire, &ev))
			wire->hud_read++;
		if (ev.kind != KPNP_CEV_SNAPSHOT || wire->read)
			continue;
		memset (&out, 0, sizeof(out));
		out.size = sizeof(out);
		out.player_row = &wire->row;
		out.entities = entities;
		out.class_of = class_of;
		out.rows = rows;
		out.row_stride = sizeof(rows[0]);
		out.capacity = sizeof(rows) / sizeof(rows[0]);
		memset (rows, 0, sizeof(rows));
		wire->read_result = kpnp_client_snapshot_read (client, ev.u.snapshot.number, &out);
		wire->read = wire->read_result == KPNP_OK && out.player_class.v == MSGK_PLAYER;
		for (i = 0; wire->read && i < out.count; i++)
		{
			if (entities[i].v != WIRE_ENTITY || class_of[i].v != MSGK_ENTITY)
				continue;
			memcpy (&wire->entity, &rows[i].entity, sizeof(wire->entity));	// its padding too: zeros
			wire->entity_read = true;
		}
	}
}

// a server declaring numvalues values and numstate words and a client of the engine's bindings, joined: the client
// holds the player class and reads the player's row, hears wire_sound when there is one, and reads the HUD records
// wire names when it names any; wire then has what the client read
static void wire_run (int numvalues, int numstate, const msgk_player_t *player, wire_t *wire)
{
	kpnp_server				*server;
	kpnp_client				*client;
	int						round;
	const int				records = wire->hud_elem ? 2 : 0;
	const msgk_hudelem_t	*hud_elem = wire->hud_elem;
	const msgk_hudcontent_t	*hud_content = wire->hud_content;

	memset (wire, 0, sizeof(*wire));
	wire->hud_elem = hud_elem;
	wire->hud_content = hud_content;
	server = lib_server (numvalues, numstate);
	client = lib_client ();
	if (server && client)
	{
		TEST_CHECK (wire_connect (server, client, wire));
		for (round = 1; round <= WIRE_ROUNDS && !(wire->read && (!wire_sound || wire->heard) && wire->hud_read >= records)
			&& !wire->closed; round++)
		{
			wire_carry (server, client, wire, wire_time (round));
			wire_server (server, wire, player);
			wire_client (client, wire);
		}
	}
	kpnp_client_destroy (client);
	kpnp_server_destroy (server);
}

// the library takes the player class with every movement value and state word declared, and with a module's few
// (3, 16); over a connection the client's binding holds it and the first snapshot carries the declared values and
// words as the server held them, any 32 bits, and zeros for the rest
static void test_library_takes_state (void)
{
	static const int		counts[][2] = {{PM_NUM_VALUES, PM_STATE_WORDS}, {3, 16}};
	static const int		words[] = {0, 1, -1, INT_MIN, INT_MAX, 0x7FC00000, (int)0xFF800000u, 0x7F800001};
	static msgk_player_t	player;
	static wire_t			wire;
	static player_state_t	ps;
	pmwide_t				pmw = {{0}};
	size_t					k;
	int						i;

	memset (&ps, 0, sizeof(ps));
	ps.fov = 90;
	MSG_KpnpPlayerRow (&player, &ps, &pmw, NULL);
	for (i = 0; i < PM_NUM_VALUES; i++)
		player.movevalues[i] = 1000 + i;
	for (i = 0; i < PM_STATE_WORDS; i++)
		player.movestate[i] = words[i % (sizeof(words) / sizeof(words[0]))] ^ (i << 8);

	for (k = 0; k < sizeof(counts) / sizeof(counts[0]); k++)
	{
		TEST_CASE_ ("%d values, %d words", counts[k][0], counts[k][1]);
		memset (&wire, 0, sizeof(wire));
		wire_run (counts[k][0], counts[k][1], &player, &wire);
		TEST_CHECK (wire.bound && wire.read && !wire.closed);
		if (!wire.read)
			continue;
		for (i = 0; i < PM_NUM_VALUES; i++)
			TEST_CHECK_ (wire.row.movevalues[i] == (i < counts[k][0] ? player.movevalues[i] : 0), "pm.values.%d: %d",
				i, wire.row.movevalues[i]);
		for (i = 0; i < PM_STATE_WORDS; i++)
			TEST_CHECK_ (wire.row.movestate[i] == (i < counts[k][1] ? player.movestate[i] : 0), "pm.state.%d: %d",
				i, wire.row.movestate[i]);
	}
}

// the step between two values of an angle of encoding 3, which is sent in 16 bits
#define	ANGLE_STEP	(360.0f / 65536)

#define	DIRECTION_FIELDS	3		// KP_direction.y, .x and .set
#define	SHAPE_FIELDS		13		// KP_shape.kind, .mins.x to .z, .maxs.x to .z, .a.x to .z, .b.x to .z
#define	LAYOUT_FIELDS		1		// KP_part_layout
#define	LIGHT_FIELDS		1		// KP_light
#define	FRESH_FIELDS		3		// old_origin.x, .y and .z, the entity's last whatever a level declares

// the text of the entity class's fresh fields, which ends its class text
static const char	fresh_text[] = ",old_origin.x:0.2.8:fresh,old_origin.y:0.2.8:fresh,old_origin.z:0.2.8:fresh";

// cuts the entity class's text before its fresh fields, after checking that it ends with them
static void cut_fresh (char *text)
{
	const size_t	len = strlen (text), fresh = strlen (fresh_text);

	TEST_ASSERT_ (len > fresh && !strcmp (text + len - fresh, fresh_text), "%s ends with the fresh fields", text);
	text[len - fresh] = 0;
}

// the engine's bindings without the fields 1.23.0's client does not know (the direction's, the shape's, the layout's
// and the light's). The old origin's follow the rest: a client binds by name, so their place does not matter
static const kpnp_class_bind *old_binds (size_t *count)
{
	static kpnp_class_bind	binds[4];
	static kpnp_field_bind	fields[KPNP_CLASS_MAX_FIELDS];
	const kpnp_class_bind	*now = MSG_KpnpBinds (count);
	const kpnp_field_bind	*f;
	size_t					i, n;

	TEST_ASSERT (*count == 6);		// (the HUD's two classes last, which 1.23.0 did not bind)
	*count = 4;
	memcpy (binds, now, sizeof(binds));
	for (i = 0; i < *count; i++)
	{
		if (binds[i].kind != KPNP_KIND_ENTITY)
			continue;
		f = binds[i].fields;
		TEST_ASSERT (binds[i].field_count <= KPNP_CLASS_MAX_FIELDS);
		n = binds[i].field_count - FRESH_FIELDS - LIGHT_FIELDS - LAYOUT_FIELDS - SHAPE_FIELDS;	// past the direction's
		TEST_ASSERT (n > 3 && !strcmp (f[n - 3].name, "KP_direction.y") && !strcmp (f[n - 2].name, "KP_direction.x")
			&& !strcmp (f[n - 1].name, "KP_direction.set") && !strcmp (f[n].name, "KP_shape.kind")
			&& !strcmp (f[n + SHAPE_FIELDS - 1].name, "KP_shape.b.z")
			&& !strcmp (f[n + SHAPE_FIELDS].name, "KP_part_layout")
			&& !strcmp (f[n + SHAPE_FIELDS + LAYOUT_FIELDS].name, "KP_light")
			&& !strcmp (f[n + SHAPE_FIELDS + LAYOUT_FIELDS + LIGHT_FIELDS].name, "old_origin.x"));
		n -= DIRECTION_FIELDS;		// the fields before the groups
		memcpy (fields, f, n * sizeof(fields[0]));
		memcpy (&fields[n], &f[binds[i].field_count - FRESH_FIELDS], FRESH_FIELDS * sizeof(fields[0]));
		binds[i].fields = fields;
		binds[i].field_count = n + FRESH_FIELDS;
	}
	return binds;
}

// stages kind, mins and maxs as row's shape, with zero ends
static void stage_shape (msgk_entity_t *row, int kind, const vec3_t mins, const vec3_t maxs)
{
	cmentshape_t	shape = {0};

	shape.kind = kind;
	VectorCopy (mins, shape.mins);
	VectorCopy (maxs, shape.maxs);
	MSG_KpnpShapeRow (row, &shape);
}

// an entity row with a model, an origin, angles and the direction pitch, yaw (none when set is false)
static void direction_entity (msgk_entity_t *row, qboolean set, float pitch, float yaw)
{
	static entity_state_t	s;
	const float				angles[2] = {pitch, yaw};

	memset (&s, 0, sizeof(s));
	s.number = WIRE_ENTITY;
	s.modelindex = 3;
	s.frame = 5;
	VectorSet (s.origin, 64, -32, 16);
	VectorSet (s.angles, 0, 90, 0);
	MSG_KpnpEntityRow (row, &s, NULL);
	MSG_KpnpDirectionRow (row, set, angles);
}

// over a connection whose level declares the direction, the client reads a row's direction as the server staged it
// (within an angle's step, from -180 to 180), and a row without one as none
static void test_direction_wire (void)
{
	static msgk_player_t	player;
	static msgk_entity_t	row;
	static wire_t			wire;
	static player_state_t	ps;
	pmwide_t				pmw = {{0}};
	float					angles[2];

	memset (&ps, 0, sizeof(ps));
	ps.fov = 90;
	MSG_KpnpPlayerRow (&player, &ps, &pmw, NULL);
	lib_declare = MSGK_DECLARE_DIRECTION;
	wire_entity = &row;

	TEST_CASE ("a direction");
	direction_entity (&row, true, 30, -90);
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (wire.entity.direction_set == 1);
	TEST_CHECK (MSG_KpnpRowDirection (&wire.entity, angles));
	TEST_CHECK_ (fabsf (angles[PITCH] - 30) <= ANGLE_STEP && fabsf (angles[YAW] + 90) <= ANGLE_STEP, "%g %g",
		angles[PITCH], angles[YAW]);

	TEST_CASE ("none");
	direction_entity (&row, false, 0, 0);
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (!MSG_KpnpRowDirection (&wire.entity, angles) && angles[0] == 0 && angles[1] == 0);

	wire_entity = NULL;
	lib_declare = 0;
}

// a client that binds no direction, shape or layout field (1.23.0's bindings) takes a level that declares the
// direction, the shape, the layout number or all three (KP_part_layouts with it), and reads the same rows from it as
// from a level that declares none
static void test_old_client_same_rows (void)
{
	static const int		declare[] = {MSGK_DECLARE_DIRECTION, MSGK_DECLARE_SHAPE,
		MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE, MSGK_DECLARE_LAYOUT,
		MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE | MSGK_DECLARE_LAYOUT};
	static const vec3_t		mins = {-32, -8, 0}, maxs = {32, 8, 24};
	static msgk_player_t	player;
	static msgk_entity_t	row;
	static byte				with[sizeof(msgk_entity_t)], without[sizeof(msgk_entity_t)];	// the rows read, bytewise
	static wire_t			wire;
	static player_state_t	ps;
	pmwide_t				pmw = {{0}};
	size_t					k;

	memset (&ps, 0, sizeof(ps));
	ps.fov = 90;
	ps.gunframe = 7;
	MSG_KpnpPlayerRow (&player, &ps, &pmw, NULL);
	direction_entity (&row, true, -45, 135);
	VectorSet (row.s.old_origin, 12, -24, 36);
	stage_shape (&row, CM_ENTSHAPE_BOX, mins, maxs);
	row.part_layout = 7;
	lib_binds = old_binds (&lib_num_binds);
	wire_entity = &row;

	lib_declare = 0;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.bound && wire.read && wire.entity_read && !wire.closed);
	memcpy (without, &wire.entity, sizeof(without));
	TEST_CHECK (wire.entity.direction_set == 0 && wire.entity.direction[0] == 0 && wire.entity.direction[1] == 0);
	TEST_CHECK (wire.entity.shape_kind == 0 && wire.entity.shape_maxs[0] == 0 && wire.entity.part_layout == 0);
	TEST_CHECK (wire.entity.s.modelindex == 3 && wire.entity.s.frame == 5 && wire.entity.s.angles[1] == 90);
	TEST_CHECK (VectorCompare (wire.entity.s.old_origin, row.s.old_origin));

	for (k = 0; k < sizeof(declare) / sizeof(declare[0]); k++)
	{
		TEST_CASE_ ("declare %d", declare[k]);
		lib_declare = declare[k];
		lib_layouts = (declare[k] & MSGK_DECLARE_LAYOUT) ? PL_TABLE_ENTRIES : 0;
		wire_run (0, 0, &player, &wire);
		TEST_CHECK (wire.bound && wire.read && wire.entity_read && !wire.closed);
		memcpy (with, &wire.entity, sizeof(with));
		TEST_CHECK (!memcmp (with, without, sizeof(with)));
	}

	wire_entity = NULL;
	lib_binds = NULL;
	lib_num_binds = 0;
	lib_declare = 0;
	lib_layouts = 0;
}

static qboolean same_vector (const float *a, const float *b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

// the player row of the wire tests: a player at the origin with a field of view
static void wire_player (msgk_player_t *player)
{
	static player_state_t	ps;
	pmwide_t				pmw = {{0}};

	memset (&ps, 0, sizeof(ps));
	ps.fov = 90;
	MSG_KpnpPlayerRow (player, &ps, &pmw, NULL);
}

// over a connection whose level declares the shape, alone or with the direction, the client reads a row's box and ball
// as the server staged them, exact, and a row without one as none
static void test_shape_wire (void)
{
	static const int		declare[] = {MSGK_DECLARE_SHAPE, MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE};
	static const vec3_t		box_mins = {-40.125f, -8, -0.5f}, box_maxs = {40, 32.875f, 24};
	static const vec3_t		ball_mins = {-4, -16, 8}, ball_maxs = {28, 16, 40};
	static msgk_player_t	player;
	static msgk_entity_t	row;
	static wire_t			wire;
	cmentshape_t			shape;
	size_t					k;

	wire_player (&player);
	wire_entity = &row;
	for (k = 0; k < sizeof(declare) / sizeof(declare[0]); k++)
	{
		TEST_CASE_ ("declare %d: a box", declare[k]);
		lib_declare = declare[k];
		direction_entity (&row, true, 30, -90);
		stage_shape (&row, CM_ENTSHAPE_BOX, box_mins, box_maxs);
		wire_run (0, 0, &player, &wire);
		TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
		TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == CM_ENTSHAPE_BOX);
		TEST_CHECK (same_vector (shape.mins, box_mins) && same_vector (shape.maxs, box_maxs));

		TEST_CASE_ ("declare %d: a ball", declare[k]);
		stage_shape (&row, CM_ENTSHAPE_BALL, ball_mins, ball_maxs);
		wire_run (0, 0, &player, &wire);
		TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
		TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == CM_ENTSHAPE_BALL);
		TEST_CHECK (same_vector (shape.mins, ball_mins) && same_vector (shape.maxs, ball_maxs));

		TEST_CASE_ ("declare %d: none", declare[k]);
		direction_entity (&row, false, 0, 0);
		wire_run (0, 0, &player, &wire);
		TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
		TEST_CHECK (!MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == 0);
	}
	wire_entity = NULL;
	lib_declare = 0;
}

// copies desc's fields without the six capsule-end fields (KP_shape.a.x..KP_shape.b.z) into out; returns the new count
static size_t strip_capsule_descs (const kpnp_class_desc *desc, kpnp_field_desc *out)
{
	size_t	i, n = 0, dropped = 0;

	TEST_ASSERT (desc->field_count <= KPNP_CLASS_MAX_FIELDS);
	for (i = 0; i < desc->field_count; i++)
	{
		if (!strncmp (desc->fields[i].bind->name, "KP_shape.a.", 11)
			|| !strncmp (desc->fields[i].bind->name, "KP_shape.b.", 11))
		{
			dropped++;
			continue;
		}
		out[n++] = desc->fields[i];
	}
	TEST_ASSERT (dropped == 6);
	return n;
}

// a client that binds only the seven box/ball shape fields (no KP_shape.a.*/b.*) talking to a server that declares all
// thirteen: non-zero capsule ends are skipped cleanly and kind 3 reads as no shape
static void check_capsule_seven_field_client (const msgk_player_t *player, msgk_entity_t *row,
	const cmentshape_t *capsule)
{
	static kpnp_class_bind	binds[6];
	static kpnp_field_bind	ebinds[KPNP_CLASS_MAX_FIELDS];
	static wire_t			wire;
	const kpnp_class_bind	*now;
	cmentshape_t			shape;
	size_t					count, i, j, n = 0, dropped = 0;

	now = MSG_KpnpBinds (&count);
	TEST_ASSERT (count <= 6);
	memcpy (binds, now, count * sizeof(binds[0]));
	for (i = 0; i < count; i++)
	{
		if (binds[i].kind != KPNP_KIND_ENTITY)
			continue;
		TEST_ASSERT (binds[i].field_count <= KPNP_CLASS_MAX_FIELDS);
		for (j = 0; j < binds[i].field_count; j++)
		{
			if (!strncmp (binds[i].fields[j].name, "KP_shape.a.", 11)
				|| !strncmp (binds[i].fields[j].name, "KP_shape.b.", 11))
			{
				dropped++;
				continue;
			}
			ebinds[n++] = binds[i].fields[j];
		}
		TEST_ASSERT (dropped == 6);
		binds[i].fields = ebinds;
		binds[i].field_count = n;
	}
	lib_binds = binds;
	lib_num_binds = count;
	MSG_KpnpShapeRow (row, capsule);
	wire_run (0, 0, player, &wire);
	TEST_CHECK (wire.bound && wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (!MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == 0);
	lib_binds = NULL;
	lib_num_binds = 0;
}

// over a connection a capsule's ends arrive exact beside its bounds, and a ball staged with ends arrives with zero
// ends. A level that declares the shape group without the six ends still gives its boxes and balls; a capsule is
// none there, since its ends read as zeros. A client that binds only those seven skips a capsule's ends cleanly
static void test_shape_wire_capsule (void)
{
	static const cmentshape_t	capsule = {CM_ENTSHAPE_CAPSULE, {-6.5f, -2.375f, -2.5f}, {30, 7.5f, 6.5f},
									   {-4, 0.125f, 0}, {27.5f, 5, 4}};
	static const cmentshape_t	ball = {CM_ENTSHAPE_BALL, {-4, -4, -4}, {4, 4, 4}, {1, 2, 3}, {4, 5, 6}};
	static const cmentshape_t	box = {CM_ENTSHAPE_BOX, {-4, -4, -4}, {4, 4, 4}, {0}, {0}};
	static kpnp_class_desc		classes[4];
	static kpnp_field_desc		fields[KPNP_CLASS_MAX_FIELDS];
	static msgk_player_t		player;
	static msgk_entity_t		row;
	static wire_t				wire;
	const kpnp_class_desc		*desc;
	cmentshape_t				shape;
	size_t						num;

	wire_player (&player);
	wire_entity = &row;
	lib_declare = MSGK_DECLARE_SHAPE;

	TEST_CASE ("a capsule");
	direction_entity (&row, false, 0, 0);
	MSG_KpnpShapeRow (&row, &capsule);
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && CM_EntityShapesEqual (&shape, &capsule));

	TEST_CASE ("a ball sent with ends: a ball, ends zero");
	MSG_KpnpShapeRow (&row, &ball);
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == CM_ENTSHAPE_BALL);
	TEST_CHECK (same_vector (shape.a, vec3_origin) && same_vector (shape.b, vec3_origin));

	TEST_CASE ("a client binding only seven shape fields skips capsule ends");
	check_capsule_seven_field_client (&player, &row, &capsule);

	desc = MSG_KpnpClasses (0, 0, MSGK_DECLARE_SHAPE, &num);
	TEST_ASSERT (num == 4);
	memcpy (classes, desc, sizeof(classes));
	classes[2].fields = fields;
	classes[2].field_count = strip_capsule_descs (&desc[2], fields);	// the group without its ends
	lib_classes = classes;
	lib_num_classes = num;

	TEST_CASE ("a class of the first seven fields: a box and a ball");
	MSG_KpnpShapeRow (&row, &box);
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && CM_EntityShapesEqual (&shape, &box));
	MSG_KpnpShapeRow (&row, &ball);
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == CM_ENTSHAPE_BALL);

	TEST_CASE ("a class of the first seven fields: a capsule is none");
	MSG_KpnpShapeRow (&row, &capsule);
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (!MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == 0);

	lib_classes = NULL;
	lib_num_classes = 0;
	wire_entity = NULL;
	lib_declare = 0;
}

// a server that declares KP_shape.kind as a real (from a float of the row, here the unused direction's pitch): the
// client's byte holds a whole value, and a value past a byte is one it cannot hold (KPNP_E_CANNOT_HOLD), never a
// protocol error
static void test_shape_kind_real (void)
{
	static const kpnp_field_bind	kind_real = {sizeof(kpnp_field_bind), KPNP_CT_F32, 0, "KP_shape.kind",
		offsetof (msgk_entity_t, direction), 1, sizeof(float), 0, 0};
	static const vec3_t		mins = {-8, -8, -8}, maxs = {8, 8, 8};
	static kpnp_class_desc	classes[4];
	static kpnp_field_desc	fields[KPNP_CLASS_MAX_FIELDS];
	static msgk_player_t	player;
	static msgk_entity_t	row;
	static wire_t			wire;
	const kpnp_class_desc	*desc;
	size_t					num, i;
	cmentshape_t			shape;

	desc = MSG_KpnpClasses (0, 0, MSGK_DECLARE_SHAPE, &num);
	TEST_ASSERT (num == 4 && desc[2].field_count <= KPNP_CLASS_MAX_FIELDS);
	memcpy (classes, desc, sizeof(classes));
	memcpy (fields, desc[2].fields, desc[2].field_count * sizeof(fields[0]));
	for (i = 0; i < desc[2].field_count; i++)
	{
		if (strcmp (fields[i].bind->name, "KP_shape.kind"))
			continue;
		fields[i].form = 1;
		fields[i].enc = 0;
		fields[i].param = 0;
		fields[i].bind = &kind_real;
	}
	classes[2].fields = fields;
	lib_classes = classes;
	lib_num_classes = num;
	wire_player (&player);
	wire_entity = &row;

	TEST_CASE ("2.0: a ball");
	direction_entity (&row, false, 0, 0);
	stage_shape (&row, CM_ENTSHAPE_NONE, mins, maxs);
	row.direction[0] = 2;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == CM_ENTSHAPE_BALL);

	TEST_CASE ("1.5 and 2.9: the fraction dropped, a box and a ball");
	row.direction[0] = 1.5f;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == CM_ENTSHAPE_BOX);
	row.direction[0] = 2.9f;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (MSG_KpnpRowShape (&wire.entity, &shape) && shape.kind == CM_ENTSHAPE_BALL);

	TEST_CASE ("300.0: not held");
	row.direction[0] = 300;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK_ (!wire.read && wire.read_result == KPNP_E_CANNOT_HOLD, "%s", kpnp_result_name (wire.read_result));

	lib_classes = NULL;
	lib_num_classes = 0;
	wire_entity = NULL;
}

// MSG_KpnpEntityRow stages layout number 0; a server takes a level that declares KP_part_layouts of 256 entries and the
// field after the other groups, and over a connection the client reads a row's layout number as the server staged it
static void test_layout_wire (void)
{
	static entity_state_t	s;
	static msgk_player_t	player;
	static msgk_entity_t	row;
	static wire_t			wire;

	memset (&s, 0, sizeof(s));
	memset (&row, 0xA5, sizeof(row));
	MSG_KpnpEntityRow (&row, &s, NULL);
	TEST_CHECK (row.part_layout == 0);

	wire_player (&player);
	lib_declare = MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE | MSGK_DECLARE_LAYOUT;
	lib_layouts = PL_TABLE_ENTRIES;
	wire_entity = &row;
	TEST_CASE ("layout 255");
	direction_entity (&row, true, 30, -90);
	row.part_layout = 255;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (wire.entity.part_layout == 255 && wire.entity.direction_set == 1);

	TEST_CASE ("none");
	direction_entity (&row, false, 0, 0);
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (wire.entity.part_layout == 0);
	wire_entity = NULL;
	lib_declare = 0;
	lib_layouts = 0;
}

// kp.sound without MSGK_DECLARE_SOUND is the class without its KP_sound fields; with it, the four fields
// follow offset, each an unsigned integer of form 0 with no divisor, bound to a 32-bit member of the row
static void test_sound_fields (void)
{
	static const char		before[] =
		"entity:0.5.0,index:0.4.2,channel:0.0.0,flags:0.0.0,origin.x:0.1.8,origin.y:0.1.8,origin.z:0.1.8,"
		"volume:0.1.255,attenuation:0.1.64,offset:0.1.64000";
	static const char		*const names[] = {"KP_sound.start", "KP_sound.lowpass", "KP_sound.dry", "KP_sound.flags"};
	static const size_t		members[] = {offsetof (msgk_sound_t, start_ms), offsetof (msgk_sound_t, lowpass_hz),
		offsetof (msgk_sound_t, dry), offsetof (msgk_sound_t, play_flags)};
	static char				without[2048], with[2048];
	const kpnp_class_desc	*desc;
	const kpnp_field_desc	*f;
	size_t					num, base, i;

	desc = MSG_KpnpClasses (0, 0, MSGK_DECLARE_WIDEPARTS, &num);
	TEST_ASSERT (num == 4 && desc[3].id.v == MSGK_SOUND);
	MSG_KpnpClassText (&desc[3], without, sizeof(without));
	TEST_CHECK_ (!strcmp (without, before), "%s", without);
	base = desc[3].field_count;

	desc = MSG_KpnpClasses (0, 0, MSGK_DECLARE_SOUND, &num);
	TEST_ASSERT (num == 4 && desc[3].field_count == base + 4);
	MSG_KpnpClassText (&desc[3], with, sizeof(with));
	TEST_CHECK_ (!strncmp (with, before, strlen (before)), "%s", with);
	for (i = 0; i < 4; i++)
	{
		f = &desc[3].fields[base + i];
		TEST_CASE (names[i]);
		TEST_CHECK (!strcmp (f->bind->name, names[i]));
		TEST_CHECK (f->form == 0 && f->enc == 0 && f->param == 0 && !f->flags);
		TEST_CHECK (f->bind->ctype == KPNP_CT_U32 && f->bind->offset == members[i] && f->bind->stride == 4);
	}
}

// a sound row with the four KP_sound members, values past a byte and every bit of the flags among them, comes over a
// connection whole on a level that declares them, and with zeros in their place on one that does not; the library
// takes the class either way
static void test_sound_round_trip (void)
{
	static msgk_player_t	player;
	static player_state_t	ps;
	static wire_t			wire;
	msgk_sound_t			sound;
	pmwide_t				pmw = {{0}};
	int						k;

	memset (&ps, 0, sizeof(ps));
	ps.fov = 90;
	MSG_KpnpPlayerRow (&player, &ps, &pmw, false);
	memset (&sound, 0, sizeof(sound));
	sound.index = 1;
	sound.entity = WIRE_PLAYER;
	sound.channel = 2;
	sound.volume = 1;
	sound.attenuation = 1;
	sound.start_ms = 4000000000u;
	sound.lowpass_hz = 2000;
	sound.dry = 300;
	sound.play_flags = 0xFFFFFFFFu;
	for (k = 0; k < 2; k++)
	{
		TEST_CASE (k ? "declared" : "not declared");
		lib_declare = k ? MSGK_DECLARE_SOUND : 0;
		wire_sound = &sound;
		wire_run (0, 0, &player, &wire);
		TEST_CHECK (wire.sound_sent && wire.heard && !wire.closed);
		TEST_CHECK (wire.sound.index == sound.index && wire.sound.entity == sound.entity
			&& wire.sound.channel == sound.channel && wire.sound.volume == sound.volume
			&& wire.sound.attenuation == sound.attenuation);
		TEST_CHECK_ (wire.sound.start_ms == (k ? sound.start_ms : 0), "start %u", (unsigned)wire.sound.start_ms);
		TEST_CHECK_ (wire.sound.lowpass_hz == (k ? sound.lowpass_hz : 0), "lowpass %u", (unsigned)wire.sound.lowpass_hz);
		TEST_CHECK_ (wire.sound.dry == (k ? sound.dry : 0), "dry %u", (unsigned)wire.sound.dry);
		TEST_CHECK_ (wire.sound.play_flags == (k ? sound.play_flags : 0), "flags %u", (unsigned)wire.sound.play_flags);
	}
	lib_declare = 0;
	wire_sound = NULL;
}

// a sound at KP_SOUND_ORIGIN_MAX, of either sign, comes over a connection exact (in eighths of a unit the bound is 2^31,
// one past a signed 32-bit integer)
static void test_sound_origin_bound (void)
{
	static msgk_player_t	player;
	static player_state_t	ps;
	static wire_t			wire;
	msgk_sound_t			sound;
	pmwide_t				pmw = {{0}};
	float					sign;
	int						k;

	memset (&ps, 0, sizeof(ps));
	ps.fov = 90;
	MSG_KpnpPlayerRow (&player, &ps, &pmw, false);
	for (k = 0; k < 2; k++)
	{
		sign = k ? 1.0f : -1.0f;
		memset (&sound, 0, sizeof(sound));
		sound.index = 1;
		sound.entity = WIRE_PLAYER;
		sound.flags = MSGK_SOUND_POSITIONED;
		sound.volume = 1;
		sound.attenuation = 1;
		VectorSet (sound.origin, sign * KP_SOUND_ORIGIN_MAX, -sign * KP_SOUND_ORIGIN_MAX, sign * KP_SOUND_ORIGIN_MAX);
		wire_sound = &sound;
		wire_run (0, 0, &player, &wire);
		TEST_CHECK (wire.sound_sent && wire.heard && !wire.closed);
		TEST_CHECK_ (wire.sound.origin[0] == sound.origin[0] && wire.sound.origin[1] == sound.origin[1]
			&& wire.sound.origin[2] == sound.origin[2], "origin %.3f %.3f %.3f", wire.sound.origin[0],
			wire.sound.origin[1], wire.sound.origin[2]);
	}
	wire_sound = NULL;
}

// a receiver keeps each KP_sound value at the ends of its range and leaves out (0) one just past them, the others of
// the sound as sent; it clears the flag bits KP_DRAFT_SOUND_1 does not define without counting them as left out
static void test_sound_additions (void)
{
	static const struct
	{
		uint32_t	start_ms, lowpass_hz, dry;		// as sent
		uint32_t	kept_start_ms, kept_lowpass_hz, kept_dry;
		qboolean	dropped;
	} cases[] =
	{
		{0, 0, 0, 0, 0, 0, false},
		{KP_SOUND_START_MAX_MS, 0, 0, KP_SOUND_START_MAX_MS, 0, 0, false},
		{KP_SOUND_START_MAX_MS + 1, 0, 0, 0, 0, 0, true},
		{0, KP_SOUND_LOWPASS_MIN - 1, 0, 0, 0, 0, true},
		{0, KP_SOUND_LOWPASS_MIN, 0, 0, KP_SOUND_LOWPASS_MIN, 0, false},
		{0, KP_SOUND_LOWPASS_MAX, 0, 0, KP_SOUND_LOWPASS_MAX, 0, false},
		{0, KP_SOUND_LOWPASS_MAX + 1, 0, 0, 0, 0, true},
		{0, 0, KP_SOUND_DRY_MAX, 0, 0, KP_SOUND_DRY_MAX, false},
		{0, 0, KP_SOUND_DRY_MAX + 1, 0, 0, 0, true},
		{KP_SOUND_START_MAX_MS + 1, 2000, 128, 0, 2000, 128, true},
		{300, 2000, KP_SOUND_DRY_MAX + 1, 300, 2000, 0, true},
	};
	msgk_sound_t	s;
	qboolean		dropped;
	int				i;

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		memset (&s, 0, sizeof(s));
		s.start_ms = cases[i].start_ms;
		s.lowpass_hz = cases[i].lowpass_hz;
		s.dry = cases[i].dry;
		s.play_flags = KP_SOUND_SKIP_SILENCE | KP_SOUND_FIXED_PITCH;
		dropped = MSG_KpnpSoundAdditions (&s);
		TEST_CHECK_ (dropped == cases[i].dropped && s.start_ms == cases[i].kept_start_ms
			&& s.lowpass_hz == cases[i].kept_lowpass_hz && s.dry == cases[i].kept_dry
			&& s.play_flags == (KP_SOUND_SKIP_SILENCE | KP_SOUND_FIXED_PITCH), "case %d", i);
	}
	memset (&s, 0, sizeof(s));
	s.play_flags = 0xFFFFFFFFu;
	TEST_CHECK (!MSG_KpnpSoundAdditions (&s) && s.play_flags == KP_SOUND_FLAGS_ALL);
}

/*
==============================================================================

the tables

==============================================================================
*/

// the tables are numbered from 1, the server declares each as the engine has it, and each is found by its name;
// together they hold as many strings as there are
static void test_tables_named (void)
{
	const msgk_table_t		*tables;
	const kpnp_table_desc	*desc;
	size_t					num_desc;
	int						num, covered, i;

	tables = MSG_KpnpTables (&num);
	desc = MSG_KpnpTableDescs (NULL, NULL, &num_desc);
	TEST_CHECK (num == 11 && num_desc == 11);
	covered = 0;
	for (i = 0; i < num; i++)
	{
		TEST_CHECK (tables[i].table == (uint32_t)i + 1);
		TEST_CHECK (desc[i].id.v == tables[i].table && !strcmp (desc[i].name, tables[i].name));
		TEST_CHECK (desc[i].entries == (uint64_t)tables[i].count && desc[i].length == (uint64_t)tables[i].length);
		TEST_CHECK (MSG_KpnpTableNamed (tables[i].name) == &tables[i]);
		covered += tables[i].count;
	}
	TEST_CHECK (covered == MAX_CONFIGSTRINGS);
	TEST_CHECK (MSG_KpnpTableNamed ("kp.nothing") == NULL);
}

// every configuration string is in one table once, but strings 8 to 28: the status bar's tail, which entry 7 of
// kp.level holds
static void test_tables_cover (void)
{
	const msgk_table_t	*t;
	int					cs, index;

	for (cs = 0; cs < MAX_CONFIGSTRINGS; cs++)
	{
		index = -1;
		t = MSG_KpnpTableOf (cs, &index);
		if (cs > CS_STATUSBAR && cs < CS_AIRACCEL)
			TEST_CHECK_ (t == NULL, "string %d", cs);
		else
			TEST_CHECK_ (t && index >= 0 && index < t->count && t->first + index == cs, "string %d", cs);
	}
	TEST_CHECK (MSG_KpnpTableOf (-1, &index) == NULL && MSG_KpnpTableOf (MAX_CONFIGSTRINGS, &index) == NULL);

	t = MSG_KpnpTableOf (CS_STATUSBAR, &index);
	TEST_CHECK (t && !strcmp (t->name, "kp.level") && index == CS_STATUSBAR);
	TEST_CHECK (t && t->length == (CS_AIRACCEL - CS_STATUSBAR) * MAX_QPATH - 1);
	t = MSG_KpnpTableOf (CS_MODELS + 5, &index);
	TEST_CHECK (t && !strcmp (t->name, "kp.models") && index == 5 && t->length == MAX_QPATH - 1);
}

// the entries of the four tables a level declares, models then sounds then images, as the sizes an array holds (the
// model skins have the models')
static void table_sizes (int sizes[RT_NUM], int models, int sounds, int images)
{
	sizes[0] = 0;
	sizes[RT_MODELS] = models;
	sizes[RT_SOUNDS] = sounds;
	sizes[RT_IMAGES] = images;
	sizes[RT_MODELSKINS] = models;
}

// the sum of the entries a set of descriptions declares
static int64_t desc_sum (const kpnp_table_desc *desc, size_t n)
{
	int64_t		sum = 0;
	size_t		i;

	for (i = 0; i < n; i++)
		sum += (int64_t)desc[i].entries;
	return sum;
}

// the descriptions at protocol 32's sizes are the same given or left out (NULL); at sizes past them only the resource
// tables change, each to its size; a size below protocol 32's is protocol 32's
static void test_table_descs (void)
{
	static kpnp_table_desc	classic[16];
	const kpnp_table_desc	*desc;
	const msgk_table_t		*tables;
	int						sizes[RT_NUM], num, i, expect;
	size_t					n;

	tables = MSG_KpnpTables (&num);
	desc = MSG_KpnpTableDescs (NULL, NULL, &n);
	TEST_ASSERT (n == (size_t)num && n <= 16);
	memcpy (classic, desc, n * sizeof(classic[0]));

	TEST_CASE ("protocol 32's sizes");
	table_sizes (sizes, MAX_MODELS, MAX_SOUNDS, MAX_IMAGES);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_CHECK (n == (size_t)num && !memcmp (desc, classic, n * sizeof(classic[0])));

	TEST_CASE ("past them");
	table_sizes (sizes, 1000, 600, 400);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_ASSERT (n == (size_t)num);
	for (i = 0; i < num; i++)
	{
		expect = tables[i].rt == RT_SOUNDS ? 600 : tables[i].rt == RT_IMAGES ? 400 : tables[i].rt ? 1000 : tables[i].count;
		TEST_CHECK_ (desc[i].entries == (uint64_t)expect, "%s: %d entries", desc[i].name, (int)desc[i].entries);
		TEST_CHECK_ (desc[i].id.v == classic[i].id.v && desc[i].length == classic[i].length
			&& !strcmp (desc[i].name, classic[i].name), "%s", desc[i].name);
	}

	TEST_CASE ("some past them, some not");
	table_sizes (sizes, MAX_MODELS, 1000, MAX_IMAGES);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_CHECK (desc_sum (desc, n) == MAX_CONFIGSTRINGS + 1000 - MAX_SOUNDS);

	TEST_CASE ("below protocol 32's");
	table_sizes (sizes, 10, 0, -5);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_CHECK (n == (size_t)num && !memcmp (desc, classic, n * sizeof(classic[0])));
}

// the entries RT_LevelEntries counts are the entries the descriptions declare: at protocol 32's sizes, at test sizes, and
// at the largest level the protocol's default entries hold
static void test_table_descs_sum (void)
{
	int			sizes[RT_NUM], models, images;
	size_t		n;
	const kpnp_table_desc	*desc;

	table_sizes (sizes, MAX_MODELS, MAX_SOUNDS, MAX_IMAGES);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_CHECK (desc_sum (desc, n) == MAX_CONFIGSTRINGS && RT_LevelEntries (sizes) == MAX_CONFIGSTRINGS);

	table_sizes (sizes, 1000, 600, 400);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_CHECK (desc_sum (desc, n) == RT_LevelEntries (sizes));
	TEST_CHECK (RT_LevelEntries (sizes) == MAX_CONFIGSTRINGS + 2 * (1000 - MAX_MODELS) + (600 - MAX_SOUNDS)
		+ (400 - MAX_IMAGES));

	// a model costs two entries, so an odd remainder goes to the images
	models = MAX_MODELS + (KPNP_TABLE_ENTRIES - MAX_CONFIGSTRINGS) / 2;
	images = MAX_IMAGES + (KPNP_TABLE_ENTRIES - MAX_CONFIGSTRINGS) % 2;
	table_sizes (sizes, models, MAX_SOUNDS, images);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_CHECK (RT_LevelEntries (sizes) == KPNP_TABLE_ENTRIES && desc_sum (desc, n) == KPNP_TABLE_ENTRIES);
	sizes[RT_IMAGES]++;
	TEST_CHECK (RT_LevelEntries (sizes) == KPNP_TABLE_ENTRIES + 1);
}

// a description as the one of KP_part_layouts with entries entries
static qboolean layout_desc (const kpnp_table_desc *d, uint64_t entries)
{
	return d->id.v == MSGK_T_PART_LAYOUTS && d->entries == entries && d->length == PL_TEXT_MAX
		&& !strcmp (d->name, "KP_part_layouts");
}

// KP_part_layouts is declared only for layouts above 0: after the strings' tables, as they are without it (at protocol
// 32's sizes and past them), with number 12, those entries and length PL_TEXT_MAX. It is found by its name as a table
// that holds no configuration string (first -1), and is not one of the strings' tables
static void test_layout_tables (void)
{
	static kpnp_table_desc	classic[16], wide[16];
	static const int		layouts[] = {1, PL_TABLE_ENTRIES};
	const kpnp_table_desc	*desc;
	const msgk_table_t		*t, *tables;
	int						sizes[RT_NUM], num, i;
	size_t					n, k;

	tables = MSG_KpnpTables (&num);
	desc = MSG_KpnpTableDescs (NULL, NULL, &n);
	TEST_ASSERT (n == (size_t)num && n < 16);
	memcpy (classic, desc, n * sizeof(classic[0]));
	table_sizes (sizes, 1000, 600, 400);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_ASSERT (n == (size_t)num);
	memcpy (wide, desc, n * sizeof(wide[0]));
	TEST_CHECK (MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){-1, 0, 0, 0}, &n) && n == (size_t)num);

	for (k = 0; k < sizeof(layouts) / sizeof(layouts[0]); k++)
	{
		TEST_CASE_ ("%d entries", layouts[k]);
		desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){layouts[k], 0, 0, 0}, &n);
		TEST_CHECK (n == (size_t)num + 1 && !memcmp (desc, classic, num * sizeof(classic[0])));
		TEST_CHECK (layout_desc (&desc[num], (uint64_t)layouts[k]));
		desc = MSG_KpnpTableDescs (sizes, &(msgk_game_sizes_t){layouts[k], 0, 0, 0}, &n);
		TEST_CHECK (n == (size_t)num + 1 && !memcmp (desc, wide, num * sizeof(wide[0])));
		TEST_CHECK (layout_desc (&desc[num], (uint64_t)layouts[k]));
	}

	t = MSG_KpnpTableNamed ("KP_part_layouts");
	TEST_CHECK (t && t->table == MSGK_T_PART_LAYOUTS && t->first == -1 && t->count == PL_TABLE_ENTRIES
		&& t->length == PL_TEXT_MAX && !t->rt);
	for (i = 0; i < num; i++)
		TEST_CHECK_ (tables[i].table != MSGK_T_PART_LAYOUTS && strcmp (tables[i].name, "KP_part_layouts"), "%s",
			tables[i].name);
	TEST_CHECK (MSG_KpnpTableNamed ("KP_part_layout") == NULL);
}

// whether d describes KP_hud_binding with that many entries
static qboolean binding_desc (const kpnp_table_desc *d, uint64_t entries)
{
	return d->id.v == MSGK_T_HUD_BINDINGS && d->entries == entries && d->length == KP_HUD_BINDING_TEXT
		&& !strcmp (d->name, "KP_hud_binding");
}

// KP_hud_binding is declared only for bindings above 0, after the strings' tables and after the entity extension's
// tables when they are declared too; with bindings 0 the descriptions are the same as without the table. It is found
// by its name as a table that holds no configuration string, and is not one of the strings' tables
static void test_binding_tables (void)
{
	static kpnp_table_desc	classic[16], wide[16], both[16];
	static const int		bindings[] = {1, KP_HUD_BINDINGS};
	const kpnp_table_desc	*desc;
	const msgk_table_t		*t, *tables;
	int						sizes[RT_NUM], num, i;
	size_t					n, k;

	tables = MSG_KpnpTables (&num);
	desc = MSG_KpnpTableDescs (NULL, NULL, &n);
	TEST_ASSERT (n == (size_t)num && n < 16);
	memcpy (classic, desc, n * sizeof(classic[0]));
	table_sizes (sizes, 1000, 600, 400);
	desc = MSG_KpnpTableDescs (sizes, NULL, &n);
	TEST_ASSERT (n == (size_t)num);
	memcpy (wide, desc, n * sizeof(wide[0]));
	desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){0, 0, 0, -1}, &n);
	TEST_CHECK (n == (size_t)num && !memcmp (desc, classic, num * sizeof(classic[0])));
	desc = MSG_KpnpTableDescs (sizes, &(msgk_game_sizes_t){0, 0, 0, -5}, &n);
	TEST_CHECK (n == (size_t)num && !memcmp (desc, wide, num * sizeof(wide[0])));

	for (k = 0; k < sizeof(bindings) / sizeof(bindings[0]); k++)
	{
		TEST_CASE_ ("%d entries", bindings[k]);
		desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){0, 0, 0, bindings[k]}, &n);
		TEST_CHECK (n == (size_t)num + 1 && !memcmp (desc, classic, num * sizeof(classic[0])));
		TEST_CHECK (binding_desc (&desc[num], (uint64_t)bindings[k]));
		desc = MSG_KpnpTableDescs (sizes, &(msgk_game_sizes_t){0, 0, 0, bindings[k]}, &n);
		TEST_CHECK (n == (size_t)num + 1 && !memcmp (desc, wide, num * sizeof(wide[0])));
		TEST_CHECK (binding_desc (&desc[num], (uint64_t)bindings[k]));

		// with the part layouts: theirs first, then the bindings'
		desc = MSG_KpnpTableDescs (sizes, &(msgk_game_sizes_t){PL_TABLE_ENTRIES, 0, 0, bindings[k]}, &n);
		TEST_CHECK (n == (size_t)num + 2 && !memcmp (desc, wide, num * sizeof(wide[0])));
		TEST_CHECK (layout_desc (&desc[num], PL_TABLE_ENTRIES) && binding_desc (&desc[num + 1], (uint64_t)bindings[k]));
		TEST_ASSERT (n <= 16);
		memcpy (both, desc, n * sizeof(both[0]));
		desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){1, 0, 0, bindings[k]}, &n);
		TEST_CHECK (n == (size_t)num + 2 && !memcmp (desc, classic, num * sizeof(classic[0])));
		TEST_CHECK (layout_desc (&desc[num], 1) && binding_desc (&desc[num + 1], (uint64_t)bindings[k]));

		// with the lights too: the layouts', the lights', then the bindings'
		desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){1, 3, KL_ENTRY_MAX, bindings[k]}, &n);
		TEST_CHECK (n == (size_t)num + 3 && layout_desc (&desc[num], 1) && desc[num + 1].id.v == MSGK_T_LIGHTS
			&& binding_desc (&desc[num + 2], (uint64_t)bindings[k]));
	}
	desc = MSG_KpnpTableDescs (sizes, &(msgk_game_sizes_t){PL_TABLE_ENTRIES, 0, 0, 0}, &n);
	TEST_CHECK (n == (size_t)num + 1 && layout_desc (&desc[num], PL_TABLE_ENTRIES));
	TEST_CHECK (!memcmp (desc, both, (num + 1) * sizeof(both[0])));

	t = MSG_KpnpTableNamed ("KP_hud_binding");
	TEST_CHECK (t && t->table == MSGK_T_HUD_BINDINGS && t->first == -1 && t->count == KP_HUD_BINDINGS
		&& t->length == KP_HUD_BINDING_TEXT && !t->rt);
	TEST_CHECK (t != MSG_KpnpTableNamed ("KP_part_layouts") && MSG_KpnpTableNamed ("KP_part_layouts"));
	for (i = 0; i < num; i++)
		TEST_CHECK_ (tables[i].table != MSGK_T_HUD_BINDINGS && strcmp (tables[i].name, "KP_hud_binding"), "%s",
			tables[i].name);
	TEST_CHECK (MSG_KpnpTableNamed ("KP_hud_bindings") == NULL && MSG_KpnpTableNamed ("KP_hud_binding ") == NULL);
}

/*
==============================================================================

the rows

==============================================================================
*/

// a part with a model, hidden objects and a skin for each object
static void set_part (model_part_t *p, int model, int invisible, int skin)
{
	int		j;

	p->modelindex = model;
	p->invisible_objects = (byte)invisible;
	for (j = 0; j < MAX_MODELPART_OBJECTS; j++)
		p->skinnum[j] = (byte)(skin + j);
}

// the parts protocol 32 sends: model, hidden objects and skins
static int parts_equal (const model_part_t *a, const model_part_t *b)
{
	int		i;

	for (i = 0; i < MAX_MODEL_PARTS; i++)
		if (a[i].modelindex != b[i].modelindex || a[i].invisible_objects != b[i].invisible_objects
			|| memcmp (a[i].skinnum, b[i].skinnum, MAX_MODELPART_OBJECTS))
			return 0;
	return 1;
}

// an entity row and back: the state, its parts and its light bits
static void check_entity (const entity_state_t *s, unsigned run_len)
{
	static msgk_entity_t	row;
	static entity_state_t	back;
	unsigned				bits;

	MSG_KpnpEntityRow (&row, s, NULL);
	TEST_CHECK_ (row.parts.len == run_len, "part run %u, expected %u", row.parts.len, run_len);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits));
	TEST_CHECK (back.num_parts == s->num_parts && parts_equal (back.model_parts, s->model_parts));
	TEST_CHECK (bits == (unsigned)MSG_ModelLightingBits (&s->model_lighting));
	TEST_CHECK (back.frame == s->frame && back.origin[2] == s->origin[2]);
}

static void test_entity_rows (void)
{
	static entity_state_t	s;
	int						i;

	TEST_CASE ("empty");
	memset (&s, 0, sizeof(s));
	s.frame = 7;
	s.origin[2] = -24.5f;
	check_entity (&s, 0);

	TEST_CASE ("one part");
	s.num_parts = 1;
	s.model_parts[0].modelindex = 12;
	check_entity (&s, 1 + 1 + 1 + 1);	// count, mask, the part's mask, its model

	TEST_CASE ("eight parts, every skin");
	s.num_parts = MAX_MODEL_PARTS;
	for (i = 0; i < MAX_MODEL_PARTS; i++)
		set_part (&s.model_parts[i], 1 + i, 0x80 >> i, 1 + i * MAX_MODELPART_OBJECTS);
	check_entity (&s, MSGK_PARTS_MAX);

	TEST_CASE ("the custom player model");
	s.modelindex = 255;
	s.num_parts = 4;
	memset (s.model_parts, 0, sizeof(s.model_parts));
	set_part (&s.model_parts[3], 255, 0, 3);
	check_entity (&s, 1 + 1 + 1 + 1 + 1 + MAX_MODELPART_OBJECTS);

	TEST_CASE ("no lights");
	s.model_lighting.num_dir_lights = 0;
	check_entity (&s, 1 + 1 + 1 + 1 + 1 + MAX_MODELPART_OBJECTS);

	TEST_CASE ("three lights");
	s.model_lighting.num_dir_lights = 3;
	s.model_lighting.light_indexes[0] = 0;
	s.model_lighting.light_indexes[1] = 511;
	s.model_lighting.light_indexes[2] = 1022;
	check_entity (&s, 1 + 1 + 1 + 1 + 1 + MAX_MODELPART_OBJECTS);
}

static void test_player_rows (void)
{
	static player_state_t	ps, back;
	static msgk_player_t	row;
	pmwide_t				pmw = {{0}};		// the player's position and velocity, as ps's
	int						i;

	memset (&ps, 0, sizeof(ps));
	ps.gunframe = 3;
	MSG_KpnpPlayerRow (&row, &ps, &pmw, NULL);
	TEST_CHECK (row.parts.len == 0);
	TEST_CHECK (MSG_KpnpRowPlayer (&row, &back, &pmw) && parts_equal (back.model_parts, ps.model_parts));
	TEST_CHECK (back.gunframe == 3);

	for (i = 0; i < MAX_MODEL_PARTS; i++)
		set_part (&ps.model_parts[i], 200 + i, i, 9);
	MSG_KpnpPlayerRow (&row, &ps, &pmw, NULL);
	TEST_CHECK (row.parts.len == MSGK_PARTS_MAX - 1 - 1);	// no count; part 0 has no hidden object
	TEST_CHECK (MSG_KpnpRowPlayer (&row, &back, &pmw) && parts_equal (back.model_parts, ps.model_parts));
}

// the text of kp.player's declaration, field by field (7.2)
static void test_player_text (void)
{
	static const char		expect[] =
		"gunframe:0.1.0,viewangles.y:0.3.16,viewoffset.z:0.1.8192,pm.origin.x:0.2.8:exact,"
		"pm.velocity.x:0.1.8:exact,pm.velocity.y:0.1.8:exact,pm.origin.y:0.2.8:exact,viewangles.x:0.3.16,"
		"pm.velocity.z:0.1.8:exact,kick_angles.x:0.1.4,kick_angles.z:0.1.4,blend.a:0.0.255,stats.18:0.1.0,"
		"viewoffset.x:0.1.4,stats.3:0.1.0,stats.23:0.1.0,kick_angles.y:0.1.4,viewoffset.y:0.1.4,"
		"blend.r:0.0.255,pm.origin.z:0.2.8:exact,parts:2.0.98,blend.g:0.0.255,blend.b:0.0.255,stats.11:0.1.0,"
		"pm.flags:0.0.0:exact,rdflags:0.0.0,stats.17:0.1.0,gunindex:0.4.1,stats.2:0.1.0,stats.1:0.1.0,"
		"stats.12:0.1.0,fov:0.1.1,pm.gravity:0.1.0:exact,pm.delta_angles.y:0.3.16:exact,stats.21:0.1.0,"
		"stats.4:0.1.0,stats.15:0.1.0,stats.7:0.1.0,stats.8:0.1.0,stats.31:0.1.0,pm.type:0.0.0:exact,"
		"stats.0:0.1.0,stats.16:0.1.0,stats.30:0.1.0,viewangles.z:0.3.16,pm.time:0.0.0:exact,"
		"pm.delta_angles.x:0.3.16:exact,pm.delta_angles.z:0.3.16:exact,gunangles.x:0.1.4,gunangles.y:0.1.4,"
		"gunangles.z:0.1.4,gunoffset.x:0.1.4,gunoffset.y:0.1.4,gunoffset.z:0.1.4,stats.5:0.1.0,stats.6:0.1.0,"
		"stats.9:0.1.0,stats.10:0.1.0,stats.13:0.1.0,stats.14:0.1.0,stats.19:0.1.0,stats.20:0.1.0,"
		"stats.22:0.1.0,stats.24:0.1.0,stats.25:0.1.0,stats.26:0.1.0,stats.27:0.1.0,stats.28:0.1.0,"
		"stats.29:0.1.0";
	const kpnp_class_desc	*desc;
	size_t					num;
	char					text[2048];

	desc = MSG_KpnpClasses (0, 0, 0, &num);
	MSG_KpnpClassText (&desc[1], text, sizeof(text));
	TEST_CHECK_ (!strcmp (text, expect), "%s", text);
}

// kp.entity's text on a classic level, field by field (7.2): the angles at 16 bits, the frame as a difference, the old
// origin fresh and last
static void test_entity_text (void)
{
	static const char		expect[] =
		"frame:0.2.0,angles.y:0.3.16,origin.y:0.2.8,origin.x:0.2.8,origin.z:0.2.8,event:0.1.0,angles.z:0.3.16,"
		"lighting:2.0.4,angles.x:0.3.16,effects:0.0.0,renderfx2:0.0.0,modelindex:0.4.1,parts:2.0.98,solid:0.1.0,"
		"renderfx:0.0.0,skinnum:0.1.0,sound:0.4.2,scale:1.0.0,old_origin.x:0.2.8:fresh,old_origin.y:0.2.8:fresh,"
		"old_origin.z:0.2.8:fresh";
	const kpnp_class_desc	*desc;
	size_t					num;
	char					text[2048];

	desc = MSG_KpnpClasses (0, 0, 0, &num);
	MSG_KpnpClassText (&desc[2], text, sizeof(text));
	TEST_CHECK_ (!strcmp (text, expect), "%s", text);
}

// the entity and player classes of a level with wide tables declare parts.wide in the place of parts, with its own greatest
// length, and are otherwise the classic classes' text (each result is read before the next call, which rebuilds it)
static void test_wide_classes (void)
{
	static char				classic[2][2048], wide[2][2048];
	static const int		which[2] = {1, 2};
	static const char		old_run[] = "parts:2.0.98";
	char					new_run[48];
	const kpnp_class_desc	*desc;
	size_t					num, i;
	char					*at;

	TEST_CHECK (MSGK_PARTS_MAX == 98);
	desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, 0, &num);
	for (i = 0; i < 2; i++)
		MSG_KpnpClassText (&desc[which[i]], classic[i], sizeof(classic[i]));
	desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, MSGK_DECLARE_WIDEPARTS, &num);
	TEST_ASSERT (num == 4);
	for (i = 0; i < 2; i++)
		MSG_KpnpClassText (&desc[which[i]], wide[i], sizeof(wide[i]));
	snprintf (new_run, sizeof(new_run), "parts.wide:2.0.%d", MSGK_PARTS_WIDE_MAX);
	for (i = 0; i < 2; i++)
	{
		TEST_CASE (which[i] == 1 ? "kp.player" : "kp.entity");
		at = strstr (classic[i], old_run);
		TEST_ASSERT (at != NULL);
		TEST_CHECK (!strstr (wide[i], old_run) && strstr (wide[i], new_run));
		TEST_CHECK (!strncmp (wide[i], classic[i], at - classic[i]));
		TEST_CHECK (strlen (wide[i]) - strlen (new_run) == strlen (classic[i]) - strlen (old_run));
		TEST_CHECK (!strcmp (strstr (wide[i], new_run) + strlen (new_run), at + strlen (old_run)));
	}
	// the other two classes are the same
	TEST_CHECK (desc[0].field_count == 10 && desc[3].field_count == 10);
}

// with every movement value and no state words, the values are the player class's last PM_NUM_VALUES fields,
// pm.values.0 to 15, signed 32-bit and exact, bound to the row's movevalues; a level without a movement module declares
// the same classes without them (each result is read before the next call, which rebuilds it)
static void test_player_values (void)
{
	const kpnp_class_desc	*with, *without;
	const kpnp_class_bind	*bind;
	const kpnp_field_desc	*f;
	size_t					num_with, num_without, num_bind, i, first, counts[4];
	char					name[32];

	with = MSG_KpnpClasses (PM_NUM_VALUES, 0, 0, &num_with);
	bind = MSG_KpnpBinds (&num_bind);
	TEST_ASSERT (num_with == 4 && num_bind == 6);
	for (i = 0; i < 4; i++)
		counts[i] = with[i].field_count;
	first = with[1].field_count - PM_NUM_VALUES;
	for (i = 0; i < PM_NUM_VALUES; i++)
	{
		f = &with[1].fields[first + i];
		snprintf (name, sizeof(name), "pm.values.%d", (int)i);
		TEST_CASE (name);
		TEST_CHECK (!strcmp (f->bind->name, name) && f->bind->ctype == KPNP_CT_I32);
		TEST_CHECK (f->flags & KPNP_FIELD_EXACT);
		TEST_CHECK (f->bind->offset == offsetof (msgk_player_t, movevalues) + i * sizeof(int));
		TEST_CHECK (f->bind == &bind[1].fields[first + i + 1]);		// past the binding of parts.wide
	}

	without = MSG_KpnpClasses (0, 0, 0, &num_without);
	TEST_ASSERT (num_without == 4);
	for (i = 0; i < 4; i++)
	{
		TEST_CASE (without[i].name);
		TEST_CHECK (without[i].field_count == counts[i] - (i == 1 ? PM_NUM_VALUES : 0));
	}
}

// the position and the velocity travel in 32 bits, bound to pmw; the reader gives them in ps cut to their low 16 bits
static void test_player_wide_row (void)
{
	static player_state_t	ps, back;
	static msgk_player_t	row;
	pmwide_t				pmw = {{300000, -300000, INT32_MAX}, {40000, -40000, INT32_MIN}}, wback;
	const kpnp_class_bind	*bind;
	const kpnp_field_bind	*f;
	size_t					num, i, wide;
	int						axis;

	memset (&ps, 0, sizeof(ps));
	ps.pmove.origin[0] = 99;		// pmw's is sent
	ps.gunframe = 5;
	MSG_KpnpPlayerRow (&row, &ps, &pmw, NULL);
	TEST_CHECK (MSG_KpnpRowPlayer (&row, &back, &wback) && back.gunframe == 5);
	TEST_CHECK (!memcmp (&wback, &pmw, sizeof(pmw)));
	TEST_CHECK (back.pmove.origin[0] == -27680 && back.pmove.origin[1] == 27680 && back.pmove.origin[2] == -1);
	TEST_CHECK (back.pmove.velocity[0] == -25536 && back.pmove.velocity[1] == 25536 && back.pmove.velocity[2] == 0);

	bind = MSG_KpnpBinds (&num);
	wide = 0;
	for (i = 0; i < bind[1].field_count; i++)
	{
		f = &bind[1].fields[i];
		if (strncmp (f->name, "pm.origin.", 10) && strncmp (f->name, "pm.velocity.", 12))
			continue;
		TEST_CASE (f->name);
		axis = f->name[strlen (f->name) - 1] - 'x';
		TEST_CHECK (f->ctype == KPNP_CT_I32 && f->scale == 8 && f->count == 1 && f->stride == sizeof(int));
		TEST_CHECK (f->offset == (f->name[3] == 'o' ? offsetof (msgk_player_t, pmw.origin)
			: offsetof (msgk_player_t, pmw.velocity)) + axis * sizeof(int));
		wide++;
	}
	TEST_CHECK (wide == 6);
}

// angles from 0 to 360 read back from -180 to 180, as protocol 32's reads give them
static void test_row_angles (void)
{
	static entity_state_t	s, back;
	static msgk_entity_t	row;
	static player_state_t	ps, pback;
	static msgk_player_t	prow;
	pmwide_t				pmw = {{0}};		// the player's position and velocity, as ps's
	unsigned				bits;

	memset (&s, 0, sizeof(s));
	VectorSet (s.angles, 0, 179.5f, 300);
	MSG_KpnpEntityRow (&row, &s, NULL);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits));
	TEST_CHECK (back.angles[0] == 0 && back.angles[1] == 179.5f && back.angles[2] == -60);

	memset (&ps, 0, sizeof(ps));
	VectorSet (ps.viewangles, 180, 359.5f, 90);
	MSG_KpnpPlayerRow (&prow, &ps, &pmw, NULL);
	TEST_CHECK (MSG_KpnpRowPlayer (&prow, &pback, &pmw));
	TEST_CHECK (pback.viewangles[0] == -180 && pback.viewangles[1] == -0.5f && pback.viewangles[2] == 90);
}

// with MSGK_DECLARE_DIRECTION the entity class ends with KP_direction.y and .x (angles of encoding 3 at 16 bits) and
// KP_direction.set (an unsigned integer), then the old origin's fields; each is bound to the client's field, and the
// other fields and classes do not change. Without it the entity's fields before the old origin's are the client's
// bindings in order, less parts or parts.wide and the groups
static void test_direction_classes (void)
{
	static const char		suffix[] = ",KP_direction.y:0.3.16,KP_direction.x:0.3.16,KP_direction.set:0.0.0";
	static const int		declare[] = {0, MSGK_DECLARE_WIDEPARTS};
	static char				without[4][2048], with[2048];
	const kpnp_class_desc	*desc;
	const kpnp_class_bind	*bind;
	const kpnp_field_desc	*f;
	size_t					num, num_bind, c, i, k, n, wide;

	bind = MSG_KpnpBinds (&num_bind);
	TEST_ASSERT (num_bind == 6);
	wide = wide_parts_bind (&bind[2]);
	for (k = 0; k < sizeof(declare) / sizeof(declare[0]); k++)
	{
		TEST_CASE_ ("declare %d", declare[k]);
		desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, declare[k], &num);
		TEST_ASSERT (num == 4);
		// kept as text: the next MSG_KpnpClasses call rebuilds desc
		for (c = 0; c < num; c++)
			MSG_KpnpClassText (&desc[c], without[c], sizeof(without[c]));
		cut_fresh (without[2]);
		n = desc[2].field_count - FRESH_FIELDS;
		TEST_CHECK (n == bind[2].field_count - 1 - DIRECTION_FIELDS - SHAPE_FIELDS - LAYOUT_FIELDS - LIGHT_FIELDS
			- FRESH_FIELDS);
		for (i = 0; i < n; i++)
			TEST_CHECK_ (desc[2].fields[i].bind == &bind[2].fields[i + (declare[k] ? i >= wide - 1 : i >= wide)],
				"field %d", (int)i);
		TEST_CHECK (!strstr (without[2], "KP_direction"));

		desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, declare[k] | MSGK_DECLARE_DIRECTION, &num);
		TEST_ASSERT (num == 4 && desc[2].field_count == n + 3 + FRESH_FIELDS);
		for (c = 0; c < num; c++)
		{
			if (c == 2)
				continue;
			MSG_KpnpClassText (&desc[c], with, sizeof(with));
			TEST_CHECK_ (!strcmp (with, without[c]), "%s as without the direction", desc[c].name);
		}
		MSG_KpnpClassText (&desc[2], with, sizeof(with));
		cut_fresh (with);
		TEST_CHECK_ (strlen (with) == strlen (without[2]) + strlen (suffix) && !strncmp (with, without[2],
			strlen (without[2])) && !strcmp (with + strlen (without[2]), suffix), "%s", with);
		for (i = 0; i < 3; i++)
		{
			f = &desc[2].fields[n + i];
			TEST_CHECK_ (f->bind == &bind[2].fields[bind[2].field_count - FRESH_FIELDS - LIGHT_FIELDS - LAYOUT_FIELDS
				- SHAPE_FIELDS - 3 + i], "%s bound", f->bind->name);
		}
		TEST_CHECK (desc[2].fields[n].bind->ctype == KPNP_CT_F32_DEG && desc[2].fields[n + 1].bind->ctype == KPNP_CT_F32_DEG);
		TEST_CHECK (desc[2].fields[n + 2].bind->ctype == KPNP_CT_U8);
		TEST_CHECK (desc[2].fields[n].bind->offset == offsetof (msgk_entity_t, direction) + sizeof(float));
		TEST_CHECK (desc[2].fields[n + 1].bind->offset == offsetof (msgk_entity_t, direction));
		TEST_CHECK (desc[2].fields[n + 2].bind->offset == offsetof (msgk_entity_t, direction_set));
	}
}

// the entity row's direction: MSG_KpnpEntityRow stages none, MSG_KpnpDirectionRow the angles as given and bit 0 from
// set
static void test_direction_row (void)
{
	static entity_state_t	s;
	static msgk_entity_t	row;
	const float				given[2] = {-45, 400};

	memset (&s, 0, sizeof(s));
	memset (&row, 0xA5, sizeof(row));
	MSG_KpnpEntityRow (&row, &s, NULL);
	TEST_CHECK (row.direction[0] == 0 && row.direction[1] == 0 && row.direction_set == 0);
	MSG_KpnpDirectionRow (&row, true, given);
	TEST_CHECK (row.direction[0] == -45 && row.direction[1] == 400 && row.direction_set == 1);
	MSG_KpnpDirectionRow (&row, false, given);
	TEST_CHECK (row.direction[0] == -45 && row.direction[1] == 400 && row.direction_set == 0);
}

// the reader of a row's direction takes bit 0 alone, refuses an angle that is not finite or lies outside -360 to 360
// (no direction, angles 0), and gives the others from -180 to 180
static void test_row_direction (void)
{
	static const struct
	{
		byte	set;
		float	pitch, yaw;
		int		ok;
		float	out_pitch, out_yaw;
	} cases[] =
	{
		{0, 10, 20, 0, 0, 0},			// bit 0 clear
		{0xFE, 10, 20, 0, 0, 0},
		{1, 10, 20, 1, 10, 20},
		{0xFF, 10, 20, 1, 10, 20},		// the other bits ignored
		{0x03, 10, 20, 1, 10, 20},
		{1, 0, 0, 1, 0, 0},				// the edges
		{1, 180, -180, 1, -180, -180},
		{1, 359.9f, 360, 1, 359.9f - 360, 0},
		{1, -360, 179.9f, 1, 0, 179.9f},
		{1, 1e30f, 0, 0, 0, 0},			// out of range
		{1, 0, -1e30f, 0, 0, 0},
		{1, 360.5f, 0, 0, 0, 0},
		{1, 0, -360.5f, 0, 0, 0}
	};
	static msgk_entity_t	row;
	const float				bad[] = {NAN, INFINITY, -INFINITY};
	float					angles[2];
	size_t					i, j;

	memset (&row, 0, sizeof(row));
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		TEST_CASE_ ("set %d, %g %g", cases[i].set, cases[i].pitch, cases[i].yaw);
		row.direction_set = cases[i].set;
		row.direction[PITCH] = cases[i].pitch;
		row.direction[YAW] = cases[i].yaw;
		angles[0] = angles[1] = 99;
		TEST_CHECK (MSG_KpnpRowDirection (&row, angles) == cases[i].ok);
		TEST_CHECK_ (angles[PITCH] == cases[i].out_pitch && angles[YAW] == cases[i].out_yaw, "%g %g", angles[PITCH],
			angles[YAW]);
	}
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		for (j = 0; j < 2; j++)
		{
			TEST_CASE_ ("not finite %d on angle %d", (int)i, (int)j);
			row.direction_set = 1;
			row.direction[0] = row.direction[1] = 10;
			row.direction[j] = bad[i];
			angles[0] = angles[1] = 99;
			TEST_CHECK (!MSG_KpnpRowDirection (&row, angles) && angles[0] == 0 && angles[1] == 0);
		}
	}
}

// the entity class under each mix of MSGK_DECLARE_DIRECTION and MSGK_DECLARE_SHAPE: the direction's three fields come
// first, then the shape's thirteen (KP_shape.kind an unsigned integer bound to a byte, each length a signed integer at
// divisor 8 bound to its float), then the old origin's; the fields before them and the other classes do not change
static void test_shape_classes (void)
{
	static const char		dir[] = ",KP_direction.y:0.3.16,KP_direction.x:0.3.16,KP_direction.set:0.0.0";
	static const char		shape[] = ",KP_shape.kind:0.0.0,KP_shape.mins.x:0.1.8,KP_shape.mins.y:0.1.8,"
		"KP_shape.mins.z:0.1.8,KP_shape.maxs.x:0.1.8,KP_shape.maxs.y:0.1.8,KP_shape.maxs.z:0.1.8,"
		"KP_shape.a.x:0.1.8,KP_shape.a.y:0.1.8,KP_shape.a.z:0.1.8,KP_shape.b.x:0.1.8,KP_shape.b.y:0.1.8,"
		"KP_shape.b.z:0.1.8";
	static char				none[4][2048], text[2048], expect[sizeof(none[0]) + sizeof(dir) + sizeof(shape)];
	const kpnp_class_desc	*desc;
	const kpnp_class_bind	*bind;
	const kpnp_field_desc	*f;
	size_t					num, num_bind, c, i, n, end;
	int						k;

	bind = MSG_KpnpBinds (&num_bind);
	desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, 0, &num);
	TEST_ASSERT (num == 4 && num_bind == 6);
	for (c = 0; c < num; c++)
		MSG_KpnpClassText (&desc[c], none[c], sizeof(none[c]));
	cut_fresh (none[2]);
	n = desc[2].field_count - FRESH_FIELDS;
	for (k = 1; k < 4; k++)
	{
		TEST_CASE_ ("declare %d", k * MSGK_DECLARE_DIRECTION);
		desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, k * MSGK_DECLARE_DIRECTION, &num);
		snprintf (expect, sizeof(expect), "%s%s%s", none[2], (k & 1) ? dir : "", (k & 2) ? shape : "");
		MSG_KpnpClassText (&desc[2], text, sizeof(text));
		cut_fresh (text);
		TEST_CHECK_ (!strcmp (text, expect), "%s", text);
		for (c = 0; c < num; c++)
		{
			if (c == 2)
				continue;
			MSG_KpnpClassText (&desc[c], text, sizeof(text));
			TEST_CHECK_ (!strcmp (text, none[c]), "%s as without the groups", desc[c].name);
		}
		if (!(k & 2))
			continue;
		for (i = 0; i < SHAPE_FIELDS; i++)
		{
			f = &desc[2].fields[desc[2].field_count - FRESH_FIELDS - SHAPE_FIELDS + i];
			TEST_CHECK_ (f->bind == &bind[2].fields[bind[2].field_count - FRESH_FIELDS - LIGHT_FIELDS - LAYOUT_FIELDS
				- SHAPE_FIELDS + i], "%s bound", f->bind->name);
			TEST_CHECK (f->bind->ctype == (i ? KPNP_CT_F32 : KPNP_CT_U8));
		}
		TEST_CHECK (desc[2].field_count == n + SHAPE_FIELDS + ((k & 1) ? DIRECTION_FIELDS : 0) + FRESH_FIELDS);
	}
	end = bind[2].field_count - FRESH_FIELDS - LIGHT_FIELDS - LAYOUT_FIELDS;		// just past the shape's fields
	TEST_CHECK (bind[2].fields[end - SHAPE_FIELDS].offset == offsetof (msgk_entity_t, shape_kind));
	TEST_CHECK (bind[2].fields[end - 12].offset == offsetof (msgk_entity_t, shape_mins));
	TEST_CHECK (bind[2].fields[end - 7].offset == offsetof (msgk_entity_t, shape_maxs) + 2 * sizeof(float));
	TEST_CHECK (bind[2].fields[end - 6].offset == offsetof (msgk_entity_t, shape_a));
	TEST_CHECK (bind[2].fields[end - 1].offset == offsetof (msgk_entity_t, shape_b) + 2 * sizeof(float));
}

// with flag the entity class ends with field (",NAME:..."), then the old origin's fields; field is bound to the row's
// byte at offset, from_end fields before the end of the binding's groups, after whatever else each of others declares.
// The rest of the class and the other classes are as without it
static void CheckFieldAppended (int flag, const char *field, const int *others, size_t count, size_t from_end,
	size_t offset)
{
	static char				without[4][2048], text[2048], expect[2048 + 64];
	const kpnp_class_desc	*desc;
	const kpnp_class_bind	*bind;
	const kpnp_field_desc	*f;
	size_t					num, num_bind, c, k, n;

	bind = MSG_KpnpBinds (&num_bind);
	TEST_ASSERT (num_bind == 6);
	for (k = 0; k < count; k++)
	{
		TEST_CASE_ ("declare %d", others[k]);
		desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, others[k], &num);
		TEST_ASSERT (num == 4);
		for (c = 0; c < num; c++)
			MSG_KpnpClassText (&desc[c], without[c], sizeof(without[c]));
		cut_fresh (without[2]);
		n = desc[2].field_count - FRESH_FIELDS;
		TEST_CHECK (!strstr (without[2], field + 1));

		desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, others[k] | flag, &num);
		TEST_ASSERT (num == 4 && desc[2].field_count == n + 1 + FRESH_FIELDS);
		snprintf (expect, sizeof(expect), "%s%s", without[2], field);
		MSG_KpnpClassText (&desc[2], text, sizeof(text));
		cut_fresh (text);
		TEST_CHECK_ (!strcmp (text, expect), "%s", text);
		for (c = 0; c < num; c++)
		{
			if (c == 2)
				continue;
			MSG_KpnpClassText (&desc[c], text, sizeof(text));
			TEST_CHECK_ (!strcmp (text, without[c]), "%s as without %s", desc[c].name, field + 1);
		}
		f = &desc[2].fields[n];
		TEST_CHECK (f->bind == &bind[2].fields[bind[2].field_count - FRESH_FIELDS - from_end]);
		TEST_CHECK (f->bind->ctype == KPNP_CT_U8 && f->bind->offset == offset);
	}
}

// with MSGK_DECLARE_LAYOUT the entity class ends with KP_part_layout, an unsigned integer of encoding 0 bound to the
// row's byte, then the old origin's fields, after whatever else a level declares (nothing, the direction, the shape,
// both, and with parts.wide); the rest of the class and the other classes as without it
static void test_layout_classes (void)
{
	static const int	others[] = {0, MSGK_DECLARE_DIRECTION, MSGK_DECLARE_SHAPE,
		MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE,
		MSGK_DECLARE_WIDEPARTS | MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE};

	CheckFieldAppended (MSGK_DECLARE_LAYOUT, ",KP_part_layout:0.0.0", others, sizeof(others) / sizeof(others[0]),
		LIGHT_FIELDS + LAYOUT_FIELDS, offsetof (msgk_entity_t, part_layout));
}

// the entity row's shape: MSG_KpnpEntityRow stages none, MSG_KpnpShapeRow the kind, the lengths and the ends as given
static void test_shape_row (void)
{
	static const cmentshape_t	given = {CM_ENTSHAPE_CAPSULE, {-1, -2, -3.5f}, {5000, 2, 3}, {7, 8, 9}, {10, 11, 12}};
	static entity_state_t		s;
	static msgk_entity_t		row;

	memset (&s, 0, sizeof(s));
	memset (&row, 0xA5, sizeof(row));
	MSG_KpnpEntityRow (&row, &s, NULL);
	TEST_CHECK (row.shape_kind == 0 && same_vector (row.shape_mins, vec3_origin) && same_vector (row.shape_maxs, vec3_origin));
	TEST_CHECK (same_vector (row.shape_a, vec3_origin) && same_vector (row.shape_b, vec3_origin));
	MSG_KpnpShapeRow (&row, &given);
	TEST_CHECK (row.shape_kind == CM_ENTSHAPE_CAPSULE && same_vector (row.shape_mins, given.mins)
		&& same_vector (row.shape_maxs, given.maxs));
	TEST_CHECK (same_vector (row.shape_a, given.a) && same_vector (row.shape_b, given.b));
}

// the reader of a row's shape: a shape only for kind 1, 2 or 3 with every length it uses finite and within 4096, each
// max above its min by 1/8 or more, a ball's three sides equal, a capsule's ends 1/8 or more apart along an axis and
// its six margins equal and 1/8 or more; else none. Every call writes the whole record (the record is filled with a
// pattern first), and a box's or a ball's ends are zeros
static void test_row_shape (void)
{
	static const struct
	{
		byte	kind;
		float	mins[3], maxs[3], a[3], b[3];
		int		ok;
	} cases[] =
	{
		{0, {-8, -8, -8}, {8, 8, 8}, {0}, {0}, 0},				// kinds
		{1, {-8, -8, -8}, {8, 8, 8}, {0}, {0}, 1},
		{2, {-8, -8, -8}, {8, 8, 8}, {0}, {0}, 1},
		{4, {-8, -8, -8}, {8, 8, 8}, {0}, {0}, 0},
		{255, {-8, -8, -8}, {8, 8, 8}, {0}, {0}, 0},
		{1, {-4096, -4096, -4096}, {4096, 4096, 4096}, {0}, {0}, 1},	// the bound
		{2, {-4096, -4096, -4096}, {4096, 4096, 4096}, {0}, {0}, 1},
		{1, {-4096.125f, -8, -8}, {8, 8, 8}, {0}, {0}, 0},		// past it
		{1, {-8, -8, -8}, {8, 8, 4096.125f}, {0}, {0}, 0},
		{1, {-8, -8, -8}, {8, 1e30f, 8}, {0}, {0}, 0},
		{1, {-8, -8, -8}, {-8, 8, 8}, {0}, {0}, 0},				// a max at its min
		{1, {-8, -8, -8}, {8, -9, 8}, {0}, {0}, 0},				// below it
		{1, {-8, -8, -8}, {8, 8, -7.9375f}, {0}, {0}, 0},		// above it by less than 1/8
		{1, {-8, -8, -8}, {8, 8, -7.875f}, {0}, {0}, 1},		// by 1/8
		{2, {-8, -8, -8}, {8, 8, 8.125f}, {0}, {0}, 0},			// a ball's sides differ
		{2, {-8, -8, -8}, {8.125f, 8, 8}, {0}, {0}, 0},
		{2, {0, 16, -32}, {0.125f, 16.125f, -31.875f}, {0}, {0}, 1},	// a ball of 1/16
		{1, {-8, -8, -8}, {8, 8, 8}, {NAN, 1e30f, 5000}, {INFINITY, 0, 1}, 1},	// a box's ends are not read
		{2, {-8, -8, -8}, {8, 8, 8}, {NAN, 1e30f, 5000}, {INFINITY, 0, 1}, 1},	// nor a ball's
		{3, {-6, -2, -2}, {6, 2, 2}, {-4, 0, 0}, {4, 0, 0}, 1},		// a capsule, radius 2
		{3, {-6, -2, -2}, {6, 2, 2}, {4, 0, 0}, {-4, 0, 0}, 1},		// its ends the other way round
		{3, {-6, -2, -2}, {6, 2, 2}, {-4, 0, 0}, {-4, 0, 0}, 0},	// ends that meet
		{3, {-2, -2, -2}, {2.125f, 2, 2}, {0, 0, 0}, {0.125f, 0, 0}, 1},	// ends 1/8 apart on one axis
		{3, {-2, -2, -2}, {2.0625f, 2, 2}, {0, 0, 0}, {0.0625f, 0, 0}, 0},	// 1/16 apart on one axis
		{3, {-2, -2, -2}, {2.0625f, 2.0625f, 2.0625f}, {0, 0, 0}, {0.0625f, 0.0625f, 0.0625f}, 0},	// and on all three
		{3, {-4.125f, -0.125f, -0.125f}, {4.125f, 0.125f, 0.125f}, {-4, 0, 0}, {4, 0, 0}, 1},	// radius 1/8
		{3, {-4.0625f, -0.0625f, -0.0625f}, {4.0625f, 0.0625f, 0.0625f}, {-4, 0, 0}, {4, 0, 0}, 0},	// below 1/8
		{3, {-6, -2, -2}, {6.125f, 2, 2}, {-4, 0, 0}, {4, 0, 0}, 0},	// margins that differ: x high
		{3, {-6, -2, -2}, {6, 2, 2.125f}, {-4, 0, 0}, {4, 0, 0}, 0},	// z high
		{3, {-6, -2.125f, -2}, {6, 2, 2}, {-4, 0, 0}, {4, 0, 0}, 0},	// y low
		{3, {-6, -2, -2}, {6, 2, 2}, {-4, 0, 0}, {4, 0, 1}, 0},		// an end 1 up: margin 1 above, 2 below
		{3, {-4096, -2, -2}, {4096, 2, 2}, {-4094, 0, 0}, {4094, 0, 0}, 1},	// at the bound
		{3, {-4098.125f, -2, -2}, {4098, 2, 2}, {-4096.125f, 0, 0}, {4096, 0, 0}, 0},	// the box past it
		{3, {-6, -2, -2}, {6, 2, 2}, {4096.125f, 0, 0}, {4, 0, 0}, 0},	// an end past it
		{3, {-6, -2, -2}, {6, 2, 2}, {1e30f, 0, 0}, {4, 0, 0}, 0}
	};
	static msgk_entity_t	row;
	const float				bad[] = {NAN, INFINITY, -INFINITY};
	cmentshape_t			shape;
	size_t					i, j;

	memset (&row, 0, sizeof(row));
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		TEST_CASE_ ("case %d", (int)i);
		row.shape_kind = cases[i].kind;
		VectorCopy (cases[i].mins, row.shape_mins);
		VectorCopy (cases[i].maxs, row.shape_maxs);
		VectorCopy (cases[i].a, row.shape_a);
		VectorCopy (cases[i].b, row.shape_b);
		memset (&shape, 0xA5, sizeof(shape));
		TEST_CHECK (MSG_KpnpRowShape (&row, &shape) == cases[i].ok);
		if (cases[i].ok)
		{
			TEST_CHECK (shape.kind == cases[i].kind && same_vector (shape.mins, cases[i].mins)
				&& same_vector (shape.maxs, cases[i].maxs));
			TEST_CHECK (same_vector (shape.a, cases[i].kind == 3 ? cases[i].a : vec3_origin)
				&& same_vector (shape.b, cases[i].kind == 3 ? cases[i].b : vec3_origin));
		}
		else
			TEST_CHECK (shape.kind == 0 && same_vector (shape.mins, vec3_origin) && same_vector (shape.maxs, vec3_origin)
				&& same_vector (shape.a, vec3_origin) && same_vector (shape.b, vec3_origin));
	}
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		for (j = 0; j < 12; j++)
		{
			TEST_CASE_ ("not finite %d in length %d", (int)i, (int)j);
			row.shape_kind = j < 6 ? CM_ENTSHAPE_BOX : CM_ENTSHAPE_CAPSULE;
			VectorSet (row.shape_mins, -6, -2, -2);
			VectorSet (row.shape_maxs, 6, 2, 2);
			VectorSet (row.shape_a, -4, 0, 0);
			VectorSet (row.shape_b, 4, 0, 0);
			TEST_CHECK (MSG_KpnpRowShape (&row, &shape) && shape.kind == row.shape_kind);
			(j < 3 ? row.shape_mins : j < 6 ? row.shape_maxs : j < 9 ? row.shape_a : row.shape_b)[j % 3] = bad[i];
			memset (&shape, 0xA5, sizeof(shape));
			TEST_CHECK (!MSG_KpnpRowShape (&row, &shape) && shape.kind == 0);
			TEST_CHECK (same_vector (shape.a, vec3_origin) && same_vector (shape.b, vec3_origin));
		}
	}
}

// MSG_KpnpPartsHeld with a kp.models of 300 entries: a part's model index of 0 (none) or below 300 is held, any other
// refused, in any of the parts; with none declared only 0 is
static void test_parts_held (void)
{
	static const struct
	{
		int			models, index;
		qboolean	held;
	} cases[] =
	{
		{ 300, 0, true }, { 300, 1, true }, { 300, 255, true }, { 300, 299, true },
		{ 300, 300, false }, { 300, -1, false }, { 300, INT_MAX, false }, { 300, INT_MIN, false },
		{ 0, 0, true }, { 0, 1, false }
	};
	model_part_t	parts[MAX_MODEL_PARTS];
	size_t			i;
	int				p;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
		for (p = 0; p < MAX_MODEL_PARTS; p++)
		{
			memset (parts, 0, sizeof(parts));
			parts[p].modelindex = cases[i].index;
			TEST_CHECK_ (MSG_KpnpPartsHeld (parts, cases[i].models) == cases[i].held, "models %d, part %d index %d",
				cases[i].models, p, cases[i].index);
		}
}

// a level of 300 models stages a part's or the entity's model index, or the gun's, outside 0 to 299 as 0 and answers
// true; an index inside it, and a narrow level's part (protocol 32's byte), as it is
static void test_index_held (void)
{
	static const struct
	{
		int			index, staged;
	} cases[] =
	{
		{ -1, 0 }, { 300, 0 }, { INT_MAX, 0 }, { 0, 0 }, { 255, 255 }, { 299, 299 }
	};
	static entity_state_t	s, back;
	static msgk_entity_t	row;
	static player_state_t	ps, pback;
	static msgk_player_t	prow;
	pmwide_t				pmw = {{0}};
	int						sizes[RT_NUM];
	unsigned				bits;
	qboolean				held;
	size_t					i;

	table_sizes (sizes, 300, MAX_SOUNDS, MAX_IMAGES);
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		TEST_CASE_ ("index %d", cases[i].index);
		held = cases[i].index == cases[i].staged;
		memset (&s, 0, sizeof(s));
		s.num_parts = 1;
		s.modelindex = s.model_parts[2].modelindex = cases[i].index;
		TEST_CHECK (MSG_KpnpEntityRow (&row, &s, sizes) == !held);
		TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits) && back.modelindex == cases[i].staged
			&& back.model_parts[2].modelindex == cases[i].staged);
		memset (&ps, 0, sizeof(ps));
		ps.gunindex = ps.model_parts[5].modelindex = cases[i].index;
		TEST_CHECK (MSG_KpnpPlayerRow (&prow, &ps, &pmw, sizes) == !held);
		TEST_CHECK (MSG_KpnpRowPlayer (&prow, &pback, &pmw) && pback.gunindex == cases[i].staged
			&& pback.model_parts[5].modelindex == cases[i].staged);
	}

	TEST_CASE ("a narrow level's part");
	memset (&s, 0, sizeof(s));
	s.num_parts = 1;
	s.model_parts[0].modelindex = 300;
	TEST_CHECK (!MSG_KpnpEntityRow (&row, &s, NULL));
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits) && back.model_parts[0].modelindex == (300 & 255));
	s.sound = MAX_SOUNDS;
	TEST_CHECK (MSG_KpnpEntityRow (&row, &s, NULL));
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits) && back.sound == 0);

	TEST_CASE ("sizes below protocol 32's");
	memset (&s, 0, sizeof(s));
	table_sizes (sizes, 10, 0, -5);
	s.modelindex = 200;
	s.sound = 300;
	TEST_CHECK (!MSG_KpnpEntityRow (&row, &s, sizes));
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits) && back.modelindex == 200 && back.sound == 300);
}

// runs a reader refuses: cut short, a byte after the end, a light run of another length. A part count above
// MAX_MODEL_PARTS is not refused: it is read back as it is
static void test_refusals (void)
{
	static entity_state_t	s, back;
	static msgk_entity_t	row, bad;
	static player_state_t	ps;
	static msgk_player_t	prow;
	pmwide_t				pmw = {{0}};		// the player's position and velocity, as ps's
	unsigned				bits;

	memset (&s, 0, sizeof(s));
	s.num_parts = 2;
	set_part (&s.model_parts[1], 4, 1, 2);
	MSG_KpnpEntityRow (&row, &s, NULL);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits));

	bad = row;
	bad.parts.len--;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));
	bad = row;
	bad.parts.data[bad.parts.len++] = 0;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));
	bad = row;
	bad.parts.len = 1;		// the count alone, with no part mask
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));
	bad = row;
	bad.parts.data[0] = MAX_MODEL_PARTS + 1;
	TEST_CHECK (MSG_KpnpRowEntity (&bad, &back, &bits) && back.num_parts == MAX_MODEL_PARTS + 1);
	bad.parts.data[0] = 255;
	TEST_CHECK (MSG_KpnpRowEntity (&bad, &back, &bits) && back.num_parts == 255);
	bad = row;
	bad.parts.len = MSGK_PARTS_MAX + 1;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));
	bad = row;
	bad.lighting.len = 3;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	memset (&ps, 0, sizeof(ps));
	set_part (&ps.model_parts[0], 6, 0, 0);
	MSG_KpnpPlayerRow (&prow, &ps, &pmw, NULL);
	prow.parts.len--;
	TEST_CHECK (!MSG_KpnpRowPlayer (&prow, &ps, &pmw));
}

/*
==============================================================================

protocol 32's part write

==============================================================================
*/

// MSG_WriteModelParts from parts to parts gives the bytes, written here as protocol 32 lays them out
static void check_parts_bytes (const model_part_t *from, const model_part_t *to, const byte *expect, int len)
{
	byte		data[MSGK_PARTS_MAX];
	sizebuf_t	sb;

	SZ_Init (&sb, data, sizeof(data));
	MSG_WriteModelParts (&sb, from, to, false);
	TEST_CHECK_ (sb.cursize == len && !memcmp (data, expect, len), "%d bytes, expected %d", sb.cursize, len);
}

static void test_parts_bytes (void)
{
	static model_part_t	from[MAX_MODEL_PARTS], to[MAX_MODEL_PARTS];
	static const byte	none[] = {0x00};
	static const byte	one[] = {0x01, 0x05, 0x05, 0x01, 0x01};
	static const byte	hidden[] = {0x04, 0x02, 0x03};
	static const byte	two[] = {0x81, 0x07, 0x02, 0x80, 0xff, 9, 9, 9, 9, 9, 9, 9, 9, 0x01, 0xff};
	static const byte	skins[] = {0x02, 0x04, 0x24, 0x06, 0x01};

	TEST_CASE ("no part");
	check_parts_bytes (from, to, none, sizeof(none));

	TEST_CASE ("one part: a model and a skin");
	to[0].modelindex = 5;
	to[0].skinnum[0] = 1;
	check_parts_bytes (from, to, one, sizeof(one));

	TEST_CASE ("hidden objects only");
	memset (to, 0, sizeof(to));
	to[2].invisible_objects = 3;
	check_parts_bytes (from, to, hidden, sizeof(hidden));

	TEST_CASE ("the first and the last part");
	memset (to, 0, sizeof(to));
	to[0].modelindex = 2;
	to[0].invisible_objects = 0x80;
	memset (to[0].skinnum, 9, MAX_MODELPART_OBJECTS);
	to[7].modelindex = 255;
	check_parts_bytes (from, to, two, sizeof(two));

	TEST_CASE ("skins changed against a base");
	memset (to, 0, sizeof(to));
	from[1].modelindex = to[1].modelindex = 3;
	from[1].skinnum[2] = 4;
	to[1].skinnum[2] = 6;
	to[1].skinnum[5] = 1;
	check_parts_bytes (from, to, skins, sizeof(skins));
}

// a run holding one part with model index index, written and read as parts.wide, is the bytes given
static void check_wide_index (int index, const byte *expect, int len)
{
	static model_part_t	none[MAX_MODEL_PARTS], to[MAX_MODEL_PARTS], back[MAX_MODEL_PARTS];
	byte				data[MSGK_PARTS_WIDE_MAX];
	sizebuf_t			sb;

	TEST_CASE_ ("index %d", index);
	memset (to, 0, sizeof(to));
	to[0].modelindex = index;
	SZ_Init (&sb, data, sizeof(data));
	MSG_WriteModelParts (&sb, none, to, true);
	TEST_CHECK_ (sb.cursize == len && !memcmp (data, expect, len), "%d bytes, expected %d", sb.cursize, len);
	memset (back, 0, sizeof(back));
	sb.readcount = 0;
	MSG_ReadModelParts (&sb, back, true);
	TEST_CHECK (sb.readcount == sb.cursize && back[0].modelindex == index);
}

// the bytes of a run of parts as parts.wide has them: protocol 32's, each model index a varint of groups of seven bits
static void test_wide_parts_bytes (void)
{
	static const byte	b300[] = {0x01, 0x01, 0xac, 0x02};
	static const byte	b127[] = {0x01, 0x01, 0x7f};
	static const byte	b128[] = {0x01, 0x01, 0x80, 0x01};
	static const byte	bmax[] = {0x01, 0x01, 0xff, 0xff, 0xff, 0xff, 0x07};

	check_wide_index (300, b300, sizeof(b300));
	check_wide_index (127, b127, sizeof(b127));
	check_wide_index (128, b128, sizeof(b128));
	check_wide_index (INT_MAX, bmax, sizeof(bmax));
}

// an entity's and the player's row with parts a byte cannot hold: the parts go in the wide run, the other is empty, and
// they read back; a row of a level without wide tables never has the wide run
static void test_wide_rows (void)
{
	static entity_state_t	s, back;
	static msgk_entity_t	row;
	static player_state_t	ps, pback;
	static msgk_player_t	prow;
	pmwide_t				pmw = {{0}};
	unsigned				bits;
	int						i;

	TEST_CASE ("entity, some parts");
	memset (&s, 0, sizeof(s));
	s.num_parts = 3;
	set_part (&s.model_parts[0], 300, 0, 1);
	set_part (&s.model_parts[1], 5, 2, 1);
	set_part (&s.model_parts[2], INT_MAX - 1, 0, 7);	// the last entry of every_index's model table
	MSG_KpnpEntityRow (&row, &s, every_index);
	TEST_CHECK (row.parts.len == 0 && row.wparts.len > 0);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits));
	TEST_CHECK (back.num_parts == s.num_parts && parts_equal (back.model_parts, s.model_parts));

	TEST_CASE ("entity, the longest run");
	s.num_parts = MAX_MODEL_PARTS;
	for (i = 0; i < MAX_MODEL_PARTS; i++)
		set_part (&s.model_parts[i], INT_MAX - 1 - i, 0x80 >> i, 1 + i * MAX_MODELPART_OBJECTS);
	MSG_KpnpEntityRow (&row, &s, every_index);
	TEST_CHECK_ (row.wparts.len == MSGK_PARTS_WIDE_MAX, "%u bytes", row.wparts.len);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits) && parts_equal (back.model_parts, s.model_parts));

	TEST_CASE ("entity, no parts");
	memset (&s, 0, sizeof(s));
	MSG_KpnpEntityRow (&row, &s, every_index);
	TEST_CHECK (row.parts.len == 0 && row.wparts.len == 0);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits) && !back.num_parts);

	TEST_CASE ("entity, a classic level after a wide one");
	s.num_parts = 1;
	set_part (&s.model_parts[0], 12, 0, 0);
	MSG_KpnpEntityRow (&row, &s, every_index);
	MSG_KpnpEntityRow (&row, &s, NULL);
	TEST_CHECK (row.parts.len > 0 && row.wparts.len == 0);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits) && parts_equal (back.model_parts, s.model_parts));

	TEST_CASE ("player");
	memset (&ps, 0, sizeof(ps));
	for (i = 0; i < MAX_MODEL_PARTS; i++)
		set_part (&ps.model_parts[i], 300 + i, i, 9);
	MSG_KpnpPlayerRow (&prow, &ps, &pmw, every_index);
	TEST_CHECK (prow.parts.len == 0 && prow.wparts.len > 0);
	TEST_CHECK (MSG_KpnpRowPlayer (&prow, &pback, &pmw) && parts_equal (pback.model_parts, ps.model_parts));
	MSG_KpnpPlayerRow (&prow, &ps, &pmw, NULL);
	TEST_CHECK (prow.wparts.len == 0 && prow.parts.len > 0);
}

// a wide run that is not what the writer writes is refused, and so is a row that holds both runs
static void test_wide_refusals (void)
{
	static entity_state_t	s, back;
	static msgk_entity_t	row, bad;
	static player_state_t	ps, pback;
	static msgk_player_t	prow, pbad;
	pmwide_t				pmw = {{0}};
	unsigned				bits;
	// a count of one part, the part mask, the part's mask for its model, then the model index
	static const byte		sixth[] = {1, 1, 1, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00};
	static const byte		above[] = {1, 1, 1, 0xff, 0xff, 0xff, 0xff, 0x08};
	static const byte		cut[] = {1, 1, 1, 0xac};
	static const byte		longer[] = {1, 1, 1, 0xac, 0x82, 0x00};		// 300 in three bytes, not its fewest
	static const byte		good[] = {1, 1, 1, 0xac, 0x02};

	memset (&s, 0, sizeof(s));
	s.num_parts = 1;
	set_part (&s.model_parts[0], 300, 0, 0);
	MSG_KpnpEntityRow (&row, &s, every_index);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits));

	TEST_CASE ("both runs");
	bad = row;
	bad.parts.len = 1;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	TEST_CASE ("a run longer than its room");
	bad = row;
	bad.wparts.len = MSGK_PARTS_WIDE_MAX + 1;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	TEST_CASE ("a run that ends early or runs on");
	bad = row;
	bad.wparts.len--;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));
	bad = row;
	bad.wparts.data[bad.wparts.len++] = 0;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	TEST_CASE ("an index of a sixth byte");
	bad = row;
	memcpy (bad.wparts.data, sixth, sizeof(sixth));
	bad.wparts.len = sizeof(sixth);
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	TEST_CASE ("an index above INT_MAX");
	bad = row;
	memcpy (bad.wparts.data, above, sizeof(above));
	bad.wparts.len = sizeof(above);
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	TEST_CASE ("an index cut short");
	bad = row;
	memcpy (bad.wparts.data, cut, sizeof(cut));
	bad.wparts.len = sizeof(cut);
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	TEST_CASE ("an index not in its fewest bytes");
	bad = row;
	memcpy (bad.wparts.data, longer, sizeof(longer));
	bad.wparts.len = sizeof(longer);
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	TEST_CASE ("the same bytes whole");
	bad = row;
	memcpy (bad.wparts.data, good, sizeof(good));
	bad.wparts.len = sizeof(good);
	TEST_CHECK (MSG_KpnpRowEntity (&bad, &back, &bits) && back.model_parts[0].modelindex == 300);

	TEST_CASE ("a part count past the parts, read back as it is");
	bad = row;
	bad.wparts.data[0] = MAX_MODEL_PARTS + 1;
	TEST_CHECK (MSG_KpnpRowEntity (&bad, &back, &bits) && back.num_parts == MAX_MODEL_PARTS + 1);
	bad.wparts.data[0] = 255;
	TEST_CHECK (MSG_KpnpRowEntity (&bad, &back, &bits) && back.num_parts == 255);

	TEST_CASE ("the player");
	memset (&ps, 0, sizeof(ps));
	set_part (&ps.model_parts[0], 300, 0, 0);
	MSG_KpnpPlayerRow (&prow, &ps, &pmw, every_index);
	TEST_CHECK (MSG_KpnpRowPlayer (&prow, &pback, &pmw));
	pbad = prow;
	pbad.parts.len = 1;
	TEST_CHECK (!MSG_KpnpRowPlayer (&pbad, &pback, &pmw));
	pbad = prow;
	pbad.wparts.len--;
	TEST_CHECK (!MSG_KpnpRowPlayer (&pbad, &pback, &pmw));
}

/*
==============================================================================

GAMEDATA (9.3)

==============================================================================
*/

// a buffer that reads the GAMEDATA items of body
static void gamedata_reader (sizebuf_t *sb, const byte *body, int len)
{
	SZ_Init (sb, (byte *)body, len);	// read, never written
	sb->cursize = len;
	sb->item = MSG_KpnpGameDataItem;
}

// A.2's GAMEDATA body after its serial: a byte 4, a byte 10, the position (30000, -1, 12) and the direction 5, written
// by the write calls into a buffer with a log, and read back
static void test_gamedata_unit (void)
{
	static const byte	expect[] = {0x01, 0x08, 0x01, 0x14, 0x06, 0x80, 0xa6, 0x1d, 0x0f, 0xc0, 0x01, 0x07, 0x05};
	msgitem_t			items[8];
	msglog_t			log;
	sizebuf_t			sb, rd;
	byte				data[64], out[64];
	vec3_t				pos = {30000, -1, 12}, dir;
	int					len;

	SZ_Init (&sb, data, sizeof(data));
	memset (&log, 0, sizeof(log));
	log.item = items;
	log.max = 8;
	sb.log = &log;
	MSG_WriteByte (&sb, 4);
	MSG_WriteByte (&sb, 10);
	MSG_WritePos (&sb, pos);
	MSG_WriteDir (&sb, bytedirs[5]);
	len = MSG_KpnpGameData (&log, out, sizeof(out));
	TEST_CHECK_ (len == sizeof(expect) && !memcmp (out, expect, sizeof(expect)), "%d bytes", len);

	gamedata_reader (&rd, out, len);
	TEST_CHECK (MSG_ReadByte (&rd) == 4);
	TEST_CHECK (MSG_ReadByte (&rd) == 10);
	MSG_ReadPos (&rd, pos);
	TEST_CHECK (pos[0] == 30000 && pos[1] == -1 && pos[2] == 12);
	MSG_ReadDir (&rd, dir);
	TEST_CHECK (VectorCompare (dir, bytedirs[5]));
	TEST_CHECK (rd.readcount == rd.cursize);

	TEST_CASE ("too small, unusable, a position GAMEDATA cannot carry");
	TEST_CHECK (MSG_KpnpGameData (&log, out, (int)sizeof(expect) - 1) == -1);
	log.unusable = true;
	TEST_CHECK (MSG_KpnpGameData (&log, out, sizeof(out)) == -1);
	SZ_Clear (&sb);
	TEST_CHECK (MSG_KpnpGameData (&log, out, sizeof(out)) == 0);
	pos[1] = 268435456;		// 2^31 eighths
	MSG_WritePos (&sb, pos);
	TEST_CHECK (MSG_KpnpGameData (&log, out, sizeof(out)) == -1);
}

// A.2: integer items wider than the layout's value keep their low bits; strings and floats come back as written
static void test_gamedata_items (void)
{
	static const byte	wide[] = {0x01, 0xd8, 0x04, 0x01, 0x01, 0x02, 0xe0, 0xc5, 0x08};
	static const byte	other[] = {0x05, 'h', 'i', 0x00, 0x04, 0x00, 0x00, 0xc0, 0x3f, 0x08, 0x40, 0x03, 0x01};
	sizebuf_t			rd;

	gamedata_reader (&rd, wide, sizeof(wide));
	TEST_CHECK (MSG_ReadByte (&rd) == 44);
	TEST_CHECK (MSG_ReadByte (&rd) == 255);
	TEST_CHECK (MSG_ReadShort (&rd) == 4464);
	TEST_CHECK (rd.readcount == rd.cursize);

	gamedata_reader (&rd, other, sizeof(other));
	TEST_CHECK (!strcmp (MSG_ReadString (&rd), "hi") && MSG_ReadFloat (&rd) == 1.5f);
	TEST_CHECK (MSG_ReadAngle (&rd) == 90 && MSG_ReadLong (&rd) == -1);
	TEST_CHECK (rd.readcount == rd.cursize);
}

// a GAMEDATA body the reader refuses: a protocol error, with protocol 32's read past the end
static void check_refused (const char *what, const byte *body, int len, qboolean position)
{
	sizebuf_t	rd;
	vec3_t		pos;

	TEST_CASE (what);
	gamedata_reader (&rd, body, len);
	if (position)
		MSG_ReadPos (&rd, pos);
	else
		MSG_ReadByte (&rd);
	TEST_CHECK (rd.readcount == rd.cursize + 1);
}

static void test_gamedata_refusals (void)
{
	static const byte	pos_2_31[] = {0x06, 0x00, 0x80, 0x80, 0x80, 0x80, 0x10, 0x00};
	static const byte	pos_below[] = {0x06, 0x81, 0x80, 0x80, 0x80, 0x10, 0x00, 0x00};
	static const byte	longs_2_31[] = {0x03, 0x00, 0x03, 0x80, 0x80, 0x80, 0x80, 0x10, 0x03, 0x00};
	static const byte	byte_2_31[] = {0x01, 0x80, 0x80, 0x80, 0x80, 0x10};
	static const byte	kind_9[] = {0x09, 0x00};
	static const byte	kind_0[] = {0x00, 0x00};
	static const byte	cut_short[] = {0x02};
	static const byte	pos_cut[] = {0x06, 0x00, 0x00};
	static const byte	no_zero[] = {0x05, 'a'};
	static const byte	two_forms[] = {0x01, 0x80, 0x00};	// a varint not in its one form
	static const byte	pos_bytes[] = {0x01, 0x00, 0x01, 0x00, 0x01, 0x00};
	sizebuf_t			rd;

	check_refused ("a coordinate at 2^31", pos_2_31, sizeof(pos_2_31), true);
	check_refused ("a coordinate below -2^31", pos_below, sizeof(pos_below), true);
	check_refused ("a long at 2^31 as a coordinate", longs_2_31, sizeof(longs_2_31), true);
	check_refused ("an integer at 2^31", byte_2_31, sizeof(byte_2_31), false);
	check_refused ("kind 9", kind_9, sizeof(kind_9), false);
	check_refused ("kind 0", kind_0, sizeof(kind_0), false);
	check_refused ("cut short", cut_short, sizeof(cut_short), false);
	check_refused ("a position cut short", pos_cut, sizeof(pos_cut), true);
	check_refused ("a string with no zero", no_zero, sizeof(no_zero), false);
	check_refused ("a varint in a second form", two_forms, sizeof(two_forms), false);
	check_refused ("bytes as a position", pos_bytes, sizeof(pos_bytes), true);
	check_refused ("a position as a byte", pos_cut, sizeof(pos_cut), false);

	TEST_CASE ("past the last item");
	gamedata_reader (&rd, kind_0 + 1, 0);
	TEST_CHECK (MSG_ReadByte (&rd) == -1 && rd.readcount == 1);
}

/*
==============================================================================

the lights

==============================================================================
*/

// a description as the one of KP_lights with entries entries, its values at most length bytes
static qboolean light_desc (const kpnp_table_desc *d, uint64_t entries, uint64_t length)
{
	return d->id.v == MSGK_T_LIGHTS && d->entries == entries && d->length == length && !strcmp (d->name, "KP_lights");
}

// KP_lights is declared only for light entries above 0: after the strings' tables and KP_part_layouts, as they are
// without it, with number 13, those entries and the level's longest entry as its length; with none the descriptions
// are those of a level without lights, byte for byte. It is found by its name as a table that holds no configuration
// string (first -1), and is not one of the strings' tables
static void test_light_tables (void)
{
	static kpnp_table_desc	classic[16];
	static const int		entries[] = {1, KL_TABLE_ENTRIES};
	const kpnp_table_desc	*desc;
	const msgk_table_t		*t, *tables;
	int						num, i;
	size_t					n, k;

	tables = MSG_KpnpTables (&num);
	desc = MSG_KpnpTableDescs (NULL, NULL, &n);
	TEST_ASSERT (n == (size_t)num && n < 16);
	memcpy (classic, desc, n * sizeof(classic[0]));

	TEST_CASE ("no lights");
	desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){0, 0, KL_ENTRY_MAX, 0}, &n);
	TEST_CHECK (n == (size_t)num && !memcmp (desc, classic, n * sizeof(classic[0])));
	desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){3, 0, KL_ENTRY_MAX, 0}, &n);
	TEST_CHECK (n == (size_t)num + 1 && layout_desc (&desc[num], 3));

	for (k = 0; k < sizeof(entries) / sizeof(entries[0]); k++)
	{
		TEST_CASE_ ("%d entries", entries[k]);
		desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){0, entries[k], KL_TEXT_MIN, 0}, &n);
		TEST_CHECK (n == (size_t)num + 1 && !memcmp (desc, classic, num * sizeof(classic[0])));
		TEST_CHECK (light_desc (&desc[num], (uint64_t)entries[k], KL_TEXT_MIN));
		desc = MSG_KpnpTableDescs (NULL, &(msgk_game_sizes_t){PL_TABLE_ENTRIES, entries[k], KL_ENTRY_MAX, 0}, &n);
		TEST_CHECK (n == (size_t)num + 2 && !memcmp (desc, classic, num * sizeof(classic[0])));
		TEST_CHECK (layout_desc (&desc[num], PL_TABLE_ENTRIES));
		TEST_CHECK (light_desc (&desc[num + 1], (uint64_t)entries[k], KL_ENTRY_MAX));
	}

	t = MSG_KpnpTableNamed ("KP_lights");
	TEST_CHECK (t && t->table == MSGK_T_LIGHTS && t->first == -1 && t->count == KL_TABLE_ENTRIES && t->length == 0
		&& !t->rt);
	for (i = 0; i < num; i++)
		TEST_CHECK_ (tables[i].table != MSGK_T_LIGHTS && strcmp (tables[i].name, "KP_lights"), "%s", tables[i].name);
	TEST_CHECK (MSG_KpnpTableNamed ("KP_light") == NULL);
}

// with MSGK_DECLARE_LIGHT the entity class ends with KP_light, an unsigned integer of encoding 0 bound to the row's
// byte, then the old origin's fields, after whatever else a level declares (nothing, each other group, all three, and
// with parts.wide), so after KP_part_layout when both are declared; without it the classes are as a level without
// lights declares them
static void test_light_classes (void)
{
	static const char	both[] = ",KP_part_layout:0.0.0,KP_light:0.0.0";
	static const int	others[] = {0, MSGK_DECLARE_DIRECTION, MSGK_DECLARE_SHAPE, MSGK_DECLARE_LAYOUT,
		MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE | MSGK_DECLARE_LAYOUT,
		MSGK_DECLARE_WIDEPARTS | MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE | MSGK_DECLARE_LAYOUT};
	static char			text[2048];
	const kpnp_class_desc	*desc;
	size_t				num;

	CheckFieldAppended (MSGK_DECLARE_LIGHT, ",KP_light:0.0.0", others, sizeof(others) / sizeof(others[0]),
		LIGHT_FIELDS, offsetof (msgk_entity_t, light));
	desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, MSGK_DECLARE_LAYOUT | MSGK_DECLARE_LIGHT, &num);
	TEST_ASSERT (num == 4);
	MSG_KpnpClassText (&desc[2], text, sizeof(text));
	cut_fresh (text);
	TEST_CHECK (strlen (text) > sizeof(both) && !strcmp (text + strlen (text) - (sizeof(both) - 1), both));
}

// MSG_KpnpEntityRow stages light number 0; over a connection whose level declares every group of the entity
// extension the client reads a row's light number as the server staged it, and a client of 1.23.0's bindings reads
// the same rows from a level that declares the light as from one that declares nothing
static void test_light_wire (void)
{
	static entity_state_t	s;
	static msgk_player_t	player;
	static msgk_entity_t	row;
	static byte				with[sizeof(msgk_entity_t)], without[sizeof(msgk_entity_t)];	// the rows read, bytewise
	static wire_t			wire;

	memset (&s, 0, sizeof(s));
	memset (&row, 0xA5, sizeof(row));
	MSG_KpnpEntityRow (&row, &s, NULL);
	TEST_CHECK (row.light == 0);

	wire_player (&player);
	lib_declare = MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE | MSGK_DECLARE_LAYOUT | MSGK_DECLARE_LIGHT;
	wire_entity = &row;
	TEST_CASE ("light 255");
	direction_entity (&row, true, 30, -90);
	row.part_layout = 7;
	row.light = 255;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (wire.entity.light == 255 && wire.entity.part_layout == 7 && wire.entity.direction_set == 1);

	TEST_CASE ("none");
	row.light = 0;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.read && wire.entity_read && !wire.closed);
	TEST_CHECK (wire.entity.light == 0 && wire.entity.part_layout == 7);

	TEST_CASE ("1.23.0's bindings");
	row.light = 9;
	lib_binds = old_binds (&lib_num_binds);
	lib_declare = 0;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.bound && wire.read && wire.entity_read && !wire.closed);
	memcpy (without, &wire.entity, sizeof(without));
	lib_declare = MSGK_DECLARE_LIGHT;
	wire_run (0, 0, &player, &wire);
	TEST_CHECK (wire.bound && wire.read && wire.entity_read && !wire.closed);
	memcpy (with, &wire.entity, sizeof(with));
	TEST_CHECK (wire.entity.light == 0 && !memcmp (with, without, sizeof(with)));

	wire_entity = NULL;
	lib_binds = NULL;
	lib_num_binds = 0;
	lib_declare = 0;
}

/*
==============================================================================

the HUD elements (game/kp_hud.h): the classes, the rows, the HELLO offer

==============================================================================
*/

// without MSGK_DECLARE_HUD a level declares the four classes; with it the same four, byte for byte, then the HUD's
// two, numbered 5 and 6 and found by name, each field as the header lists it
static void test_hud_classes (void)
{
	static const char		elem_expect[] =
		"KP_hud.id:0.0.0,KP_hud.kind:0.0.0,KP_hud.anchor:0.0.0,KP_hud.x:0.1.0,KP_hud.y:0.1.0,KP_hud.width:0.0.0,"
		"KP_hud.height:0.0.0,KP_hud.depth:0.0.0,KP_hud.colour:0.0.0,KP_hud.align:0.0.0,KP_hud.text_scale:0.0.0,"
		"KP_hud.flags:0.0.0,KP_hud.picture:0.4.3,KP_hud.column.0:0.1.0,KP_hud.column.1:0.1.0,KP_hud.column.2:0.1.0,"
		"KP_hud.column.3:0.1.0,KP_hud.column.4:0.1.0,KP_hud.column.5:0.1.0,KP_hud.column.6:0.1.0,"
		"KP_hud.column.7:0.1.0,KP_hud.column_align.0:0.0.0,KP_hud.column_align.1:0.0.0,KP_hud.column_align.2:0.0.0,"
		"KP_hud.column_align.3:0.0.0,KP_hud.column_align.4:0.0.0,KP_hud.column_align.5:0.0.0,"
		"KP_hud.column_align.6:0.0.0,KP_hud.column_align.7:0.0.0";
	static const char		content_expect[] =
		"KP_hud.id:0.0.0,KP_hud.slot:0.0.0,KP_hud.source:0.0.0,KP_hud.number:0.1.0,KP_hud.text:2.0.1023";
	const kpnp_class_desc	*desc;
	kpnp_class_desc			four[4];
	size_t					num;
	char					text[2048];

	desc = MSG_KpnpClasses (3, 16, 0, &num);
	TEST_ASSERT (num == 4);
	memcpy (four, desc, sizeof(four));
	desc = MSG_KpnpClasses (3, 16, MSGK_DECLARE_HUD, &num);
	TEST_ASSERT (num == 6);
	TEST_CHECK (!memcmp (desc, four, sizeof(four)));
	TEST_CHECK (desc[4].id.v == MSGK_HUD_ELEMENT && !strcmp (desc[4].name, "KP_hud_element"));
	TEST_CHECK (desc[5].id.v == MSGK_HUD_CONTENT && !strcmp (desc[5].name, "KP_hud_content"));
	TEST_CHECK (desc[4].row_size == sizeof(msgk_hudelem_t) && desc[5].row_size == sizeof(msgk_hudcontent_t));
	MSG_KpnpClassText (&desc[4], text, sizeof(text));
	TEST_CHECK_ (!strcmp (text, elem_expect), "%s", text);
	MSG_KpnpClassText (&desc[5], text, sizeof(text));
	TEST_CHECK_ (!strcmp (text, content_expect), "%s", text);
	// the flags this engine does not have declare nothing
	desc = MSG_KpnpClasses (3, 16, ~(MSGK_DECLARE_WIDEPARTS | MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE
		| MSGK_DECLARE_LAYOUT | MSGK_DECLARE_LIGHT | MSGK_DECLARE_SOUND | MSGK_DECLARE_HUD), &num);
	TEST_CHECK (num == 4 && !memcmp (desc, four, sizeof(four)));

	TEST_CHECK (MSG_KpnpClassNumber ("KP_hud_element") == MSGK_HUD_ELEMENT);
	TEST_CHECK (MSG_KpnpClassNumber ("KP_hud_content") == MSGK_HUD_CONTENT);
	TEST_CHECK (MSG_KpnpClassNumber ("kp.sound") == MSGK_SOUND && MSG_KpnpClassNumber ("KP_hud") == 0);
}

// a class's greatest event record by 9.1's rule: 3 + 37 + 10 bytes, ten for a field of form 0, a byte run's greatest
// length and its length's varint
static size_t hud_record_max (const kpnp_class_desc *c)
{
	size_t	i, size = 3 + 37 + 10;

	for (i = 0; i < c->field_count; i++)
		size += c->fields[i].form == 0 ? 10 : (size_t)c->fields[i].param + (c->fields[i].param < 128 ? 1 : 2);
	return size;
}

// every HUD record fits the least max_message 4.5 allows, so the library never refuses one for its size: 340 bytes
// for an element, 1115 for a slot
static void test_hud_record_size (void)
{
	const kpnp_class_desc	*desc;
	size_t					num;

	desc = MSG_KpnpClasses (0, 0, MSGK_DECLARE_HUD, &num);
	TEST_ASSERT (num == 6);
	TEST_CHECK_ (hud_record_max (&desc[4]) == 340, "%d", (int)hud_record_max (&desc[4]));
	TEST_CHECK_ (hud_record_max (&desc[5]) == 1115, "%d", (int)hud_record_max (&desc[5]));
	TEST_CHECK (hud_record_max (&desc[5]) <= 4096 - 32);
}

// an element with every field at its lower limit (low) or its upper one
static kp_hud_element_t hud_element (qboolean low)
{
	kp_hud_element_t	e;
	int					i;

	memset (&e, 0, sizeof(e));
	e.size = (int32_t)sizeof(e);
	e.kind = low ? KP_HUD_KIND_TEXT : KP_HUD_KIND_NUMBER;
	e.anchor = low ? KP_HUD_ANCHOR_TOP_LEFT : KP_HUD_ANCHOR_BOTTOM_RIGHT;
	e.x = e.y = low ? -KP_HUD_REACH : KP_HUD_REACH;
	e.width = e.height = low ? 0 : KP_HUD_REACH;
	e.depth = low ? 0 : KP_HUD_DEPTH_MAX;
	e.colour = low ? 0 : 0xffffffffu;
	e.align = low ? KP_HUD_ALIGN_LEFT : KP_HUD_ALIGN_RIGHT;
	e.text_scale = low ? KP_HUD_TEXT_SCALE_MIN : KP_HUD_TEXT_SCALE_MAX;
	e.flags = low ? 0 : KP_HUD_FLAGS_ALL;
	e.picture = low ? 0 : MAX_IMAGES - 1;
	for (i = 0; i < KP_HUD_COLUMNS; i++)
	{
		e.column_x[i] = (int16_t)(low ? -KP_HUD_REACH : KP_HUD_REACH);
		e.column_align[i] = low ? KP_HUD_ALIGN_LEFT : KP_HUD_ALIGN_RIGHT;
	}
	return e;
}

// an element row and back gives the element and its id, every field at its limits, a removal (kind 0) too
static void test_hud_element_rows (void)
{
	kp_hud_element_t	e, back;
	msgk_hudelem_t		row;
	int32_t				id;
	int					k;

	for (k = 0; k < 3; k++)
	{
		TEST_CASE (k == 0 ? "low" : k == 1 ? "high" : "removed");
		e = hud_element (k == 0);
		if (k == 2)
		{
			memset (&e, 0, sizeof(e));
			e.size = (int32_t)sizeof(e);
		}
		MSG_KpnpHudElementRow (&row, k ? INT32_MAX : 0, &e);
		TEST_CHECK (MSG_KpnpRowHudElement (&row, &id, &back));
		TEST_CHECK (id == (k ? INT32_MAX : 0) && !memcmp (&back, &e, sizeof(e)));
	}
}

// a reader refuses a row whose unsigned field passes INT32_MAX where the element holds a signed one, each field in
// turn; the colour and the flags are unsigned in the element too and take any 32 bits
static void test_hud_element_refusals (void)
{
	static const size_t	at[] = {offsetof (msgk_hudelem_t, id), offsetof (msgk_hudelem_t, width),
		offsetof (msgk_hudelem_t, height), offsetof (msgk_hudelem_t, depth), offsetof (msgk_hudelem_t, text_scale),
		offsetof (msgk_hudelem_t, picture)};
	const uint32_t		past = (uint32_t)INT32_MAX + 1u, most = UINT32_MAX;
	kp_hud_element_t	e = hud_element (false), back;
	msgk_hudelem_t		good, row;
	int32_t				id;
	size_t				i;

	MSG_KpnpHudElementRow (&good, 1, &e);
	for (i = 0; i < sizeof(at) / sizeof(at[0]); i++)
	{
		TEST_CASE_ ("field at %d", (int)at[i]);
		row = good;
		memcpy ((byte *)&row + at[i], &past, sizeof(past));
		TEST_CHECK (!MSG_KpnpRowHudElement (&row, &id, &back));
		memcpy ((byte *)&row + at[i], &most, sizeof(most));
		TEST_CHECK (!MSG_KpnpRowHudElement (&row, &id, &back));
	}
	row = good;
	row.colour = row.flags = most;
	TEST_CHECK (MSG_KpnpRowHudElement (&row, &id, &back) && back.colour == most && back.flags == most);
}

// a slot row and back gives the slot, its id and number, every field at its limits, its text pointing into the row;
// a row whose id, slot or source passes INT32_MAX, or whose text is longer than KP_HUD_TEXT_MAX, is refused
static void test_hud_content_rows (void)
{
	static char					text[KP_HUD_TEXT_MAX];
	static msgk_hudcontent_t	row, bad;
	hudslot_t					s;
	const char					*back;
	uint32_t					len;
	int32_t						id, number;
	int							slot, source;

	memset (text, 'x', sizeof(text));
	memset (&s, 0, sizeof(s));
	s.source = KP_HUD_SOURCE_CLOCK;
	s.number = INT32_MIN;
	s.text = text;
	s.len = KP_HUD_TEXT_MAX;
	MSG_KpnpHudContentRow (&row, INT32_MAX, KP_HUD_SLOTS - 1, &s);
	TEST_CHECK (MSG_KpnpRowHudContent (&row, &id, &slot, &source, &number, &back, &len));
	TEST_CHECK (id == INT32_MAX && slot == KP_HUD_SLOTS - 1 && source == KP_HUD_SOURCE_CLOCK);
	TEST_CHECK (number == INT32_MIN && len == KP_HUD_TEXT_MAX && back == (const char *)row.text.data);
	TEST_CHECK (!memcmp (back, text, KP_HUD_TEXT_MAX));

	memset (&s, 0, sizeof(s));
	s.number = INT32_MAX;
	MSG_KpnpHudContentRow (&row, 0, 0, &s);
	TEST_CHECK (MSG_KpnpRowHudContent (&row, &id, &slot, &source, &number, &back, &len));
	TEST_CHECK (id == 0 && slot == 0 && source == KP_HUD_SOURCE_NUMBER && number == INT32_MAX && !len);

	bad = row;
	bad.id = (uint32_t)INT32_MAX + 1u;
	TEST_CHECK (!MSG_KpnpRowHudContent (&bad, &id, &slot, &source, &number, &back, &len));
	bad = row;
	bad.slot = UINT32_MAX;
	TEST_CHECK (!MSG_KpnpRowHudContent (&bad, &id, &slot, &source, &number, &back, &len));
	bad = row;
	bad.source = (uint32_t)INT32_MAX + 1u;
	TEST_CHECK (!MSG_KpnpRowHudContent (&bad, &id, &slot, &source, &number, &back, &len));
	bad = row;
	bad.text.len = KP_HUD_TEXT_MAX + 1;
	TEST_CHECK (!MSG_KpnpRowHudContent (&bad, &id, &slot, &source, &number, &back, &len));
}

// over a connection the library carries both records: what the client reads back is what the server set
static void test_hud_library_carries (void)
{
	static wire_t			wire;
	static msgk_player_t	player;
	static msgk_hudelem_t	elem;
	static msgk_hudcontent_t	content;
	static player_state_t	ps;
	static char				text[] = "1\tKiera\t0:42.5";
	pmwide_t				pmw = {{0}};
	kp_hud_element_t		e = hud_element (false), back;
	hudslot_t				s;
	const char				*back_text;
	uint32_t				back_len;
	int32_t					id, number;
	int						slot, source;

	memset (&ps, 0, sizeof(ps));
	MSG_KpnpPlayerRow (&player, &ps, &pmw, false);
	MSG_KpnpHudElementRow (&elem, 12, &e);
	memset (&s, 0, sizeof(s));
	s.number = -5;
	s.text = text;
	s.len = (uint32_t)strlen (text);
	MSG_KpnpHudContentRow (&content, 12, 3, &s);

	memset (&wire, 0, sizeof(wire));
	wire.hud_elem = &elem;
	wire.hud_content = &content;
	lib_declare = MSGK_DECLARE_HUD;
	wire_run (0, 0, &player, &wire);
	lib_declare = 0;
	TEST_ASSERT (wire.hud_read == 2 && !wire.closed);
	TEST_CHECK (MSG_KpnpRowHudElement (&wire.elem, &id, &back) && id == 12 && !memcmp (&back, &e, sizeof(e)));
	TEST_CHECK (MSG_KpnpRowHudContent (&wire.content, &id, &slot, &source, &number, &back_text, &back_len) && id == 12
		&& slot == 3);
	TEST_CHECK (source == KP_HUD_SOURCE_NUMBER && number == -5 && back_len == s.len && !memcmp (back_text, text, s.len));
}

// a HELLO whose one active extension is name, with bytes after it
static const kpnp_ev_hello *hud_hello (const char *name, const uint8_t *bytes, size_t n)
{
	static kpnp_ext_info	info;
	static kpnp_ev_hello	hello;

	memset (&info, 0, sizeof(info));
	info.size = sizeof(info);
	info.name.len = (uint8_t)strlen (name);
	snprintf (info.name.text, sizeof(info.name.text), "%s", name);
	info.bytes = kpnp_span_of (bytes, n);
	memset (&hello, 0, sizeof(hello));
	hello.ext = &info;
	hello.ext_count = 1;
	return &hello;
}

// the room after the name: five varints, each within 32 bits, bytes after them ignored; ending early, a varint past
// 32 bits or no such extension give false and a zero room
static void test_hud_room (void)
{
	static const uint8_t	good[] = {0x0e, 0x01, 0x80, 0x02, 0x80, 0x20, 0x80, 0x80, 0x10, 0xff, 0xff};
	static const uint8_t	most[] = {0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0x0f};
	static const uint8_t	past[] = {0, 0, 0, 0, 0x80, 0x80, 0x80, 0x80, 0x10};
	static const hudroom_t	zero;
	hudroom_t				room;

	TEST_CHECK (Netkpnp_HudRoom (hud_hello (KP_HUD_DRAFT1, good, 9), &room));
	TEST_CHECK (room.kinds == HUD_CLIENT_KINDS && room.sources == HUD_CLIENT_SOURCES);
	TEST_CHECK (room.elements == HUD_CLIENT_ELEMENTS && room.slots == HUD_CLIENT_SLOTS && room.text == HUD_CLIENT_TEXT);
	TEST_CHECK (Netkpnp_HudRoom (hud_hello (KP_HUD_DRAFT1, good, sizeof(good)), &room) && room.text == HUD_CLIENT_TEXT);
	TEST_CHECK (Netkpnp_HudRoom (hud_hello (KP_HUD_DRAFT1, most, sizeof(most)), &room) && room.text == UINT32_MAX);

	TEST_CHECK (!Netkpnp_HudRoom (hud_hello (KP_HUD_DRAFT1, good, 6), &room) && !memcmp (&room, &zero, sizeof(room)));
	TEST_CHECK (!Netkpnp_HudRoom (hud_hello (KP_HUD_DRAFT1, good, 8), &room) && !memcmp (&room, &zero, sizeof(room)));
	TEST_CHECK (!Netkpnp_HudRoom (hud_hello (KP_HUD_DRAFT1, NULL, 0), &room) && !memcmp (&room, &zero, sizeof(room)));
	TEST_CHECK (!Netkpnp_HudRoom (hud_hello (KP_HUD_DRAFT1, past, sizeof(past)), &room)
		&& !memcmp (&room, &zero, sizeof(room)));
	TEST_CHECK (!Netkpnp_HudRoom (hud_hello (NETKPNP_EXT_MOVE_WIDE, good, 9), &room)
		&& !memcmp (&room, &zero, sizeof(room)));
}

// the offers in order, each when its flags are set; only the client's HUD offer carries bytes, and they read back as
// this engine's client's room
static void test_hud_extensions (void)
{
	const kpnp_ext_offer	*o;
	size_t					n, i;
	hudroom_t				room;

	o = Netkpnp_Extensions (0, &n);
	TEST_CHECK (n == 1 && !strcmp (o[0].name, NETKPNP_EXT_MOVE_WIDE));
	o = Netkpnp_Extensions (NETKPNP_OFFER_MOVE_MODES, &n);
	TEST_CHECK (n == 1);
	o = Netkpnp_Extensions (NETKPNP_OFFER_MOVE_ALL | NETKPNP_OFFER_HUD_SERVER, &n);
	TEST_ASSERT (n == 6);
	TEST_CHECK (!strcmp (o[1].name, NETKPNP_EXT_MOVECODE) && !strcmp (o[2].name, NETKPNP_EXT_MOVE_MODES));
	TEST_CHECK (!strcmp (o[3].name, NETKPNP_EXT_MOVE_ORIENTED) && !strcmp (o[4].name, NETKPNP_EXT_MOVE_SPHERE));
	TEST_CHECK (!strcmp (o[5].name, KP_HUD_DRAFT1) && !o[5].bytes.n);
	for (i = 0; i < n; i++)
		TEST_CHECK (o[i].size == sizeof(kpnp_ext_offer) && !o[i].needs_block);

	o = Netkpnp_Extensions (NETKPNP_OFFER_MOVECODE | NETKPNP_OFFER_HUD_CLIENT, &n);
	TEST_ASSERT (n == 3);
	TEST_CHECK (!strcmp (o[1].name, NETKPNP_EXT_MOVECODE) && !strcmp (o[2].name, KP_HUD_DRAFT1) && o[2].bytes.n == 9);
	TEST_CHECK (Netkpnp_HudRoom (hud_hello (KP_HUD_DRAFT1, o[2].bytes.p, o[2].bytes.n), &room));
	TEST_CHECK (room.kinds == HUD_CLIENT_KINDS && room.sources == HUD_CLIENT_SOURCES);
	TEST_CHECK (room.elements == HUD_CLIENT_ELEMENTS && room.slots == HUD_CLIENT_SLOTS && room.text == HUD_CLIENT_TEXT);
}

// kpnp.closed's counts carry the HUD records and those left unsent before the three it ends with
static void test_hud_counts_text (void)
{
	kpnp_conn_stats		st;
	kpnp_conn_summary	sum;
	msgk_level_log_t	level;
	msgk_counts_t		counts;
	char				text[1024];
	const char			*tail = "read_us=0 hud_records=7 hud_unsent=2 stepbacks=0 gaps=0 cut_entities=0";

	memset (&st, 0, sizeof(st));
	memset (&sum, 0, sizeof(sum));
	sum.stats = &st;
	memset (&level, 0, sizeof(level));
	memset (&counts, 0, sizeof(counts));
	counts.hud_records = 7;
	counts.hud_unsent = 2;
	Netkpnp_CountsText (&sum, &level, &counts, text, sizeof(text));
	TEST_CHECK_ (strlen (text) > strlen (tail) && !strcmp (text + strlen (text) - strlen (tail), tail), "%s", text);
}

// the entity class's fresh fields (8.2) are old_origin.x, .y and .z, its last three whatever else a level declares;
// no other field of any class is fresh
static void test_fresh_fields (void)
{
	static const char *const	names[FRESH_FIELDS] = {"old_origin.x", "old_origin.y", "old_origin.z"};
	static const int			declare[] = {0, MSGK_DECLARE_WIDEPARTS, MSGK_DECLARE_DIRECTION, MSGK_DECLARE_SHAPE,
		MSGK_DECLARE_LAYOUT, MSGK_DECLARE_LIGHT, MSGK_DECLARE_SOUND | MSGK_DECLARE_HUD,
		MSGK_DECLARE_WIDEPARTS | MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE | MSGK_DECLARE_LAYOUT | MSGK_DECLARE_LIGHT
		| MSGK_DECLARE_SOUND | MSGK_DECLARE_HUD};
	const kpnp_class_desc		*desc;
	const kpnp_field_desc		*f;
	size_t						num, k, c, i, last;

	for (k = 0; k < sizeof(declare) / sizeof(declare[0]); k++)
	{
		TEST_CASE_ ("declare %d", declare[k]);
		desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, declare[k], &num);
		TEST_ASSERT (num == ((declare[k] & MSGK_DECLARE_HUD) ? 6 : 4));
		for (c = 0; c < num; c++)
		{
			last = desc[c].kind == KPNP_KIND_ENTITY ? desc[c].field_count - FRESH_FIELDS : desc[c].field_count;
			for (i = 0; i < desc[c].field_count; i++)
			{
				f = &desc[c].fields[i];
				if (i < last)
					TEST_CHECK_ (!(f->flags & KPNP_FIELD_FRESH), "%s %s not fresh", desc[c].name, f->bind->name);
				else
					TEST_CHECK_ ((f->flags & KPNP_FIELD_FRESH) && !strcmp (f->bind->name, names[i - last]),
						"%s field %d is %s, fresh", desc[c].name, (int)i, names[i - last]);
			}
		}
	}
}

// MSG_KpnpEntityAfresh: never for an entity that is no beam; for a beam with no row before, one that was no beam, and
// one whose far end (old_origin) moved on any axis; not for a beam whose far end stayed, whatever else moved
static void test_entity_afresh (void)
{
	entity_state_t	before, now;
	int				axis;

	memset (&before, 0, sizeof(before));
	VectorSet (before.origin, 10, 20, 30);
	VectorSet (before.old_origin, 100, 200, 300);
	now = before;

	TEST_CASE ("no beam");
	TEST_CHECK (!MSG_KpnpEntityAfresh (NULL, &now));
	now.old_origin[0] += 64;
	TEST_CHECK (!MSG_KpnpEntityAfresh (&before, &now));
	before.renderfx = RF_BEAM;
	TEST_CHECK (!MSG_KpnpEntityAfresh (&before, &now));

	TEST_CASE ("a beam");
	now = before;
	TEST_CHECK (MSG_KpnpEntityAfresh (NULL, &now));
	TEST_CHECK (!MSG_KpnpEntityAfresh (&before, &now));
	now.origin[2] += 64;
	now.frame = 4;
	TEST_CHECK (!MSG_KpnpEntityAfresh (&before, &now));
	for (axis = 0; axis < 3; axis++)
	{
		TEST_CASE_ ("a beam whose far end moved on axis %d", axis);
		now = before;
		now.old_origin[axis] += 0.125f;
		TEST_CHECK (MSG_KpnpEntityAfresh (&before, &now));
	}

	TEST_CASE ("a beam that was no beam");
	now = before;
	before.renderfx = 0;
	TEST_CHECK (MSG_KpnpEntityAfresh (&before, &now));
}

TEST_LIST =
{
	{ "fields_match", test_fields_match },
	{ "registry", test_registry },
	{ "library_takes", test_library_takes },
	{ "library_takes_wide", test_library_takes_wide },
	{ "classes_counts", test_classes_counts },
	{ "classes_counts_held", test_classes_counts_held },
	{ "state_fields_bound", test_state_fields_bound },
	{ "row_stride", test_row_stride },
	{ "library_takes_state", test_library_takes_state },
	{ "direction_wire", test_direction_wire },
	{ "old_client_same_rows", test_old_client_same_rows },
	{ "shape_wire", test_shape_wire },
	{ "shape_wire_capsule", test_shape_wire_capsule },
	{ "shape_kind_real", test_shape_kind_real },
	{ "layout_wire", test_layout_wire },
	{ "sound_fields", test_sound_fields },
	{ "sound_round_trip", test_sound_round_trip },
	{ "sound_origin_bound", test_sound_origin_bound },
	{ "sound_additions", test_sound_additions },
	{ "tables_named", test_tables_named },
	{ "tables_cover", test_tables_cover },
	{ "table_descs", test_table_descs },
	{ "table_descs_sum", test_table_descs_sum },
	{ "layout_tables", test_layout_tables },
	{ "binding_tables", test_binding_tables },
	{ "entity_rows", test_entity_rows },
	{ "player_rows", test_player_rows },
	{ "player_text", test_player_text },
	{ "entity_text", test_entity_text },
	{ "fresh_fields", test_fresh_fields },
	{ "entity_afresh", test_entity_afresh },
	{ "wide_classes", test_wide_classes },
	{ "player_wide_row", test_player_wide_row },
	{ "player_values", test_player_values },
	{ "row_angles", test_row_angles },
	{ "direction_classes", test_direction_classes },
	{ "direction_row", test_direction_row },
	{ "row_direction", test_row_direction },
	{ "shape_classes", test_shape_classes },
	{ "layout_classes", test_layout_classes },
	{ "shape_row", test_shape_row },
	{ "row_shape", test_row_shape },
	{ "refusals", test_refusals },
	{ "parts_held", test_parts_held },
	{ "index_held", test_index_held },
	{ "parts_bytes", test_parts_bytes },
	{ "wide_parts_bytes", test_wide_parts_bytes },
	{ "wide_rows", test_wide_rows },
	{ "wide_refusals", test_wide_refusals },
	{ "gamedata_unit", test_gamedata_unit },
	{ "gamedata_items", test_gamedata_items },
	{ "gamedata_refusals", test_gamedata_refusals },
	{ "light_tables", test_light_tables },
	{ "light_classes", test_light_classes },
	{ "light_wire", test_light_wire },
	{ "hud_classes", test_hud_classes },
	{ "hud_record_size", test_hud_record_size },
	{ "hud_element_rows", test_hud_element_rows },
	{ "hud_element_refusals", test_hud_element_refusals },
	{ "hud_content_rows", test_hud_content_rows },
	{ "hud_library_carries", test_hud_library_carries },
	{ "hud_room", test_hud_room },
	{ "hud_extensions", test_hud_extensions },
	{ "hud_counts_text", test_hud_counts_text },
	{ NULL, NULL }
};
