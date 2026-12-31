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
// unit tests of each voice's targets (client/snd_spatial.c, S_SpatialTargets): which voices the settings reach, the
// velocities the Doppler shift is given, the occlusion rays' rules, water, and the order the frame's ray budget is spent
// in. The core (snd_dsp.c) and the world's traces are fakes that record what they are asked
#include <math.h>
#include "acutest.h"
#include "../../client/client.h"
#include "../../client/snd_loc.h"
#include "fakes.h"

#define LISTENER		1			// the listener's own entity
#define SOURCE			5			// the entity a test's sound comes from
#define VOICES			30			// voices for the budget tests: more than the budget can trace in a frame
#define RAY_BUDGET		24			// the rays a frame may cast (snd_spatial.c)
#define SNAP_MSEC		25			// the time between two snapshots (a 40 Hz server)
#define NOW_MS			100000		// the client time of the tests

client_state_t	cl;
client_static_t	cls;
centity_t		cl_entities[MAX_EDICTS];
entity_state_t	cl_parse_entities[MAX_PARSE_ENTITIES];
dma_t			dma;

// the fake world: every ray clear, every ray stopped half way, every ray stopped just short of its end, every ray
// starting in solid, or every ray stopped half way but one that ends at a y above 0
enum { RAY_CLEAR, RAY_BLOCKED, RAY_NEAR_END, RAY_IN_SOLID, RAY_LEFT_CLEAR };
static int			ray_mode;
static int			rays_cast;
static int			ray_ignore;			// the entity the last ray left out
static vec3_t		ray_ends[8];		// where the first rays since the reset end
static int			point_contents;		// what every point of the fake world holds
static cl_world_t	fake_world;
static vec3_t		entity_origin[MAX_EDICTS];

// what the fake core was last asked
static int				doppler_calls;
static vec3_t			doppler_source, doppler_listener;
static float			doppler_factor;
static snd_acoustics_t	acoustics_in;

void CL_GetEntitySoundOrigin (int ent, vec3_t org)
{
	VectorCopy (entity_origin[ent], org);
}

trace_t CL_WorldTraceThroughAlpha (const cl_world_t *w, vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end,
	const cl_clip_t *clip)
{
	trace_t	tr;

	memset (&tr, 0, sizeof(tr));
	if (rays_cast < 8)
		VectorCopy (end, ray_ends[rays_cast]);
	rays_cast++;
	ray_ignore = clip->ignore;
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	if (ray_mode == RAY_BLOCKED || (ray_mode == RAY_LEFT_CLEAR && end[1] <= 0))
	{
		tr.fraction = 0.5f;
		VectorAdd (start, end, tr.endpos);
		VectorScale (tr.endpos, 0.5f, tr.endpos);
	}
	else if (ray_mode == RAY_NEAR_END)
	{
		tr.fraction = 0.99f;
		tr.endpos[0] -= 2;
	}
	else if (ray_mode == RAY_IN_SOLID)
		tr.startsolid = true;
	return tr;
}

int CL_WorldPointContents (const cl_world_t *w, vec3_t point)
{
	return point_contents;
}

float SndDsp_DopplerPitch (const float to_listener[3], const float v_listener[3], const float v_source[3], float factor)
{
	doppler_calls++;
	doppler_factor = factor;
	VectorCopy (v_source, doppler_source);
	VectorCopy (v_listener, doppler_listener);
	return 1.5f;
}

void SndDsp_Acoustics (const snd_acoustics_t *in, float *cutoff, float *gain)
{
	acoustics_in = *in;
	*cutoff = (float)in->lowpass_hz;
	*gain = 1 - in->occlusion / 2;
}

static sfx_t		sfx_oneshot, sfx_loop;
static sfxcache_t	cache_oneshot, cache_loop;
static channel_t	voices[VOICES];
static snd_listener_t	listener;

// a frame of the client later
static void frame_next (void)
{
	cls.framecount++;
}

