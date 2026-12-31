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
// unit tests of the temporary entity, muzzle flash and sound decoders (qcommon/msg_tent.c, with qcommon/msg.c): every
// type the client takes is written byte by byte as the message holds it and must come back as the values written, in
// the slots its layout names. The expected values are written here by hand; nothing is read from the decoder's table.
// Also the room a configuration string has.
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/msg_tent.h"

#define NUM_NAMED_TYPES	59		// temp_event_t has the types 0 to 58; four of them are not taken (TE_SUN_FLARE, TE_GUN_FLARE, TE_LIGHT_FLARE, TE_BARMACHINGUN)

// the normal table's indices the tests use, and what MSG_ReadDir gives for them
#define DIR_UP			5
#define DIR_FIRST		0
#define DIR_LAST		161
static const vec3_t	dir_up = { 0.000000f, 0.000000f, 1.000000f };
static const vec3_t	dir_first = { -0.525731f, 0.000000f, 0.850651f };
static const vec3_t	dir_last = { -0.688191f, -0.587785f, -0.425325f };

typedef struct
{
	sizebuf_t	sb;
	byte		data[256];
} wire_t;

static void wire_open (wire_t *w)
{
	memset (w, 0, sizeof(*w));
	SZ_Init (&w->sb, w->data, sizeof(w->data));
}

// a position of multiples of 1/8 that the message holds as shorts
static void put_pos (wire_t *w, float x, float y, float z)
{
	MSG_WriteShort (&w->sb, (int)(x * 8));
	MSG_WriteShort (&w->sb, (int)(y * 8));
	MSG_WriteShort (&w->sb, (int)(z * 8));
}

static int vec_equal (const vec3_t a, const vec3_t b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

// every value of two events the same
static int tent_equal (const tent_t *a, const tent_t *b)
{
	int		i;

	if (a->type != b->type || !vec_equal (a->dir, b->dir) || a->angles[0] != b->angles[0] || a->angles[1] != b->angles[1])
		return 0;
	for (i = 0; i < 3; i++)
		if (!vec_equal (a->pos[i], b->pos[i]))
			return 0;
	for (i = 0; i < 5; i++)
		if (a->arg[i] != b->arg[i])
			return 0;
	return 1;
}

static void wire_read (wire_t *w)
{
	MSG_BeginReading (&w->sb);
}

static tent_t want (int type)
{
	tent_t	te;

	memset (&te, 0, sizeof(te));
	te.type = type;
	return te;
}

static void set_pos (tent_t *te, int n, float x, float y, float z)
{
	te->pos[n][0] = x;
	te->pos[n][1] = y;
	te->pos[n][2] = z;
}

// the message in w, with the type byte replaced by each of the types in turn: each must decode to want (with that type) and
// use every byte written
static void check_types (const int *types, int count, wire_t *w, const tent_t *expected)
{
	tent_t	got, exp;
	int		i;

	for (i = 0; i < count; i++)
	{
		TEST_CASE_ ("type %d", types[i]);
		w->data[0] = (byte)types[i];
		wire_read (w);
		exp = *expected;
		exp.type = types[i];
		TEST_CHECK (MSG_ReadTEnt (&w->sb, &got));
		TEST_CHECK (tent_equal (&got, &exp));
		TEST_CHECK (w->sb.readcount == w->sb.cursize);
	}
}

// decodes one event; 1 if it raised an error (the fake jumped back), 0 if it returned
static int decode_raises (wire_t *w, tent_t *te)
{
	fake_error_armed = 1;
	if (setjmp (fake_error_jump))
		return 1;
	MSG_ReadTEnt (&w->sb, te);
	fake_error_armed = 0;
	return 0;
}

// ---- case 1: every type, by the shape of its message ----

static void test_position_direction (void)
{
	// GUNSHOT, GUNSHOT_VISIBLE, BLASTER, SHOTGUN, METAL_SPARKS, SPARKS, SCREEN_SPARKS, SHIELD_SPARKS, BULLET_SPARKS, GREENBLOOD,
	// BLUEHYPERBLASTER, BLOOD_POOL, IMPACT, IMPACT_CONCUSSION
	static const int	types[] = { 0, 1, 3, 5, 10, 11, 14, 15, 16, 28, 29, 42, 48, 52 };
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 10, -20, 50.125f);
	MSG_WriteByte (&w.sb, DIR_UP);
	set_pos (&e, 0, 10, -20, 50.125f);
	memcpy (e.dir, dir_up, sizeof(e.dir));
	check_types (types, sizeof(types) / sizeof(types[0]), &w, &e);
}

static void test_count_position_direction_kind (void)
{
	static const int	types[] = { 12, 17, 27, 31 };	// SPLASH, LASER_SPARKS, WELDING_SPARKS, TUNNEL_SPARKS
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteByte (&w.sb, 7);
	put_pos (&w, -3, 4, 5);
	MSG_WriteByte (&w.sb, DIR_FIRST);
	MSG_WriteByte (&w.sb, 3);
	e.arg[0] = 7;
	e.arg[1] = 3;
	set_pos (&e, 0, -3, 4, 5);
	memcpy (e.dir, dir_first, sizeof(e.dir));
	check_types (types, sizeof(types) / sizeof(types[0]), &w, &e);
}

