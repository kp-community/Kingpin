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
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/msg_kpnp.h"
#include "kpnp/kpnp.h"
#include "kpnp/registry.h"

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

// the server's description of each class is the client's binding of it: the same name, kind and row, and each field
// description points at the binding of the same place, with no name twice
static void test_fields_match (void)
{
	const kpnp_class_desc	*desc;
	const kpnp_class_bind	*bind;
	size_t					num_desc, num_bind, c, i, j;

	desc = MSG_KpnpClasses (&num_desc);
	bind = MSG_KpnpBinds (&num_bind);
	TEST_CHECK (num_desc == 4 && num_bind == 4);
	for (c = 0; c < num_desc && c < num_bind; c++)
	{
		TEST_CASE (desc[c].name);
		TEST_CHECK (desc[c].id.v == c + 1);
		TEST_CHECK (!strcmp (desc[c].name, bind[c].class_name));
		TEST_CHECK (desc[c].kind == bind[c].kind);
		TEST_CHECK (desc[c].row_size == bind[c].row_size);
		TEST_CHECK (desc[c].field_count == bind[c].field_count && desc[c].field_count <= KPNP_CLASS_MAX_FIELDS);
		for (i = 0; i < desc[c].field_count; i++)
		{
			TEST_CHECK_ (desc[c].fields[i].bind == &bind[c].fields[i], "field %d", (int)i);
			for (j = 0; j < i; j++)
				TEST_CHECK_ (strcmp (bind[c].fields[i].name, bind[c].fields[j].name), "%s twice",
					bind[c].fields[i].name);
		}
	}
	TEST_CHECK (desc[0].kind == KPNP_KIND_INPUT && desc[1].kind == KPNP_KIND_PLAYER);
	TEST_CHECK (desc[2].kind == KPNP_KIND_ENTITY && desc[3].kind == KPNP_KIND_EVENT);
	TEST_CHECK (desc[0].row_size == sizeof(usercmd_t));
}

// each class and field is one the registry holds (16), declared as its type allows (7.4), an index field naming the
// registry's table; the fields come in the registry's recommended order (7.2)
static void test_registry (void)
{
	const kpnp_class_desc	*desc;
	const kpnp_reg_name		*reg;
	const kpnp_field_desc	*f;
	const char *const		*order;
	const msgk_table_t		*tables;
	size_t					num, c, i, ordered;
	bool					rest;
	int						num_tables;

	desc = MSG_KpnpClasses (&num);
	tables = MSG_KpnpTables (&num_tables);
	for (c = 0; c < num; c++)
	{
		TEST_CASE (desc[c].name);
		TEST_CHECK (kpnp_reg_class_kind (desc[c].name) == (kpnp_class_kind)desc[c].kind);
		order = kpnp_reg_order (desc[c].name, &ordered, &rest);
		TEST_CHECK (order && ordered <= desc[c].field_count && (rest || ordered == desc[c].field_count));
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
			if (order && i < ordered)
				TEST_CHECK_ (!strcmp (order[i], f->bind->name), "field %d is %s, recommended %s", (int)i, f->bind->name,
					order[i]);
		}
	}
}

