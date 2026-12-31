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
// the read against a reference read, the step, the filter, Doppler, the acoustics, the start position, the
// onset, the neutral voice and the neutral answer to inputs that are not finite numbers.
//
// Partitions (SndDsp_ function, partition, representative input, case):
//
//   ReadMono/Stereo  8-bit, 16-bit, stereo, pitched           the reference's numbers   read_*
//                    whole positions; past the end            the samples; 0            read_whole_and_past_end
//                    across a loop's wrap; no loop            the loop's start; 0       read_loop_wrap
//   Step             set pitches; 0, negative; past the top   the reference's; 1; top   step
//                    a tiny pitch                             the bottom, not 0         step
//   Filter*          a step in, 1 kHz, gain 1 and 0.5         settles on it times gain  filter_step_response
//                    a block's ramp; a new target in it       reaches targets; stops it filter_ramp
//                    open to 50 Hz and back under full scale  finite, within 3 times    filter_ramp_stays_bounded
//                    silence after sound; back to open        states 0; switched off    filter_flush
//                    every cut-off 0 to 0.45 of four rates    within its error of tan   filter_tangent
//                    over the share, no cut-off, no rate      the open coefficient      filter_cutoff_limit
//   DopplerPitch     toward, away, across; the factor         above, below, at 1        doppler_signs
//                    past half the speed of sound             the half; 0.5 and 2       doppler_limits
//   Acoustics        near, far; walls; water; low-pass        the cut-offs and gains    acoustics
//                    a low-pass past 0.45 of the rate         no filter                 acoustics
//   StartPos         a one-shot before and past its end       the sample; -1            startpos_one_shot
//                    a loop, also of a pitch copy             wrapped by a remainder    startpos_loop
//                    a one-sample loop, largest start         the loop's sample         startpos_one_sample_loop
//                    a loop of no samples                     as no loop                startpos_empty_loop
//   Onset            quiet then a tone                        less the pre-roll         onset_quiet_then_tone
//                    loud start, silent, under the pre-roll   0                         onset_nothing_to_skip
//                    quiet 1 ms under, at, over the longest   found; found; 0           onset_longest_lead_in
//                    quiet over half the sound                0                         onset_over_half
//                    8-bit and 16-bit, mono and stereo        the same answer           onset_formats
//                    a click under and at the share           skipped; found            onset_click
//                    a sound with a loop                      0                         onset_loop
//   Neutral          zeros; each state or target set          neutral; not neutral      neutral_voice
//   all              NaN and infinities                       the neutral answer        not_finite
#include <limits.h>
#include <math.h>
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/snd_dsp.h"

#define RATE			22050		// the mixer's rate in the start and onset cases
#define FILTER_RATE		44100		// and in the filter's
#define SOUND_FRAMES	RATE		// one second
#define TONE_LEVEL		16000		// a tone's peak, 16-bit
#define HISS_LEVEL		100			// the quiet before it: far below a sixteenth of the tone

static short		words[SOUND_FRAMES * 2];
static signed char	bytes[SOUND_FRAMES * 2];

// a second, plain read (Catmull-Rom over four samples, 0 outside the sound): the reference the core's read must
// match to the integer
typedef struct
{
	const void	*data;
	int			width, length;
} refsound_t;

static int Ref_SampleAt (const refsound_t *sc, int stride, int c, long long i)
{
	if (sc->width == 1)
		return ((const signed char *)sc->data)[i * stride + c] * 256;
	return ((const short *)sc->data)[i * stride + c];
}

static float Ref_Interp (const refsound_t *sc, int stride, int c, long long i, float t)
{
	int		len = sc->length;
	float	xm1 = (i - 1 >= 0 && i - 1 < len) ? Ref_SampleAt (sc, stride, c, i - 1) : 0;
	float	x0 = (i >= 0 && i < len) ? Ref_SampleAt (sc, stride, c, i) : 0;
	float	x1 = (i + 1 < len) ? Ref_SampleAt (sc, stride, c, i + 1) : 0;
	float	x2 = (i + 2 < len) ? Ref_SampleAt (sc, stride, c, i + 2) : 0;

	return x0 + 0.5f * t * (x1 - xm1 + t * (2.0f * xm1 - 5.0f * x0 + 4.0f * x1 - x2 + t * (3.0f * (x0 - x1) + x2 - xm1)));
}

static int Ref_Round (float f)
{
	return (int)floor (f + 0.5f);
}

static unsigned long long Ref_Step (float pitch)
{
	return (unsigned long long)((double)pitch * 4294967296.0 + 0.5);
}

// the pitches the read is checked at, set pool pitches among them (cents and Kingpin's pitch request)
static const float	pitches[] = {0.5f, 0.6180339f, 0.7731f, 0.94387431f, 1.0f, 1.0594631f, 1.25f, 1.5f, 1.9f, 2.0f};

// a reproducible noise over the whole 16-bit range, with both ends in it (the read's overshoot)
static void FillNoise (void)
{
	unsigned int	seed = 12345;
	int				i;

	for (i = 0; i < SOUND_FRAMES * 2; i++)
	{
		seed = seed * 1103515245u + 12345u;
		words[i] = (short)(seed >> 16);
		bytes[i] = (signed char)(seed >> 24);
	}
	words[100] = 32767;
	words[101] = -32768;
	words[102] = 32767;
	bytes[100] = 127;
	bytes[101] = -128;
}