static void test_position_only (void)
{
	// EXPLOSION2, ROCKET_EXPLOSION, GRENADE_EXPLOSION, ROCKET_EXPLOSION_WATER, GRENADE_EXPLOSION_WATER, BFG_EXPLOSION,
	// BFG_BIGEXPLOSION, BOSSTPORT, PLASMA_EXPLOSION, BURN_TO_A_CRISP
	static const int	types[] = { 7, 8, 9, 19, 20, 22, 23, 24, 30, 44 };
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 100, 200, -300);
	set_pos (&e, 0, 100, 200, -300);
	check_types (types, sizeof(types) / sizeof(types[0]), &w, &e);
}

static void test_explosion_one (void)
{
	static const int	types[] = { 6, 47, 49 };	// EXPLOSION1, EXPLOSION1B, EXPLOSION1C
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 1, 2, 3);
	MSG_WriteByte (&w.sb, DIR_LAST);
	MSG_WriteByte (&w.sb, 40);
	MSG_WriteByte (&w.sb, 150);
	set_pos (&e, 0, 1, 2, 3);
	memcpy (e.dir, dir_last, sizeof(e.dir));
	e.arg[0] = 40;
	e.arg[1] = 150;
	check_types (types, sizeof(types) / sizeof(types[0]), &w, &e);
}

static void test_concussion (void)
{
	static const int	types[] = { 45, 46, 56 };	// CONCUSSION_EXPLOSION, CONCUSSION_EXPLOSION_WATER, CONCUSSION_EXPLOSION_BIG
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 8, 9, 10);
	MSG_WriteByte (&w.sb, DIR_UP);
	MSG_WriteByte (&w.sb, 13);
	set_pos (&e, 0, 8, 9, 10);
	memcpy (e.dir, dir_up, sizeof(e.dir));
	e.arg[0] = 13;
	check_types (types, sizeof(types) / sizeof(types[0]), &w, &e);
}

static void test_blood_and_gibs (void)
{
	wire_t	w;
	tent_t	e = want (0);
	int		blood = 2, gibs = 55, drip = 40, splat = 41;

	Fake_Reset ();
	// BLOOD: a position and a count
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 5, 6, 7);
	MSG_WriteByte (&w.sb, 21);
	set_pos (&e, 0, 5, 6, 7);
	e.arg[0] = 21;
	check_types (&blood, 1, &w, &e);
	// GIBS: a position, a direction and four bytes
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 5, 6, 7);
	MSG_WriteByte (&w.sb, DIR_UP);
	MSG_WriteByte (&w.sb, 1);
	MSG_WriteByte (&w.sb, 2);
	MSG_WriteByte (&w.sb, 3);
	MSG_WriteByte (&w.sb, 4);
	e = want (0);
	set_pos (&e, 0, 5, 6, 7);
	memcpy (e.dir, dir_up, sizeof(e.dir));
	e.arg[0] = 1;
	e.arg[1] = 2;
	e.arg[2] = 3;
	e.arg[3] = 4;
	check_types (&gibs, 1, &w, &e);
	// BLOOD_DRIP and BLOOD_SPLAT: the type alone
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	e = want (0);
	check_types (&drip, 1, &w, &e);
	check_types (&splat, 1, &w, &e);
}

static void test_trails_and_lasers (void)
{
	static const int	pairs[] = { 13, 25, 54 };		// BUBBLETRAIL, BFG_LASER, FOG_BRUSH: two positions
	int		rail = 4;									// RAILTRAIL: two positions and a direction
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 1, 2, 3);
	put_pos (&w, 4, 5, 6);
	set_pos (&e, 0, 1, 2, 3);
	set_pos (&e, 1, 4, 5, 6);
	check_types (pairs, sizeof(pairs) / sizeof(pairs[0]), &w, &e);
	MSG_WriteByte (&w.sb, DIR_UP);
	memcpy (e.dir, dir_up, sizeof(e.dir));
	check_types (&rail, 1, &w, &e);
}

static void test_beams (void)
{
	static const int	two[] = { 18, 21 };		// PARASITE_ATTACK, MEDIC_CABLE_ATTACK: an entity, two positions
	int		grapple = 26;						// GRAPPLE_CABLE: an entity and three positions
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteShort (&w.sb, 300);
	put_pos (&w, 1, 2, 3);
	put_pos (&w, 4, 5, 6);
	e.arg[0] = 300;
	set_pos (&e, 0, 1, 2, 3);
	set_pos (&e, 1, 4, 5, 6);
	check_types (two, 2, &w, &e);
	put_pos (&w, 7, 8, 9);
	set_pos (&e, 2, 7, 8, 9);
	check_types (&grapple, 1, &w, &e);
}