// a server takes the tables and then the classes of a level, and a client takes the bindings
static void test_library_takes (void)
{
	kpnp_allocator		alloc;
	kpnp_random			rnd;
	kpnp_limits			limits;
	kpnp_server_config	scfg;
	kpnp_client_config	ccfg;
	kpnp_level_desc		level;
	kpnp_proto_ver		version = {1};
	kpnp_server			*server = NULL;
	kpnp_client			*client = NULL;
	const kpnp_table_desc	*tables;
	const kpnp_class_desc	*classes;
	const kpnp_class_bind	*binds;
	kpnp_result			r;
	size_t				n;

	test_ports (&alloc, &rnd);
	memset (&limits, 0, sizeof(limits));
	limits.size = sizeof(limits);
	limits.mtu = 1200;
	limits.rate = kpnp_rate_of (25000);
	limits.window = 65536;
	limits.max_message = 65536;
	limits.ack_delay = kpnp_dur_of_ms (25);
	limits.max_table_bytes = 1048576;
	limits.max_manifest = 1048576;

	memset (&scfg, 0, sizeof(scfg));
	scfg.size = sizeof(scfg);
	scfg.limits = &limits;
	scfg.alloc = &alloc;
	scfg.random = &rnd;
	scfg.max_connections = 4;
	r = kpnp_server_create (&scfg, &server);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_server_create: %s", kpnp_result_name (r));

	memset (&level, 0, sizeof(level));
	level.size = sizeof(level);
	level.flags = KPNP_LEVEL_OPEN;
	level.tick_len = kpnp_dur_of_ms (100);
	level.game = "main";
	level.map = "test";
	level.title = "the test level";
	level.movement = "kp.pmove";
	r = kpnp_server_level_begin (server, &level);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_server_level_begin: %s", kpnp_result_name (r));
	tables = MSG_KpnpTableDescs (&n);
	r = kpnp_server_tables (server, tables, n);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_server_tables: %s", kpnp_result_name (r));
	classes = MSG_KpnpClasses (&n);
	r = kpnp_server_classes (server, classes, n);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_server_classes: %s", kpnp_result_name (r));
	kpnp_server_destroy (server);

	// a client states every limit
	limits.max_entities = MAX_EDICTS;
	limits.max_classes = 64;
	limits.max_tables = 64;
	limits.max_table_entries = 8192;
	limits.history = 32;
	limits.max_parts = 32;
	memset (&ccfg, 0, sizeof(ccfg));
	ccfg.size = sizeof(ccfg);
	ccfg.limits = &limits;
	ccfg.alloc = &alloc;
	ccfg.random = &rnd;
	ccfg.versions = &version;
	ccfg.version_count = 1;
	r = kpnp_client_create (&ccfg, &client);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_client_create: %s", kpnp_result_name (r));
	binds = MSG_KpnpBinds (&n);
	r = kpnp_client_bind (client, binds, n);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_client_bind: %s", kpnp_result_name (r));
	kpnp_client_destroy (client);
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
	desc = MSG_KpnpTableDescs (&num_desc);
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

	MSG_KpnpEntityRow (&row, s);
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
	MSG_KpnpPlayerRow (&row, &ps, &pmw);
	TEST_CHECK (row.parts.len == 0);
	TEST_CHECK (MSG_KpnpRowPlayer (&row, &back, &pmw) && parts_equal (back.model_parts, ps.model_parts));
	TEST_CHECK (back.gunframe == 3);

	for (i = 0; i < MAX_MODEL_PARTS; i++)
		set_part (&ps.model_parts[i], 200 + i, i, 9);
	MSG_KpnpPlayerRow (&row, &ps, &pmw);
	TEST_CHECK (row.parts.len == MSGK_PARTS_MAX - 1 - 1);	// no count; part 0 has no hidden object
	TEST_CHECK (MSG_KpnpRowPlayer (&row, &back, &pmw) && parts_equal (back.model_parts, ps.model_parts));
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
	MSG_KpnpEntityRow (&row, &s);
	TEST_CHECK (MSG_KpnpRowEntity (&row, &back, &bits));
	TEST_CHECK (back.angles[0] == 0 && back.angles[1] == 179.5f && back.angles[2] == -60);

	memset (&ps, 0, sizeof(ps));
	VectorSet (ps.viewangles, 180, 359.5f, 90);
	MSG_KpnpPlayerRow (&prow, &ps, &pmw);
	TEST_CHECK (MSG_KpnpRowPlayer (&prow, &pback, &pmw));
	TEST_CHECK (pback.viewangles[0] == -180 && pback.viewangles[1] == -0.5f && pback.viewangles[2] == 90);
}

// runs a reader refuses: cut short, a byte after the end, more parts than an entity has, a light run of another length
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
	MSG_KpnpEntityRow (&row, &s);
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
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));
	bad = row;
	bad.parts.len = MSGK_PARTS_MAX + 1;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));
	bad = row;
	bad.lighting.len = 3;
	TEST_CHECK (!MSG_KpnpRowEntity (&bad, &back, &bits));

	memset (&ps, 0, sizeof(ps));
	set_part (&ps.model_parts[0], 6, 0, 0);
	MSG_KpnpPlayerRow (&prow, &ps, &pmw);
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
	MSG_WriteModelParts (&sb, from, to);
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

TEST_LIST =
{
	{ "fields_match", test_fields_match },
	{ "registry", test_registry },
	{ "library_takes", test_library_takes },
	{ "tables_named", test_tables_named },
	{ "tables_cover", test_tables_cover },
	{ "entity_rows", test_entity_rows },
	{ "player_rows", test_player_rows },
	{ "row_angles", test_row_angles },
	{ "refusals", test_refusals },
	{ "parts_bytes", test_parts_bytes },
	{ NULL, NULL }
};
