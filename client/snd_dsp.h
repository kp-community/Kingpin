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
// snd_dsp.h: the core of each voice's processing (snd_dsp.c): reading a sound at a 32.32 fixed-point position, a
// two-pole low-pass filter, Doppler's pitch, the world's acoustics as a cut-off and a gain, where a start lands in a
// sound and where a sound's first real audio is. No engine header and no state of its own; only + - * / and floor, in a
// fixed order, so that every compiler paints the same samples. An input that is not a finite number gives the neutral
// answer: pitch 1, no filter, gain 1.
#ifndef SND_DSP_H
#define SND_DSP_H

#include <stdint.h>

#define SND_POS_ONE				((uint64_t)1 << 32)	// 1 in a 32.32 position or step

// the core's tunables
#define SND_SPEED_OF_SOUND		13500.0f	// units a second: 343 m/s at a unit to the inch
#define SND_DOPPLER_MIN			0.5f		// the lowest pitch Doppler gives
#define SND_DOPPLER_MAX			2.0f		// the highest
#define SND_SPEED_MAX			4000.0f		// a speed (units a second) past this counts as this
#define SND_AIR_NEAR			400.0f		// air absorption starts at this distance (units)
#define SND_AIR_FAR				2400.0f		// and is at its strongest from this distance on
#define SND_AIR_CUTOFF			3000.0f		// its cut-off there, hertz
#define SND_WALL_CUTOFF			1500.0f		// the cut-off of a source every ray finds blocked, hertz
#define SND_WALL_GAIN			0.7f		// its gain
#define SND_WATER_CUTOFF		650.0f		// the cut-off when one of the listener and the source is under water, hertz
#define SND_WATER_GAIN			0.9f		// its gain
#define SND_CUTOFF_RATE_SHARE	0.45f		// no cut-off lies above this share of the mixer's rate
#define SND_ONSET_SHARE			16			// first real audio: a sample at least 1/16 as loud as the sound's loudest
#define SND_ONSET_PREROLL_MS	20			// a sound starts this many milliseconds before its first real audio
#define SND_ONSET_MAX_MS		250			// a quiet start longer than this, or than half the sound, is played whole

// a voice's low-pass filter: a two-pole state-variable filter for each side of a stereo voice (a mono voice uses side
// 0), whose coefficient and gain move from their values to their targets across a block
typedef struct
{
	int		active;					// 0: no filter, and the rest is not used
	float	state1[2], state2[2];	// the two integrators of the left and the right side
	float	coef, coef_target;		// the cut-off's coefficient: tan (pi * cut-off / rate)
	float	gain, gain_target;		// the filter's gain, 0 to 1 (walls, water)
	float	coef_step, gain_step;	// added to coef and gain after each sample while ramp_left is above 0
	int		ramp_left;				// the samples of the block still to ramp
} snd_filter_t;

// what a voice is asked to do this frame; each 0 for none
typedef struct
{
	float	pitch;			// the rate it plays at; 0 or 1: as recorded
	float	cutoff;			// the low-pass cut-off, hertz; 0: no filter
	float	loss;			// the share of its volume taken away (1 - gain), 0 to 1
	int		dry;			// how much of it the room reverb does not hear, 0 to 255
} snd_voicetargets_t;

// what the world around a voice does to its sound (SndDsp_Acoustics)
typedef struct
{
	float	distance;				// from the listener to the source, units
	float	occlusion;				// the share of the rays between them that are blocked, 0 to 1
	int		listener_underwater;
	int		source_underwater;
	int		lowpass_hz;				// the start's own low-pass cut-off (a server's), 0: none
	int		rate;					// the mixer's rate, hertz
} snd_acoustics_t;

