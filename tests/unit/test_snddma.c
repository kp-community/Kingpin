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
// unit tests of the stock channels (client/snd_dma.c): their allocation (S_PickChannel), how many sounds play at once
// and which one a new sound cuts when every channel is taken; where a voice starts in its sound and what its start
// adds to it (S_IssuePlaysound); and the kept entity loop sounds (S_AddLoopSounds): which entities keep one, the
// channels from frame to frame, and one sound's volume kept and merged together
#include <math.h>
#include "acutest.h"
#include "../../client/client.h"
#include "../../client/snd_loc.h"
#include "fakes.h"

#define FIRST_ENTITY	2			// the first entity that makes a sound; entity 1 is the listener's own
#define SOUNDS			64			// how many sounds must play at once: one for each stock channel

// stand-ins for what snd_dma.c takes from the client and the other sound files
client_state_t	cl;
client_static_t	cls;
centity_t		cl_entities[MAX_EDICTS];
entity_state_t	cl_parse_entities[MAX_PARSE_ENTITIES];
cvar_t			*cl_paused;
cvar_t			*cl_physical_memory;
static cvar_t	paused, skip_silence, doppler, spatial_eq;
cvar_t			*s_doppler = &doppler;
cvar_t			*s_spatial_eq = &spatial_eq;

void S_AddLoopSounds (void);		// snd_dma.c's, called by S_Update
extern int			sound_started;		// snd_dma.c's
extern cvar_t		*s_capture;			// snd_dma.c's
extern playsound_t	s_freeplays;		// snd_dma.c's free playsounds
extern vec3_t		listener_origin;	// snd_dma.c's: where the listener is

qboolean CL_AnimMuted (const char *sound) { return false; }
void CL_CopyString (char *dst, const char *src, int size) { }
qboolean CL_DemoGoingBack (void) { return false; }
static vec3_t	entity_origins[MAX_EDICTS];		// where each entity's sounds play
void CL_GetEntitySoundOrigin (int ent, vec3_t org) { VectorCopy (entity_origins[ent], org); }
void Cmd_AddCommand (char *cmd_name, xcommand_t function) { }
void Cmd_RemoveCommand (char *cmd_name) { }
int Cmd_Argc (void) { return 0; }
char *Cmd_Argv (int arg) { return ""; }
void Com_DPrintfArea (int area, char *fmt, ...) { }
cvar_t *Cvar_ForceSet (char *var_name, char *value) { return NULL; }
char *FS_Gamedir (void) { return "."; }
int FS_LoadFile (char *path, void **buffer) { return -1; }
qboolean FS_NameInGame (const char *name) { return false; }
FILE *FS_fopen (const char *path, const char *mode) { return NULL; }
qboolean SNDDMA_Init (void) { return false; }
int SNDDMA_GetDMAPos (void) { return 0; }
void SNDDMA_Shutdown (void) { }
void SNDDMA_BeginPainting (void) { }
void SNDDMA_Submit (void) { }
void S_AsyncFatal (const char *msg) { }
void S_AsyncFlush (void) { }
qboolean S_AsyncIsLoader (void) { return false; }
qboolean S_AsyncQueue (const snd_start_t *start) { return false; }
void S_AsyncShutdown (void) { }
void S_AsyncUpdate (void) { }
void S_EventClockSample (void) { }
void S_InitScaletable (void) { }
sfxcache_t *S_LoadSound (sfx_t *s) { return s->cache; }
void S_MusicFill (int endtime) { }
void S_PaintChannels (int endtime) { }
void S_ReverbStop (void) { }
struct sfx_s *S_ScaleSfx (struct sfx_s *sfx, float scale) { return sfx; }
void S_SetInit (void) { }
void S_SetLoopNote (sfx_t *sfx) { }
void S_SetRegistration (void) { }
void S_SetStockStart (int entnum, int entchannel) { }
void S_SetStopAll (void) { }
void S_SetTrigger (const snd_start_t *start) { }
void S_SetUpdate (const snd_listener_t *listener) { }
void S_SpatialInit (void) { }
static int		spatial_targets_calls;
void S_SpatialTargets (channel_t *ch, const snd_listener_t *listener) { spatial_targets_calls++; }
void S_VoiceStart (channel_t *ch, const sfxcache_t *sc, int start) { }
static int		z_frees;		// how many blocks have been freed
void Z_Free (void *ptr) { z_frees++; }
void (*snd_fatal) (const char *msg);

