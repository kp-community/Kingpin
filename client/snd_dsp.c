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
// snd_dsp.c: the core of each voice's processing (snd_dsp.h). Every function works on its arguments only, so the unit
// tests link it alone.
#include <float.h>
#include <math.h>
#include <string.h>

#include "snd_dsp.h"

#define SND_PI					3.14159265f
#define SND_POS_FRACTION		0xFFFFFFFFu				// the fraction bits of a 32.32 position
#define SND_POS_SCALE			4294967296.0			// 2^32: a pitch times this is its step
#define SND_FRACTION_SCALE		(1.0f / 4294967296.0f)	// a position's fraction bits times this is 0 to 1
#define SND_PITCH_TOP			1048576.0f				// the highest pitch a step is made from
#define SND_PITCH_BOTTOM		(1.0f / 1048576.0f)		// the lowest pitch a step is made from
#define SND_FILTER_DAMPING			1.41421356f				// 1 / Q, for Q = 1 / sqrt 2: a flat pass band with no peak
#define SND_FILTER_FLUSH		1e-15f					// a filter state nearer 0 than this is set to 0 (no denormals)
#define SND_DOPPLER_SHARE		0.5f					// the most a speed toward the listener counts, as a share of the speed of sound
#define SND_MS_PER_SECOND		1000

// tan x as one polynomial in x over another: Lambert's continued fraction for tan, six terms deep
#define SND_TAN_N0				10395.0f
#define SND_TAN_N1				-1260.0f
#define SND_TAN_N2				21.0f
#define SND_TAN_D0				10395.0f
#define SND_TAN_D1				-4725.0f
#define SND_TAN_D2				210.0f
#define SND_TAN_D3				-1.0f

// true for a number that is neither infinite nor NaN
static int SndDsp_Finite (float x)
{
	return x >= -FLT_MAX && x <= FLT_MAX;
}

static float SndDsp_Clamp (float x, float low, float high)
{
	return x < low ? low : x > high ? high : x;
}

uint64_t SndDsp_Step (float pitch)
{
	if (!SndDsp_Finite (pitch) || pitch <= 0)
		return SND_POS_ONE;
	pitch = SndDsp_Clamp (pitch, SND_PITCH_BOTTOM, SND_PITCH_TOP);
	return (uint64_t)((double)pitch * SND_POS_SCALE + 0.5);
}

// a sound's samples as the read sees them: each width bytes (1 or 2), stride sides interleaved, length samples a side
typedef struct
{
	const void	*data;
	int			width, stride, length;
	int			loop;		// the sample a looped sound wraps to, -1 for none
} snd_samples_t;

// sample i of side c, as a 16-bit value (8-bit samples are stored signed)
static int SndDsp_SampleAt (const snd_samples_t *s, int c, int64_t i)
{
	if (s->width == 1)
		return ((const signed char *)s->data)[i * s->stride + c] * 256;
	return ((const short *)s->data)[i * s->stride + c];
}

// sample i of side c as the read takes it: past the end of a looped sound, the loop's samples go on from its start;
// past the end of any other, and before the start, 0
static float SndDsp_Tap (const snd_samples_t *s, int c, int64_t i)
{
	if (i >= s->length && s->loop >= 0 && s->loop < s->length)
		i = s->loop + (i - s->length) % (s->length - s->loop);
	return i >= 0 && i < s->length ? (float)SndDsp_SampleAt (s, c, i) : 0;
}

// side c at position i + t (0 <= t < 1): Catmull-Rom over the four samples around it
static float SndDsp_Interp (const snd_samples_t *s, int c, int64_t i, float t)
{
	float	xm1 = SndDsp_Tap (s, c, i - 1);
	float	x0 = SndDsp_Tap (s, c, i);
	float	x1 = SndDsp_Tap (s, c, i + 1);
	float	x2 = SndDsp_Tap (s, c, i + 2);

	return x0 + 0.5f * t * (x1 - xm1 + t * (2.0f * xm1 - 5.0f * x0 + 4.0f * x1 - x2 + t * (3.0f * (x0 - x1) + x2 - xm1)));
}

static int SndDsp_Round (float f)
{
	return (int)floor (f + 0.5f);
}

