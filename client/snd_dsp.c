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
// snd_dsp.c: the core of each voice's processing (snd_dsp.h). For now every function gives the neutral answer: a read
// as recorded, no filter, pitch and gain 1, a start at the first sample and no silence to skip.
#include "snd_dsp.h"

uint64_t SndDsp_Step (float pitch)
{
	return SND_POS_ONE;
}

// the sample at the position's whole part, as a 16-bit value
int SndDsp_ReadMono (const void *data, int width, int length, uint64_t pos)
{
	uint64_t	i = pos >> 32;

	if (i >= (uint64_t)length)
		return 0;
	if (width == 1)
		return ((const signed char *)data)[i] * 256;
	return ((const short *)data)[i];
}

void SndDsp_ReadStereo (const short *data, int length, uint64_t pos, int *left, int *right)
{
	uint64_t	i = pos >> 32;

	*left = *right = 0;
	if (i >= (uint64_t)length)
		return;
	*left = data[i * 2];
	*right = data[i * 2 + 1];
}

void SndDsp_FilterTarget (snd_filter_t *f, int rate, float cutoff, float gain)
{
}

void SndDsp_FilterBlock (snd_filter_t *f, int count)
{
}

void SndDsp_FilterSample (snd_filter_t *f, float *left, float *right)
{
}

// a voice is neutral when nothing about it differs from a sound played as recorded, and nothing is asked to
int SndDsp_Neutral (const snd_voice_t *v)
{
	const snd_voicetargets_t	*t = &v->targets;

	if (v->pitched || v->step_ramp || v->filter.active || v->dry || v->gramp || v->rel_len)
		return 0;
	return (t->pitch == 0 || t->pitch == 1) && t->cutoff == 0 && t->loss == 0 && t->dry == 0;
}

float SndDsp_DopplerPitch (const float to_listener[3], const float v_listener[3], const float v_source[3], float factor)
{
	return 1;
}

void SndDsp_Acoustics (const snd_acoustics_t *in, float *cutoff, float *gain)
{
	*cutoff = 0;
	*gain = 1;
}

int SndDsp_StartPos (int length, int loopstart, int recorded_length, int rate, int start_ms)
{
	return 0;
}

int SndDsp_Onset (const void *data, int width, int channels, int length, int loopstart, int rate)
{
	return 0;
}