static void test_weather (void)
{
	int		snow = 37, rain = 38;
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 20, 30, 40);
	MSG_WriteShort (&w.sb, 50);		// a count, three sizes (and for the rain a kind)
	MSG_WriteShort (&w.sb, 60);
	MSG_WriteShort (&w.sb, 70);
	MSG_WriteShort (&w.sb, 80);
	set_pos (&e, 0, 20, 30, 40);
	e.arg[0] = 50;
	e.arg[1] = 60;
	e.arg[2] = 70;
	e.arg[3] = 80;
	check_types (&snow, 1, &w, &e);
	MSG_WriteShort (&w.sb, 90);
	e.arg[4] = 90;
	check_types (&rain, 1, &w, &e);
}

static void test_sprites (void)
{
	static const int	fire[] = { 32, 33, 58 };	// SFXFIRE, SFXSMOKE, SFXFIRET: a position and two bytes
	int		firego = 34, smoke2 = 51, steam = 50;
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 1, 2, 3);
	MSG_WriteByte (&w.sb, 11);
	MSG_WriteByte (&w.sb, 22);
	set_pos (&e, 0, 1, 2, 3);
	e.arg[0] = 11;
	e.arg[1] = 22;
	check_types (fire, 3, &w, &e);
	// SFXFIREGO: a position and a byte
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 1, 2, 3);
	MSG_WriteByte (&w.sb, 99);
	e = want (0);
	set_pos (&e, 0, 1, 2, 3);
	e.arg[0] = 99;
	check_types (&firego, 1, &w, &e);
	// SFXSMOKE2: two positions and four bytes
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 1, 2, 3);
	put_pos (&w, -4, -5, -6);
	MSG_WriteByte (&w.sb, 5);
	MSG_WriteByte (&w.sb, 6);
	MSG_WriteByte (&w.sb, 7);
	MSG_WriteByte (&w.sb, 8);
	e = want (0);
	set_pos (&e, 0, 1, 2, 3);
	set_pos (&e, 1, -4, -5, -6);
	e.arg[0] = 5;
	e.arg[1] = 6;
	e.arg[2] = 7;
	e.arg[3] = 8;
	check_types (&smoke2, 1, &w, &e);
	// SFXSTEAM: a position, a direction and five bytes
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 1, 2, 3);
	MSG_WriteByte (&w.sb, DIR_FIRST);
	MSG_WriteByte (&w.sb, 1);
	MSG_WriteByte (&w.sb, 2);
	MSG_WriteByte (&w.sb, 3);
	MSG_WriteByte (&w.sb, 4);
	MSG_WriteByte (&w.sb, 5);
	e = want (0);
	set_pos (&e, 0, 1, 2, 3);
	memcpy (e.dir, dir_first, sizeof(e.dir));
	e.arg[0] = 1;
	e.arg[1] = 2;
	e.arg[2] = 3;
	e.arg[3] = 4;
	e.arg[4] = 5;
	check_types (&steam, 1, &w, &e);
}

static void test_surface_sprite_and_art_burn (void)
{
	int		sprite = 43, burn = 53;
	wire_t	w;
	tent_t	e = want (0);

	Fake_Reset ();
	// TE_SURFACE_SPRITE_ENTITY: an id, a width and a height, a position and two angles (signed bytes, 360 / 256 degrees each)
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteByte (&w.sb, 5);
	MSG_WriteByte (&w.sb, 16);
	MSG_WriteByte (&w.sb, 32);
	put_pos (&w, 1, 2, 3);
	MSG_WriteByte (&w.sb, 32);			// 45 degrees
	MSG_WriteByte (&w.sb, 192);			// -90 degrees
	e.arg[0] = 5;
	e.arg[1] = 16;
	e.arg[2] = 32;
	set_pos (&e, 0, 1, 2, 3);
	e.angles[0] = 45;
	e.angles[1] = -90;
	check_types (&sprite, 1, &w, &e);
	// TE_ART_BURN: a position, a short and four bytes
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 1, 2, 3);
	MSG_WriteShort (&w.sb, -300);
	MSG_WriteByte (&w.sb, 10);
	MSG_WriteByte (&w.sb, 20);
	MSG_WriteByte (&w.sb, 30);
	MSG_WriteByte (&w.sb, 255);
	e = want (0);
	set_pos (&e, 0, 1, 2, 3);
	e.arg[0] = -300;
	e.arg[1] = 10;
	e.arg[2] = 20;
	e.arg[3] = 30;
	e.arg[4] = 255;
	check_types (&burn, 1, &w, &e);
}

// ---- case 2: every type byte ----