// every output sample of a sound at each pitch, while the position is inside the sound, against the reference read
static void CheckReadMono (const void *data, int width)
{
	refsound_t			sc = {data, width, 4000};
	unsigned long long	pos;
	int					p, bad = 0;

	for (p = 0; p < (int)(sizeof(pitches) / sizeof(pitches[0])); p++)
		for (pos = 0; (pos >> 32) < (unsigned long long)sc.length; pos += Ref_Step (pitches[p]))
		{
			int	want = Ref_Round (Ref_Interp (&sc, 1, 0, (long long)(pos >> 32),
				(float)(pos & 0xFFFFFFFFu) * (1.0f / 4294967296.0f)));

			if (SndDsp_ReadMono (data, width, sc.length, -1, pos) != want && bad++ < 5)
				TEST_MSG ("pitch %g position %llu: %d, want %d", pitches[p], pos,
					SndDsp_ReadMono (data, width, sc.length, -1, pos), want);
		}
	TEST_CHECK (bad == 0);
}

static void test_read_mono8 (void)
{
	Fake_Reset ();
	FillNoise ();
	CheckReadMono (bytes, 1);
}

static void test_read_mono16 (void)
{
	Fake_Reset ();
	FillNoise ();
	CheckReadMono (words, 2);
}

static void test_read_stereo16 (void)
{
	refsound_t			sc = {words, 2, 4000};
	unsigned long long	pos;
	int					p, left, right, bad = 0;

	Fake_Reset ();
	FillNoise ();
	for (p = 0; p < (int)(sizeof(pitches) / sizeof(pitches[0])); p++)
		for (pos = 0; (pos >> 32) < (unsigned long long)sc.length; pos += Ref_Step (pitches[p]))
		{
			long long	k = (long long)(pos >> 32);
			float		t = (float)(pos & 0xFFFFFFFFu) * (1.0f / 4294967296.0f);
			int			want_left = Ref_Round (Ref_Interp (&sc, 2, 0, k, t));
			int			want_right = Ref_Round (Ref_Interp (&sc, 2, 1, k, t));

			SndDsp_ReadStereo (words, sc.length, -1, pos, &left, &right);
			if ((left != want_left || right != want_right) && bad++ < 5)
				TEST_MSG ("pitch %g position %llu: %d %d, want %d %d", pitches[p], pos, left, right, want_left,
					want_right);
		}
	TEST_CHECK (bad == 0);
}

// a whole position reads its sample exactly; at or past the end the read is 0
static void test_read_whole_and_past_end (void)
{
	static const signed char	small8[3] = {10, -20, 30};
	static const short			small16[3] = {1000, -2000, 3000};
	static const short			pairs[4] = {100, -100, 200, -200};
	int							left, right;

	Fake_Reset ();
	TEST_CHECK (SndDsp_ReadMono (small8, 1, 3, -1, 1 * SND_POS_ONE) == -20 * 256);
	TEST_CHECK (SndDsp_ReadMono (small16, 2, 3, -1, 2 * SND_POS_ONE) == 3000);
	TEST_CHECK (SndDsp_ReadMono (small16, 2, 3, -1, 3 * SND_POS_ONE) == 0);
	TEST_CHECK (SndDsp_ReadMono (small16, 2, 3, -1, 3 * SND_POS_ONE + SND_POS_ONE / 2) == 0);
	TEST_CHECK (SndDsp_ReadMono (small16, 2, 3, 0, 3 * SND_POS_ONE) == 0);
	SndDsp_ReadStereo (pairs, 2, -1, 1 * SND_POS_ONE, &left, &right);
	TEST_CHECK (left == 200 && right == -200);
	SndDsp_ReadStereo (pairs, 2, -1, 2 * SND_POS_ONE, &left, &right);
	TEST_CHECK (left == 0 && right == 0);
	TEST_CHECK (SndDsp_ReadMono (small16, 2, 0, -1, 0) == 0);
	TEST_CHECK (SndDsp_ReadMono (NULL, 2, 3, -1, 0) == 0);
	SndDsp_ReadStereo (NULL, 2, -1, 0, &left, &right);
	TEST_CHECK (left == 0 && right == 0);
}

// between a looped sound's last sample and the next, the read takes its neighbours from the sample the loop wraps to:
// a constant sound reads the constant there (and after wrapping back to sample 0), also with a one-sample loop and in
// stereo; without a loop it falls to 0
static void test_read_loop_wrap (void)
{
	static const short	flat[4] = {1000, 1000, 1000, 1000};
	static const short	pairs[4] = {1000, -1000, 1000, -1000};
	uint64_t			half_past_last = 3 * SND_POS_ONE + SND_POS_ONE / 2;
	int					left, right;

	Fake_Reset ();
	TEST_CHECK (SndDsp_ReadMono (flat, 2, 4, 0, half_past_last) == 1000);
	TEST_CHECK (SndDsp_ReadMono (flat, 2, 4, 0, SND_POS_ONE / 2) == 1000);
	TEST_CHECK (SndDsp_ReadMono (flat, 2, 4, 2, half_past_last) == 1000);
	TEST_CHECK (SndDsp_ReadMono (flat, 2, 4, 3, half_past_last) == 1000);
	TEST_CHECK (SndDsp_ReadMono (flat, 2, 4, -1, half_past_last) < 1000);
	TEST_CHECK (SndDsp_ReadMono (flat, 2, 4, 4, half_past_last) < 1000);		// a loop mark past the end is none
	SndDsp_ReadStereo (pairs, 2, 0, SND_POS_ONE + SND_POS_ONE / 2, &left, &right);
	TEST_CHECK (left == 1000 && right == -1000);
}

