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
// unit tests of the held voices' rule and arithmetic (client/snd_hold.c). The expected values are written here by hand;
// positions are 32.32 fixed point (a sample is 1 << 32).
//
// Partitions (what, partition, case):
//
//   S_HoldAction    every one of the 16 inputs (held, same, fading, wanted) against the table       action_table
//   S_HoldLoop      loopstart -1, 0, inside, length - 1, length, above                               loop_edges
//   S_HoldPhase     small loops by hand: the old voice at its loop start, middle, last sample and
//                   half a sample past it; in its head (before its loop: the new loop's start);
//                   loops of different lengths and loop starts                                       phase_small
//                   a loop of 1 sample, from and to                                                  phase_one_sample
//                   the same sound: the start is at most one loop's length of steps before fpos      phase_same
//                   loops near 2^24 and 2^30 samples and of 2^31 - 1, at their edges and at spread
//                   positions, against an integer reference (the exact position by 128-bit
//                   multiplication and division made of 64-bit parts): start <= exact < start +
//                   (to_length - to_loop), and the start always inside [to_loop, to_length)         phase_large
//   S_HoldPlace     place 0, half and the top share (0xFFFFFFFF); loop start 0 and inside; loops
//                   of 1 sample and of a power of 2                                                  place_edges
//                   lengths up to 2^31 - 1 with the top share: the product does not pass 2^63, so
//                   the position stays in [loop, length) samples; a hand-worked product             place_large
//
// The pool that uses these (snd_setplay.c) needs the engine and is not tested here.
#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../client/snd_hold.h"

#define SAMPLE(n)	((unsigned long long)(n) << 32)

static void test_action_table (void)
{
	static const struct
	{
		qboolean		held, same, fading, wanted;
		holdaction_t	action;
	} rows[16] =
	{
		{ false, false, false, false, HOLD_NONE },
		{ false, false, true, false, HOLD_NONE },
		{ false, true, false, false, HOLD_NONE },
		{ false, true, true, false, HOLD_NONE },
		{ true, false, false, false, HOLD_RELEASE },
		{ true, false, true, false, HOLD_RELEASE },
		{ true, true, false, false, HOLD_RELEASE },
		{ true, true, true, false, HOLD_RELEASE },
		{ false, false, false, true, HOLD_START },
		{ false, false, true, true, HOLD_WAIT },
		{ false, true, false, true, HOLD_START },		// same means nothing without a held voice
		{ false, true, true, true, HOLD_WAIT },
		{ true, false, false, true, HOLD_SWAP },
		{ true, false, true, true, HOLD_WAIT },
		{ true, true, false, true, HOLD_KEEP },
		{ true, true, true, true, HOLD_KEEP }
	};
	int		i;

	for (i = 0; i < 16; i++)
	{
		TEST_CHECK (S_HoldAction (rows[i].held, rows[i].same, rows[i].fading, rows[i].wanted) == rows[i].action);
		TEST_MSG ("row %d: held %d same %d fading %d wanted %d", i, rows[i].held, rows[i].same, rows[i].fading, rows[i].wanted);
	}
}

static void test_loop_edges (void)
{
	TEST_CHECK (S_HoldLoop (-1, 100) == 0);
	TEST_CHECK (S_HoldLoop (0, 100) == 0);
	TEST_CHECK (S_HoldLoop (40, 100) == 40);
	TEST_CHECK (S_HoldLoop (99, 100) == 99);
	TEST_CHECK (S_HoldLoop (100, 100) == 0);
	TEST_CHECK (S_HoldLoop (150, 100) == 0);
}