// a voice's processing state, in every channel of both pools. A record of zeros is the neutral voice: it plays as
// recorded, through the 1999 paints (the integer paints of S_PaintChannelFrom8, From16 and FromStereo16)
typedef struct
{
	// the read position: with pitched set, it runs in 32.32 fixed point at step per output sample
	int					pitched;
	uint64_t			fpos, step;
	float				pitch;			// the voice's own rate (a set layer's; 0 or 1: as recorded), before the frame's target
	uint64_t			step_target;	// the step the pitch ramp moves to
	int					step_ramp;		// the samples of the pitch ramp still to go (0: none)
	// the gain ramp and the release
	// the gain, Q16 (65536: the 1999 arithmetic). A stock channel's is not read while it is neutral and is set to 65536
	// when it leaves the 1999 paints
	int					gq;
	int					gq_target, gramp;	// a changed gain is reached linearly over gramp samples
	int					cutfade;		// the samples a release lasts (0: the 1999 hard cut)
	int					rel_len, rel_left;	// a release: a ramp from the gain to 0 over rel_len samples, rel_left to go
	snd_filter_t		filter;
	int					dry;			// the dry share being painted, 0 to 255
	// what its start asked for (snd_start_t), kept for snd_spatial.c
	int					start_lowpass_hz;
	int					start_dry;
	int					start_flags;	// SND_START_FIXED_PITCH, SND_START_UNOCCLUDED, SND_START_SKIP_SILENCE
	snd_voicetargets_t	targets;		// this frame's, set by S_SpatialTargets
	// its occlusion traces (snd_spatial.c)
	int					traced;			// 1: the voice has been traced at least once
	int					traced_ms;		// the client time of its last trace
	float				blocked;		// the share of its rays blocked, smoothed, 0 to 1
	int					source_underwater;	// its source was in water at the last trace
} snd_voice_t;

// the 32.32 step of a pitch (1: as recorded), never 0
uint64_t	SndDsp_Step (float pitch);
// a mono sound's sample at a 32.32 position, as a 16-bit value (width 1: 8-bit samples, stored signed); 0 at or past
// its end. loop is the sample a looped sound wraps to: the samples after its last are read from there (-1: no loop,
// and they read as 0)
int			SndDsp_ReadMono (const void *data, int width, int length, int loop, uint64_t pos);
// a 16-bit stereo sound's left and right samples at a 32.32 position, as SndDsp_ReadMono reads a mono one
void		SndDsp_ReadStereo (const short *data, int length, int loop, uint64_t pos, int *left, int *right);
// sets the filter's targets: cutoff in hertz (0: open) at the mixer's rate, and gain 0 to 1
void		SndDsp_FilterTarget (snd_filter_t *f, int rate, float cutoff, float gain);
// starts a block of count samples, across which the coefficient and the gain reach their targets
void		SndDsp_FilterBlock (snd_filter_t *f, int count);
// filters one sample of each side in place (right NULL for a mono voice) and moves the ramp one sample on
void		SndDsp_FilterSample (snd_filter_t *f, float *left, float *right);
// true when the voice can take the 1999 paints: pitch 1, no filter, no dry share, no ramp, and none of these asked for
int			SndDsp_Neutral (const snd_voice_t *v);
// the Doppler pitch of a source; to_listener is the unit vector from the source to the listener, factor s_doppler's
float		SndDsp_DopplerPitch (const float to_listener[3], const float v_listener[3], const float v_source[3],
				float factor);
// the cut-off (hertz, 0: none) and the gain that occlusion, distance, water and the start's low-pass give together
void		SndDsp_Acoustics (const snd_acoustics_t *in, float *cutoff, float *gain);
// the sample a start of start_ms lands on: length and loopstart are the sound's as it plays (a pitch copy's own),
// recorded_length its length as recorded, at the mixer's rate; -1 when a sound without a loop has ended by then
int			SndDsp_StartPos (int length, int loopstart, int recorded_length, int rate, int start_ms);
// where a loaded sound's first real audio is, in whole milliseconds; 0 when there is nothing to skip
int			SndDsp_Onset (const void *data, int width, int channels, int length, int loopstart, int rate);

#endif