// the step of a pitch is the reference's; a pitch of 0 or below plays as recorded; a huge pitch is held at a top and a
// tiny one at a bottom, so no step is 0
static void test_step (void)
{
	int		p;

	Fake_Reset ();
	TEST_CHECK (SndDsp_Step (1) == SND_POS_ONE);
	for (p = 0; p < (int)(sizeof(pitches) / sizeof(pitches[0])); p++)
		TEST_CHECK_ (SndDsp_Step (pitches[p]) == Ref_Step (pitches[p]), "pitch %g", pitches[p]);
	TEST_CHECK (SndDsp_Step (0) == SND_POS_ONE);
	TEST_CHECK (SndDsp_Step (-2) == SND_POS_ONE);
	TEST_CHECK (SndDsp_Step (1e30f) == SndDsp_Step (1e20f));
	TEST_CHECK (SndDsp_Step (1e30f) > 1000 * SND_POS_ONE);
	TEST_CHECK (SndDsp_Step (1e-30f) == SndDsp_Step (1e-20f) && SndDsp_Step (1e-30f) > 0);
}

// a filter at a cut-off and a gain at a mixer's rate, reached at once
static void FilterAtRate (snd_filter_t *f, int rate, float cutoff, float gain)
{
	memset (f, 0, sizeof(*f));
	SndDsp_FilterTarget (f, rate, cutoff, gain);
	SndDsp_FilterBlock (f, 0);
}

// a filter at a cut-off and a gain at FILTER_RATE, reached at once
static void FilterAt (snd_filter_t *f, float cutoff, float gain)
{
	FilterAtRate (f, FILTER_RATE, cutoff, gain);
}

// a step in settles on the step times the gain, the overshoot of Q 1 / sqrt 2 (about 4 %) on the way; the sides are
// filtered apart
static void test_filter_step_response (void)
{
	snd_filter_t	f;
	float			left = 0, right = 0, most = 0;
	int				i;

	Fake_Reset ();
	FilterAt (&f, 1000, 1);
	TEST_CHECK (f.active);
	for (i = 0; i < FILTER_RATE / 10; i++)
	{
		left = 10000;
		right = -10000;
		SndDsp_FilterSample (&f, &left, &right);
		if (left > most)
			most = left;
		TEST_CHECK (right == -left);
	}
	TEST_CHECK_ (fabs (left - 10000) < 0.01, "settled on %g", left);
	TEST_CHECK_ (most > 10300 && most < 10600, "overshoot to %g", most);
	FilterAt (&f, 1000, 0.5f);
	for (i = 0; i < FILTER_RATE / 10; i++)
	{
		left = 10000;
		SndDsp_FilterSample (&f, &left, NULL);
	}
	TEST_CHECK_ (fabs (left - 5000) < 0.01, "settled on %g", left);
}

// across a block the coefficient and the gain move evenly from where they were to their targets, and end on them; a new
// target stops a ramp where it is
static void test_filter_ramp (void)
{
	snd_filter_t	f;
	float			start_coef, end_coef, x = 0;
	int				i;

	Fake_Reset ();
	FilterAt (&f, 4000, 1);
	start_coef = f.coef;
	SndDsp_FilterTarget (&f, FILTER_RATE, 1000, 0.5f);
	end_coef = f.coef_target;
	TEST_CHECK (f.coef == start_coef && f.gain == 1);
	SndDsp_FilterBlock (&f, 100);
	for (i = 0; i < 50; i++)
		SndDsp_FilterSample (&f, &x, NULL);
	TEST_CHECK (fabs (f.coef - (start_coef + end_coef) / 2) < 1e-4);
	TEST_CHECK (fabs (f.gain - 0.75f) < 1e-4);
	for (; i < 100; i++)
		SndDsp_FilterSample (&f, &x, NULL);
	TEST_CHECK (f.coef == end_coef && f.gain == 0.5f && f.ramp_left == 0);
	SndDsp_FilterSample (&f, &x, NULL);
	TEST_CHECK (f.coef == end_coef && f.gain == 0.5f);

	SndDsp_FilterTarget (&f, FILTER_RATE, 4000, 1);
	SndDsp_FilterBlock (&f, 100);
	for (i = 0; i < 10; i++)
		SndDsp_FilterSample (&f, &x, NULL);
	SndDsp_FilterTarget (&f, FILTER_RATE, 2000, 1);
	start_coef = f.coef;
	SndDsp_FilterSample (&f, &x, NULL);
	TEST_CHECK (f.ramp_left == 0 && f.coef == start_coef);
}

