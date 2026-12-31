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
// the paint buffer and transferred to the device's buffer, which the test reads afterwards; the room reverb
// (client/snd_reverb.c) on the music and on a game sound; and the general paint of a voice that is not neutral
// (S_PaintVoice, with the core of client/snd_dsp.c) against the 1999 paints and a reference paint of a pitched voice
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
void S_FreePitchCopy (sfx_t *sfx) { }
void Z_Free (void *ptr) { }

sfxcache_t *S_LoadSound (sfx_t *s)
{
	return s->cache;
}

static short	dma_buffer[64];
static int		cache_mem[512];		// an sfxcache_t and its samples
static sfx_t	sfx;

// a fresh mixer with s_volume at vol, no echo
static void mix_open (float vol)
{
	memset (channels, 0, sizeof(channels));
	memset (paintbuffer, 0, 256 * sizeof(paintbuffer[0]));
	memset (&cl, 0, sizeof(cl));
	cl.playernum = PLAYER - 1;
	dma.channels = 2;
	dma.samplebits = 16;
	dma.samples = 64;
	dma.buffer = (byte *)dma_buffer;
	dma.speed = 22050;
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

/*
the voice path: a neutral voice paints exactly what the 1999 paints give, and a voice that is not neutral only
because of a dry share paints the same integers through the general paint
*/

#define VOICE_FRAMES	96		// the test sound's frames

// the 1999 paints of a channel, written out again as the reference
static void ref_paint (const channel_t *ch, const sfxcache_t *sc, int count, portable_samplepair_t *out)
{
	int		i, lv = ch->leftvol * snd_vol, rv = ch->rightvol * snd_vol, data;

	for (i = 0 ; i < count ; i++)
	{
		if (sc->stereo)
		{
			const short	*sfx = (const short *)sc->data + (ch->pos + i) * 2;

			if (ch->entnum == PLAYER || (!ch->autosound && ch->dist_mult == 0))
			{
				out[i].left += (int)(((long long)sfx[0] * lv) >> 8);
				out[i].right += (int)(((long long)sfx[1] * rv) >> 8);
				continue;
			}
			data = (sfx[0] + sfx[1]) >> 1;
		}
		else if (sc->width == 1)
		{
			data = ((const unsigned char *)sc->data)[ch->pos + i];
			out[i].left += snd_scaletable[ch->leftvol >> 3][data];
			out[i].right += snd_scaletable[ch->rightvol >> 3][data];
			continue;
		}
		else
			data = ((const short *)sc->data)[ch->pos + i];
		out[i].left += (int)(((long long)data * lv) >> 8);
		out[i].right += (int)(((long long)data * rv) >> 8);
	}
}

// a test sound of VOICE_FRAMES frames: 16-bit mono, 16-bit stereo or 8-bit mono, a sweep over the sample range
static void voice_load (int stereo, int width)
{
	sfxcache_t	*sc = (sfxcache_t *)cache_mem;
	int			i, n = VOICE_FRAMES * (stereo ? 2 : 1);

	memset (cache_mem, 0, sizeof(cache_mem));
	sc->length = VOICE_FRAMES;
	sc->loopstart = -1;
	sc->width = width;
	sc->stereo = stereo;
	for (i = 0 ; i < n ; i++)
	{
		if (width == 1)
			((signed char *)sc->data)[i] = (signed char)(i * 37 - 128);
		else
			((short *)sc->data)[i] = (short)(i * 1361 - 32768 + (i & 1) * 7919);
	}
	memset (&sfx, 0, sizeof(sfx));
	sfx.cache = sc;
	sfx.kp_scale = 1;
}

#define VOICE_THIRD		(VOICE_FRAMES / 3)

// plays the test sound on channel 0 of entity entnum at volumes 200 / 90 in three blocks of VOICE_THIRD samples, the
// voice set up by setup (NULL: neutral) for the first block only; returns through out each block's paint buffer
static void voice_paint (int entnum, void (*setup) (channel_t *ch), portable_samplepair_t out[3][VOICE_THIRD])
{
	channel_t	*ch = &channels[0];
	int			b;

	mix_open (2);
	S_InitScaletable ();
	mix_channel (ch, entnum);
	ch->leftvol = 200;
	ch->rightvol = 90;
	if (setup)
		setup (ch);
	for (b = 0 ; b < 3 ; b++)
	{
		S_PaintChannels ((b + 1) * VOICE_THIRD);
		memcpy (out[b], paintbuffer, VOICE_THIRD * sizeof(out[b][0]));
		memset (&ch->voice.targets, 0, sizeof(ch->voice.targets));	// from the second block on, no target
	}
}

static void voice_dry_share (channel_t *ch)
{
	ch->voice.targets.dry = 255;
}

// the reference for voice_paint's block b: the 1999 paints of the samples it holds
static void voice_reference (int entnum, int b, portable_samplepair_t *out)
{
	channel_t	ch;

	memset (out, 0, VOICE_THIRD * sizeof(out[0]));
	memset (&ch, 0, sizeof(ch));
	ch.leftvol = 200;
	ch.rightvol = 90;
	ch.entnum = entnum;
	ch.dist_mult = 1;
	ch.pos = b * VOICE_THIRD;
	ref_paint (&ch, sfx.cache, VOICE_THIRD, out);
}

// the listener's own mono 16-bit sound with the echoes of s_reverb_test, a target given or not (cutoff); returns through
// out what the first block paints
static void voice_echo (float cutoff, portable_samplepair_t *out)
{
	mix_open (2);
	S_InitScaletable ();
	reverb_test.value = 1;
	reverb_count.value = 3;
	reverb_delay.value = 10;
	reverb_volscale.value = 0.5f;
	mix_channel (&channels[0], PLAYER);
	channels[0].voice.targets.cutoff = cutoff;
	S_PaintChannels (VOICE_THIRD);
	memcpy (out, paintbuffer, VOICE_THIRD * sizeof(out[0]));
}

// a neutral voice (a record of zeros) paints the 1999 integers on all three formats; a voice the echoes of
// s_reverb_test take paints them too, whatever its targets
static void test_voice_neutral (void)
{
	static const int	formats[4][3] = { { 0, 2, OTHER }, { 1, 2, PLAYER }, { 1, 2, OTHER }, { 0, 1, OTHER } };
	portable_samplepair_t	got[3][VOICE_THIRD], want[VOICE_THIRD], echo[VOICE_THIRD];
	int		f, b;

	for (f = 0 ; f < 4 ; f++)
	{
		voice_load (formats[f][0], formats[f][1]);
		voice_paint (formats[f][2], NULL, got);
		for (b = 0 ; b < 3 ; b++)
		{
			voice_reference (formats[f][2], b, want);
			TEST_CHECK_ (!memcmp (got[b], want, sizeof(want)), "format %i block %i paints the 1999 integers", f, b);
		}
	}
	voice_load (0, 2);
	voice_echo (0, want);
	voice_echo (500, echo);
	TEST_CHECK (!memcmp (echo, want, sizeof(want)));
}

/*
a stock voice that leaves the neutral paints for a block (a dry share) keeps its level and its place in the sound:
every block is what the 1999 paints give, the last one painted by them again
*/
static void test_voice_hand_over (void)
{
	static const int	formats[3][2] = { { 0, OTHER }, { 1, PLAYER }, { 1, OTHER } };
	portable_samplepair_t	got[3][VOICE_THIRD], want[VOICE_THIRD];
	int		f, b;

	for (f = 0 ; f < 3 ; f++)
	{
		voice_load (formats[f][0], 2);
		voice_paint (formats[f][1], voice_dry_share, got);
		for (b = 0 ; b < 3 ; b++)
		{
			voice_reference (formats[f][1], b, want);
			TEST_CHECK_ (!memcmp (got[b], want, sizeof(want)), "format %i: block %i", f, b);
		}
		TEST_CHECK_ (channels[0].voice.gq == 65536 && !channels[0].voice.pitched, "format %i: back on the 1999 paints", f);
	}
}

// the loudest left value of the TAIL samples after a one-sample game sound with the room reverb on, its voice's dry
// share dry; *first is that sample's own value
static int dry_tail (int dry, int *first)
{
	int		i, peak = 0;

	mix_open (1);
	reverb_room ();
	mix_load (0, &full[1], 1);
	mix_channel (&channels[0], OTHER);
	channels[0].voice.targets.dry = dry;
	S_PaintChannels (1);
	*first = paintbuffer[0].left;
	S_PaintChannels (1 + TAIL);
	for (i = 0 ; i < TAIL ; i++)
		if (abs (paintbuffer[i].left) > peak)
			peak = abs (paintbuffer[i].left);
	return peak;
}

// a dry share leaves the paint buffer as it is without one, and the room reverb hears that much less of the voice: a
// fully dry voice has no echo
static void test_voice_dry (void)
{
	int		first, first_dry;

	TEST_CHECK (dry_tail (0, &first) > 0);
	TEST_CHECK (dry_tail (255, &first_dry) == 0);
	TEST_CHECK (first_dry == first);
	TEST_CHECK (dry_tail (128, &first_dry) > 0);
}

// a voice with a low-pass filter paints other integers than without, and none past twice the 16-bit range times the
// volume (the open filter's own peak is about twice its input)
static void test_voice_filtered (void)
{
	portable_samplepair_t	open[VOICE_FRAMES], cut[VOICE_FRAMES];
	int		i, k, differ = 0, inrange = 1;

	for (k = 0 ; k < 2 ; k++)
	{
		voice_load (0, 2);
		mix_open (1);
		mix_channel (&channels[0], OTHER);
		channels[0].voice.targets.dry = 1;		// the general paint either way
		channels[0].voice.targets.cutoff = k ? 500.0f : 0;
		S_PaintChannels (VOICE_FRAMES);
		memcpy (k ? cut : open, paintbuffer, sizeof(open));
	}
	for (i = 0 ; i < VOICE_FRAMES ; i++)
	{
		differ |= cut[i].left != open[i].left;
		inrange &= abs (cut[i].left) <= 2 * 32768 * 255;
	}
	TEST_CHECK (differ);
	TEST_CHECK (inrange);
}

/*
a second, plain paint of a pitched voice (a 4-point read at a 32.32 position, a gain ramp and a release), as the
reference S_PaintVoice must match to the integer for a pitched set voice
*/
typedef struct
{
	int					gq, gq_target, gramp, rel_len, rel_left;
	unsigned long long	fpos, step;
	int					pos;
} refvoice_t;

static int ref_sample_at (const sfxcache_t *sc, int stride, int c, long long i)
{
	if (sc->width == 1)
		return ((const signed char *)sc->data)[i * stride + c] * 256;
	return ((const short *)sc->data)[i * stride + c];
}

static float ref_interp (const sfxcache_t *sc, int stride, int c, long long i, float t)
{
	int		len = sc->length;
	float	xm1 = (i - 1 >= 0 && i - 1 < len) ? ref_sample_at (sc, stride, c, i - 1) : 0;
	float	x0 = (i >= 0 && i < len) ? ref_sample_at (sc, stride, c, i) : 0;
	float	x1 = (i + 1 < len) ? ref_sample_at (sc, stride, c, i + 1) : 0;
	float	x2 = (i + 2 < len) ? ref_sample_at (sc, stride, c, i + 2) : 0;

	return x0 + 0.5f * t * (x1 - xm1 + t * (2.0f * xm1 - 5.0f * x0 + 4.0f * x1 - x2 + t * (3.0f * (x0 - x1) + x2 - xm1)));
}

static int ref_round (float f)
{
	return (int)floor (f + 0.5f);
}

static void ref_paint_general (refvoice_t *v, const channel_t *ch, const sfxcache_t *sc, int count, portable_samplepair_t *samp)
{
	int			i, lv = ch->leftvol*snd_vol, rv = ch->rightvol*snd_vol, l, r;
	int			own = ch->entnum == PLAYER || (!ch->autosound && ch->dist_mult == 0);
	long long	g;

	for (i = 0; i < count; i++, samp++)
	{
		long long	k = (long long)(v->fpos >> 32);
		float		t = (float)(v->fpos & 0xFFFFFFFFu) * (1.0f / 4294967296.0f);

		if (v->gramp)
		{
			v->gq += (v->gq_target - v->gq) / v->gramp;
			v->gramp--;
		}
		g = v->gq;
		if (v->rel_len)
		{
			if (v->rel_left <= 0)
				break;
			g = g * v->rel_left / v->rel_len;
			v->rel_left--;
		}
		if (sc->stereo)
		{
			l = ref_round (ref_interp (sc, 2, 0, k, t));
			r = ref_round (ref_interp (sc, 2, 1, k, t));
			if (!own)
				l = r = (l + r) >> 1;
		}
		else
			l = r = ref_round (ref_interp (sc, 1, 0, k, t));
		v->fpos += v->step;
		samp->left += (int)(((long long)l * lv * g) >> 24);
		samp->right += (int)(((long long)r * rv * g) >> 24);
	}
}

// a pitched set voice (a gain ramp, then a release) paints the reference paint's integers, on all three formats
static void test_voice_set_pitched (void)
{
	static const int	formats[3][3] = { { 0, 2, OTHER }, { 1, 2, PLAYER }, { 0, 1, OTHER } };
	static const float	pitch = 1.37f;
	portable_samplepair_t	want[VOICE_FRAMES];
	channel_t	*ch = &channels[0];
	refvoice_t	ref;
	int			f, count;

	for (f = 0 ; f < 3 ; f++)
	{
		voice_load (formats[f][0], formats[f][1]);
		mix_open (2);
		snd_vol = 512;
		mix_channel (ch, formats[f][2]);
		ch->dist_mult = 0.5f;
		memset (&ref, 0, sizeof(ref));
		ref.gq = ch->voice.gq = 30000;
		ref.gq_target = ch->voice.gq_target = 50000;
		ref.gramp = ch->voice.gramp = 20;
		ref.step = (unsigned long long)((double)pitch * 4294967296.0 + 0.5);
		ch->voice.pitch = pitch;
		ch->voice.pitched = 1;
		ch->voice.step = ch->voice.step_target = SndDsp_Step (pitch);
		count = (int)((((unsigned long long)VOICE_FRAMES << 32) + ref.step - 1) / ref.step);
		memset (want, 0, sizeof(want));
		ref_paint_general (&ref, ch, sfx.cache, 30, want);
		ref.rel_len = ref.rel_left = 12;
		ref_paint_general (&ref, ch, sfx.cache, count - 30, want + 30);
		S_PaintVoice (ch, sfx.cache, 30, 0, -1);
		ch->voice.rel_len = ch->voice.rel_left = 12;
		S_PaintVoice (ch, sfx.cache, count - 30, 30, -1);
		TEST_CHECK_ (!memcmp (paintbuffer, want, count * sizeof(want[0])), "format %i paints the reference's integers", f);
	}
}

// a sound of VOICE_FRAMES frames that repeats 20000, 0, -20000, 0: a tone at a quarter of the mixer's rate
static void voice_load_tone (void)
{
	short	tone[VOICE_FRAMES];
	int		i;

	for (i = 0 ; i < VOICE_FRAMES ; i++)
		tone[i] = (short)((i & 1) ? 0 : (i & 2) ? -20000 : 20000);
	mix_load (0, tone, VOICE_FRAMES);
}

// a new voice with a start's low-pass (S_VoiceStart) is filtered from its first sample: its first samples are far below
// those of the same voice without the low-pass, which a ramp from the open filter would let through nearly whole
static void test_voice_start_at_targets (void)
{
	int		k, i, most[2] = {0, 0};

	for (k = 0 ; k < 2 ; k++)
	{
		voice_load_tone ();
		mix_open (1);
		mix_channel (&channels[0], OTHER);
		channels[0].voice.targets.dry = 1;		// the general paint either way
		channels[0].voice.targets.cutoff = k ? 500.0f : 0;
		S_VoiceStart (&channels[0], sfx.cache, 0);
		TEST_CHECK (channels[0].voice.filter.ramp_left == 0 && channels[0].voice.step == channels[0].voice.step_target);
		TEST_CHECK (channels[0].voice.filter.coef == channels[0].voice.filter.coef_target);
		S_PaintChannels (VOICE_FRAMES);
		for (i = 0 ; i < 8 ; i++)
			if (abs (paintbuffer[i].left) > most[k])
				most[k] = abs (paintbuffer[i].left);
	}
	TEST_CHECK_ (most[1] * 4 < most[0], "the first samples reach %d filtered, %d open", most[1], most[0]);
}

// a looped voice at a pitch other than 1 (Doppler's) keeps its fractional phase and overshoot across wraps: painting
// across several wraps matches reading the looped waveform directly at pitch > 1 and pitch < 1
static void test_voice_loop_wrap (void)
{
	static const float	pitches[2] = {1.25f, 0.5f};
	short				wave[32];
	int					k, i, bad = 0;

	for (i = 0 ; i < 32 ; i++)
		wave[i] = (short)(1000 + (int)(600.0 * sin (2.0 * M_PI * i / 32.0)));
	for (k = 0 ; k < 2 ; k++)
	{
		uint64_t	step = SndDsp_Step (pitches[k]);
		uint64_t	pos = 0, period = (uint64_t)32 << 32;

		mix_open (1);
		mix_load (0, wave, 32);
		sfx.cache->loopstart = 0;
		mix_channel (&channels[0], OTHER);
		channels[0].autosound = channels[0].kept_loop = true;
		channels[0].voice.targets.pitch = pitches[k];
		S_VoiceStart (&channels[0], sfx.cache, 0);
		S_PaintChannels (VOICE_FRAMES);
		for (i = 0 ; i < VOICE_FRAMES ; i++)
		{
			int		sample = SndDsp_ReadMono (wave, 2, 32, 0, pos);
			int		want = (int)(((long long)sample * (255 * 256) * 65536) >> 24);

			if (paintbuffer[i].left != want && bad++ < 5)
				TEST_MSG ("pitch %g sample %d: %d, want %d", pitches[k], i, paintbuffer[i].left, want);
			pos = (pos + step) % period;
		}
		TEST_CHECK (channels[0].sfx == &sfx);
	}
	TEST_CHECK (bad == 0);
}

// a very low pitch never overflows ch->end negative, and a non-pitch voice entering S_PaintVoice starts no pitch ramp
static void test_voice_low_pitch_and_settle (void)
{
	short	flat[64];
	int		i;

	for (i = 0 ; i < 64 ; i++)
		flat[i] = 1000;
	mix_open (1);
	mix_load (0, flat, 64);
	sfx.cache->length = 64000;
	mix_channel (&channels[0], OTHER);
	channels[0].voice.targets.pitch = 1.0f / 64000.0f;
	S_VoiceStart (&channels[0], sfx.cache, 1000);
	TEST_CHECK (channels[0].end == INT_MAX);

	mix_open (1);
	mix_load (0, flat, 32);
	sfx.cache->loopstart = 0;
	mix_channel (&channels[0], OTHER);
	channels[0].voice.targets.dry = 128;
	S_PaintChannels (48);
	TEST_CHECK (channels[0].voice.step_ramp == 0);
	channels[0].voice.targets.dry = 0;
	S_PaintChannels (64);
	TEST_CHECK (SndDsp_Neutral (&channels[0].voice));
}

// a stock voice at twice the pitch ends after half its sound, and at half the pitch after twice it: ch->end is the
// sample it stops on, and nothing is painted from there
static void test_voice_pitch_ends (void)
{
	static const float	pitches[2] = {2.0f, 0.5f};
	static const int	ends[2] = {VOICE_FRAMES / 2, VOICE_FRAMES * 2};
	int					k, i, silent;

	for (k = 0 ; k < 2 ; k++)
	{
		voice_load (0, 2);
		mix_open (1);
		mix_channel (&channels[0], OTHER);
		channels[0].voice.targets.pitch = pitches[k];
		S_VoiceStart (&channels[0], sfx.cache, 0);
		TEST_CHECK_ (channels[0].end == ends[k], "pitch %g: end %d", pitches[k], channels[0].end);
		S_PaintChannels (ends[k] + 8);
		TEST_CHECK_ (!channels[0].sfx, "pitch %g: stopped", pitches[k]);
		for (i = ends[k], silent = 1 ; i < ends[k] + 8 ; i++)
			silent &= !paintbuffer[i].left && !paintbuffer[i].right;
		TEST_CHECK_ (silent, "pitch %g: nothing past its end", pitches[k]);
	}
}

// a stock voice's release (a displaced kept loop's): 12 samples falling to 0, then nothing, with both volumes 0 and the
// channel left for S_AddLoopSounds to free
static void test_voice_release (void)
{
	short	flat[32];
	int		i, falling = 1, silent = 1;

	for (i = 0 ; i < 32 ; i++)
		flat[i] = 1000;
	mix_open (1);
	mix_load (0, flat, 32);
	mix_channel (&channels[0], OTHER);
	channels[0].voice.rel_len = channels[0].voice.rel_left = 12;
	S_PaintChannels (24);
	for (i = 0 ; i < 11 ; i++)
		falling &= paintbuffer[i].left > paintbuffer[i + 1].left;
	for (i = 12 ; i < 24 ; i++)
		silent &= !paintbuffer[i].left;
	TEST_CHECK (falling && paintbuffer[11].left > 0);
	TEST_CHECK (silent);
	TEST_CHECK (channels[0].sfx == &sfx && !channels[0].leftvol && !channels[0].rightvol);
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
	{ "voice_neutral", test_voice_neutral },
	{ "voice_hand_over", test_voice_hand_over },
	{ "voice_dry", test_voice_dry },
	{ "voice_filtered", test_voice_filtered },
	{ "voice_set_pitched", test_voice_set_pitched },
	{ "voice_start_at_targets", test_voice_start_at_targets },
	{ "voice_loop_wrap", test_voice_loop_wrap },
	{ "voice_low_pitch_and_settle", test_voice_low_pitch_and_settle },
	{ "voice_pitch_ends", test_voice_pitch_ends },
	{ "voice_release", test_voice_release },
	{ NULL, NULL }
};
