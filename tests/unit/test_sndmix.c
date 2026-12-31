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
// unit tests of the mixer's paints (client/snd_mix.c) at s_volume above 1: channels painted by S_PaintChannels into
// the paint buffer and transferred to the device's buffer, which the test reads afterwards; and the room reverb
// (client/snd_reverb.c) on the music and on a game sound
#include <math.h>
#include "acutest.h"
#include "../../client/client.h"
#include "../../client/snd_loc.h"
#include "fakes.h"
#include "fakes_cm.h"

#define PLAYER		1			// cl.playernum + 1: the listener's own entity
#define OTHER		2

// what snd_mix.c takes from the client and the other sound files, as the test sets it
client_state_t	cl;
client_static_t	cls;
dma_t			dma;
channel_t		channels[MAX_CHANNELS];
int				paintedtime;
int				s_rawend;
portable_samplepair_t	s_rawsamples[MAX_RAW_SAMPLES];
playsound_t		s_pendingplays;
qboolean		s_capturing;

static cvar_t	volume, testsound, reverb_test, khz, reverb_delay, reverb_count, reverb_volscale, reverb;
cvar_t	*s_volume = &volume;
cvar_t	*s_testsound = &testsound;
cvar_t	*s_reverb_test = &reverb_test;
cvar_t	*s_khz = &khz;
cvar_t	*s_reverb_delay = &reverb_delay;
cvar_t	*s_reverb_count = &reverb_count;
cvar_t	*s_reverb_volscale = &reverb_volscale;
cvar_t	*s_reverb = &reverb;

qboolean CL_DemoStopped (void) { return false; }
float CL_DemoSpeed (void) { return 1; }
void S_IssuePlaysound (playsound_t *ps) { }
int S_SetBlockStart (int end) { return end; }
void S_SetPaint (int end) { }
void S_CaptureWrite (portable_samplepair_t *pb, int count) { }
void Z_Free (void *ptr) { }

sfxcache_t *S_LoadSound (sfx_t *s)
{
	return s->cache;
}

static short	dma_buffer[64];
static int		cache_mem[64];		// an sfxcache_t and its samples
static sfx_t	sfx;

// a fresh mixer with s_volume at vol, no echo
static void mix_open (float vol)
{
	memset (channels, 0, sizeof(channels));
	memset (paintbuffer, 0, 16 * sizeof(paintbuffer[0]));
	memset (&cl, 0, sizeof(cl));
	cl.playernum = PLAYER - 1;
	dma.channels = 2;
	dma.samplebits = 16;
	dma.samples = 64;
	dma.buffer = (byte *)dma_buffer;
	paintedtime = 0;
	s_rawend = 0;
	s_pendingplays.next = s_pendingplays.prev = &s_pendingplays;
	volume.value = vol;
	khz.value = 22;
	reverb_test.value = 0;
	reverb_count.value = 0;
	reverb_delay.value = 0;
	reverb_volscale.value = 0;
	reverb.value = 0;
}

// the sound the channels play: count frames of a 16-bit sound (stereo: count pairs)
static void mix_load (int stereo, const short *samples, int count)
{
	sfxcache_t	*sc = (sfxcache_t *)cache_mem;

	memset (cache_mem, 0, sizeof(cache_mem));
	sc->length = count;
	sc->loopstart = -1;
	sc->width = 2;
	sc->stereo = stereo;
	memcpy (sc->data, samples, count * (stereo ? 2 : 1) * sizeof(short));
	memset (&sfx, 0, sizeof(sfx));
	sfx.cache = sc;
	sfx.kp_scale = 1;
}

// channel ch plays the loaded sound from its start, at volume 255 on both sides
static void mix_channel (channel_t *ch, int entnum)
{
	ch->sfx = &sfx;
	ch->leftvol = ch->rightvol = 255;
	ch->entnum = entnum;
	ch->dist_mult = 1;
	ch->end = sfx.cache->length;
}

// one channel playing count frames of a 16-bit sound (stereo: count pairs)
static void mix_play (int entnum, int stereo, const short *samples, int count)
{
	mix_load (stereo, samples, count);
	mix_channel (&channels[0], entnum);
	S_PaintChannels (count);
}

// a mono sound's frames painted at s_volume vol: the left side of each frame
static void mix_mono (float vol, const short *samples, int count, int *left)
{
	int		i;

	mix_open (vol);
	mix_play (OTHER, 0, samples, count);
	for (i = 0 ; i < count ; i++)
		left[i] = paintbuffer[i].left;
}

static const short	full[2] = { -32768, 32767 };