static void test_phase_small (void)
{
	// a loop of 100 samples from 0, half way: half way along a loop of 200
	TEST_CHECK (S_HoldPhase (SAMPLE (50), 0, 100, 0, 200) == SAMPLE (100));
	// from a loop of 100 samples from 20 to one of 50 samples from 10: at its start, in its middle
	TEST_CHECK (S_HoldPhase (SAMPLE (20), 20, 120, 10, 60) == SAMPLE (10));
	TEST_CHECK (S_HoldPhase (SAMPLE (70), 20, 120, 10, 60) == SAMPLE (35));
	// at its last sample (99 / 100 of the loop: exactly 59.5) and half a sample past it (99.5 / 100: exactly 59.75); the
	// floor division of the share puts the start below the exact position by less than 50 (the new loop's length)
	TEST_CHECK (S_HoldPhase (SAMPLE (119), 20, 120, 10, 60) == 255550554110ULL);
	TEST_CHECK (SAMPLE (59) + 0x80000000ULL - 255550554110ULL == 2);
	TEST_CHECK (S_HoldPhase (SAMPLE (119) + 0x80000000ULL, 20, 120, 10, 60) == 256624295910ULL);
	TEST_CHECK (SAMPLE (59) + 0xC0000000ULL - 256624295910ULL == 26);
	// in its head, before its loop: the new loop's own start (the head is never played by a change)
	TEST_CHECK (S_HoldPhase (SAMPLE (5), 20, 120, 10, 60) == SAMPLE (10));
	TEST_CHECK (S_HoldPhase (SAMPLE (20) - 1, 20, 120, 10, 60) == SAMPLE (10));
	TEST_CHECK (S_HoldPhase (0, 20, 120, 0, 60) == 0);
}

static void test_phase_one_sample (void)
{
	// from a loop of 1 sample (99 of 100), a quarter through it: a quarter through a loop of 4 samples
	TEST_CHECK (S_HoldPhase (SAMPLE (99) + 0x40000000ULL, 99, 100, 0, 4) == SAMPLE (1));
	// to a loop of 1 sample (7 of 8), from half way along a loop of 100
	TEST_CHECK (S_HoldPhase (SAMPLE (50), 0, 100, 7, 8) == SAMPLE (7) + 0x80000000ULL);
	// a loop of 1 sample to itself: the whole sample position is the loop's, the fraction is kept
	TEST_CHECK (S_HoldPhase (SAMPLE (99) + 12345, 99, 100, 99, 100) == SAMPLE (99) + 12345);
}

static void test_phase_same (void)
{
	unsigned long long	fpos = SAMPLE (57) + 12345, start = S_HoldPhase (fpos, 20, 120, 20, 120);

	TEST_CHECK (start == 244813148120ULL);
	TEST_CHECK (start <= fpos && fpos - start < 100);
	// a whole sample of a loop whose length divides 2^32 comes back exactly
	TEST_CHECK (S_HoldPhase (SAMPLE (30), 0, 64, 0, 64) == SAMPLE (30));
}

