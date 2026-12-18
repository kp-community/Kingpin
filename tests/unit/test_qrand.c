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
// unit tests of the shared random number generator (game/q_shared.c and its header): the Windows C runtime's rand and
// srand, results 0 to Q_RAND_MAX, seed 1. The expected values are written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   Q_rand       default seed 1                      the first 10 values: 41, 18467, 6334, ...      rand_default_seed
//   Q_srand      a seed in the middle                4242: 13891, 22171, 8669, 6693, 17999          rand_seed_4242
//                seed 0                              38, 7719, 21238                                rand_seed_zero
//                seed 0xffffffff                     35, 29739, 3374                                rand_seed_max
//                the same seed twice                 the same sequence again                        rand_reseed_repeats
//   Q_rand       range                               100,000 draws, each in 0..0x7fff               rand_range
//   Q_rand_r     its own state, the same seed        the sequence of Q_rand, Q_rand untouched       rand_r_own_state
//                (the renderer's copy has no Q_rand_r: this case is not built there)
#include "acutest.h"
#include "fakes.h"

// the next values of Q_rand must be these
static int rand_follows (const int *want, int count)
{
	int	i;

	for (i = 0; i < count; i++)
	{
		if (Q_rand () != want[i])
			return 0;
	}
	return 1;
}

static void test_rand_default_seed (void)
{
	static const int	want[10] = { 41, 18467, 6334, 26500, 19169, 15724, 11478, 29358, 26962, 24464 };

	Fake_Reset ();
	Q_srand (1);
	TEST_CHECK (rand_follows (want, 10));
}

static void test_rand_seed_4242 (void)
{
	static const int	want[5] = { 13891, 22171, 8669, 6693, 17999 };

	Fake_Reset ();
	Q_srand (4242);
	TEST_CHECK (rand_follows (want, 5));
}

static void test_rand_seed_zero (void)
{
	static const int	want[3] = { 38, 7719, 21238 };

	Fake_Reset ();
	Q_srand (0);
	TEST_CHECK (rand_follows (want, 3));
}

static void test_rand_seed_max (void)
{
	static const int	want[3] = { 35, 29739, 3374 };

	Fake_Reset ();
	Q_srand (0xffffffffu);
	TEST_CHECK (rand_follows (want, 3));
}

static void test_rand_reseed_repeats (void)
{
	static const int	want[3] = { 41, 18467, 6334 };

	Fake_Reset ();
	Q_srand (1);
	Q_rand ();
	Q_rand ();
	Q_srand (1);
	TEST_CHECK (rand_follows (want, 3));
}

static void test_rand_range (void)
{
	int	i, r, bad = 0;

	Fake_Reset ();
	Q_srand (1);
	for (i = 0; i < 100000; i++)
	{
		r = Q_rand ();
		bad += r < 0 || r > 0x7fff;
	}
	TEST_CHECK (bad == 0);
}

#ifndef KP_UNIT_REF_COPY // differs until Q_rand converges
static void test_rand_r_own_state (void)
{
	static const int	want[4] = { 41, 18467, 6334, 26500 };
	unsigned int		state = 1;
	int					i, same = 1;

	Fake_Reset ();
	Q_srand (4242);
	for (i = 0; i < 4; i++)
		same &= Q_rand_r (&state) == want[i];
	TEST_CHECK (same);
	TEST_CHECK (state != 1);
	TEST_CHECK (Q_rand () == 13891);	// Q_rand's state was not moved by Q_rand_r
	TEST_CHECK (Q_rand () == 22171);
}
#endif

TEST_LIST = {
	{ "rand_default_seed", test_rand_default_seed },
	{ "rand_seed_4242", test_rand_seed_4242 },
	{ "rand_seed_zero", test_rand_seed_zero },
	{ "rand_seed_max", test_rand_seed_max },
	{ "rand_reseed_repeats", test_rand_reseed_repeats },
	{ "rand_range", test_rand_range },
#ifndef KP_UNIT_REF_COPY // differs until Q_rand converges
	{ "rand_r_own_state", test_rand_r_own_state },
#endif
	{ NULL, NULL }
};
