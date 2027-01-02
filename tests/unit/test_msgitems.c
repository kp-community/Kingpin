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
// unit tests of the message buffers' write log and item reader (qcommon/msg.c), which GAMEDATA carries (KP-RFC 0003,
// Section 9.3). The items here come from a reader over an array, one item for each byte of the buffer; the GAMEDATA
// bytes of the items are test_msg_kpnp.c's.
#include "acutest.h"
#include "fakes.h"

#define	TEST_LOG_MAX	32

static msgitem_t	test_log_items[TEST_LOG_MAX];
static msglog_t		test_log;
static byte			test_data[256];

// a buffer that logs its write calls into test_log (max items)
static void log_buffer (sizebuf_t *sb, int max)
{
	Fake_Reset ();
	SZ_Init (sb, test_data, sizeof(test_data));
	memset (&test_log, 0, sizeof(test_log));
	test_log.item = test_log_items;
	test_log.max = max;
	sb->log = &test_log;
}

/*
==============================================================================

an item reader over an array: the buffer's readcount is the index of the next item, so a copy of the buffer reads the
same items

==============================================================================
*/

static const msgitem_t	*test_items;
static int				test_malformed;		// the index of an item the reader refuses (malformed or cut short); -1: none

static qboolean test_item (sizebuf_t *msg, msgitem_t *out)
{
	if (msg->readcount == test_malformed)
		return false;
	*out = test_items[msg->readcount++];
	return true;
}

// a buffer of count items for the MSG_Read calls
static void item_buffer (sizebuf_t *sb, const msgitem_t *items, int count)
{
	static byte	data[TEST_LOG_MAX];

	Fake_Reset ();
	SZ_Init (sb, data, sizeof(data));
	sb->cursize = count;
	sb->item = test_item;
	test_items = items;
	test_malformed = -1;
}

static msgitem_t num_item (int kind, int64_t num)
{
	msgitem_t	item;

	memset (&item, 0, sizeof(item));
	item.kind = kind;
	item.u.num = num;
	return item;
}

static msgitem_t pos_item (int64_t x, int64_t y, int64_t z)
{
	msgitem_t	item;

	memset (&item, 0, sizeof(item));
	item.kind = MI_POS;
	item.u.pos[0] = x;
	item.u.pos[1] = y;
	item.u.pos[2] = z;
	return item;
}

// the read stopped as protocol 32's read past the end leaves it (also for a refused item)
static int stopped (const sizebuf_t *sb)
{
	return sb->readcount == sb->cursize + 1;
}

/*
==============================================================================

the write log

==============================================================================
*/

// a buffer starts with no log and no item reader
static void test_init (void)
{
	sizebuf_t	sb;
	byte		data[16];

	Fake_Reset ();
	memset (&sb, 0xff, sizeof(sb));
	SZ_Init (&sb, data, sizeof(data));
	TEST_CHECK (!sb.log && !sb.item && sb.data == data && sb.maxsize == sizeof(data));
}

// the write calls a game makes, into sb
static void write_calls (sizebuf_t *sb)
{
	vec3_t	pos = {30000, -1, 12.9f};
	vec3_t	up = {0, 0, 1};

	MSG_WriteChar (sb, -5);
	MSG_WriteByte (sb, 200);
	MSG_WriteShort (sb, -300);
	MSG_WriteLong (sb, -123456789);
	MSG_WriteFloat (sb, 1.5f);
	MSG_WriteString (sb, "hi");
	MSG_WriteString (sb, NULL);
	MSG_WritePos (sb, pos);
	MSG_WriteDir (sb, up);
	MSG_WriteDir (sb, NULL);
	MSG_WriteAngle (sb, 90);
	MSG_WriteAngle16 (sb, -45);
}