// settings, the listener at the origin in a level, and a queue of traces emptied by a frame outside a level
static void spatial_reset (float doppler, float eq)
{
	channel_t	ch;

	S_SpatialInit ();
	s_doppler->value = doppler;
	s_spatial_eq->value = eq;
	memset (&listener, 0, sizeof(listener));
	memset (&ch, 0, sizeof(ch));
	ch.sfx = &sfx_oneshot;
	frame_next ();
	S_SpatialTargets (&ch, &listener);		// no world: the queue is emptied
	frame_next ();
	listener.world = &fake_world;
	VectorSet (listener.right, 0, -1, 0);
	cl.playernum = LISTENER - 1;
	cls.realtime = NOW_MS;
	cls.frame_msec = SNAP_MSEC;
	cache_oneshot.loopstart = -1;
	sfx_oneshot.cache = &cache_oneshot;
	cache_loop.loopstart = 0;
	sfx_loop.cache = &cache_loop;
	ray_mode = RAY_CLEAR;
	rays_cast = 0;
	point_contents = 0;
	doppler_calls = 0;
	memset (voices, 0, sizeof(voices));
	memset (entity_origin, 0, sizeof(entity_origin));
}

// a voice of an entity at x units in front of the listener, loud and positioned as S_IssuePlaysound leaves it
static channel_t *voice_at (int i, int entnum, sfx_t *sfx, float x)
{
	channel_t	*ch = &voices[i];

	ch->sfx = sfx;
	ch->entnum = entnum;
	ch->dist_mult = 0.0005f;
	ch->master_vol = 255;
	ch->leftvol = ch->rightvol = 200;
	VectorSet (entity_origin[entnum], x, 0, 0);
	return ch;
}

// the newest snapshot (frame 10 of level 1, or of a new level number so the facts are read again) holds the source;
// the snapshot before is frame 10 - gap and holds it when held_before; the source moved by step along x between them
static void snapshot (int level, int gap, qboolean held_before, float step)
{
	frame_t	*before;

	memset (cl.frames, 0, sizeof(cl.frames));
	memset (cl_entities, 0, sizeof(cl_entities));
	cl.servercount = level;
	cl.frame.serverframe = 10;
	before = &cl.frames[(10 - gap) & UPDATE_MASK];
	before->valid = true;
	before->serverframe = 10 - gap;
	before->parse_entities = 0;
	before->num_entities = 1;
	cl_parse_entities[0].number = held_before ? SOURCE : SOURCE + 1;
	cl.parse_entities = 2;
	cl_entities[SOURCE].serverframe = 10;
	VectorSet (cl_entities[SOURCE].current.origin, 1000 + step, 0, 0);
	VectorSet (cl_entities[SOURCE].prev.origin, 1000, 0, 0);
}

// a voice's targets after snapshot (level, gap, held_before, step)
static void velocity_after (channel_t *ch, int level, int gap, qboolean held_before, float step)
{
	snapshot (level, gap, held_before, step);
	S_SpatialTargets (ch, &listener);
}

// with both settings 0 a voice gets only what its start asked for: its low-pass and its dry share, no pitch, no ray
static void test_off_keeps_start (void)
{
	channel_t	*ch;

	spatial_reset (0, 0);
	ch = voice_at (0, SOURCE, &sfx_loop, 1000);
	ch->voice.start_lowpass_hz = 800;
	ch->voice.start_dry = 100;
	S_SpatialTargets (ch, &listener);
	TEST_CHECK (ch->voice.targets.pitch == 1);
	TEST_CHECK (ch->voice.targets.cutoff == 800);
	TEST_CHECK (ch->voice.targets.dry == 100);
	TEST_CHECK (acoustics_in.distance == 0 && acoustics_in.occlusion == 0);
	frame_next ();
	S_SpatialTargets (ch, &listener);
	TEST_CHECK (doppler_calls == 0 && rays_cast == 0);
}