// the fraction of a 32.32 position, 0 to 1
static float SndDsp_Fraction (uint64_t pos)
{
	return (float)(pos & SND_POS_FRACTION) * SND_FRACTION_SCALE;
}

int SndDsp_ReadMono (const void *data, int width, int length, int loop, uint64_t pos)
{
	snd_samples_t	s = {data, width, 1, length, loop};
	int64_t			i = (int64_t)(pos >> 32);

	if (length <= 0 || i >= length)
		return 0;
	return SndDsp_Round (SndDsp_Interp (&s, 0, i, SndDsp_Fraction (pos)));
}

void SndDsp_ReadStereo (const short *data, int length, int loop, uint64_t pos, int *left, int *right)
{
	snd_samples_t	s = {data, 2, 2, length, loop};
	int64_t			i = (int64_t)(pos >> 32);
	float			t = SndDsp_Fraction (pos);

	*left = *right = 0;
	if (length <= 0 || i >= length)
		return;
	*left = SndDsp_Round (SndDsp_Interp (&s, 0, i, t));
	*right = SndDsp_Round (SndDsp_Interp (&s, 1, i, t));
}

// tan x for x from 0 to 0.45 pi, with + - * / only, so every compiler gives the same number
static float SndDsp_Tan (float x)
{
	float	y = x * x;

	return x * (SND_TAN_N0 + y * (SND_TAN_N1 + y * SND_TAN_N2))
		/ (SND_TAN_D0 + y * (SND_TAN_D1 + y * (SND_TAN_D2 + y * SND_TAN_D3)));
}

// the coefficient of an open filter: its cut-off at the highest share of the rate, whatever the rate
static float SndDsp_OpenCoef (void)
{
	return SndDsp_Tan (SND_PI * SND_CUTOFF_RATE_SHARE);
}

// the coefficient of a cut-off at a rate: tan (pi * cut-off / rate); open for no cut-off or no rate
static float SndDsp_Coef (int rate, float cutoff)
{
	float	share;

	if (!SndDsp_Finite (cutoff) || cutoff <= 0 || rate <= 0)
		return SndDsp_OpenCoef ();
	share = cutoff / (float)rate;
	if (share > SND_CUTOFF_RATE_SHARE)
		share = SND_CUTOFF_RATE_SHARE;
	return SndDsp_Tan (SND_PI * share);
}

void SndDsp_FilterTarget (snd_filter_t *f, int rate, float cutoff, float gain)
{
	float	coef = SndDsp_Coef (rate, cutoff);

	gain = SndDsp_Finite (gain) ? SndDsp_Clamp (gain, 0, 1) : 1;
	if (!f->active)
	{
		if (coef == SndDsp_OpenCoef () && gain == 1)
			return;
		memset (f, 0, sizeof(*f));
		f->active = 1;
		f->coef = SndDsp_OpenCoef ();
		f->gain = 1;
	}
	f->coef_target = coef;
	f->gain_target = gain;
	f->ramp_left = 0;
}

// an open filter at gain 1 with nothing left to ramp is switched off, and its record cleared to the neutral zeros
void SndDsp_FilterBlock (snd_filter_t *f, int count)
{
	float	open = SndDsp_OpenCoef ();

	if (!f->active)
		return;
	if (f->coef == open && f->coef_target == open && f->gain == 1 && f->gain_target == 1)
	{
		memset (f, 0, sizeof(*f));
		return;
	}
	if (count <= 0)
	{
		f->coef = f->coef_target;
		f->gain = f->gain_target;
		f->ramp_left = 0;
		return;
	}
	f->coef_step = (f->coef_target - f->coef) / (float)count;
	f->gain_step = (f->gain_target - f->gain) / (float)count;
	f->ramp_left = count;
}

// a filter state, or 0 when it is too near 0 to hear (a denormal would slow the mixer) or not a finite number
static float SndDsp_Flush (float s)
{
	if ((s > SND_FILTER_FLUSH && s <= FLT_MAX) || (s < -SND_FILTER_FLUSH && s >= -FLT_MAX))
		return s;
	return 0;
}

