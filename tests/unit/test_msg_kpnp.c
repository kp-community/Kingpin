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
//                     (PM_NUM_VALUES, PM_STATE_WORDS) and (3, 16) taken, and over a connection  library_takes_state
//                     the client holds the player class and reads the declared values and
//                     words of any bits, zeros for the rest
#include <limits.h>
#include <stddef.h>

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

	desc = MSG_KpnpClasses (PM_NUM_VALUES, PM_STATE_WORDS, &num_desc);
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
// registry's table; the fields come in the registry's recommended order (7.2). The classes of a level without a movement
// module: the movement values are not in the registry yet (player_values checks them)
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

	desc = MSG_KpnpClasses (0, 0, &num);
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

// the player class with numvalues movement values and numstate state words declared, as the counts are held to their
// ranges: the client's player fields before the values, then pm.values.0 on, then pm.state.0 on, each declared with
// the client's own binding of it; each value and word signed 32-bit and exact
static void check_player_class (const kpnp_class_desc *player, int numvalues, int numstate)
{
	const kpnp_class_bind	*bind;
	const kpnp_field_desc	*f;
	size_t					num, base, i, at;
	int						n;
	char					name[32];

	bind = MSG_KpnpBinds (&num);
	base = bind[1].field_count - PM_NUM_VALUES - PM_STATE_WORDS;
	TEST_CHECK_ (player->field_count == base + numvalues + numstate, "%d fields", (int)player->field_count);
	if (player->field_count != base + numvalues + numstate)
		return;
	for (i = 0; i < player->field_count; i++)
	{
		f = &player->fields[i];
		at = i < base + numvalues ? i : i - numvalues + PM_NUM_VALUES;
		TEST_CHECK_ (f->bind == &bind[1].fields[at], "field %d is %s", (int)i, f->bind->name);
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
		desc = MSG_KpnpClasses (counts[k][0], counts[k][1], &num);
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
		desc = MSG_KpnpClasses (counts[k][0], counts[k][1], &num);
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
	TEST_ASSERT (num == 4 && bind[1].field_count > PM_NUM_VALUES + PM_STATE_WORDS);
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
		tables = MSG_KpnpTableDescs (&n);
		r = kpnp_server_tables (server, tables, n);
	}
	if (r == KPNP_OK)
	{
		call = "kpnp_server_classes";
		classes = MSG_KpnpClasses (numvalues, numstate, &n);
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
	binds = MSG_KpnpBinds (&n);
	r = kpnp_client_bind (client, binds, n);
	TEST_CHECK_ (r == KPNP_OK, "kpnp_client_bind: %s", kpnp_result_name (r));
	if (r == KPNP_OK)
		return client;
	kpnp_client_destroy (client);
	return NULL;
}

// a server takes the tables and then main's classes of a level, without a movement module and with one, and a client
// takes the bindings
static void test_library_takes (void)
{
	kpnp_server	*server;
	kpnp_client	*client;

	server = lib_server (0, 0);
	kpnp_server_destroy (server);
	server = lib_server (PM_NUM_VALUES, 0);
	kpnp_server_destroy (server);
	client = lib_client ();
	kpnp_client_destroy (client);
}

/*
==============================================================================

a server and a client of the library joined in memory

Every datagram one side sends is given to the other at once; the time moves on by 10 milliseconds a round.

==============================================================================
*/

#define	WIRE_ROUNDS		2000
#define	WIRE_PLAYER		1		// the player's entity

static const kpnp_addr	wire_addr = {sizeof(kpnp_addr), KPNP_AF_IPV4, 0, 27901, 0, {127, 0, 0, 1}};

// what the client took of a level: whether its binding holds the player class, and the player's row as it read it
// from the first snapshot
typedef struct
{
	kpnp_conn_id	conn;
	qboolean		bound;
	qboolean		entered;		// the server has the client's ENTER
	qboolean		sent;			// the server made the snapshot
	qboolean		read;
	qboolean		closed;			// either side ended the connection
	uint64_t		tick;
	msgk_player_t	row;
} wire_t;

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

// the server's events: once connected the client is sent the level; once it has entered, a snapshot of a tick with
// no entity but the player, whose row is player, until one is made
static void wire_server (kpnp_server *server, wire_t *wire, const msgk_player_t *player)
{
	static msgk_entity_t	none[1];
	static kpnp_class_id	class_of[1];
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
	if (!wire->entered || wire->sent)
		return;

	memset (&world, 0, sizeof(world));
	world.size = sizeof(world);
	world.base = none;
	world.stride = sizeof(none[0]);
	world.class_of = class_of;
	world.count = 1;
	if (kpnp_server_tick (server, kpnp_tick_of (++wire->tick), &world) != KPNP_OK)
		return;
	memset (&view, 0, sizeof(view));
	view.size = sizeof(view);
	view.player_class = kpnp_class_id_of (MSGK_PLAYER);
	view.player_row = player;
	wire->sent = kpnp_server_snapshot (server, wire->conn, &view) == KPNP_OK;
}

// the client's events: whether its binding holds the player class; it enters when the level is ready, and reads the
// first snapshot's player row at the stride the client reads rows at
static void wire_client (kpnp_client *client, wire_t *wire)
{
	static msgk_row_t		rows[4];
	static kpnp_entity		entities[4];
	static kpnp_class_id	class_of[4];
	kpnp_client_event		ev;
	kpnp_rows_out			out;

	memset (&ev, 0, sizeof(ev));
	ev.size = sizeof(ev);
	while (kpnp_client_next_event (client, &ev) == KPNP_OK)
	{
		if (ev.kind == KPNP_CEV_CLASS && ev.u.cls.kind == KPNP_KIND_PLAYER)
			wire->bound = ev.u.cls.bound;
		if (ev.kind == KPNP_CEV_READY)
			TEST_CHECK (kpnp_client_enter (client, ev.u.ready.serial) == KPNP_OK);
		wire->closed |= ev.kind == KPNP_CEV_CLOSED;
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
		wire->read = kpnp_client_snapshot_read (client, ev.u.snapshot.number, &out) == KPNP_OK
			&& out.player_class.v == MSGK_PLAYER;
	}
}

// a server declaring numvalues values and numstate words and a client of the engine's bindings, joined: the client
// holds the player class and reads the player's row; wire has what it read
static void wire_run (int numvalues, int numstate, const msgk_player_t *player, wire_t *wire)
{
	kpnp_server	*server;
	kpnp_client	*client;
	int			round;

	memset (wire, 0, sizeof(*wire));
	server = lib_server (numvalues, numstate);
	client = lib_client ();
	if (server && client)
	{
		TEST_CHECK (wire_connect (server, client, wire));
		for (round = 1; round <= WIRE_ROUNDS && !wire->read && !wire->closed; round++)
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
	MSG_KpnpPlayerRow (&player, &ps, &pmw);
	for (i = 0; i < PM_NUM_VALUES; i++)
		player.movevalues[i] = 1000 + i;
	for (i = 0; i < PM_STATE_WORDS; i++)
		player.movestate[i] = words[i % (sizeof(words) / sizeof(words[0]))] ^ (i << 8);

	for (k = 0; k < sizeof(counts) / sizeof(counts[0]); k++)
	{
		TEST_CASE_ ("%d values, %d words", counts[k][0], counts[k][1]);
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

	desc = MSG_KpnpClasses (0, 0, &num);
	MSG_KpnpClassText (&desc[1], text, sizeof(text));
	TEST_CHECK_ (!strcmp (text, expect), "%s", text);
}

// the text of kp.entity's declaration, field by field (7.2): the angles at 16 bits
static void test_entity_text (void)
{
	static const char		expect[] =
		"frame:0.1.0,angles.y:0.3.16,origin.y:0.2.8,origin.x:0.2.8,effects:0.0.0,origin.z:0.2.8,renderfx2:0.0.0,"
		"old_origin.x:0.2.8,old_origin.y:0.2.8,old_origin.z:0.2.8,angles.z:0.3.16,lighting:2.0.4,angles.x:0.3.16,"
		"event:0.1.0,modelindex:0.4.1,parts:2.0.98,solid:0.1.0,renderfx:0.0.0,skinnum:0.1.0,sound:0.4.2,"
		"scale:1.0.0";
	const kpnp_class_desc	*desc;
	size_t					num;
	char					text[2048];

	desc = MSG_KpnpClasses (0, 0, &num);
	MSG_KpnpClassText (&desc[2], text, sizeof(text));
	TEST_CHECK_ (!strcmp (text, expect), "%s", text);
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

	with = MSG_KpnpClasses (PM_NUM_VALUES, 0, &num_with);
	bind = MSG_KpnpBinds (&num_bind);
	TEST_ASSERT (num_with == 4 && num_bind == 4);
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
		TEST_CHECK (f->bind == &bind[1].fields[first + i]);
	}

	without = MSG_KpnpClasses (0, 0, &num_without);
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
	MSG_KpnpPlayerRow (&row, &ps, &pmw);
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

TEST_LIST =
{
	{ "fields_match", test_fields_match },
	{ "registry", test_registry },
	{ "library_takes", test_library_takes },
	{ "classes_counts", test_classes_counts },
	{ "classes_counts_held", test_classes_counts_held },
	{ "state_fields_bound", test_state_fields_bound },
	{ "row_stride", test_row_stride },
	{ "library_takes_state", test_library_takes_state },
	{ "tables_named", test_tables_named },
	{ "tables_cover", test_tables_cover },
	{ "entity_rows", test_entity_rows },
	{ "player_rows", test_player_rows },
	{ "player_text", test_player_text },
	{ "entity_text", test_entity_text },
	{ "player_wide_row", test_player_wide_row },
	{ "player_values", test_player_values },
	{ "row_angles", test_row_angles },
	{ "refusals", test_refusals },
	{ "parts_bytes", test_parts_bytes },
	{ "gamedata_unit", test_gamedata_unit },
	{ "gamedata_items", test_gamedata_items },
	{ "gamedata_refusals", test_gamedata_refusals },
	{ NULL, NULL }
};