// the Doppler shift reaches looping voices only, not near ones, not a start that fixed its pitch
static void test_doppler_reach (void)
{
	channel_t	*oneshot, *loop, *nearby, *pinned;

	spatial_reset (1, 0);
	snapshot (1, 1, true, 10);
	oneshot = voice_at (0, SOURCE, &sfx_oneshot, 1000);
	S_SpatialTargets (oneshot, &listener);
	TEST_CHECK (doppler_calls == 0 && oneshot->voice.targets.pitch == 1);
	loop = voice_at (1, SOURCE, &sfx_loop, 1000);
	S_SpatialTargets (loop, &listener);
	TEST_CHECK (doppler_calls == 1 && loop->voice.targets.pitch == 1.5f);
	nearby = voice_at (2, SOURCE + 1, &sfx_loop, 40);
	S_SpatialTargets (nearby, &listener);
	TEST_CHECK (doppler_calls == 1 && nearby->voice.targets.pitch == 1);
	pinned = voice_at (3, SOURCE, &sfx_loop, 1000);
	pinned->voice.start_flags = SND_START_FIXED_PITCH;
	S_SpatialTargets (pinned, &listener);
	TEST_CHECK (doppler_calls == 1 && pinned->voice.targets.pitch == 1);
	voices[4] = *loop;
	voices[4].sfx = &sfx_oneshot;
	voices[4].kept_loop = true;		// an entity's kept loop sound loops whatever its file's loop mark
	S_SpatialTargets (&voices[4], &listener);
	TEST_CHECK (doppler_calls == 2);
}

// the source's velocity: its step over the time between the two snapshots, zero for a new entity, a teleport's step and
// a sound at a fixed place, and no faster than the speed limit (as the listener's)
static void test_source_velocity (void)
{
	channel_t	*ch;

	spatial_reset (1, 0);
	ch = voice_at (0, SOURCE, &sfx_loop, 1000);
	velocity_after (ch, 11, 1, true, 10);
	TEST_CHECK_ (fabs (doppler_source[0] - 400) < 0.01, "10 units in 25 ms: %g", doppler_source[0]);
	velocity_after (ch, 12, 2, true, 10);
	TEST_CHECK_ (fabs (doppler_source[0] - 200) < 0.01, "10 units in two snapshots: %g", doppler_source[0]);
	velocity_after (ch, 13, 1, false, 10);
	TEST_CHECK_ (doppler_source[0] == 0, "an entity new in the snapshot: %g", doppler_source[0]);
	velocity_after (ch, 14, 1, true, SND_TELEPORT_STEP + 1);
	TEST_CHECK_ (doppler_source[0] == 0, "a teleport's step: %g", doppler_source[0]);
	VectorSet (listener.velocity, -10000, 0, 0);
	velocity_after (ch, 15, 1, true, 200);
	TEST_CHECK_ (fabs (doppler_source[0] - SND_SPEED_MAX) < 0.01, "200 units in 25 ms: %g", doppler_source[0]);
	TEST_CHECK_ (fabs (doppler_listener[0] + SND_SPEED_MAX) < 0.01, "the listener: %g", doppler_listener[0]);
	ch->fixed_origin = true;
	VectorSet (ch->origin, 1000, 0, 0);
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (doppler_source[0] == 0, "a sound at a fixed place: %g", doppler_source[0]);
}

// no velocity from a snapshot more than the ring's length behind, from one whose entities have left the ring, or for an
// entity not in the newest snapshot; an entity number outside the entities in the snapshot before is passed over
static void test_source_velocity_bounds (void)
{
	channel_t	*ch;

	spatial_reset (1, 0);
	ch = voice_at (0, SOURCE, &sfx_loop, 1000);
	velocity_after (ch, 21, UPDATE_BACKUP, true, 10);
	TEST_CHECK_ (doppler_source[0] > 0, "a gap of the ring's length: %g", doppler_source[0]);
	velocity_after (ch, 22, UPDATE_BACKUP + 1, true, 10);
	TEST_CHECK_ (doppler_source[0] == 0, "a gap past the ring's length: %g", doppler_source[0]);
	snapshot (23, 1, true, 10);
	cl.parse_entities = MAX_PARSE_ENTITIES + 1;
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (doppler_source[0] == 0, "entities no longer in the ring: %g", doppler_source[0]);
	snapshot (24, 1, true, 10);
	cl_entities[SOURCE].serverframe = 9;
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (doppler_source[0] == 0, "not in the newest snapshot: %g", doppler_source[0]);
	snapshot (25, 1, true, 10);
	cl_parse_entities[0].number = MAX_EDICTS;
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (doppler_source[0] == 0, "a number past the entities: %g", doppler_source[0]);
	snapshot (26, 1, true, 10);
	cl_parse_entities[0].number = -1;
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (doppler_source[0] == 0, "a number below 0: %g", doppler_source[0]);
}

