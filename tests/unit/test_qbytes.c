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
// unit tests of the byte swapping and the small helpers of game/q_shared.c: Swap_Init and the pointers it sets, the
// swap and no-swap functions, Q_fabs, Q_log2 and Com_PageInMemory. The host is little-endian. The expected values are
// written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   Swap_Init         little-endian host                Little* identity                               little_identity
//                                                       Big* swap                                      big_swaps
//   ShortSwap         a normal value                    0x1234 -> 0x3412                               short_swap
//                     the sign bit                      0x8000 -> 0x0080; 0x0080 -> 0x8000 (-32768)    short_sign
//   LongSwap          a normal value, the sign bit      0x12345678 -> 0x78563412; 0x80000000 -> 0x80   long_swap
//   FloatSwap         the bytes reversed                bits 0x3f800000 (1.0) -> 0x0000803f            float_swap
//                     a round trip                      swapping twice gives the input                 float_round_trip
//   *NoSwap           identity                          the same value back                            noswap_identity
//   Q_fabs            normal values                     -2.5 -> 2.5; 2.5 -> 2.5; 0 -> 0                fabs_normal
//                     negative zero, infinity, NaN      the sign bit is cleared                        fabs_special
//   Q_log2            0, 1, 2, 3, 0x7fffffff            0, 0, 1, 1, 30                                 log2_values
//                     a negative value                  -1 and INT_MIN as unsigned: 31                 log2_negative
//   Com_PageInMemory  one byte per 4096 from the end    sums buffer[size-1], size-1-4096, ...          page_in_sums
//                     a size of 0 or 1, and 4097        nothing read; only buffer[4096]                page_in_small
#include "acutest.h"
#include "fakes.h"

float Q_fabs (float f);		// not in the header
short ShortSwap (short l);
short ShortNoSwap (short l);
int LongSwap (int l);
int LongNoSwap (int l);
float FloatSwap (float f);
float FloatNoSwap (float f);
extern int paged_total;

static unsigned int float_bits (float f)
{
	unsigned int	b;

	memcpy (&b, &f, sizeof(b));
	return b;
}

static float bits_float (unsigned int b)
{
	float	f;

	memcpy (&f, &b, sizeof(f));
	return f;
}

static void test_little_identity (void)
{
	Fake_Reset ();
	TEST_CHECK (LittleShort (0x1234) == 0x1234);
	TEST_CHECK (LittleLong (0x12345678) == 0x12345678);
	TEST_CHECK (float_bits (LittleFloat (bits_float (0x3f800000u))) == 0x3f800000u);
}

static void test_big_swaps (void)
{
	Fake_Reset ();
	TEST_CHECK (BigShort (0x1234) == 0x3412);
	TEST_CHECK (BigLong (0x12345678) == 0x78563412);
	TEST_CHECK (float_bits (BigFloat (bits_float (0x3f800000u))) == 0x0000803fu);
}

static void test_short_swap (void)
{
	Fake_Reset ();
	TEST_CHECK (ShortSwap (0x1234) == 0x3412);
	TEST_CHECK (ShortSwap (0) == 0);
	TEST_CHECK (ShortSwap (0x00ff) == (short)0xff00);
}

static void test_short_sign (void)
{
	Fake_Reset ();
	TEST_CHECK (ShortSwap ((short)0x8000) == 0x0080);
	TEST_CHECK (ShortSwap (0x0080) == (short)0x8000);
	TEST_CHECK (ShortSwap (-1) == -1);
}

static void test_long_swap (void)
{
	Fake_Reset ();
	TEST_CHECK (LongSwap (0x12345678) == 0x78563412);
	TEST_CHECK (LongSwap (0x80) == (int)0x80000000u);
	TEST_CHECK (LongSwap ((int)0x80000000u) == 0x80);
	TEST_CHECK (LongSwap (-1) == -1);
}

static void test_float_swap (void)
{
	Fake_Reset ();
	TEST_CHECK (float_bits (FloatSwap (bits_float (0x3f800000u))) == 0x0000803fu);
	TEST_CHECK (float_bits (FloatSwap (bits_float (0x12345678u))) == 0x78563412u);
}

static void test_float_round_trip (void)
{
	Fake_Reset ();
	TEST_CHECK (FloatSwap (FloatSwap (1.5f)) == 1.5f);
	TEST_CHECK (BigFloat (BigFloat (-123.25f)) == -123.25f);
	TEST_CHECK (float_bits (FloatSwap (FloatSwap (bits_float (0x7fc12345u)))) == 0x7fc12345u);
}

static void test_noswap_identity (void)
{
	Fake_Reset ();
	TEST_CHECK (ShortNoSwap (0x1234) == 0x1234);
	TEST_CHECK (LongNoSwap (0x12345678) == 0x12345678);
	TEST_CHECK (FloatNoSwap (2.5f) == 2.5f);
}

static void test_fabs_normal (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_fabs (-2.5f) == 2.5f);
	TEST_CHECK (Q_fabs (2.5f) == 2.5f);
	TEST_CHECK (float_bits (Q_fabs (0.0f)) == 0);
}

static void test_fabs_special (void)
{
	Fake_Reset ();
	TEST_CHECK (float_bits (Q_fabs (bits_float (0x80000000u))) == 0);			// -0.0
	TEST_CHECK (float_bits (Q_fabs (bits_float (0xff800000u))) == 0x7f800000u);	// -inf
	TEST_CHECK (float_bits (Q_fabs (bits_float (0xffc12345u))) == 0x7fc12345u);	// NaN
}

static void test_log2_negative (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_log2 (-1) == 31);
	TEST_CHECK (Q_log2 (-2147483647 - 1) == 31);
}

static void test_log2_values (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_log2 (0) == 0);
	TEST_CHECK (Q_log2 (1) == 0);
	TEST_CHECK (Q_log2 (2) == 1);
	TEST_CHECK (Q_log2 (3) == 1);
	TEST_CHECK (Q_log2 (0x7fffffff) == 30);
}

static void test_page_in_sums (void)
{
	static byte	buffer[10000];
	int			before;

	Fake_Reset ();
	memset (buffer, 0, sizeof(buffer));
	buffer[9999] = 1;
	buffer[5903] = 20;
	buffer[1807] = 100;
	buffer[0] = 7;						// the loop stops before index 0
	buffer[9998] = 9;					// not on the 4096 stride
	before = paged_total;
	Com_PageInMemory (buffer, 10000);
	TEST_CHECK (paged_total - before == 121);
}

static void test_page_in_small (void)
{
	static byte	buffer[4097];
	int			before;

	Fake_Reset ();
	memset (buffer, 5, sizeof(buffer));
	before = paged_total;
	Com_PageInMemory (buffer, 1);
	Com_PageInMemory (buffer, 0);
	TEST_CHECK (paged_total == before);
	Com_PageInMemory (buffer, 4097);
	TEST_CHECK (paged_total - before == 5);
}

TEST_LIST = {
	{ "little_identity", test_little_identity },
	{ "big_swaps", test_big_swaps },
	{ "short_swap", test_short_swap },
	{ "short_sign", test_short_sign },
	{ "long_swap", test_long_swap },
	{ "float_swap", test_float_swap },
	{ "float_round_trip", test_float_round_trip },
	{ "noswap_identity", test_noswap_identity },
	{ "fabs_normal", test_fabs_normal },
	{ "fabs_special", test_fabs_special },
	{ "log2_values", test_log2_values },
	{ "log2_negative", test_log2_negative },
	{ "page_in_sums", test_page_in_sums },
	{ "page_in_small", test_page_in_small },
	{ NULL, NULL }
};