static void test_every_type_byte (void)
{
	static const int	not_taken[] = { 35, 36, 39, 57 };	// TE_SUN_FLARE, TE_GUN_FLARE, TE_LIGHT_FLARE, TE_BARMACHINGUN
	wire_t	w;
	tent_t	te;
	int		type, i, refused, accepted = 0;

	Fake_Reset ();
	for (type = 0; type < 256; type++)
	{
		wire_open (&w);
		memset (w.data, 0x05, 64);					// 0x05 is a valid direction wherever one is read
		w.data[0] = (byte)type;
		w.sb.cursize = 64;
		MSG_BeginReading (&w.sb);
		refused = type >= NUM_NAMED_TYPES;
		for (i = 0; i < (int)(sizeof(not_taken) / sizeof(not_taken[0])); i++)
			refused |= type == not_taken[i];
		TEST_CHECK (MSG_ReadTEnt (&w.sb, &te) == !refused);
		TEST_MSG ("type %d", type);
		TEST_CHECK (te.type == type);
		if (refused)
			TEST_CHECK (w.sb.readcount == 1);
		else
			accepted++;
	}
	TEST_CHECK (accepted == 55);

	// a message that ends before its type: -1, not taken, and the read count has moved past the end
	wire_open (&w);
	MSG_BeginReading (&w.sb);
	TEST_CHECK (!MSG_ReadTEnt (&w.sb, &te));
	TEST_CHECK (te.type == -1);
	TEST_CHECK (w.sb.readcount == 1);
}

// ---- case 3: the extremes of every kind of value ----

static void test_extremes (void)
{
	int		sprite = 43, art = 53, rain = 38;
	wire_t	w;
	tent_t	te;

	Fake_Reset ();
	// coordinates: the shorts -32768 and 32767 are -4096 and 4095.875
	wire_open (&w);
	MSG_WriteByte (&w.sb, 7);					// TE_EXPLOSION2
	MSG_WriteShort (&w.sb, -32768);
	MSG_WriteShort (&w.sb, 32767);
	MSG_WriteShort (&w.sb, 0);
	wire_read (&w);
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &te));
	TEST_CHECK (te.pos[0][0] == -4096.0f && te.pos[0][1] == 4095.875f && te.pos[0][2] == 0.0f);
	// shorts and bytes
	wire_open (&w);
	MSG_WriteByte (&w.sb, (byte)rain);
	put_pos (&w, 0, 0, 0);
	MSG_WriteShort (&w.sb, -32768);
	MSG_WriteShort (&w.sb, 32767);
	MSG_WriteShort (&w.sb, 0);
	MSG_WriteShort (&w.sb, -1);
	MSG_WriteShort (&w.sb, 1);
	wire_read (&w);
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &te));
	TEST_CHECK (te.arg[0] == -32768 && te.arg[1] == 32767 && te.arg[2] == 0 && te.arg[3] == -1 && te.arg[4] == 1);
	wire_open (&w);
	MSG_WriteByte (&w.sb, (byte)art);
	put_pos (&w, 0, 0, 0);
	MSG_WriteShort (&w.sb, 0);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteByte (&w.sb, 255);
	MSG_WriteByte (&w.sb, 1);
	MSG_WriteByte (&w.sb, 254);
	wire_read (&w);
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &te));
	TEST_CHECK (te.arg[1] == 0 && te.arg[2] == 255 && te.arg[3] == 1 && te.arg[4] == 254);
	// angles: a signed byte times 360 / 256: 0, 127 (178.59375), 128 (-180) and 255 (-1.40625)
	wire_open (&w);
	MSG_WriteByte (&w.sb, (byte)sprite);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 0, 0, 0);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteByte (&w.sb, 127);
	wire_read (&w);
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &te));
	TEST_CHECK (te.angles[0] == 0.0f && te.angles[1] == 178.59375f);
	wire_open (&w);
	MSG_WriteByte (&w.sb, (byte)sprite);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteByte (&w.sb, 0);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 0, 0, 0);
	MSG_WriteByte (&w.sb, 128);
	MSG_WriteByte (&w.sb, 255);
	wire_read (&w);
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &te));
	TEST_CHECK (te.angles[0] == -180.0f && te.angles[1] == -1.40625f);
}

// ---- case 4: the direction ----

static void test_direction_index (void)
{
	static const int	bad[] = { 162, 255 };
	wire_t	w;
	tent_t	te;
	int		i;

	Fake_Reset ();
	// 0 and 161 are the ends of the normal table
	wire_open (&w);
	MSG_WriteByte (&w.sb, 0);						// TE_GUNSHOT
	put_pos (&w, 1, 2, 3);
	MSG_WriteByte (&w.sb, DIR_FIRST);
	MSG_WriteByte (&w.sb, 0);
	put_pos (&w, 1, 2, 3);
	MSG_WriteByte (&w.sb, DIR_LAST);
	wire_read (&w);
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &te));
	TEST_CHECK (vec_equal (te.dir, dir_first));
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &te));
	TEST_CHECK (vec_equal (te.dir, dir_last));
	// 162 and above is an error of MSG_ReadDir, after the fields before it are read
	for (i = 0; i < 2; i++)
	{
		Fake_Reset ();
		wire_open (&w);
		MSG_WriteByte (&w.sb, 12);					// TE_SPLASH: a count, a position, a direction, a kind
		MSG_WriteByte (&w.sb, 9);
		put_pos (&w, 4, 5, 6);
		MSG_WriteByte (&w.sb, bad[i]);
		MSG_WriteByte (&w.sb, 1);
		wire_read (&w);
		TEST_CHECK (decode_raises (&w, &te));
		TEST_CHECK (!fake_error_armed);
		TEST_CHECK (fake_error_code == ERR_DROP && !strcmp (fake_error_text, "MSG_ReadDir: out of range"));
		TEST_CHECK (te.type == 12 && te.arg[0] == 9);
		TEST_CHECK (te.pos[0][0] == 4 && te.pos[0][1] == 5 && te.pos[0][2] == 6);
	}
}