// s_doppler is held within 0 to 4: not a number or below 0 shifts nothing, past 4 is 4
static void test_doppler_factor (void)
{
	channel_t	*ch;

	spatial_reset (NAN, 0);
	ch = voice_at (0, SOURCE, &sfx_loop, 1000);
	S_SpatialTargets (ch, &listener);
	s_doppler->value = -1;
	S_SpatialTargets (ch, &listener);
	TEST_CHECK (doppler_calls == 0 && ch->voice.targets.pitch == 1);
	s_doppler->value = 9;
	S_SpatialTargets (ch, &listener);
	TEST_CHECK (doppler_calls == 1 && doppler_factor == 4);
}

// a source whose place is not a finite number is neither shifted nor traced: no ray, no Doppler call, pitch 1
static void test_origin_not_finite (void)
{
	channel_t	*ch;

	spatial_reset (1, 1);
	ch = voice_at (0, SOURCE, &sfx_loop, NAN);
	S_SpatialTargets (ch, &listener);
	TEST_CHECK (rays_cast == 0 && doppler_calls == 0 && ch->voice.targets.pitch == 1);
}

// the voices no ray is cast for: the listener's own, an unattenuated one, a quiet one, one whose start asked not to be
// occluded (it is still given its distance), and any while the client is not in a level
static void test_untraced_voices (void)
{
	channel_t	*ch;

	spatial_reset (0, 1);
	voice_at (0, LISTENER, &sfx_oneshot, 0);
	voice_at (1, SOURCE, &sfx_oneshot, 1000)->dist_mult = 0;
	ch = voice_at (2, SOURCE, &sfx_oneshot, 1000);
	ch->leftvol = ch->rightvol = 15;
	voice_at (3, SOURCE, &sfx_oneshot, 1000)->voice.start_flags = SND_START_UNOCCLUDED;
	voice_at (4, SOURCE, &sfx_oneshot, 1000);
	listener.world = NULL;
	for (ch = voices; ch < voices + 5; ch++)
		S_SpatialTargets (ch, &listener);
	listener.world = &fake_world;
	frame_next ();
	for (ch = voices; ch < voices + 4; ch++)
		S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (rays_cast == 0, "rays: %i", rays_cast);
	TEST_CHECK (acoustics_in.distance == 1000 && acoustics_in.occlusion == 0);
	frame_next ();
	S_SpatialTargets (&voices[0], &listener);
	TEST_CHECK_ (rays_cast == 0, "rays: %i", rays_cast);
}

// a new voice is traced at once, the centre ray alone when it is clear; a ray stopped just short of the source is
// clear and the rays leave the source's own entity out; a later trace waits SND_TRACE_MS, then for the next frame
static void test_ray_rules (void)
{
	channel_t	*ch;

	spatial_reset (0, 1);
	ray_mode = RAY_NEAR_END;
	ch = voice_at (0, SOURCE, &sfx_oneshot, 1000);
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (rays_cast == 1, "rays: %i", rays_cast);
	TEST_CHECK (ch->voice.traced && ch->voice.blocked == 0 && ray_ignore == SOURCE);
	cls.realtime += 63;
	frame_next ();
	S_SpatialTargets (ch, &listener);
	frame_next ();
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (rays_cast == 1, "traced again within the interval: %i rays", rays_cast);
	cls.realtime += 1;
	ray_mode = RAY_IN_SOLID;
	frame_next ();
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (rays_cast == 1, "a voice traced before waits for the next frame: %i rays", rays_cast);
	frame_next ();
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (rays_cast == 4, "a blocked centre ray adds two side rays: %i rays", rays_cast);
	TEST_CHECK_ (ch->voice.blocked == 0.5f, "smoothed from 0 to all blocked: %g", ch->voice.blocked);
	TEST_CHECK (acoustics_in.occlusion == 0.5f);
}