// one sample of one side through the state-variable low-pass, the topology-preserving form; a holds its three
// coefficients for this sample
static float SndDsp_FilterSide (snd_filter_t *f, int side, float in, const float a[3])
{
	float	s1 = f->state1[side], s2 = f->state2[side];
	float	v1, v2, v3;

	if (!SndDsp_Finite (in))
		in = 0;
	v3 = in - s2;
	v1 = a[0] * s1 + a[1] * v3;
	v2 = s2 + a[1] * s1 + a[2] * v3;
	f->state1[side] = SndDsp_Flush (2.0f * v1 - s1);
	f->state2[side] = SndDsp_Flush (2.0f * v2 - s2);
	return v2 * f->gain;
}

void SndDsp_FilterSample (snd_filter_t *f, float *left, float *right)
{
	float	a[3];

	if (!f->active)
		return;
	a[0] = 1.0f / (1.0f + f->coef * (f->coef + SND_FILTER_DAMPING));
	a[1] = f->coef * a[0];
	a[2] = f->coef * a[1];
	*left = SndDsp_FilterSide (f, 0, *left, a);
	if (right)
		*right = SndDsp_FilterSide (f, 1, *right, a);
	if (f->ramp_left <= 0)
		return;
	if (--f->ramp_left == 0)
	{
		f->coef = f->coef_target;
		f->gain = f->gain_target;
	}
	else
	{
		f->coef += f->coef_step;
		f->gain += f->gain_step;
	}
}

// a voice is neutral when it plays as recorded and nothing else is asked of it; a target that is not a finite number
// asks for nothing
int SndDsp_Neutral (const snd_voice_t *v)
{
	const snd_voicetargets_t	*t = &v->targets;

	if (v->pitched || v->step_ramp || v->filter.active || v->dry || v->gramp || v->rel_len || t->dry > 0)
		return 0;
	if (SndDsp_Finite (t->pitch) && t->pitch > 0 && t->pitch != 1)
		return 0;
	return !(SndDsp_Finite (t->cutoff) && t->cutoff > 0) && !(SndDsp_Finite (t->loss) && t->loss > 0);
}

// a speed toward the listener (along the unit vector to it) times the factor, held within half the speed of sound; a
// speed that is not a finite number is handed back as it is
static float SndDsp_Toward (const float to_listener[3], const float v[3], float factor)
{
	float	along = (to_listener[0] * v[0] + to_listener[1] * v[1] + to_listener[2] * v[2]) * factor;
	float	most = SND_SPEED_OF_SOUND * SND_DOPPLER_SHARE;

	return SndDsp_Finite (along) ? SndDsp_Clamp (along, -most, most) : along;
}

float SndDsp_DopplerPitch (const float to_listener[3], const float v_listener[3], const float v_source[3], float factor)
{
	float	listener, source;

	if (!SndDsp_Finite (factor) || factor <= 0)
		return 1;
	listener = SndDsp_Toward (to_listener, v_listener, factor);
	source = SndDsp_Toward (to_listener, v_source, factor);
	if (!SndDsp_Finite (listener) || !SndDsp_Finite (source))
		return 1;
	return SndDsp_Clamp ((SND_SPEED_OF_SOUND - listener) / (SND_SPEED_OF_SOUND - source), SND_DOPPLER_MIN,
		SND_DOPPLER_MAX);
}

// the cut-off a share (0 to 1) of the way from top down to low. Its period (1 / cut-off) moves evenly, so the cut-off
// falls fastest at first
static float SndDsp_Between (float top, float low, float share)
{
	if (low >= top)
		return low;
	return top * low / (low + share * (top - low));
}

// the lower of two cut-offs; cutoff may be 0, for none yet
static float SndDsp_Lower (float cutoff, float other)
{
	return cutoff == 0 || other < cutoff ? other : cutoff;
}