// a filter ramped from open to 50 Hz and back, in blocks of 1, 2 and 64 samples at each mixer rate, under a full-scale
// input of alternating sign: every output is a finite number within 3 times the input times the gain (a ramp of one
// sample from open to 50 Hz under this input peaks at about 2.9 times; one of 64 samples stays below the input)
static void test_filter_ramp_stays_bounded (void)
{
	static const int	rates[] = {11025, 22050, 44100, 48000}, blocks[] = {1, 2, 64};
	static const float	cutoffs[3] = {0, 50, 0};
	snd_filter_t		f;
	float				x, most = 0;
	int					r, b, k, i, finite = 1;

	Fake_Reset ();
	for (r = 0; r < 4; r++)
		for (b = 0; b < 3; b++)
		{
			FilterAtRate (&f, rates[r], 0, 0.5f);		// open, at a gain that keeps it on
			for (k = 0; k < 3; k++)
			{
				SndDsp_FilterTarget (&f, rates[r], cutoffs[k], 0.5f);
				SndDsp_FilterBlock (&f, blocks[b]);
				for (i = 0; i < (k ? 500 : 200); i++)
				{
					x = (i & 1) ? -32768.0f : 32767.0f;
					SndDsp_FilterSample (&f, &x, NULL);
					finite &= isfinite (x) != 0;
					if (fabsf (x) > most)
						most = fabsf (x);
				}
			}
		}
	TEST_CHECK (finite);
	TEST_CHECK_ (most <= 3.0f * 32768 * 0.5f, "greatest output %g", most);
}

// after the sound stops the states reach 0 exactly, not a denormal; a filter taken back to open at gain 1 switches
// itself off and is the zeroed record again
static void test_filter_flush (void)
{
	snd_filter_t	f;
	float			left = 0, right = 0;
	int				i;

	Fake_Reset ();
	FilterAt (&f, 100, 1);
	for (i = 0; i < 1000; i++)
	{
		left = 20000;
		right = -20000;
		SndDsp_FilterSample (&f, &left, &right);
	}
	for (i = 0; i < FILTER_RATE * 2; i++)
	{
		left = right = 0;
		SndDsp_FilterSample (&f, &left, &right);
	}
	TEST_CHECK (f.state1[0] == 0 && f.state2[0] == 0 && f.state1[1] == 0 && f.state2[1] == 0);
	TEST_CHECK (left == 0 && right == 0);

	SndDsp_FilterTarget (&f, FILTER_RATE, 0, 1);
	SndDsp_FilterBlock (&f, 64);
	for (i = 0; i < 64; i++)
		SndDsp_FilterSample (&f, &left, &right);
	TEST_CHECK (f.active);
	SndDsp_FilterBlock (&f, 64);
	TEST_CHECK (!f.active && f.ramp_left == 0);
	TEST_CHECK (f.coef == 0 && f.coef_target == 0 && f.coef_step == 0);
	TEST_CHECK (f.gain == 0 && f.gain_target == 0 && f.gain_step == 0);
	TEST_CHECK (f.state1[0] == 0 && f.state2[0] == 0 && f.state1[1] == 0 && f.state2[1] == 0);
}

// The coefficient's tangent against tan (pi * cut-off / rate) over every whole cut-off from 1 Hz to 0.45 of each
// rate: its greatest relative error is 1.09e-6 (19799 Hz of 44100, the float argument's rounding included); the test
// allows 3e-6. It is finite and rising over the whole range.
static void test_filter_tangent (void)
{
	static const int	rates[] = {11025, 22050, 44100, 48000};
	snd_filter_t		f;
	double				want, error, most;
	float				last;
	int					r, cutoff, top, rising;

	Fake_Reset ();
	for (r = 0; r < 4; r++)
	{
		memset (&f, 0, sizeof(f));
		most = 0;
		last = 0;
		rising = 1;
		top = (int)(SND_CUTOFF_RATE_SHARE * rates[r]);
		for (cutoff = 1; cutoff <= top; cutoff++)
		{
			SndDsp_FilterTarget (&f, rates[r], (float)cutoff, 0.5f);
			want = tan (3.14159265358979 * cutoff / rates[r]);
			error = fabs (f.coef_target - want) / want;
			if (error > most)
				most = error;
			if (!(f.coef_target > last) || !isfinite (f.coef_target))
				rising = 0;
			last = f.coef_target;
		}
		TEST_CHECK_ (most < 3e-6, "rate %d: greatest relative error %g", rates[r], most);
		TEST_CHECK_ (rising, "rate %d: rising", rates[r]);
	}
}