static sfx_t	sfx;

// empties every channel and sets the painted time to 0
static void channels_reset (void)
{
	memset (channels, 0, sizeof(channels));
	memset (&sfx, 0, sizeof(sfx));
	sfx.kp_scale = 1;		// not a pitch copy, which S_PickChannel would free with its channel
	paintedtime = 0;
}

// starts a sound of entity entnum on its channel 1 that plays until sample end, filling the channel as S_IssuePlaysound
// does; returns the channel
static channel_t *sound_start (int entnum, int end)
{
	channel_t	*ch = S_PickChannel (entnum, 1);

	if (ch)
	{
		ch->sfx = &sfx;
		ch->entnum = entnum;
		ch->entchannel = 1;
		ch->end = end;
	}
	return ch;
}

// sounds from different entities, started together, each get a channel of their own: none cuts another
static void test_sounds_at_once (void)
{
	channel_t	*ch[SOUNDS];
	int			i;

	channels_reset ();
	for (i = 0 ; i < SOUNDS ; i++)
		ch[i] = sound_start (FIRST_ENTITY + i, 1000 + i);
	for (i = 0 ; i < SOUNDS ; i++)
		TEST_CHECK_ (ch[i] && ch[i]->entnum == FIRST_ENTITY + i, "sound %i still plays", i + 1);
}

// with every channel taken, one more sound cuts the one nearest its end (here a channel in the middle, not the first)
static void test_full_cuts_nearest_end (void)
{
	channel_t	*nearest = NULL;
	int			i;

	channels_reset ();
	for (i = 0 ; i < SOUNDS ; i++)
	{
		if (i == SOUNDS / 2)
			nearest = sound_start (FIRST_ENTITY + i, 1000);
		else
			sound_start (FIRST_ENTITY + i, 2000 + i);
	}
	TEST_ASSERT (nearest != NULL);
	TEST_CHECK (sound_start (FIRST_ENTITY + SOUNDS, 3000) == nearest);
	TEST_CHECK (nearest->entnum == FIRST_ENTITY + SOUNDS);
}

#define START_RATE		22050		// the mixer's rate in the start tests
#define START_FRAMES	4410		// the test sound: 200 ms
#define START_ONSET		50			// its first real audio, milliseconds

static int		start_cache[1 + START_FRAMES / 2 + 16];	// an sfxcache_t and its 16-bit samples

// a fresh mixer and the test sound (no loop, its onset START_ONSET), with s_skip_silence at skip
static void start_reset (float skip)
{
	sfxcache_t	*sc = (sfxcache_t *)start_cache;

	channels_reset ();
	memset (start_cache, 0, sizeof(start_cache));
	sc->length = START_FRAMES;
	sc->loopstart = -1;
	sc->width = 2;
	sc->onset_ms = START_ONSET;
	sfx.cache = sc;
	strcpy (sfx.name, "test.wav");
	dma.speed = START_RATE;
	skip_silence.value = skip;
	s_skip_silence = &skip_silence;
	s_show = &paused;		// any cvar at 0
	s_freeplays.next = s_freeplays.prev = &s_freeplays;
	cls.state = ca_disconnected;		// every voice at full volume
}

// issues a start of the test sound with what it added; returns the channel it took (NULL: none)
static channel_t *start_issue (int start_ms, int flags, int lowpass_hz, int dry)
{
	playsound_t	ps;
	int			i;

	memset (&ps, 0, sizeof(ps));
	ps.prev = ps.next = &ps;
	ps.sfx = &sfx;
	ps.entnum = FIRST_ENTITY;
	ps.entchannel = 1;
	ps.volume = 255;
	ps.start_ms = start_ms;
	ps.flags = flags;
	ps.lowpass_hz = lowpass_hz;
	ps.dry = dry;
	S_IssuePlaysound (&ps);
	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].sfx)
			return &channels[i];
	return NULL;
}