// a frame casts at most RAY_BUDGET rays, and a voice is traced only while its three rays still fit: voices never traced
// first, then those traced longest ago; the rest keep their share until a later frame
static void test_budget_order (void)
{
	int		i, before;

	spatial_reset (0, 1);
	for (i = 0; i < VOICES; i++)
	{
		voice_at (i, SOURCE, &sfx_oneshot, 1000);
		voices[i].voice.traced = i >= 4;		// voices 0 to 3 have never been traced
		voices[i].voice.traced_ms = NOW_MS - 100 - i;		// the later voices have waited longer
		voices[i].voice.blocked = 0.25f;
	}
	for (i = 0; i < VOICES; i++)
		S_SpatialTargets (&voices[i], &listener);
	TEST_CHECK_ (rays_cast == 4, "the new voices at once: %i rays", rays_cast);
	frame_next ();
	S_SpatialTargets (&voices[0], &listener);
	TEST_CHECK_ (rays_cast == 4 + 22, "the next frame, one clear ray a voice: %i rays", rays_cast - 4);
	for (i = 0; i < VOICES; i++)
		TEST_CHECK_ ((voices[i].voice.traced_ms == NOW_MS) == (i < 4 || i >= 8), "voice %i", i);
	for (i = 4; i < 8; i++)
		TEST_CHECK_ (voices[i].voice.blocked == 0.25f, "voice %i keeps its share", i);

	// two rays left in this frame: new voices wait, and go first in the next
	ray_mode = RAY_BLOCKED;
	cls.realtime += 1000;
	for (i = 0; i < 4; i++)
		voices[i].voice.traced = 0;
	before = rays_cast;
	for (i = 0; i < VOICES; i++)
		S_SpatialTargets (&voices[i], &listener);
	TEST_CHECK_ (rays_cast == before, "past the budget: %i rays", rays_cast - before);
	frame_next ();
	S_SpatialTargets (&voices[0], &listener);
	TEST_CHECK_ (rays_cast == before + RAY_BUDGET, "blocked voices, three rays each: %i rays", rays_cast - before);
	for (i = 0; i < VOICES; i++)
		TEST_CHECK_ ((voices[i].voice.traced_ms == cls.realtime) == (i < 8), "voice %i", i);
}

// a queued voice is traced at the next frame's start only if its occlusion is still traced: not when its channel
// has been freed, taken by the listener's own sound or fallen quiet
static void test_queue_drops_untraced (void)
{
	channel_t	*ch;
	int			k;

	for (k = 0; k < 3; k++)
	{
		spatial_reset (0, 1);
		ch = voice_at (0, SOURCE, &sfx_oneshot, 1000);
		ch->voice.traced = 1;
		ch->voice.traced_ms = NOW_MS - 100;		// due a trace: queued
		S_SpatialTargets (ch, &listener);
		TEST_CHECK (rays_cast == 0);
		if (k == 0)
			memset (ch, 0, sizeof(*ch));
		else if (k == 1)
			ch->entnum = LISTENER;
		else
			ch->leftvol = ch->rightvol = 15;
		frame_next ();
		S_SpatialTargets (voice_at (1, LISTENER, &sfx_oneshot, 0), &listener);
		TEST_CHECK_ (rays_cast == 0, "case %d: %d rays", k, rays_cast);
	}
}

// the side rays end SND_RAY_SPREAD (24) units to each side of the source, horizontal and at right angles to the line
// from the listener; for a source straight above, along the listener's right
static void test_side_rays (void)
{
	channel_t	*ch;

	spatial_reset (0, 1);
	ray_mode = RAY_BLOCKED;
	ch = voice_at (0, SOURCE, &sfx_oneshot, 1000);
	S_SpatialTargets (ch, &listener);
	TEST_ASSERT (rays_cast == 3);
	TEST_CHECK (VectorCompare (ray_ends[0], entity_origin[SOURCE]));
	TEST_CHECK (ray_ends[1][0] == 1000 && fabs (fabs (ray_ends[1][1]) - 24) < 1e-3 && ray_ends[1][2] == 0);
	TEST_CHECK (ray_ends[2][0] == 1000 && fabs (ray_ends[2][1] + ray_ends[1][1]) < 1e-3 && ray_ends[2][2] == 0);

	spatial_reset (0, 1);
	ray_mode = RAY_BLOCKED;
	ch = voice_at (0, SOURCE, &sfx_oneshot, 0);
	entity_origin[SOURCE][2] = 1000;
	S_SpatialTargets (ch, &listener);
	TEST_ASSERT (rays_cast == 3);
	TEST_CHECK (ray_ends[1][0] == 0 && fabs (fabs (ray_ends[1][1]) - 24) < 1e-3 && ray_ends[1][2] == 1000);
	TEST_CHECK (ray_ends[2][0] == 0 && fabs (ray_ends[2][1] + ray_ends[1][1]) < 1e-3 && ray_ends[2][2] == 1000);
}