// every write call is one item with the value as passed, and its bytes are the bytes a buffer with no log gets
static void test_log_writes (void)
{
	sizebuf_t	sb, plain;
	byte		plain_data[256];
	msgitem_t	*it = test_log_items;

	log_buffer (&sb, TEST_LOG_MAX);
	write_calls (&sb);
	SZ_Init (&plain, plain_data, sizeof(plain_data));
	write_calls (&plain);
	TEST_CHECK (sb.cursize == plain.cursize && !memcmp (sb.data, plain.data, sb.cursize));

	TEST_CHECK_ (test_log.count == 12 && !test_log.unusable, "%d items", test_log.count);
	TEST_CHECK (it[0].kind == MI_BYTE && it[0].u.num == -5);
	TEST_CHECK (it[1].kind == MI_BYTE && it[1].u.num == 200);
	TEST_CHECK (it[2].kind == MI_SHORT && it[2].u.num == -300);
	TEST_CHECK (it[3].kind == MI_LONG && it[3].u.num == -123456789);
	TEST_CHECK (it[4].kind == MI_FLOAT && it[4].u.f32 == 0x3fc00000u);
	TEST_CHECK (it[5].kind == MI_STRING && it[5].u.str.len == 2 && !memcmp (it[5].u.str.text, "hi", 2));
	TEST_CHECK (it[6].kind == MI_STRING && it[6].u.str.len == 0);
	TEST_CHECK (it[7].kind == MI_POS && it[7].u.pos[0] == 240000 && it[7].u.pos[1] == -8 && it[7].u.pos[2] == 103);
	TEST_CHECK (it[8].kind == MI_DIR && it[8].u.num >= 0 && it[8].u.num < NUMVERTEXNORMALS && it[8].u.num == sb.data[22]);	// after 22 bytes
	TEST_CHECK (it[9].kind == MI_DIR && it[9].u.num == 0);
	TEST_CHECK (it[10].kind == MI_ANGLE && it[10].u.num == 64);
	TEST_CHECK (it[11].kind == MI_SHORT && it[11].u.num == ANGLE2SHORT (-45.0f));
}

// a position is one item whatever its size; its bytes are the low 16 bits of each coordinate's eighths, and a
// coordinate outside the 32-bit range of eighths (or not a number) is logged outside it with 0 as its low 16 bits
static void test_log_far_pos (void)
{
	static const byte	bytes[] = {0x80, 0xa9, 0xf8, 0xff, 0x60, 0x00};	// 240000, -8, 96 cut to 16 bits
	sizebuf_t			sb;
	vec3_t				distant = {30000, -1, 12};
	vec3_t				outside = {1e10f, -1e10f, -0.9f};
	vec3_t				edge = {268435440, -268435456, 0};	// 2^28 - 16 and -2^28 units, both floats

	log_buffer (&sb, TEST_LOG_MAX);
	MSG_WritePos (&sb, distant);
	TEST_CHECK (test_log.count == 1 && sb.cursize == 6 && !memcmp (sb.data, bytes, sizeof(bytes)));
	TEST_CHECK (test_log_items[0].u.pos[0] == 240000 && test_log_items[0].u.pos[1] == -8);

	MSG_WritePos (&sb, outside);
	TEST_CHECK (test_log_items[1].u.pos[0] == 4294967296LL && test_log_items[1].u.pos[1] == -4294967296LL);
	TEST_CHECK (test_log_items[1].u.pos[2] == -7);		// cut toward zero
	TEST_CHECK (!sb.data[6] && !sb.data[7] && !sb.data[8] && !sb.data[9] && sb.data[10] == 0xf9 && sb.data[11] == 0xff);

	outside[0] = NAN;
	MSG_WritePos (&sb, outside);
	TEST_CHECK (test_log_items[2].u.pos[0] == 4294967296LL && !sb.data[12] && !sb.data[13]);

	MSG_WritePos (&sb, edge);
	TEST_CHECK (test_log_items[3].u.pos[0] == 2147483520LL && test_log_items[3].u.pos[1] == INT32_MIN);
	TEST_CHECK (test_log.count == 4);
}