// the sample a start of ms lands on in the test sound, as the core says
static int start_pos (int ms)
{
	return SndDsp_StartPos (START_FRAMES, -1, START_FRAMES, START_RATE, ms);
}

/*
a voice starts at the start's start_ms when it gives one (the flag and the setting do nothing then); else at the
sound's first real audio when the start's flag or s_skip_silence asks; else at its first sample. A start past the end
of a sound without a loop makes no voice and frees the private pitch copy it would have played
*/
static void test_start_choice (void)
{
	channel_t	*ch;

	start_reset (0);
	ch = start_issue (100, SND_START_SKIP_SILENCE, 0, 0);
	TEST_ASSERT (ch != NULL);
	TEST_CHECK (ch->pos == start_pos (100) && ch->end == START_FRAMES - ch->pos);
	start_reset (0);
	TEST_CHECK (start_issue (0, SND_START_SKIP_SILENCE, 0, 0)->pos == start_pos (START_ONSET));
	start_reset (1);
	TEST_CHECK (start_issue (0, 0, 0, 0)->pos == start_pos (START_ONSET));
	start_reset (NAN);
	TEST_CHECK (start_issue (0, 0, 0, 0)->pos == 0);
	start_reset (0);
	TEST_CHECK (start_issue (0, 0, 0, 0)->pos == 0);
	start_reset (0);
	TEST_CHECK (start_pos (1000) < 0 && start_issue (1000, 0, 0, 0) == NULL);
	start_reset (0);
	sfx.kp_scale = 0.5f;		// a pitch copy: its sound and its cache are freed
	z_frees = 0;
	TEST_CHECK (start_issue (1000, 0, 0, 0) == NULL && z_frees == 2);
}

// a start's low-pass and dry share are the voice's targets before its first sample is painted
static void test_start_additions (void)
{
	channel_t	*ch;

	start_reset (0);
	ch = start_issue (0, SND_START_UNOCCLUDED, 800, 200);
	TEST_ASSERT (ch != NULL);
	TEST_CHECK (ch->voice.targets.cutoff == 800 && ch->voice.targets.dry == 200);
	TEST_CHECK (ch->voice.start_lowpass_hz == 800 && ch->voice.start_dry == 200 && ch->voice.start_flags == SND_START_UNOCCLUDED);
	TEST_CHECK (!SndDsp_Neutral (&ch->voice));
}

// a kept loop channel of entity FIRST_ENTITY, and a channel of another sound beside it
static void kept_setup (void)
{
	channels_reset ();
	memset (&cl, 0, sizeof(cl));
	cl_paused = &paused;
	paused.value = 0;
	doppler.value = 1;
	spatial_eq.value = 0;
	cls.state = ca_active;
	cl.sound_prepped = true;
	channels[3].sfx = &sfx;
	channels[3].entnum = FIRST_ENTITY;
	channels[3].autosound = channels[3].kept_loop = true;
	channels[3].leftvol = channels[3].rightvol = 100;
	channels[5].sfx = &sfx;
	channels[5].entnum = FIRST_ENTITY + 1;
	channels[5].entchannel = 1;
	channels[5].leftvol = channels[5].rightvol = 100;
}

// a kept loop stops when the game pauses, when the client leaves the level and when both settings are 0; other
// channels play on
static void test_kept_loop_freed (void)
{
	kept_setup ();
	paused.value = 1;
	S_AddLoopSounds ();
	TEST_CHECK (!channels[3].sfx && !channels[3].kept_loop);
	TEST_CHECK (channels[5].sfx == &sfx);

	kept_setup ();
	cls.state = ca_disconnected;
	S_AddLoopSounds ();
	TEST_CHECK (!channels[3].sfx);

	kept_setup ();
	doppler.value = 0;
	S_AddLoopSounds ();
	TEST_CHECK (!channels[3].sfx);
	TEST_CHECK (channels[5].sfx == &sfx);

	kept_setup ();
	S_AddLoopSounds ();			// its entity is not in the snapshot (it has none)
	TEST_CHECK (!channels[3].sfx);
}