// no cut-off lies above 0.45 of the rate: a higher one, a missing one and a missing rate all give the open coefficient;
// an inactive filter asked for nothing stays off
static void test_filter_cutoff_limit (void)
{
	snd_filter_t	f;
	float			open;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	SndDsp_FilterTarget (&f, FILTER_RATE, SND_CUTOFF_RATE_SHARE * FILTER_RATE, 0.5f);
	open = f.coef_target;
	TEST_CHECK (f.active && open > 6.0f && open < 6.7f);
	SndDsp_FilterTarget (&f, FILTER_RATE, 30000, 0.5f);
	TEST_CHECK (f.coef_target == open);
	SndDsp_FilterTarget (&f, FILTER_RATE, 0, 0.5f);
	TEST_CHECK (f.coef_target == open);
	SndDsp_FilterTarget (&f, 0, 1000, 0.5f);
	TEST_CHECK (f.coef_target == open);
	SndDsp_FilterTarget (&f, FILTER_RATE, 1000, 2);
	TEST_CHECK (f.gain_target == 1);
	SndDsp_FilterTarget (&f, FILTER_RATE, 1000, -1);
	TEST_CHECK (f.gain_target == 0);
	memset (&f, 0, sizeof(f));
	SndDsp_FilterTarget (&f, FILTER_RATE, 0, 1);
	TEST_CHECK (!f.active);
	SndDsp_FilterTarget (&f, FILTER_RATE, 30000, 1);
	TEST_CHECK (!f.active);
}

static const float	still[3] = {0, 0, 0};
static const float	toward_x[3] = {1, 0, 0};	// the unit vector from the source to the listener

static int Near (float a, float b)
{
	return fabs (a - b) < 1e-5f;
}

// a source moving toward the listener, or a listener toward the source, raises the pitch; away lowers it; across
// leaves it; the factor scales the speeds
static void test_doppler_signs (void)
{
	static const float	plus[3] = {1000, 0, 0}, minus[3] = {-1000, 0, 0}, across[3] = {0, 1000, 0};
	float				c = SND_SPEED_OF_SOUND;

	Fake_Reset ();
	TEST_CHECK (Near (SndDsp_DopplerPitch (toward_x, still, plus, 1), c / (c - 1000)));
	TEST_CHECK (Near (SndDsp_DopplerPitch (toward_x, still, minus, 1), c / (c + 1000)));
	TEST_CHECK (Near (SndDsp_DopplerPitch (toward_x, minus, still, 1), (c + 1000) / c));
	TEST_CHECK (Near (SndDsp_DopplerPitch (toward_x, plus, still, 1), (c - 1000) / c));
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, across, across, 1) == 1);
	TEST_CHECK (Near (SndDsp_DopplerPitch (toward_x, still, plus, 2), c / (c - 2000)));
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, still, plus, 0) == 1);
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, still, plus, -1) == 1);
}

// each speed counts at most half the speed of sound, and the pitch lies from 0.5 to 2
static void test_doppler_limits (void)
{
	static const float	fast_plus[3] = {1e6f, 0, 0}, fast_minus[3] = {-1e6f, 0, 0};

	Fake_Reset ();
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, still, fast_plus, 1) == SND_DOPPLER_MAX);
	TEST_CHECK (Near (SndDsp_DopplerPitch (toward_x, still, fast_minus, 1), 1 / 1.5f));
	TEST_CHECK (Near (SndDsp_DopplerPitch (toward_x, fast_minus, still, 1), 1.5f));
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, fast_plus, still, 1) == SND_DOPPLER_MIN);
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, fast_plus, fast_minus, 1) == SND_DOPPLER_MIN);
	TEST_CHECK (Near (SndDsp_DopplerPitch (toward_x, fast_minus, fast_plus, 1), SND_DOPPLER_MAX));
}

static void Acoustics (float distance, float occlusion, int listener_water, int source_water, int lowpass,
	float *cutoff, float *gain)
{
	snd_acoustics_t	in;

	memset (&in, 0, sizeof(in));
	in.distance = distance;
	in.occlusion = occlusion;
	in.listener_underwater = listener_water;
	in.source_underwater = source_water;
	in.lowpass_hz = lowpass;
	in.rate = FILTER_RATE;
	SndDsp_Acoustics (&in, cutoff, gain);
}