// SZ_Clear empties the log and makes it usable again
static void test_log_clear (void)
{
	sizebuf_t	sb;

	log_buffer (&sb, 1);
	MSG_WriteByte (&sb, 1);
	MSG_WriteByte (&sb, 2);
	TEST_CHECK (test_log.count == 1 && test_log.unusable);
	SZ_Clear (&sb);
	TEST_CHECK (test_log.count == 0 && !test_log.unusable && sb.cursize == 0);
	MSG_WriteByte (&sb, 3);
	TEST_CHECK (test_log.count == 1 && !test_log.unusable && test_log_items[0].u.num == 3);
}

// bytes written by other means than a write call, or a write call into a full log, make the log unusable; a raw write
// of no byte does not
static void test_log_raw_write (void)
{
	sizebuf_t	sb;

	log_buffer (&sb, TEST_LOG_MAX);
	SZ_Write (&sb, "x", 0);
	TEST_CHECK (!test_log.unusable);
	SZ_Write (&sb, "x", 1);
	TEST_CHECK (test_log.unusable && test_log.count == 0);

	log_buffer (&sb, TEST_LOG_MAX);
	MSG_WriteByte (&sb, 12);
	SZ_Print (&sb, "text");
	TEST_CHECK (test_log.unusable && test_log.count == 1);

	log_buffer (&sb, 2);
	MSG_WriteByte (&sb, 1);
	MSG_WriteShort (&sb, 2);
	TEST_CHECK (!test_log.unusable);
	MSG_WriteLong (&sb, 3);
	TEST_CHECK (test_log.unusable && test_log.count == 2 && sb.cursize == 7);
}

// an overflow empties a buffer that allows one: its log is unusable until it is cleared
static void test_log_overflow (void)
{
	sizebuf_t	sb;

	log_buffer (&sb, TEST_LOG_MAX);
	sb.maxsize = 4;
	sb.allowoverflow = true;
	MSG_WriteShort (&sb, 1);
	MSG_WriteLong (&sb, 2);
	TEST_CHECK (sb.overflowed && sb.cursize == 4 && test_log.unusable);
	SZ_Clear (&sb);
	TEST_CHECK (!test_log.unusable && test_log.count == 0);
}

// a buffer with no log takes no item
static void test_no_log (void)
{
	sizebuf_t	sb;

	Fake_Reset ();
	SZ_Init (&sb, test_data, sizeof(test_data));
	MSG_WriteByte (&sb, 1);
	SZ_Write (&sb, "ab", 2);
	SZ_Clear (&sb);
	TEST_CHECK (!sb.log && sb.cursize == 0);
}

/*
==============================================================================

the item reader

==============================================================================
*/

// an integer item wider than the call's value keeps its low bits, as protocol 32's write keeps them (9.3, A.2)
static void test_read_narrowing (void)
{
	static const msgitem_t	items[] = {
		{MI_BYTE, {300}}, {MI_BYTE, {-1}}, {MI_SHORT, {70000}}, {MI_BYTE, {200}}, {MI_BYTE, {-1}}, {MI_SHORT, {-1}},
		{MI_SHORT, {32768}}, {MI_LONG, {INT32_MIN}}, {MI_LONG, {INT32_MAX}}, {MI_BYTE, {INT32_MIN}}
	};
	sizebuf_t				sb;

	item_buffer (&sb, items, 10);
	TEST_CHECK (MSG_ReadByte (&sb) == 44);
	TEST_CHECK (MSG_ReadByte (&sb) == 255);
	TEST_CHECK (MSG_ReadShort (&sb) == 4464);
	TEST_CHECK (MSG_ReadChar (&sb) == -56);
	TEST_CHECK (MSG_ReadChar (&sb) == -1);
	TEST_CHECK (MSG_ReadShort (&sb) == -1);
	TEST_CHECK (MSG_ReadShort (&sb) == -32768);
	TEST_CHECK (MSG_ReadLong (&sb) == INT32_MIN);
	TEST_CHECK (MSG_ReadLong (&sb) == INT32_MAX);
	TEST_CHECK (MSG_ReadByte (&sb) == 0);
	TEST_CHECK (sb.readcount == sb.cursize);
}