// ---- case 5: a message that is cut ----

// every type taken, with the bytes of its message: p a position (6), d a direction (1), b a byte (1), s a short (2), a an angle (1).
// Written for this test; the decoder's own table is not read.
static const struct
{
	int			type;
	const char	*layout;
} kinds[] =
{
	{ 0, "pd" }, { 1, "pd" }, { 2, "pb" }, { 3, "pd" }, { 4, "ppd" }, { 5, "pd" }, { 6, "pdbb" }, { 7, "p" }, { 8, "p" }, { 9, "p" },
	{ 10, "pd" }, { 11, "pd" }, { 12, "bpdb" }, { 13, "pp" }, { 14, "pd" }, { 15, "pd" }, { 16, "pd" }, { 17, "bpdb" },
	{ 18, "spp" }, { 19, "p" }, { 20, "p" }, { 21, "spp" }, { 22, "p" }, { 23, "p" }, { 24, "p" }, { 25, "pp" }, { 26, "sppp" },
	{ 27, "bpdb" }, { 28, "pd" }, { 29, "pd" }, { 30, "p" }, { 31, "bpdb" }, { 32, "pbb" }, { 33, "pbb" }, { 34, "pb" },
	{ 37, "pssss" }, { 38, "psssss" }, { 40, "" }, { 41, "" }, { 42, "pd" }, { 43, "bbbpaa" }, { 44, "p" }, { 45, "pdb" },
	{ 46, "pdb" }, { 47, "pdbb" }, { 48, "pd" }, { 49, "pdbb" }, { 50, "pdbbbbb" }, { 51, "ppbbbb" }, { 52, "pd" },
	{ 53, "psbbbb" }, { 54, "pp" }, { 55, "pdbbbb" }, { 56, "pdb" }, { 58, "pbb" }
};
#define NUM_KINDS	((int)(sizeof(kinds) / sizeof(kinds[0])))

static int field_size (char c)
{
	return c == 'p' ? 6 : c == 's' ? 2 : 1;
}

// the message of one type written in full: every byte of it is 0x05 (a valid direction), after the type
static void write_full (wire_t *w, int type)
{
	wire_open (w);
	memset (w->data, 0x05, 64);
	w->data[0] = (byte)type;
	w->sb.cursize = 64;
}

// the values of write_full's bytes: a byte 5, a short 0x0505, a coordinate 0x0505 / 8, an angle 5 * 360 / 256 degrees
#define FULL_BYTE	5
#define FULL_SHORT	1285
#define FULL_COORD	160.625f
#define FULL_ANGLE	7.03125f

// an event of write_full's bytes, read from a message cut to k bytes: each value that lies wholly before the cut reads as
// written, each other one as the reader gives a missing value
static void check_cut_fields (const char *layout, int k, const tent_t *te)
{
	const char	*f;
	int			o = 1, npos = 0, narg = 0, nang = 0, i;

	for (f = layout; *f; o += field_size (*f), f++)
	{
		int		missing = o + field_size (*f) > k;

		switch (*f)
		{
		case 'p':
			for (i = 0; i < 3; i++)
				TEST_CHECK (te->pos[npos][i] == (o + 2 * i + 2 <= k ? FULL_COORD : -0.125f));
			npos++;
			break;
		case 'd':
			TEST_CHECK (vec_equal (te->dir, dir_up));
			break;
		case 'a':
			TEST_CHECK (te->angles[nang] == (missing ? -1.40625f : FULL_ANGLE));
			nang++;
			break;
		case 'b':
			TEST_CHECK (te->arg[narg] == (missing ? -1 : FULL_BYTE));
			narg++;
			break;
		case 's':
			TEST_CHECK (te->arg[narg] == (missing ? -1 : FULL_SHORT));
			narg++;
			break;
		}
	}
}

static void test_cut_message (void)
{
	wire_t	w;
	tent_t	te;
	int		n, k, length, dir_at;
	const char	*f;

	TEST_CHECK (NUM_KINDS == 55);
	for (n = 0; n < NUM_KINDS; n++)
	{
		length = 1;
		dir_at = -1;
		for (f = kinds[n].layout; *f; f++)
		{
			if (*f == 'd')
				dir_at = length;
			length += field_size (*f);
		}
		Fake_Reset ();
		for (k = 1; k <= length; k++)
		{
			TEST_CASE_ ("type %d, %d of %d bytes", kinds[n].type, k, length);
			write_full (&w, kinds[n].type);
			w.sb.cursize = k;
			MSG_BeginReading (&w.sb);
			if (dir_at >= 0 && k <= dir_at)
			{
				// the direction byte is missing: -1, out of range
				TEST_CHECK (decode_raises (&w, &te));
				TEST_CHECK (fake_error_code == ERR_DROP && !strcmp (fake_error_text, "MSG_ReadDir: out of range"));
				continue;
			}
			TEST_CHECK (MSG_ReadTEnt (&w.sb, &te));
			TEST_CHECK (w.sb.readcount == length);
			check_cut_fields (kinds[n].layout, k, &te);
		}
	}
}