#define LOOP_ENTITIES	10			// the loop sound tests' entities, FIRST_ENTITY on, each nearer than the next

static sfx_t	loop_sfx, other_sfx;
static sfx_t	*loop_table[3];			// the level's sound table: 1 is loop_sfx, 2 other_sfx
static int		loop_cache[1 + 16];		// an sfxcache_t and a few silent samples, shared by both loop sounds

// a level of count entities that play loop sound 1, the first nearest, all within full range of the listener at the
// origin; a mono device, so each side gets the whole volume
static void loop_level (int count)
{
	int		i;

	kept_setup ();
	memset (channels, 0, sizeof(channels));
	memset (cl_entities, 0, sizeof(cl_entities));
	memset (entity_origins, 0, sizeof(entity_origins));
	memset (loop_cache, 0, sizeof(loop_cache));
	((sfxcache_t *)loop_cache)->length = 16;
	((sfxcache_t *)loop_cache)->width = 2;
	memset (&loop_sfx, 0, sizeof(loop_sfx));
	loop_sfx.cache = (sfxcache_t *)loop_cache;
	loop_sfx.kp_scale = 1;
	other_sfx = loop_sfx;
	loop_table[1] = &loop_sfx;
	loop_table[2] = &other_sfx;
	cl.sound_precache = loop_table;
	cl.num_sounds = 3;
	cl.frame.num_entities = count;
	cl.frame.parse_entities = 0;
	dma.channels = 1;
	dma.speed = START_RATE;
	VectorClear (listener_origin);
	for (i = 0 ; i < count ; i++)
	{
		cl_parse_entities[i].number = FIRST_ENTITY + i;
		cl_parse_entities[i].sound = 1;
		entity_origins[FIRST_ENTITY + i][0] = 100 + 30 * i;
	}
}

// one frame of the loop sounds as S_Update runs it: the last frame's merged channels go, the kept ones are spatialized
static void loop_frame (void)
{
	int		i;

	for (i = 0 ; i < MAX_CHANNELS ; i++)
	{
		if (channels[i].autosound && !channels[i].kept_loop)
			memset (&channels[i], 0, sizeof(channels[i]));
		else if (channels[i].sfx)
			S_Spatialize (&channels[i]);
	}
	S_AddLoopSounds ();
}

// the kept channel of entity entnum playing sfx, not fading out; NULL when there is none
static channel_t *kept_of (int entnum, const sfx_t *sfx)
{
	int		i;

	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].kept_loop && !channels[i].voice.rel_len && channels[i].entnum == entnum && channels[i].sfx == sfx)
			return &channels[i];
	return NULL;
}

// how many channels play loop sounds: kept ones not fading out, and merged ones
static void loop_counts (int *kept, int *merged)
{
	int		i;

	*kept = *merged = 0;
	for (i = 0 ; i < MAX_CHANNELS ; i++)
	{
		*kept += channels[i].kept_loop && !channels[i].voice.rel_len;
		*merged += channels[i].autosound && !channels[i].kept_loop;
	}
}

// the volume a side of every channel playing sfx, summed
static int loop_total (const sfx_t *sfx, qboolean right)
{
	int		i, total = 0;

	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].sfx == sfx)
			total += right ? channels[i].rightvol : channels[i].leftvol;
	return total;
}