// a float by its bits, a string, an angle and a direction by their bytes
static void test_read_kinds (void)
{
	static char		text[3000];
	msgitem_t		items[7];
	sizebuf_t		sb;
	vec3_t			dir;
	char			*s;

	memset (text, 'a', sizeof(text));
	items[0] = num_item (MI_FLOAT, 0);
	items[0].u.f32 = 0xc0490fdbu;		// -pi
	items[1] = num_item (MI_STRING, 0);
	items[1].u.str.text = "kingpin";
	items[1].u.str.len = 4;				// not ended by a zero: the item says how many
	items[2] = num_item (MI_ANGLE, 64);
	items[3] = num_item (MI_ANGLE, 192);
	items[4] = num_item (MI_DIR, 5);
	items[5] = num_item (MI_STRING, 0);
	items[5].u.str.text = text;
	items[5].u.str.len = sizeof(text);
	items[6] = num_item (MI_BYTE, 9);

	item_buffer (&sb, items, 7);
	TEST_CHECK (MSG_ReadFloat (&sb) == -3.14159274f);
	s = MSG_ReadString (&sb);
	TEST_CHECK (!strcmp (s, "king"));
	TEST_CHECK (MSG_ReadAngle (&sb) == 90);
	TEST_CHECK (MSG_ReadAngle (&sb) == -90);
	MSG_ReadDir (&sb, dir);
	TEST_CHECK (VectorCompare (dir, bytedirs[5]));
	s = MSG_ReadString (&sb);
	TEST_CHECK (strlen (s) == 2047 && s[0] == 'a');		// protocol 32's read keeps no more; the item is taken whole
	TEST_CHECK (MSG_ReadByte (&sb) == 9 && sb.readcount == sb.cursize);
}

static int pos_is (const vec3_t pos, float x, float y, float z)
{
	return pos[0] == x && pos[1] == y && pos[2] == z;
}

// a position is one position item, or three short or three long items, in eighths, taken whole
static void test_read_positions (void)
{
	msgitem_t	items[7];
	sizebuf_t	sb;
	vec3_t		pos;

	items[0] = pos_item (240000, -8, 96);
	items[1] = num_item (MI_SHORT, 80000);
	items[2] = num_item (MI_SHORT, 16);
	items[3] = num_item (MI_SHORT, -24);
	items[4] = num_item (MI_LONG, INT32_MIN);
	items[5] = num_item (MI_LONG, INT32_MAX);
	items[6] = num_item (MI_LONG, 4);
	item_buffer (&sb, items, 7);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (pos_is (pos, 30000, -1, 12));
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (pos_is (pos, 10000, 2, -3));
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (pos_is (pos, -268435456.0f, 268435456.0f, 0.5f));
	TEST_CHECK (sb.readcount == sb.cursize);

	TEST_CASE ("the ends of the range");
	items[0] = pos_item (INT32_MIN, INT32_MAX, 0);
	item_buffer (&sb, items, 1);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (pos[0] == -268435456.0f && pos[1] == 268435456.0f);

	TEST_CASE ("the nearest float to eighths that are no float's image");
	items[0] = pos_item (16777217, 16777219, 0);
	item_buffer (&sb, items, 1);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (pos_is (pos, 2097152.0f, 2097152.5f, 0));
}

// a far position written by the position call reads back as the float that was passed
static void test_far_round_trip (void)
{
	vec3_t		sent = {3000000.25f, -268435456.0f, 1048576.125f};
	vec3_t		pos;
	sizebuf_t	sb;

	log_buffer (&sb, TEST_LOG_MAX);
	MSG_WritePos (&sb, sent);
	item_buffer (&sb, test_log.item, test_log.count);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (VectorCompare (pos, sent) && sb.readcount == sb.cursize);
}