// the largest gain the mixer applies: s_volume 4 with channel volume 255 multiplies a sample by 1020 (255 * 1024 / 256)
static void test_from16_largest (void)
{
	int		left[2];

	mix_mono (4, full, 2, left);
	TEST_CHECK (left[0] == -32768 * 1020);
	TEST_CHECK (left[1] == 32767 * 1020);
	TEST_CHECK (paintbuffer[1].right == 32767 * 1020);
}

static void test_from16_sign (void)
{
	int		left[2];

	mix_mono (2, full, 2, left);
	TEST_CHECK (left[0] == -32768 * 510);
	TEST_CHECK (left[1] == 32767 * 510);
}

static void test_stereo16_sign (void)
{
	static const short	pair[2] = { 32767, -32768 };
	static const short	same[2] = { -32768, -32768 };

	mix_open (2);
	mix_play (PLAYER, 1, pair, 1);			// the listener's own: both channels kept
	TEST_CHECK (paintbuffer[0].left == 32767 * 510);
	TEST_CHECK (paintbuffer[0].right == -32768 * 510);

	mix_open (2);
	mix_play (OTHER, 1, same, 1);			// positional: mixed down to mono
	TEST_CHECK (paintbuffer[0].left == -32768 * 510);
	TEST_CHECK (paintbuffer[0].right == -32768 * 510);
}

// the listener's own sound painted twice at no delay: once in full, and once scaled by s_reverb_volscale, which is
// kept within 0..1
static int echo_left (float volscale)
{
	mix_open (4);
	reverb_test.value = 1;
	reverb_count.value = 2;
	reverb_volscale.value = volscale;
	mix_play (PLAYER, 0, &full[1], 1);
	return paintbuffer[0].left;
}

static void test_echo_held (void)
{
	TEST_CHECK (echo_left (1) == 2 * 32767 * 1020);
	TEST_CHECK (echo_left (100) == 2 * 32767 * 1020);
	TEST_CHECK (echo_left (-1) == 32767 * 1020);
	TEST_CHECK (echo_left (NAN) == 32767 * 1020);
}

// the first painted sample's left side when the listener's own one-sample sound (value 1) plays with s_reverb_count
// count and s_reverb_delay delay, every play at full volume: 1020 for each play that lands on that sample
static int echo_paint (float count, float delay)
{
	static const short	one = 1;

	mix_open (4);
	reverb_test.value = 1;
	reverb_count.value = count;
	reverb_delay.value = delay;
	reverb_volscale.value = 1;
	mix_play (PLAYER, 0, &one, 1);
	return paintbuffer[0].left;
}

// s_reverb_count is kept within 0..16
static void test_echo_count_held (void)
{
	TEST_CHECK (echo_paint (4, 0) == 4 * 1020);
	TEST_CHECK (echo_paint (1000, 0) == 16 * 1020);
	TEST_CHECK (echo_paint (-4, 0) == 0);
	TEST_CHECK (echo_paint (NAN, 0) == 0);
}

// s_reverb_delay is kept within 0..22050 samples: a negative or NaN delay paints as no delay
static void test_echo_delay_held (void)
{
	TEST_CHECK (echo_paint (2, -1000) == 2 * 1020);
	TEST_CHECK (echo_paint (2, NAN) == 2 * 1020);
	TEST_CHECK (echo_paint (3, 1e9f) == 1020);		// the later plays start long after this paint
}

// a delay above 22050 samples counts as 22050: with three plays the channel is kept 3 * 22050 samples after its sound ends
static void test_echo_delay_max (void)
{
	echo_paint (3, 1e9f);							// the sound ends at sample 1
	S_PaintChannels (3 * 22050);
	TEST_CHECK (channels[0].sfx != NULL);
	S_PaintChannels (1 + 3 * 22050);
	TEST_CHECK (channels[0].sfx == NULL);
}

static void test_volume_held (void)
{
	int		at4[2], at0[2], left[2];

	mix_mono (4, full, 2, at4);
	mix_mono (0, full, 2, at0);
	mix_mono (100, full, 2, left);
	TEST_CHECK (left[0] == at4[0] && left[1] == at4[1]);
	mix_mono (-1, full, 2, left);
	TEST_CHECK (left[0] == at0[0] && left[1] == at0[1]);
	mix_mono (NAN, full, 2, left);
	TEST_CHECK (left[0] == at0[0] && left[1] == at0[1]);
	TEST_CHECK (at0[0] == 0 && at0[1] == 0);
}

// the room reverb on (s_reverb 2), with a wall 64 units in front of the listener
static void reverb_room (void)
{
	reverb.value = 2;
	cls.state = ca_active;
	dma.speed = 22050;
	FakeCM_Reset ();
	fake_wall_x = 64;
	S_ReverbStop ();
	S_ReverbListener (true, vec3_origin, false);
}