void SndDsp_Acoustics (const snd_acoustics_t *in, float *cutoff, float *gain)
{
	float	top = SND_CUTOFF_RATE_SHARE * (float)in->rate;
	float	c = 0, g = 1, share;

	*cutoff = 0;
	*gain = 1;
	if (in->rate <= 0 || !SndDsp_Finite (in->distance) || !SndDsp_Finite (in->occlusion))
		return;
	if (in->distance > SND_AIR_NEAR)
	{
		share = SndDsp_Clamp ((in->distance - SND_AIR_NEAR) / (SND_AIR_FAR - SND_AIR_NEAR), 0, 1);
		c = SndDsp_Between (top, SND_AIR_CUTOFF, share);
	}
	if (in->occlusion > 0)
	{
		share = SndDsp_Clamp (in->occlusion, 0, 1);
		c = SndDsp_Lower (c, SndDsp_Between (top, SND_WALL_CUTOFF, share));
		g *= 1 + share * (SND_WALL_GAIN - 1);
	}
	if (!in->listener_underwater != !in->source_underwater)
	{
		c = SndDsp_Lower (c, SND_WATER_CUTOFF);
		g *= SND_WATER_GAIN;
	}
	if (in->lowpass_hz > 0)
		c = SndDsp_Lower (c, (float)in->lowpass_hz);
	if (c >= top)
		c = 0;		// a cut-off the filter cannot reach is no filter
	*cutoff = c;
	*gain = g;
}

// the sample a start past a looped sound's end lands on, taken round its loop: the start is whole lengths of the
// sound plus part samples. whole times length is never worked out, so no start overflows
static int SndDsp_WrapLoop (int64_t whole, int64_t part, int length, int loopstart)
{
	int64_t	loop = length - loopstart;
	int64_t	into = (whole % loop) * (length % loop) % loop;
	int64_t	rest = ((part - loopstart) % loop + loop) % loop;

	return (int)(loopstart + (into + rest) % loop);
}

// the start time is counted in samples of the sound as recorded, then scaled to the copy that plays (a pitch copy is
// longer or shorter); a loop of no samples counts as none
int SndDsp_StartPos (int length, int loopstart, int recorded_length, int rate, int start_ms)
{
	int64_t	recorded, whole, part;

	if (start_ms <= 0 || length <= 0 || recorded_length <= 0 || rate <= 0)
		return 0;
	recorded = (int64_t)start_ms * rate / SND_MS_PER_SECOND;
	whole = recorded / recorded_length;
	part = recorded % recorded_length * length / recorded_length;
	if (whole == 0)
		return (int)part;
	if (loopstart < 0 || loopstart >= length)
		return -1;
	return SndDsp_WrapLoop (whole, part, length, loopstart);
}

// the magnitude of interleaved sample i (a stereo sound's sides come one after another), as a 16-bit value
static int SndDsp_Magnitude (const snd_samples_t *s, int64_t i)
{
	int		x = SndDsp_SampleAt (s, 0, i);

	return x < 0 ? -x : x;
}

// the loudest sample's magnitude
static int SndDsp_Peak (const snd_samples_t *s, int64_t count)
{
	int64_t	i;
	int		peak = 0, x;

	for (i = 0; i < count; i++)
	{
		x = SndDsp_Magnitude (s, i);
		if (x > peak)
			peak = x;
	}
	return peak;
}

// the first sample at least 1 / SND_ONSET_SHARE as loud as the peak (count when there is none)
static int64_t SndDsp_FirstLoud (const snd_samples_t *s, int64_t count, int peak)
{
	int64_t	i;

	for (i = 0; i < count; i++)
		if (SndDsp_Magnitude (s, i) * SND_ONSET_SHARE >= peak)
			break;
	return i;
}

int SndDsp_Onset (const void *data, int width, int channels, int length, int loopstart, int rate)
{
	snd_samples_t	s = {data, width, 1, length, -1};
	int64_t			count = (int64_t)length * channels, first, quiet_ms;
	int				peak;

	if (!data || (width != 1 && width != 2) || (channels != 1 && channels != 2) || length <= 0 || rate <= 0)
		return 0;
	if (loopstart >= 0 && loopstart < length)
		return 0;
	peak = SndDsp_Peak (&s, count);
	if (peak == 0)
		return 0;
	first = SndDsp_FirstLoud (&s, count, peak) / channels;
	quiet_ms = first * SND_MS_PER_SECOND / rate;
	if (quiet_ms > SND_ONSET_MAX_MS || first * 2 > length)
		return 0;
	return quiet_ms > SND_ONSET_PREROLL_MS ? (int)quiet_ms - SND_ONSET_PREROLL_MS : 0;
}