// distance, walls and water each give their cut-off and gain; the lowest cut-off and the product of the gains win, and
// the server's low-pass joins the lowest
static void test_acoustics (void)
{
	float	top = SND_CUTOFF_RATE_SHARE * FILTER_RATE;
	float	cutoff, gain;

	Fake_Reset ();
	Acoustics (SND_AIR_NEAR, 0, 0, 0, 0, &cutoff, &gain);
	TEST_CHECK (cutoff == 0 && gain == 1);
	Acoustics (SND_AIR_FAR, 0, 0, 0, 0, &cutoff, &gain);
	TEST_CHECK (fabs (cutoff - SND_AIR_CUTOFF) < 0.01f && gain == 1);
	Acoustics (SND_AIR_FAR * 4, 0, 0, 0, 0, &cutoff, &gain);
	TEST_CHECK (fabs (cutoff - SND_AIR_CUTOFF) < 0.01f);
	// half way the period is half way, so the cut-off is below the half way of the hertz
	Acoustics ((SND_AIR_NEAR + SND_AIR_FAR) / 2, 0, 0, 0, 0, &cutoff, &gain);
	TEST_CHECK_ (fabs (cutoff - 2 / (1 / top + 1 / SND_AIR_CUTOFF)) < 0.1f, "cut-off %g", cutoff);
	Acoustics (100, 1, 0, 0, 0, &cutoff, &gain);
	TEST_CHECK (fabs (cutoff - SND_WALL_CUTOFF) < 0.01f && Near (gain, SND_WALL_GAIN));
	Acoustics (100, 2, 0, 0, 0, &cutoff, &gain);
	TEST_CHECK (fabs (cutoff - SND_WALL_CUTOFF) < 0.01f && Near (gain, SND_WALL_GAIN));
	// a third of the rays blocked: a third of the way
	Acoustics (100, 1.0f / 3, 0, 0, 0, &cutoff, &gain);
	TEST_CHECK (Near (gain, 1 + (SND_WALL_GAIN - 1) / 3));
	TEST_CHECK_ (fabs (cutoff - 3 / (2 / top + 1 / SND_WALL_CUTOFF)) < 0.1f, "cut-off %g", cutoff);
	Acoustics (100, 0, 1, 0, 0, &cutoff, &gain);
	TEST_CHECK (cutoff == SND_WATER_CUTOFF && gain == SND_WATER_GAIN);
	Acoustics (100, 0, 0, 1, 0, &cutoff, &gain);
	TEST_CHECK (cutoff == SND_WATER_CUTOFF && gain == SND_WATER_GAIN);
	Acoustics (100, 0, 1, 1, 0, &cutoff, &gain);
	TEST_CHECK (cutoff == 0 && gain == 1);
	Acoustics (100, 0, 0, 0, 5000, &cutoff, &gain);
	TEST_CHECK (cutoff == 5000 && gain == 1);
	Acoustics (100, 0, 0, 0, -5, &cutoff, &gain);
	TEST_CHECK (cutoff == 0 && gain == 1);
	Acoustics (SND_AIR_FAR, 1, 0, 0, 20000, &cutoff, &gain);
	TEST_CHECK (fabs (cutoff - SND_WALL_CUTOFF) < 0.01f);
	Acoustics (SND_AIR_FAR, 1, 0, 1, 2000, &cutoff, &gain);
	TEST_CHECK (cutoff == SND_WATER_CUTOFF && Near (gain, SND_WALL_GAIN * SND_WATER_GAIN));
	Acoustics (SND_AIR_FAR, 0, 0, 0, 100, &cutoff, &gain);
	TEST_CHECK (cutoff == 100);
	// a low-pass the filter cannot reach is no filter, so the voice can stay on the 1999 paints
	Acoustics (100, 0, 0, 0, 30000, &cutoff, &gain);
	TEST_CHECK (cutoff == 0 && gain == 1);
	Acoustics (100, 0, 0, 0, 20000, &cutoff, &gain);
	TEST_CHECK (cutoff == 0);
}

// a one-shot starts at the sample its time lands on and gives no voice once it has ended; a pitch copy's sample is
// scaled from the sound as recorded
static void test_startpos_one_shot (void)
{
	Fake_Reset ();
	TEST_CHECK (SndDsp_StartPos (RATE, -1, RATE, RATE, 0) == 0);
	TEST_CHECK (SndDsp_StartPos (RATE, -1, RATE, RATE, -5) == 0);
	TEST_CHECK (SndDsp_StartPos (RATE, -1, RATE, RATE, 300) == RATE * 300 / 1000);
	TEST_CHECK (SndDsp_StartPos (RATE, -1, RATE, RATE, 999) == RATE * 999 / 1000);
	TEST_CHECK (SndDsp_StartPos (RATE, -1, RATE, RATE, 1000) == -1);
	TEST_CHECK (SndDsp_StartPos (RATE, -1, RATE, RATE, INT_MAX) == -1);
	TEST_CHECK (SndDsp_StartPos (RATE / 2, -1, RATE, RATE, 500) == RATE / 4);
	TEST_CHECK (SndDsp_StartPos (RATE * 2, -1, RATE, RATE, 500) == RATE);
	TEST_CHECK (SndDsp_StartPos (RATE / 2, -1, RATE, RATE, 1000) == -1);
	TEST_CHECK (SndDsp_StartPos (0, -1, RATE, RATE, 500) == 0);
	TEST_CHECK (SndDsp_StartPos (RATE, -1, RATE, 0, 500) == 0);
}

// a looped sound's start past its end goes round its loop, also in a pitch copy
static void test_startpos_loop (void)
{
	Fake_Reset ();
	TEST_CHECK (SndDsp_StartPos (1000, 200, 1000, 1000, 500) == 500);
	TEST_CHECK (SndDsp_StartPos (1000, 200, 1000, 1000, 1000) == 200);
	TEST_CHECK (SndDsp_StartPos (1000, 200, 1000, 1000, 1500) == 700);
	TEST_CHECK (SndDsp_StartPos (1000, 200, 1000, 1000, 1000 + 800 * 7 + 13) == 213);
	TEST_CHECK (SndDsp_StartPos (1000, 0, 1000, 1000, 123456) == 456);
	TEST_CHECK (SndDsp_StartPos (2000, 400, 1000, 1000, 1500) == 1400);
	TEST_CHECK (SndDsp_StartPos (RATE, 1000, RATE, RATE, INT_MAX) == 1000 + (int)(((long long)INT_MAX * RATE / 1000
		- 1000) % (RATE - 1000)));
}

// a one-sample loop with the largest start answers at once with the loop's sample
static void test_startpos_one_sample_loop (void)
{
	Fake_Reset ();
	TEST_CHECK (SndDsp_StartPos (RATE, RATE - 1, RATE, 48000, 600000) == RATE - 1);
	TEST_CHECK (SndDsp_StartPos (RATE, RATE - 1, RATE, 48000, INT_MAX) == RATE - 1);
	TEST_CHECK (SndDsp_StartPos (RATE * 3, RATE * 3 - 1, RATE, 192000, INT_MAX) == RATE * 3 - 1);
}

