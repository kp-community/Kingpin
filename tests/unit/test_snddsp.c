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
// unit tests of the core of each voice's processing (client/snd_dsp.c, snd_dsp.h), which needs nothing of the engine:
// a record of zeros is the neutral voice, and the neutral answers of the reads, the step, the filter, Doppler, the
// acoustics, the start position and the onset.
//
// Partitions (function, partition, representative input, case):
//
//   SndDsp_Neutral       a record of zeros; each state or target set alone      neutral; not neutral   neutral_voice
//                        a pitch target of 1                                     neutral                neutral_voice
//   SndDsp_Step          pitch 1                                                 1 in 32.32             neutral_answers
//   SndDsp_ReadMono      8-bit and 16-bit at whole positions; past the end       the samples; 0         neutral_answers
//   SndDsp_ReadStereo    a whole position; past the end                          both sides; 0          neutral_answers
//   SndDsp_DopplerPitch  no motion                                               1                      neutral_answers
//   SndDsp_Acoustics     nothing between, near                                   no cut-off, gain 1     neutral_answers
//   SndDsp_StartPos      start 0                                                 0                      neutral_answers
//   SndDsp_Onset         a sound that starts loud                                0                      neutral_answers
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/snd_dsp.h"

// a record of zeros is neutral; setting any one of its states or targets makes it not
static void test_neutral_voice (void)
{
	snd_voice_t	v;
	int			i;

	Fake_Reset ();
	memset (&v, 0, sizeof(v));
	TEST_CHECK (SndDsp_Neutral (&v));
	v.targets.pitch = 1;
	TEST_CHECK (SndDsp_Neutral (&v));
	for (i = 0; i < 9; i++)
	{
		memset (&v, 0, sizeof(v));
		switch (i)
		{
		case 0: v.pitched = 1; break;
		case 1: v.step_ramp = 1; break;
		case 2: v.filter.active = 1; break;
		case 3: v.dry = 1; break;
		case 4: v.gramp = 1; break;
		case 5: v.rel_len = 1; break;
		case 6: v.targets.pitch = 1.5f; break;
		case 7: v.targets.cutoff = 1000; break;
		default: v.targets.loss = 0.5f; break;
		}
		TEST_CHECK_ (!SndDsp_Neutral (&v), "case %d", i);
	}
	memset (&v, 0, sizeof(v));
	v.targets.dry = 255;
	TEST_CHECK (!SndDsp_Neutral (&v));
}

// the answers a neutral voice gets
static void test_neutral_answers (void)
{
	static const signed char	bytes[3] = {10, -20, 30};
	static const short			words[3] = {1000, -2000, 3000};
	static const short			pairs[4] = {100, -100, 200, -200};
	static const float			zero[3] = {0, 0, 0};
	static const float			toward[3] = {1, 0, 0};
	snd_acoustics_t				in;
	float						cutoff = -1, gain = -1;
	int							left, right;

	Fake_Reset ();
	TEST_CHECK (SndDsp_Step (1) == SND_POS_ONE);
	TEST_CHECK (SndDsp_ReadMono (bytes, 1, 3, 1 * SND_POS_ONE) == -20 * 256);
	TEST_CHECK (SndDsp_ReadMono (words, 2, 3, 2 * SND_POS_ONE) == 3000);
	TEST_CHECK (SndDsp_ReadMono (words, 2, 3, 3 * SND_POS_ONE) == 0);
	SndDsp_ReadStereo (pairs, 2, 1 * SND_POS_ONE, &left, &right);
	TEST_CHECK (left == 200 && right == -200);
	SndDsp_ReadStereo (pairs, 2, 2 * SND_POS_ONE, &left, &right);
	TEST_CHECK (left == 0 && right == 0);
	TEST_CHECK (SndDsp_DopplerPitch (toward, zero, zero, 1) == 1);
	memset (&in, 0, sizeof(in));
	in.distance = 100;
	in.rate = 22050;
	SndDsp_Acoustics (&in, &cutoff, &gain);
	TEST_CHECK (cutoff == 0 && gain == 1);
	TEST_CHECK (SndDsp_StartPos (22050, -1, 22050, 22050, 0) == 0);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, 3, -1, 22050) == 0);
}

TEST_LIST =
{
	{ "neutral_voice", test_neutral_voice },
	{ "neutral_answers", test_neutral_answers },
	{ NULL, NULL }
};