// ---- case 6: one event after another ----

static void test_two_events_in_a_row (void)
{
	wire_t	w;
	tent_t	a, b;

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 7);						// TE_EXPLOSION2
	put_pos (&w, 1, 2, 3);
	MSG_WriteByte (&w.sb, 12);						// TE_SPLASH
	MSG_WriteByte (&w.sb, 4);
	put_pos (&w, 5, 6, 7);
	MSG_WriteByte (&w.sb, DIR_UP);
	MSG_WriteByte (&w.sb, 2);
	MSG_WriteByte (&w.sb, 0x7e);					// the next message's byte
	wire_read (&w);
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &a));
	TEST_CHECK (w.sb.readcount == 7);
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &b));
	TEST_CHECK (a.type == 7 && a.pos[0][0] == 1 && a.pos[0][2] == 3 && a.pos[1][0] == 0 && a.arg[0] == 0 && a.dir[2] == 0);
	TEST_CHECK (b.type == 12 && b.arg[0] == 4 && b.arg[1] == 2 && b.pos[0][0] == 5 && b.pos[0][1] == 6 && b.pos[0][2] == 7);
	TEST_CHECK (b.pos[1][0] == 0 && b.pos[2][2] == 0 && b.angles[0] == 0 && b.arg[2] == 0 && b.arg[4] == 0);
	TEST_CHECK (vec_equal (b.dir, dir_up));
	TEST_CHECK (w.sb.readcount == w.sb.cursize - 1);
	TEST_CHECK (MSG_ReadByte (&w.sb) == 0x7e);
}

// ---- case 7: the same bytes give the same event and are not changed ----

static void test_decoding_is_pure (void)
{
	wire_t	w;
	byte	copy[sizeof(w.data)];
	tent_t	a, b;

	Fake_Reset ();
	wire_open (&w);
	MSG_WriteByte (&w.sb, 50);						// TE_SFXSTEAM
	put_pos (&w, 9, 8, 7);
	MSG_WriteByte (&w.sb, DIR_LAST);
	MSG_WriteByte (&w.sb, 1);
	MSG_WriteByte (&w.sb, 2);
	MSG_WriteByte (&w.sb, 3);
	MSG_WriteByte (&w.sb, 4);
	MSG_WriteByte (&w.sb, 5);
	memcpy (copy, w.data, sizeof(copy));
	wire_read (&w);
	memset (&a, 0xaa, sizeof(a));						// whatever the caller left in the structure is overwritten
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &a));
	wire_read (&w);
	memset (&b, 0x55, sizeof(b));
	TEST_CHECK (MSG_ReadTEnt (&w.sb, &b));
	TEST_CHECK (tent_equal (&a, &b));
	TEST_CHECK (!memcmp (copy, w.data, sizeof(copy)));
}

// ---- the muzzle flash messages ----

static void test_muzzle_flash_entity_range (void)
{
	// the entity numbers 1 and 2047 (MAX_EDICTS - 1) are the ends of what is taken; the short 0xFFFF is -1
	static const int	taken[] = { 1, 2, 2047 };
	static const int	refused[] = { 0, 2048, 4095, -1 };
	wire_t		w;
	mflash_t	mf;
	int			i;

	Fake_Reset ();
	TEST_CHECK (MAX_EDICTS == 2048);
	for (i = 0; i < (int)(sizeof(taken) / sizeof(taken[0])); i++)
	{
		wire_open (&w);
		MSG_WriteShort (&w.sb, taken[i]);
		MSG_WriteByte (&w.sb, 6);
		wire_read (&w);
		TEST_CHECK (MSG_ReadMuzzleFlash (&w.sb, &mf));
		TEST_CHECK (mf.entity == taken[i] && mf.weapon == 6 && w.sb.readcount == 3);
		TEST_MSG ("entity %d", taken[i]);
	}
	for (i = 0; i < (int)(sizeof(refused) / sizeof(refused[0])); i++)
	{
		wire_open (&w);
		MSG_WriteShort (&w.sb, refused[i]);
		MSG_WriteByte (&w.sb, 6);
		wire_read (&w);
		TEST_CHECK (!MSG_ReadMuzzleFlash (&w.sb, &mf));
		TEST_CHECK (mf.entity == refused[i] && mf.weapon == 0 && w.sb.readcount == 2);
		TEST_MSG ("entity %d", refused[i]);
	}
}