// a loop that starts at the sound's end has no samples: the sound counts as a one-shot
static void test_startpos_empty_loop (void)
{
	Fake_Reset ();
	TEST_CHECK (SndDsp_StartPos (RATE, RATE, RATE, RATE, 500) == RATE / 2);
	TEST_CHECK (SndDsp_StartPos (RATE, RATE, RATE, RATE, 1500) == -1);
	TEST_CHECK (SndDsp_StartPos (RATE, RATE + 5, RATE, RATE, 1500) == -1);
}

// the frame of a time in milliseconds at RATE, rounded up so that the frame's own time is that millisecond
static int Frame (int ms)
{
	return (ms * RATE + 999) / 1000;
}

// a 16-bit mono sound: hiss until quiet_ms, then a tone until the sound's end
static void MakeSound (int quiet_ms, int frames)
{
	int		i;

	for (i = 0; i < frames; i++)
		if (i < Frame (quiet_ms))
			words[i] = (short)(i & 1 ? HISS_LEVEL : -HISS_LEVEL);
		else
			words[i] = (short)(i & 2 ? TONE_LEVEL : -TONE_LEVEL / 2);
}

// 100 ms of quiet, then a tone: the onset is 20 ms before the tone
static void test_onset_quiet_then_tone (void)
{
	Fake_Reset ();
	MakeSound (100, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == 100 - SND_ONSET_PREROLL_MS);
	MakeSound (37, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == 37 - SND_ONSET_PREROLL_MS);
}

// a sound that starts loud, a silent one and one whose quiet is shorter than the pre-roll: nothing to skip
static void test_onset_nothing_to_skip (void)
{
	Fake_Reset ();
	MakeSound (0, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == 0);
	memset (words, 0, sizeof(words));
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == 0);
	MakeSound (SND_ONSET_PREROLL_MS - 5, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == 0);
	MakeSound (100, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (NULL, 2, 1, SOUND_FRAMES, -1, RATE) == 0);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, 0) == 0);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, 0, -1, RATE) == 0);
}

// a quiet start one millisecond under the longest lead-in and at it is skipped; one over it is meant, and played whole
static void test_onset_longest_lead_in (void)
{
	Fake_Reset ();
	MakeSound (SND_ONSET_MAX_MS - 1, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == SND_ONSET_MAX_MS - 1 - SND_ONSET_PREROLL_MS);
	MakeSound (SND_ONSET_MAX_MS, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == SND_ONSET_MAX_MS - SND_ONSET_PREROLL_MS);
	MakeSound (SND_ONSET_MAX_MS + 1, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == 0);
}

// a quiet start longer than half the sound is played whole
static void test_onset_over_half (void)
{
	Fake_Reset ();
	MakeSound (150, Frame (250));
	TEST_CHECK (SndDsp_Onset (words, 2, 1, Frame (250), -1, RATE) == 0);
	MakeSound (100, Frame (250));
	TEST_CHECK (SndDsp_Onset (words, 2, 1, Frame (250), -1, RATE) == 100 - SND_ONSET_PREROLL_MS);
}

// one sound as 8-bit or 16-bit, mono or stereo, has one onset; in stereo either side's first real audio counts
static void test_onset_formats (void)
{
	int		i, want = 100 - SND_ONSET_PREROLL_MS;

	Fake_Reset ();
	MakeSound (100, SOUND_FRAMES);
	for (i = 0; i < SOUND_FRAMES; i++)
		bytes[i] = (signed char)(words[i] / 256);
	TEST_CHECK (SndDsp_Onset (bytes, 1, 1, SOUND_FRAMES, -1, RATE) == want);
	// stereo, made in place from the end: the mono sound on the right, hiss or silence on the left
	for (i = SOUND_FRAMES / 2 - 1; i >= 0; i--)
	{
		words[i * 2 + 1] = words[i];
		words[i * 2] = (short)(i & 1 ? HISS_LEVEL : -HISS_LEVEL);
		bytes[i * 2 + 1] = bytes[i];
		bytes[i * 2] = 0;
	}
	TEST_CHECK (SndDsp_Onset (words, 2, 2, SOUND_FRAMES / 2, -1, RATE) == want);
	TEST_CHECK (SndDsp_Onset (bytes, 1, 2, SOUND_FRAMES / 2, -1, RATE) == want);
}

// a click in the lead-in quieter than a sixteenth of the peak is skipped with the quiet; one at a sixteenth is
// first real audio
static void test_onset_click (void)
{
	Fake_Reset ();
	MakeSound (100, SOUND_FRAMES);
	words[Frame (50)] = (short)(TONE_LEVEL / SND_ONSET_SHARE - 1);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == 100 - SND_ONSET_PREROLL_MS);
	words[Frame (50)] = (short)(-TONE_LEVEL / SND_ONSET_SHARE);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, -1, RATE) == 50 - SND_ONSET_PREROLL_MS);
}