// the reference: a 128-bit product of two 64-bit numbers, as hi and lo words
static void Mul128 (unsigned long long a, unsigned long long b, unsigned long long *hi, unsigned long long *lo)
{
	unsigned long long	a0 = a & 0xFFFFFFFFu, a1 = a >> 32, b0 = b & 0xFFFFFFFFu, b1 = b >> 32;
	unsigned long long	p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
	unsigned long long	mid = (p00 >> 32) + (p01 & 0xFFFFFFFFu) + (p10 & 0xFFFFFFFFu);

	*lo = (mid << 32) | (p00 & 0xFFFFFFFFu);
	*hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

// the reference: (hi, lo) / d rounded down, by long division a bit at a time; the quotient fits 64 bits here
static unsigned long long Div128 (unsigned long long hi, unsigned long long lo, unsigned long long d)
{
	unsigned long long	r = 0, q = 0;
	int					i;

	for (i = 127; i >= 0; i--)
	{
		unsigned long long	bit = i >= 64 ? (hi >> (i - 64)) & 1 : (lo >> i) & 1;
		int					carry = (int)(r >> 63);

		r = (r << 1) | bit;
		q <<= 1;
		if (carry || r >= d)
		{
			r -= d;
			q |= 1;
		}
	}
	return q;
}

// the exact position rounded down to a 32.32 step: to_loop + (fpos - loop) * (to_length - to_loop) / (length - loop)
static unsigned long long Phase_Exact (unsigned long long fpos, int loop, int length, int to_loop, int to_length)
{
	unsigned long long	hi, lo;

	if (fpos < SAMPLE (loop))
		return SAMPLE (to_loop);
	Mul128 (fpos - SAMPLE (loop), (unsigned long long)(to_length - to_loop), &hi, &lo);
	return SAMPLE (to_loop) + Div128 (hi, lo, (unsigned long long)(length - loop));
}

static void Phase_Check (unsigned long long fpos, int loop, int length, int to_loop, int to_length)
{
	unsigned long long	start = S_HoldPhase (fpos, loop, length, to_loop, to_length);
	unsigned long long	exact = Phase_Exact (fpos, loop, length, to_loop, to_length);

	TEST_CHECK (start <= exact && exact < start + (unsigned long long)(to_length - to_loop));
	TEST_CHECK (start >= SAMPLE (to_loop) && start < SAMPLE (to_length));
	TEST_MSG ("fpos %llu, loop %d of %d, to %d of %d: start %llu, exact %llu", fpos, loop, length, to_loop, to_length, start, exact);
}

static void test_phase_large (void)
{
	static const int	sounds[][2] =
	{
		{ 0, 1 << 24 }, { 12345, (1 << 24) - 7 }, { (1 << 24) - 1, 1 << 24 }, { 0, 1 << 30 }, { 999999, (1 << 30) - 3 },
		{ 0, 0x7FFFFFFF }, { 0x7FFFFFFE, 0x7FFFFFFF }, { 0, 3 }, { 1, 100 }
	};
	const int			n = (int)(sizeof(sounds) / sizeof(sounds[0]));
	unsigned long long	seed = 1;
	int					a, b, k;

	// the reference itself, on a value worked by hand: (2^40 * 3) / 2 = 3 * 2^39
	{
		unsigned long long	hi, lo;

		Mul128 (1ULL << 40, 3, &hi, &lo);
		TEST_CHECK (hi == 0 && Div128 (hi, lo, 2) == 3ULL << 39);
		Mul128 (0xFFFFFFFFFFFFFFFFULL, 0xFFFFFFFFFFFFFFFFULL, &hi, &lo);
		TEST_CHECK (hi == 0xFFFFFFFFFFFFFFFEULL && lo == 1);
		TEST_CHECK (Div128 (1ULL << 20, 0, 1ULL << 40) == 1ULL << 44);
	}

	for (a = 0; a < n; a++)
		for (b = 0; b < n; b++)
		{
			int					loop = sounds[a][0], length = sounds[a][1];
			unsigned long long	last = SAMPLE (length) - 1;

			// the loop's start, its middle, its last sample, the last step before its end, and the head
			Phase_Check (SAMPLE (loop), loop, length, sounds[b][0], sounds[b][1]);
			Phase_Check (SAMPLE (loop) + (SAMPLE (length - loop) >> 1), loop, length, sounds[b][0], sounds[b][1]);
			Phase_Check (SAMPLE (length - 1), loop, length, sounds[b][0], sounds[b][1]);
			Phase_Check (last, loop, length, sounds[b][0], sounds[b][1]);
			if (loop > 0)
				Phase_Check (SAMPLE (loop) - 1, loop, length, sounds[b][0], sounds[b][1]);
			// spread positions inside the loop (a fixed linear congruential sequence)
			for (k = 0; k < 64; k++)
			{
				seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
				Phase_Check (SAMPLE (loop) + seed % (SAMPLE (length) - SAMPLE (loop)), loop, length, sounds[b][0], sounds[b][1]);
			}
		}
}

static void test_place_edges (void)
{
	// the loop's start at place 0, whatever the loop and length
	TEST_CHECK (S_HoldPlace (0, 0, 100) == 0);
	TEST_CHECK (S_HoldPlace (0, 20, 120) == SAMPLE (20));
	TEST_CHECK (S_HoldPlace (0, 99, 100) == SAMPLE (99));
	// half the loop: loop start 0, and a loop that starts inside the sound
	TEST_CHECK (S_HoldPlace (0x80000000u, 0, 100) == SAMPLE (50));
	TEST_CHECK (S_HoldPlace (0x80000000u, 20, 120) == SAMPLE (70));
	TEST_CHECK (S_HoldPlace (0x40000000u, 0, 64) == SAMPLE (16));
	TEST_CHECK (S_HoldPlace (0x80000000u, 0, 64) == SAMPLE (32));
	// the top share: one step of the share short of the loop's end
	TEST_CHECK (S_HoldPlace (0xFFFFFFFFu, 0, 100) == 0xFFFFFFFFULL * 100);
	TEST_CHECK (S_HoldPlace (0xFFFFFFFFu, 20, 120) == SAMPLE (20) + 0xFFFFFFFFULL * 100);
	TEST_CHECK (S_HoldPlace (0xFFFFFFFFu, 0, 100) < SAMPLE (100));
	TEST_CHECK (S_HoldPlace (0xFFFFFFFFu, 20, 120) < SAMPLE (120));
	// a loop of 1 sample: the position stays within that sample
	TEST_CHECK (S_HoldPlace (0, 99, 100) == SAMPLE (99));
	TEST_CHECK (S_HoldPlace (0x80000000u, 99, 100) == SAMPLE (99) + 0x80000000ULL);
	TEST_CHECK (S_HoldPlace (0xFFFFFFFFu, 99, 100) == SAMPLE (99) + 0xFFFFFFFFULL);
	TEST_CHECK (S_HoldPlace (0x12345678u, 0, 1) == 0x12345678ULL);
	// a share of a power of 2's length is a shift
	TEST_CHECK (S_HoldPlace (0x12345678u, 0, 1 << 10) == 0x12345678ULL << 10);
	TEST_CHECK (S_HoldPlace (0x12345678u, 8, 8 + (1 << 10)) == SAMPLE (8) + (0x12345678ULL << 10));
}

static void test_place_large (void)
{
	static const int	lengths[] = { 1 << 24, (1 << 24) - 7, 1 << 30, (1 << 30) - 3, 0x7FFFFFFF };
	static const int	loops[] = { 0, 1, 12345 };
	static const unsigned	places[] = { 0, 1, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFEu, 0xFFFFFFFFu };
	int					a, b, c;

	// the top share of the longest sound by hand: 0xFFFFFFFF * 0x7FFFFFFF
	TEST_CHECK (S_HoldPlace (0xFFFFFFFFu, 0, 0x7FFFFFFF) == 0x7FFFFFFE80000001ULL);
	TEST_CHECK (S_HoldPlace (0xFFFFFFFFu, 0x7FFFFFFE, 0x7FFFFFFF) == SAMPLE (0x7FFFFFFE) + 0xFFFFFFFFULL);

	// the position lies in [loop, length) samples, so no product wrapped
	for (a = 0; a < (int)(sizeof(lengths) / sizeof(lengths[0])); a++)
		for (b = 0; b < (int)(sizeof(loops) / sizeof(loops[0])); b++)
			for (c = 0; c < (int)(sizeof(places) / sizeof(places[0])); c++)
			{
				unsigned long long	at = S_HoldPlace (places[c], loops[b], lengths[a]);

				TEST_CHECK (at >= SAMPLE (loops[b]) && at < SAMPLE (lengths[a]));
				TEST_MSG ("place %#x, loop %d of %d: %llu", places[c], loops[b], lengths[a], at);
			}
}

TEST_LIST = {
	{ "action_table", test_action_table },
	{ "loop_edges", test_loop_edges },
	{ "phase_small", test_phase_small },
	{ "phase_one_sample", test_phase_one_sample },
	{ "phase_same", test_phase_same },
	{ "phase_large", test_phase_large },
	{ "place_edges", test_place_edges },
	{ "place_large", test_place_large },
	{ NULL, NULL }
};