static void test_muzzle_flash_weapon (void)
{
	wire_t		w;
	mflash_t	mf;

	Fake_Reset ();
	// the weapon byte is stored as sent: the silenced flag (128) stays in it
	wire_open (&w);
	MSG_WriteShort (&w.sb, 7);
	MSG_WriteByte (&w.sb, 19);
	MSG_WriteShort (&w.sb, 7);
	MSG_WriteByte (&w.sb, 19 + 128);
	MSG_WriteShort (&w.sb, 7);
	MSG_WriteByte (&w.sb, 255);
	wire_read (&w);
	TEST_CHECK (MSG_ReadMuzzleFlash (&w.sb, &mf) && mf.weapon == 19);
	TEST_CHECK (MSG_ReadMuzzleFlash (&w.sb, &mf) && mf.weapon == 147);
	TEST_CHECK (MSG_ReadMuzzleFlash (&w.sb, &mf) && mf.weapon == 255);
	TEST_CHECK (w.sb.readcount == w.sb.cursize);
	// a message that ends after the entity: the weapon is -1
	wire_open (&w);
	MSG_WriteShort (&w.sb, 7);
	wire_read (&w);
	TEST_CHECK (MSG_ReadMuzzleFlash (&w.sb, &mf));
	TEST_CHECK (mf.entity == 7 && mf.weapon == -1 && w.sb.readcount == 3);
	// a message that ends inside the entity: -1, refused
	wire_open (&w);
	MSG_WriteByte (&w.sb, 7);
	wire_read (&w);
	TEST_CHECK (!MSG_ReadMuzzleFlash (&w.sb, &mf));
	TEST_CHECK (mf.entity == -1 && w.sb.readcount == 2);
}

// ---- the sound message ----

// a sound message's body, after its number, as the server writes it (server/sv_send.c, SV_StartSoundMessage)
static void put_sound (wire_t *w, int flags, const msgk_sound_t *s, int sendchan)
{
	vec3_t	origin;

	MSG_WriteByte (&w->sb, flags);
	MSG_WriteByte (&w->sb, s->index);
	if (flags & SND_VOLUME)
		MSG_WriteByte (&w->sb, s->volume*255);
	if (flags & SND_ATTENUATION)
		MSG_WriteByte (&w->sb, s->attenuation*64);
	if (flags & SND_OFFSET)
		MSG_WriteByte (&w->sb, s->offset*1000);
	if (flags & SND_OFFSET_NEG)
		MSG_WriteByte (&w->sb, -s->offset*64);
	if (flags & SND_ENT)
		MSG_WriteShort (&w->sb, sendchan);
	if (flags & SND_POS)
	{
		VectorCopy (s->origin, origin);
		MSG_WritePos (&w->sb, origin);
	}
}

// the sound the server starts in the cases below: sound 9 at a point, with a volume, an attenuation and an offset;
// SENT_CHANNEL is its entity (37) and channel (2)
static msgk_sound_t sent_sound (void)
{
	msgk_sound_t	s;

	memset (&s, 0, sizeof(s));
	s.index = 9;
	s.volume = 0.5f;
	s.attenuation = 2.5f;
	s.offset = 0.1f;
	s.origin[0] = 100.125f;
	s.origin[1] = -2000.5f;
	s.origin[2] = 4095.875f;
	return s;
}

#define SENT_CHANNEL	((37 << 3) | 2)

// what protocol 32's client reads from sent_sound written with these flags; a field the flags leave out has its default
static msgk_sound_t read_sound (int flags)
{
	msgk_sound_t	s;

	memset (&s, 0, sizeof(s));
	s.index = 9;
	s.volume = (flags & SND_VOLUME) ? 127 / 255.0 : 1.0;		// 0.5 * 255 written as 127
	s.attenuation = (flags & SND_ATTENUATION) ? 160 / 64.0 : 1.0;
	if (flags & SND_OFFSET)
		s.offset = 100 / 1000.0;
	if (flags & SND_ENT)
	{
		s.entity = 37;
		s.channel = 2;
	}
	if (flags & SND_POS)
	{
		s.origin[0] = 100.125f;
		s.origin[1] = -2000.5f;
		s.origin[2] = 4095.875f;
		s.flags = MSGK_SOUND_POSITIONED;
	}
	return s;
}

static int sound_equal (const msgk_sound_t *a, const msgk_sound_t *b)
{
	return a->index == b->index && a->entity == b->entity && a->channel == b->channel && a->flags == b->flags
		&& vec_equal (a->origin, b->origin) && a->volume == b->volume && a->attenuation == b->attenuation
		&& a->offset == b->offset;
}

static void test_sound_flags (void)
{
	static const int	flags[] = { 0, SND_VOLUME, SND_ATTENUATION, SND_OFFSET, SND_ENT, SND_POS,
		SND_VOLUME | SND_ATTENUATION | SND_OFFSET | SND_ENT | SND_POS };
	msgk_sound_t		sent = sent_sound (), got, exp;
	wire_t				w;
	int					i;

	Fake_Reset ();
	for (i = 0; i < (int)(sizeof(flags) / sizeof(flags[0])); i++)
	{
		TEST_CASE_ ("flags %d", flags[i]);
		wire_open (&w);
		put_sound (&w, flags[i], &sent, SENT_CHANNEL);
		wire_read (&w);
		exp = read_sound (flags[i]);
		TEST_CHECK (MSG_ReadSound (&w.sb, &got));
		TEST_CHECK (sound_equal (&got, &exp));
		TEST_CHECK (w.sb.readcount == w.sb.cursize);
	}
}