// a voice's first trace gives its blocked share as found, not smoothed: all three rays blocked is 1, the centre and
// one side ray 2/3
static void test_first_share (void)
{
	channel_t	*ch;

	spatial_reset (0, 1);
	ray_mode = RAY_BLOCKED;
	ch = voice_at (0, SOURCE, &sfx_oneshot, 1000);
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (ch->voice.blocked == 1, "all blocked: %g", ch->voice.blocked);
	spatial_reset (0, 1);
	ray_mode = RAY_LEFT_CLEAR;
	ch = voice_at (0, SOURCE, &sfx_oneshot, 1000);
	S_SpatialTargets (ch, &listener);
	TEST_CHECK_ (fabs (ch->voice.blocked - 2.0f / 3) < 1e-6, "one side clear: %g", ch->voice.blocked);
}

// water at either end reaches the core once the voice has been traced: the listener's from the listener record, the
// source's from the trace; a voice not yet traced is given neither
static void test_water (void)
{
	int		i;

	spatial_reset (0, 1);
	listener.underwater = true;
	point_contents = CONTENTS_WATER;
	S_SpatialTargets (voice_at (0, SOURCE, &sfx_oneshot, 1000), &listener);
	TEST_CHECK (voices[0].voice.source_underwater && acoustics_in.source_underwater && acoustics_in.listener_underwater);

	spatial_reset (0, 1);
	listener.underwater = true;
	point_contents = CONTENTS_WATER;
	ray_mode = RAY_BLOCKED;
	for (i = 0; i < RAY_BUDGET / 3; i++)		// three rays each: the frame's rays are spent
		S_SpatialTargets (voice_at (i, SOURCE, &sfx_oneshot, 1000), &listener);
	S_SpatialTargets (voice_at (i, SOURCE, &sfx_oneshot, 1000), &listener);
	TEST_CHECK (!voices[i].voice.traced && !acoustics_in.source_underwater && !acoustics_in.listener_underwater);
}

// a queued voice whose origin becomes NaN before the next frame drains the queue casts no ray; and an unblocked
// voice's smoothed blocked share flushes cleanly to 0 instead of decaying into subnormals
static void test_queued_nan_and_flush (void)
{
	channel_t	*ch;
	int			i;

	spatial_reset (0, 1);
	ray_mode = RAY_BLOCKED;
	ch = voice_at (0, SOURCE, &sfx_oneshot, 1000);
	S_SpatialTargets (ch, &listener);
	TEST_ASSERT (ch->voice.traced && ch->voice.blocked == 1);
	cls.realtime += 100;
	frame_next ();
	S_SpatialTargets (ch, &listener);		// queues ch for the next frame
	entity_origin[SOURCE][0] = NAN;
	rays_cast = 0;
	frame_next ();
	S_SpatialTargets (voice_at (1, LISTENER, &sfx_oneshot, 0), &listener);		// drains queue
	TEST_CHECK (rays_cast == 0);

	entity_origin[SOURCE][0] = 1000;
	ray_mode = RAY_CLEAR;
	for (i = 0; i < 20; i++)
	{
		cls.realtime += 100;
		frame_next ();
		S_SpatialTargets (ch, &listener);
		frame_next ();
		S_SpatialTargets (voice_at (1, LISTENER, &sfx_oneshot, 0), &listener);
	}
	TEST_CHECK (ch->voice.blocked == 0);
}

TEST_LIST = {
	{ "off_keeps_start", test_off_keeps_start },
	{ "doppler_reach", test_doppler_reach },
	{ "source_velocity", test_source_velocity },
	{ "source_velocity_bounds", test_source_velocity_bounds },
	{ "doppler_factor", test_doppler_factor },
	{ "origin_not_finite", test_origin_not_finite },
	{ "untraced_voices", test_untraced_voices },
	{ "ray_rules", test_ray_rules },
	{ "budget_order", test_budget_order },
	{ "queue_drops_untraced", test_queue_drops_untraced },
	{ "side_rays", test_side_rays },
	{ "first_share", test_first_share },
	{ "water", test_water },
	{ "queued_nan_and_flush", test_queued_nan_and_flush },
	{ NULL, NULL }
};