// every channel plays the listener's own full-scale sound at s_volume 4, each 16 times at no delay (s_reverb_count 16),
// so the sums are far past the int range. They must stay at its ends, also after the room reverb when room is set,
// and the device must get the loudest sample of each sign
static void sum_held (qboolean room)
{
	int		i;

	mix_open (4);
	if (room)
		reverb_room ();
	reverb_test.value = 1;
	reverb_count.value = 16;
	reverb_volscale.value = 1;
	mix_load (0, full, 2);
	for (i = 0 ; i < MAX_CHANNELS ; i++)
		mix_channel (&channels[i], PLAYER);
	S_PaintChannels (2);
	TEST_CHECK (paintbuffer[0].left == INT_MIN && paintbuffer[0].right == INT_MIN);
	TEST_CHECK (paintbuffer[1].left == INT_MAX && paintbuffer[1].right == INT_MAX);
	TEST_CHECK (dma_buffer[0] == -32768 && dma_buffer[1] == -32768);
	TEST_CHECK (dma_buffer[2] == 32767 && dma_buffer[3] == 32767);
}

static void test_sum_held (void)
{
	sum_held (false);
	sum_held (true);
}

// the 8-bit sounds' scale table keeps s_volume within 0..4 too
static void test_scaletable_held (void)
{
	volume.value = 100;
	S_InitScaletable ();
	TEST_CHECK (snd_scaletable[31][127] == 127 * 31 * 8 * 256 * 4);
	TEST_CHECK (snd_scaletable[31][128] == -128 * 31 * 8 * 256 * 4);
	volume.value = NAN;
	S_InitScaletable ();
	TEST_CHECK (snd_scaletable[31][127] == 0);
}

// at s_volume up to 1 the 16-bit paint and the scale table give the values of Quake II's 32-bit arithmetic
static void test_classic (void)
{
	static const short	samples[6] = { -32768, -12345, -1, 1, 12345, 32767 };
	static const float	vols[4] = { 0.25f, 0.7f, 0.8f, 1 };
	int		v, i, j, left[6], vol, scale;

	for (v = 0 ; v < 4 ; v++)
	{
		vol = 255 * (int)(vols[v] * 256);
		mix_mono (vols[v], samples, 6, left);
		for (i = 0 ; i < 6 ; i++)
			TEST_CHECK (left[i] == (samples[i] * vol) >> 8);

		volume.value = vols[v];
		S_InitScaletable ();
		for (i = 0 ; i < 32 ; i++)
		{
			scale = i * 8 * 256 * vols[v];
			for (j = 0 ; j < 256 ; j++)
				TEST_CHECK (snd_scaletable[i][j] == ((signed char)j) * scale);
		}
	}
}

#define TAIL		2000		// samples painted after the one sample played: longer than the reverb's first echo

// plays one sample of the music or of a game sound with the room reverb on (s_reverb 2) and a wall 64 units in front of
// the listener; returns the loudest left value of the TAIL samples after it, and sets *first to that sample's own value
static int reverb_tail (qboolean music, int *first)
{
	int		i, peak;

	mix_open (1);
	reverb_room ();
	if (music)
	{
		s_rawsamples[0].left = s_rawsamples[0].right = 32767 * 256;
		s_rawend = 1;
		S_PaintChannels (1);
	}
	else
		mix_play (OTHER, 0, &full[1], 1);
	*first = paintbuffer[0].left;
	S_PaintChannels (1 + TAIL);
	peak = 0;
	for (i = 0 ; i < TAIL ; i++)
		if (abs (paintbuffer[i].left) > peak)
			peak = abs (paintbuffer[i].left);
	return peak;
}

// with the room reverb on, the music plays at its level with no echo and a game sound echoes
static void test_reverb_music_dry (void)
{
	int		first;

	TEST_CHECK (reverb_tail (true, &first) == 0);
	TEST_CHECK (first == 32767 * 256);
	TEST_CHECK (reverb_tail (false, &first) > 0);
}

TEST_LIST = {
	{ "classic", test_classic },
	{ "from16_largest", test_from16_largest },
	{ "from16_sign", test_from16_sign },
	{ "stereo16_sign", test_stereo16_sign },
	{ "echo_held", test_echo_held },
	{ "echo_count_held", test_echo_count_held },
	{ "echo_delay_held", test_echo_delay_held },
	{ "echo_delay_max", test_echo_delay_max },
	{ "volume_held", test_volume_held },
	{ "sum_held", test_sum_held },
	{ "scaletable_held", test_scaletable_held },
	{ "reverb_music_dry", test_reverb_music_dry },
	{ NULL, NULL }
};