// Kingpin's voice pitch: a negative offset, a byte of 64ths
static void test_sound_negative_offset (void)
{
	msgk_sound_t	sent = sent_sound (), got, exp = read_sound (0);
	wire_t			w;

	Fake_Reset ();
	sent.offset = -1.2f;
	wire_open (&w);
	put_sound (&w, SND_OFFSET_NEG, &sent, 0);
	wire_read (&w);
	exp.offset = -(76 / 64.0);		// 1.2 * 64 written as 76
	TEST_CHECK (MSG_ReadSound (&w.sb, &got));
	TEST_CHECK (sound_equal (&got, &exp));
	TEST_CHECK (w.sb.readcount == w.sb.cursize);
}

// a channel short of 0x8000 or more is read signed, as protocol 32's client reads it: a negative entity, which the
// unsigned entity holds far above MAX_EDICTS
static void test_sound_channel_sign (void)
{
	static const struct
	{
		int			written;
		uint32_t	entity;
		int			channel;
	} cases[] = { { 0x7fff, 4095, 7 }, { 0x8000, (uint32_t)-4096, 0 }, { 0xffff, (uint32_t)-1, 7 } };
	msgk_sound_t	sent = sent_sound (), got;
	wire_t			w;
	int				i;

	Fake_Reset ();
	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		TEST_CASE_ ("channel short 0x%x", cases[i].written);
		wire_open (&w);
		put_sound (&w, SND_ENT, &sent, cases[i].written);
		wire_read (&w);
		TEST_CHECK (MSG_ReadSound (&w.sb, &got));
		TEST_CHECK (got.entity == cases[i].entity && got.channel == cases[i].channel);
		TEST_CHECK (got.entity >= MAX_EDICTS);
	}
}

// a body cut short at every length reads as false. Each cut copy is a block of exactly its size, so a sanitizer build
// reports a read past its end
static void test_sound_cut (void)
{
	msgk_sound_t	sent = sent_sound (), got;
	wire_t			w;
	sizebuf_t		cut;
	byte			*data;
	int				len;

	Fake_Reset ();
	wire_open (&w);
	put_sound (&w, SND_VOLUME | SND_ATTENUATION | SND_OFFSET | SND_ENT | SND_POS, &sent, SENT_CHANNEL);
	for (len = 0; len < w.sb.cursize; len++)
	{
		TEST_CASE_ ("%d of %d bytes", len, w.sb.cursize);
		data = malloc (len ? len : 1);
		memcpy (data, w.data, len);
		memset (&cut, 0, sizeof(cut));
		cut.data = data;
		cut.maxsize = cut.cursize = len;
		TEST_CHECK (!MSG_ReadSound (&cut, &got));
		TEST_CHECK (cut.readcount > cut.cursize);
		free (data);
	}
}

// the room of the slots around the status bar's: its own slot runs on to CS_AIRACCEL, each later slot to the same end
static void test_configstring_room (void)
{
	TEST_CHECK (CS_STATUSBAR == 7 && CS_AIRACCEL == 29 && MAX_QPATH == 64);
	TEST_CHECK (MSG_ConfigstringRoom (CS_STATUSBAR - 1) == 64);
	TEST_CHECK (MSG_ConfigstringRoom (CS_STATUSBAR) == 22 * 64);
	TEST_CHECK (MSG_ConfigstringRoom (CS_STATUSBAR + 1) == 21 * 64);
	TEST_CHECK (MSG_ConfigstringRoom (CS_AIRACCEL - 1) == 64);
	TEST_CHECK (MSG_ConfigstringRoom (CS_AIRACCEL) == 64);
}

TEST_LIST = {
	{ "position_direction", test_position_direction },
	{ "count_position_direction_kind", test_count_position_direction_kind },
	{ "position_only", test_position_only },
	{ "explosion_one", test_explosion_one },
	{ "concussion", test_concussion },
	{ "blood_and_gibs", test_blood_and_gibs },
	{ "trails_and_lasers", test_trails_and_lasers },
	{ "beams", test_beams },
	{ "weather", test_weather },
	{ "sprites", test_sprites },
	{ "surface_sprite_and_art_burn", test_surface_sprite_and_art_burn },
	{ "every_type_byte", test_every_type_byte },
	{ "extremes", test_extremes },
	{ "direction_index", test_direction_index },
	{ "cut_message", test_cut_message },
	{ "two_events_in_a_row", test_two_events_in_a_row },
	{ "decoding_is_pure", test_decoding_is_pure },
	{ "muzzle_flash_entity_range", test_muzzle_flash_entity_range },
	{ "muzzle_flash_weapon", test_muzzle_flash_weapon },
	{ "sound_flags", test_sound_flags },
	{ "sound_negative_offset", test_sound_negative_offset },
	{ "sound_channel_sign", test_sound_channel_sign },
	{ "sound_cut", test_sound_cut },
	{ "configstring_room", test_configstring_room },
	{ NULL, NULL }
};