// the nearest SND_KEPT_LOOPS entities keep their loop sound on a channel of their own and the rest merge; the next
// frame finds the same channels; an entity that comes nearer displaces the farthest kept one, which fades out; an
// entity whose sound changes has its channel freed and a new one started
static void test_kept_loops (void)
{
	channel_t	*first[SND_KEPT_LOOPS];
	int			i, kept, merged, same = 1;

	loop_level (LOOP_ENTITIES);
	spatial_eq.value = 1;
	doppler.value = 0;
	loop_frame ();
	loop_counts (&kept, &merged);
	TEST_CHECK_ (kept == SND_KEPT_LOOPS && merged == 1, "%d kept, %d merged", kept, merged);
	for (i = 0 ; i < SND_KEPT_LOOPS ; i++)
	{
		first[i] = kept_of (FIRST_ENTITY + i, &loop_sfx);
		TEST_CHECK_ (first[i] != NULL, "entity %d kept", FIRST_ENTITY + i);
	}
	TEST_CHECK (!kept_of (FIRST_ENTITY + SND_KEPT_LOOPS, &loop_sfx));

	loop_frame ();
	loop_counts (&kept, &merged);
	for (i = 0 ; i < SND_KEPT_LOOPS ; i++)
		same &= kept_of (FIRST_ENTITY + i, &loop_sfx) == first[i];
	TEST_CHECK (kept == SND_KEPT_LOOPS && merged == 1 && same);

	entity_origins[FIRST_ENTITY + LOOP_ENTITIES - 1][0] = 50;		// the farthest comes nearest
	loop_frame ();
	TEST_CHECK (kept_of (FIRST_ENTITY + LOOP_ENTITIES - 1, &loop_sfx) != NULL);
	TEST_CHECK (!kept_of (FIRST_ENTITY + SND_KEPT_LOOPS - 1, &loop_sfx));
	TEST_CHECK (first[SND_KEPT_LOOPS - 1]->kept_loop && first[SND_KEPT_LOOPS - 1]->voice.rel_len > 0);

	cl_parse_entities[0].sound = 2;		// the nearest entity plays another sound
	loop_frame ();
	TEST_CHECK (!kept_of (FIRST_ENTITY, &loop_sfx) && kept_of (FIRST_ENTITY, &other_sfx) != NULL);
}

// with s_doppler alone, an entity that does not move keeps its loop sound merged
static void test_kept_loops_doppler_still (void)
{
	int		kept, merged;

	loop_level (3);
	spatial_eq.value = 0;
	doppler.value = 1;
	loop_frame ();
	loop_counts (&kept, &merged);
	TEST_CHECK_ (kept == 0 && merged == 1, "%d kept, %d merged", kept, merged);
}

// entities that play one loop sound are no louder together kept than merged: three at full volume give 255 a side in
// all, with both settings 0 (merged) and with s_spatial_eq 1 (kept); with ten, the kept and the merged channels share it
static void test_kept_loops_volume (void)
{
	int		eq, left, right;

	for (eq = 0 ; eq < 2 ; eq++)
	{
		loop_level (3);
		entity_origins[FIRST_ENTITY + 1][0] = entity_origins[FIRST_ENTITY + 2][0] = 0;
		entity_origins[FIRST_ENTITY][0] = 0;
		spatial_eq.value = (float)eq;
		doppler.value = 0;
		loop_frame ();
		left = loop_total (&loop_sfx, false);
		right = loop_total (&loop_sfx, true);
		TEST_CHECK_ (left == 255 && right == 255, "s_spatial_eq %d: %d %d", eq, left, right);
	}
	loop_level (LOOP_ENTITIES);
	spatial_eq.value = 1;
	loop_frame ();
	left = loop_total (&loop_sfx, false);
	TEST_CHECK_ (left <= 255 && left > 255 - LOOP_ENTITIES, "ten entities: %d", left);
}

static void teardown_setup (void)
{
	static cvar_t	vol = {"s_volume", "1", NULL, 0, false, 1.0f, NULL};
	static cvar_t	show = {"s_show", "0", NULL, 0, false, 0.0f, NULL};
	static cvar_t	capture = {"s_capture", "", NULL, 0, false, 0.0f, NULL};

	channels_reset ();
	cl.playernum = 0;
	dma.channels = 2;
	sound_started = 1;
	s_volume = &vol;
	s_show = &show;
	s_capture = &capture;
	cl_paused = &paused;
	paused.value = 0;
	cls.state = ca_active;
	cl.sound_prepped = false;
	cls.disable_screen = 0;
	S_StopAllSounds ();
}