// a sound with a loop starts at its first sample; a loop mark of no samples is no loop
static void test_onset_loop (void)
{
	Fake_Reset ();
	MakeSound (100, SOUND_FRAMES);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, 0, RATE) == 0);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, SOUND_FRAMES - 1, RATE) == 0);
	TEST_CHECK (SndDsp_Onset (words, 2, 1, SOUND_FRAMES, SOUND_FRAMES, RATE) == 100 - SND_ONSET_PREROLL_MS);
}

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
	for (i = 0; i < 10; i++)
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
		case 8: v.targets.dry = 255; break;
		default: v.targets.loss = 0.5f; break;
		}
		TEST_CHECK_ (!SndDsp_Neutral (&v), "case %d", i);
	}
}

// an input that is not a finite number gives the neutral answer: step 1, pitch 1, no cut-off, gain 1, no filter (an
// open one when it is on), a filter state that stays finite, and a neutral voice
static void test_not_finite (void)
{
	const float		odd[3] = {NAN, INFINITY, -INFINITY};
	float			nan3[3] = {NAN, 0, 0}, inf3[3] = {INFINITY, 0, 0}, cutoff, gain, left, right, open;
	snd_acoustics_t	in;
	snd_filter_t	f;
	snd_voice_t		v;
	int				i;

	Fake_Reset ();
	for (i = 0; i < 3; i++)
	{
		TEST_CHECK (SndDsp_Step (odd[i]) == SND_POS_ONE);
		TEST_CHECK (SndDsp_DopplerPitch (toward_x, still, toward_x, odd[i]) == 1);
		memset (&in, 0, sizeof(in));
		in.rate = FILTER_RATE;
		in.distance = odd[i];
		SndDsp_Acoustics (&in, &cutoff, &gain);
		TEST_CHECK (cutoff == 0 && gain == 1);
		in.distance = SND_AIR_FAR;
		in.occlusion = odd[i];
		SndDsp_Acoustics (&in, &cutoff, &gain);
		TEST_CHECK (cutoff == 0 && gain == 1);
		memset (&f, 0, sizeof(f));
		SndDsp_FilterTarget (&f, FILTER_RATE, odd[i], odd[i]);
		TEST_CHECK (!f.active);
		memset (&v, 0, sizeof(v));
		v.targets.pitch = v.targets.cutoff = v.targets.loss = odd[i];
		TEST_CHECK_ (SndDsp_Neutral (&v), "case %d", i);
	}
	TEST_CHECK (SndDsp_DopplerPitch (nan3, still, toward_x, 1) == 1);
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, nan3, still, 1) == 1);
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, still, nan3, 1) == 1);
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, inf3, still, 1) == 1);
	TEST_CHECK (SndDsp_DopplerPitch (toward_x, still, inf3, 1) == 1);
	FilterAt (&f, 1000, 1);
	left = NAN;
	right = INFINITY;
	SndDsp_FilterSample (&f, &left, &right);
	TEST_CHECK (left == 0 && right == 0);
	TEST_CHECK (isfinite (f.state1[0]) && isfinite (f.state2[0]) && isfinite (f.state1[1]) && isfinite (f.state2[1]));
	FilterAt (&f, 1000, 0.5f);
	SndDsp_FilterTarget (&f, FILTER_RATE, 0, 0.5f);
	open = f.coef_target;
	SndDsp_FilterTarget (&f, FILTER_RATE, NAN, 0.5f);
	TEST_CHECK (f.active && f.coef_target == open);
	SndDsp_FilterTarget (&f, FILTER_RATE, 1000, NAN);
	TEST_CHECK (f.gain_target == 1);
}

TEST_LIST =
{
	{ "read_mono8", test_read_mono8 },
	{ "read_mono16", test_read_mono16 },
	{ "read_stereo16", test_read_stereo16 },
	{ "read_whole_and_past_end", test_read_whole_and_past_end },
	{ "read_loop_wrap", test_read_loop_wrap },
	{ "step", test_step },
	{ "filter_step_response", test_filter_step_response },
	{ "filter_ramp", test_filter_ramp },
	{ "filter_ramp_stays_bounded", test_filter_ramp_stays_bounded },
	{ "filter_flush", test_filter_flush },
	{ "filter_tangent", test_filter_tangent },
	{ "filter_cutoff_limit", test_filter_cutoff_limit },
	{ "doppler_signs", test_doppler_signs },
	{ "doppler_limits", test_doppler_limits },
	{ "acoustics", test_acoustics },
	{ "startpos_one_shot", test_startpos_one_shot },
	{ "startpos_loop", test_startpos_loop },
	{ "startpos_one_sample_loop", test_startpos_one_sample_loop },
	{ "startpos_empty_loop", test_startpos_empty_loop },
	{ "onset_quiet_then_tone", test_onset_quiet_then_tone },
	{ "onset_nothing_to_skip", test_onset_nothing_to_skip },
	{ "onset_longest_lead_in", test_onset_longest_lead_in },
	{ "onset_over_half", test_onset_over_half },
	{ "onset_formats", test_onset_formats },
	{ "onset_click", test_onset_click },
	{ "onset_loop", test_onset_loop },
	{ "neutral_voice", test_neutral_voice },
	{ "not_finite", test_not_finite },
	{ NULL, NULL }
};