// a coordinate outside the 32-bit range of eighths, three integers of two kinds, or another kind is refused
static void test_read_position_refusals (void)
{
	msgitem_t	items[3];
	sizebuf_t	sb;
	vec3_t		pos;

	TEST_CASE ("a coordinate at 2^31");
	items[0] = pos_item (0, 2147483648LL, 0);
	item_buffer (&sb, items, 1);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (stopped (&sb) && pos_is (pos, -0.125f, -0.125f, -0.125f));

	TEST_CASE ("a coordinate below -2^31");
	items[0] = pos_item (-2147483649LL, 0, 0);
	item_buffer (&sb, items, 1);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (stopped (&sb));

	TEST_CASE ("a long at 2^31 as a coordinate");
	items[0] = num_item (MI_LONG, 0);
	items[1] = num_item (MI_LONG, 2147483648LL);
	items[2] = num_item (MI_LONG, 0);
	item_buffer (&sb, items, 3);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (stopped (&sb));

	TEST_CASE ("a short, then a long");
	items[1] = num_item (MI_SHORT, 0);
	item_buffer (&sb, items, 3);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (stopped (&sb));

	TEST_CASE ("a byte");
	items[0] = num_item (MI_BYTE, 0);
	item_buffer (&sb, items, 3);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (stopped (&sb));

	TEST_CASE ("two shorts, then the end");
	items[0] = num_item (MI_SHORT, 0);
	items[1] = num_item (MI_SHORT, 0);
	item_buffer (&sb, items, 2);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (stopped (&sb));
}

// an item of another kind, an integer outside the 32-bit range and an item the reader refuses are protocol errors; a
// read past the last item is protocol 32's read past the end
static void test_read_refusals (void)
{
	msgitem_t	items[2];
	sizebuf_t	sb;
	byte		data[4];
	vec3_t		dir = {1, 1, 1};

	TEST_CASE ("another kind");
	items[0] = num_item (MI_BYTE, 1);
	item_buffer (&sb, items, 1);
	TEST_CHECK (MSG_ReadShort (&sb) == -1 && stopped (&sb));
	item_buffer (&sb, items, 1);
	TEST_CHECK (MSG_ReadAngle (&sb) == -1 * (360.0f / 256) && stopped (&sb));

	TEST_CASE ("an integer outside the 32-bit range");
	items[0] = num_item (MI_BYTE, 2147483648LL);
	item_buffer (&sb, items, 1);
	TEST_CHECK (MSG_ReadByte (&sb) == -1 && stopped (&sb));
	items[0] = num_item (MI_LONG, -2147483649LL);
	item_buffer (&sb, items, 1);
	TEST_CHECK (MSG_ReadLong (&sb) == -1 && stopped (&sb));

	TEST_CASE ("a direction out of the table");
	items[0] = num_item (MI_DIR, 200);
	item_buffer (&sb, items, 1);
	TEST_CHECK (!MSG_ReadDir (&sb, dir));
	TEST_CHECK (stopped (&sb) && !dir[0] && !dir[1] && !dir[2]);

	TEST_CASE ("an item the reader refuses (cut short or malformed)");
	items[0] = num_item (MI_BYTE, 7);
	items[1] = num_item (MI_BYTE, 8);
	item_buffer (&sb, items, 2);
	test_malformed = 1;
	TEST_CHECK (MSG_ReadByte (&sb) == 7);
	TEST_CHECK (MSG_ReadByte (&sb) == -1 && stopped (&sb));

	TEST_CASE ("past the last item");
	item_buffer (&sb, items, 1);
	TEST_CHECK (MSG_ReadByte (&sb) == 7);
	TEST_CHECK (MSG_ReadByte (&sb) == -1 && stopped (&sb));
	TEST_CHECK (!strcmp (MSG_ReadString (&sb), "") && MSG_ReadFloat (&sb) == -1 && stopped (&sb));
	sb.readcount = 0;
	sb.cursize = 0;
	TEST_CHECK (MSG_ReadLong (&sb) == -1 && stopped (&sb));

	TEST_CASE ("the readers no GAMEDATA layout has");
	item_buffer (&sb, items, 2);
	MSG_ReadData (&sb, data, sizeof(data));
	TEST_CHECK (stopped (&sb) && data[0] == 0xff);
	item_buffer (&sb, items, 2);
	TEST_CHECK (!strcmp (MSG_ReadStringLine (&sb), "") && stopped (&sb));
}