// S_FreePitchCopy runs on S_StopAllSounds (active channels and pending playsounds), S_Update silent eviction, and
// S_Shutdown; S_StopAllSounds and S_Shutdown also clear s_listener
static void test_pitch_copy_freed (void)
{
	sfx_t			pitch_chan, pitch_pending, pitch_silent;
	sfxcache_t		cache_chan, cache_pending, cache_silent;
	snd_listener_t	listener;
	playsound_t		*ps;

	teardown_setup ();
	memset (&pitch_chan, 0, sizeof(pitch_chan));
	memset (&pitch_pending, 0, sizeof(pitch_pending));
	memset (&pitch_silent, 0, sizeof(pitch_silent));
	pitch_chan.kp_scale = pitch_pending.kp_scale = pitch_silent.kp_scale = 1.5f;
	pitch_chan.cache = &cache_chan;
	pitch_pending.cache = &cache_pending;
	pitch_silent.cache = &cache_silent;

	channels[0].sfx = &pitch_chan;
	ps = S_AllocPlaysound ();
	TEST_ASSERT (ps != NULL);
	ps->sfx = &pitch_pending;
	ps->next = &s_pendingplays;
	ps->prev = s_pendingplays.prev;
	ps->prev->next = ps;
	s_pendingplays.prev = ps;
	s_listener = &listener;
	z_frees = 0;
	S_StopAllSounds ();
	TEST_CHECK_ (z_frees == 4, "S_StopAllSounds freed %d blocks, want 4", z_frees);
	TEST_CHECK (s_listener == NULL);

	memset (&listener, 0, sizeof(listener));
	channels[0].sfx = &pitch_silent;
	channels[0].entnum = FIRST_ENTITY;
	channels[0].fixed_origin = true;
	VectorSet (channels[0].origin, 10000, 0, 0);
	channels[0].master_vol = 255;
	channels[0].dist_mult = 0.001f;
	z_frees = 0;
	S_Update (&listener);
	TEST_CHECK_ (z_frees == 2, "silent eviction freed %d blocks, want 2", z_frees);
	TEST_CHECK (channels[0].sfx == NULL);

	channels[0].sfx = &pitch_chan;
	s_listener = &listener;
	z_frees = 0;
	S_Shutdown ();
	TEST_CHECK_ (z_frees == 2, "S_Shutdown freed %d blocks, want 2", z_frees);
	TEST_CHECK (s_listener == NULL);
}

// a finished releasing kept loop is cleared in S_Update without being re-spatialized or traced
static void test_dead_kept_loop (void)
{
	snd_listener_t	listener;

	teardown_setup ();
	memset (&listener, 0, sizeof(listener));
	channels[0].sfx = &sfx;
	channels[0].autosound = channels[0].kept_loop = true;
	channels[0].fixed_origin = true;
	VectorSet (channels[0].origin, 10, 0, 0);
	channels[0].master_vol = 255;
	channels[0].dist_mult = 0.003f;
	channels[0].voice.rel_len = 12;
	channels[0].voice.rel_left = 0;
	spatial_targets_calls = 0;
	S_Update (&listener);
	TEST_CHECK (channels[0].sfx == NULL);
	TEST_CHECK_ (spatial_targets_calls == 0, "dead kept loop traced %d times", spatial_targets_calls);
	S_Shutdown ();
}

TEST_LIST = {
	{ "sounds_at_once", test_sounds_at_once },
	{ "full_cuts_nearest_end", test_full_cuts_nearest_end },
	{ "start_choice", test_start_choice },
	{ "start_additions", test_start_additions },
	{ "kept_loop_freed", test_kept_loop_freed },
	{ "kept_loops", test_kept_loops },
	{ "kept_loops_doppler_still", test_kept_loops_doppler_still },
	{ "kept_loops_volume", test_kept_loops_volume },
	{ "pitch_copy_freed", test_pitch_copy_freed },
	{ "dead_kept_loop", test_dead_kept_loop },
	{ NULL, NULL }
};