// the reader keeps no state outside the buffer: a copy reads the same items
static void test_read_copy (void)
{
	msgitem_t	items[3];
	sizebuf_t	sb, peek;
	vec3_t		pos;

	items[0] = num_item (MI_BYTE, 4);
	items[1] = pos_item (8, 16, 24);
	items[2] = num_item (MI_SHORT, 9);
	item_buffer (&sb, items, 3);
	TEST_CHECK (MSG_ReadByte (&sb) == 4);
	peek = sb;
	MSG_ReadPos (&peek, pos);
	TEST_CHECK (pos_is (pos, 1, 2, 3) && MSG_ReadShort (&peek) == 9 && peek.readcount == peek.cursize);
	MSG_ReadPos (&sb, pos);
	TEST_CHECK (pos_is (pos, 1, 2, 3) && MSG_ReadShort (&sb) == 9 && sb.readcount == sb.cursize);
}

// the items a write logs read back as its bytes do: a GAMEDATA message reads as the protocol 32 message of the same calls
static void test_round_trip (void)
{
	sizebuf_t	bytes, items;
	vec3_t		pa, pb, da, db;
	char		sa[16];

	log_buffer (&bytes, TEST_LOG_MAX);
	write_calls (&bytes);
	MSG_WriteCoord (&bytes, -2.5f);
	item_buffer (&items, test_log.item, test_log.count);
	MSG_BeginReading (&bytes);

	TEST_CHECK (MSG_ReadChar (&bytes) == MSG_ReadChar (&items));
	TEST_CHECK (MSG_ReadByte (&bytes) == MSG_ReadByte (&items));
	TEST_CHECK (MSG_ReadShort (&bytes) == MSG_ReadShort (&items));
	TEST_CHECK (MSG_ReadLong (&bytes) == MSG_ReadLong (&items));
	TEST_CHECK (MSG_ReadFloat (&bytes) == MSG_ReadFloat (&items));
	Com_sprintf (sa, sizeof(sa), "%s", MSG_ReadString (&bytes));
	TEST_CHECK (!strcmp (sa, MSG_ReadString (&items)));
	Com_sprintf (sa, sizeof(sa), "%s", MSG_ReadString (&bytes));
	TEST_CHECK (!strcmp (sa, MSG_ReadString (&items)));
	MSG_ReadPos (&bytes, pa);
	MSG_ReadPos (&items, pb);
	TEST_CHECK (pa[1] == pb[1] && pa[2] == pb[2] && pb[0] == 30000);	// x is past 4096: protocol 32 keeps 16 bits
	MSG_ReadDir (&bytes, da);
	MSG_ReadDir (&items, db);
	TEST_CHECK (VectorCompare (da, db));
	MSG_ReadDir (&bytes, da);
	MSG_ReadDir (&items, db);
	TEST_CHECK (VectorCompare (da, db));
	TEST_CHECK (MSG_ReadAngle (&bytes) == MSG_ReadAngle (&items));
	TEST_CHECK (MSG_ReadAngle16 (&bytes) == MSG_ReadAngle16 (&items));
	TEST_CHECK (MSG_ReadCoord (&bytes) == MSG_ReadCoord (&items));
	TEST_CHECK (bytes.readcount == bytes.cursize && items.readcount == items.cursize);
}

TEST_LIST = {
	{ "init", test_init },
	{ "log_writes", test_log_writes },
	{ "log_far_pos", test_log_far_pos },
	{ "far_round_trip", test_far_round_trip },
	{ "log_clear", test_log_clear },
	{ "log_raw_write", test_log_raw_write },
	{ "log_overflow", test_log_overflow },
	{ "no_log", test_no_log },
	{ "read_narrowing", test_read_narrowing },
	{ "read_kinds", test_read_kinds },
	{ "read_positions", test_read_positions },
	{ "read_position_refusals", test_read_position_refusals },
	{ "read_refusals", test_read_refusals },
	{ "read_copy", test_read_copy },
	{ "round_trip", test_round_trip },
	{ NULL, NULL }
};
