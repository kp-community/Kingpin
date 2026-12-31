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
// unit tests of a movement module's layers in the sound (client/snd_voice.c), with a fake presentation (the layers the
// test sets), a fake held-voice pool that records its calls, and a sound table of equal fake sounds. The dma speed is
// 1000 and a sound has 1000 samples, so a frame of 0.25 s at pitch 1 moves a layer's place on by a quarter of its loop
// (0x40000000 of the 0.32 share), exactly.
//
// Partitions (what, partition, case):
//
//   S_UpdateModuleVoices  the loudest S_HELD_VOICES of more layers, the quieter left out; layers with no
//                         sound never chosen, whatever their volume; fewer layers than voices             choose_loudest
//                         equal volumes: the earlier layers; a layer with volume 0 and a sound is a
//                         layer                                                                           choose_ties
//                         a held layer keeps its slot as the others change volume; a slot freed by a
//                         layer that goes quiet is the one a new layer takes; a layer chosen again
//                         takes a slot no chosen layer keeps                                              slots_kept
//                         the sound the pool is given is the level's entry, the gain the layer's
//                         volume; an index past the table is no sound (NULL)                              hold_arguments
//                         the pitch held to S_HOLD_MIN_PITCH .. S_HOLD_MAX_PITCH, at both edges, just
//                         inside and outside, and in range                                                pitch_held
//                         the place moves on by pitch * dt * speed / loop length per frame, from the
//                         loop's start inside the sound or from 0, and wraps at the top of the share      place_advance
//                         a layer that is not held (quieter than eight others) moves on too and
//                         starts there; no sound that loads, or a frame of no time, keeps the place       place_unheld
//                         the entity whose loop sound a layer plays: named only when the layer
//                         plays (the pool says so), its sound is the entity's own, and it was chosen      voice_entity
//                         not presenting, paused, not prepped or not active, no layers: nothing held,
//                         no entity, and the layers' state is dropped (places start again)                let_go
//                         the state block is made again when the entry's layers table or its count
//                         changes, and freed when there is none                                           state_resized
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/client.h"
#include "../../qcommon/movelevel.h"
#include "../../client/snd_loc.h"
#include "../../client/cl_present.h"

client_state_t	cl;
client_static_t	cls;
centity_t		cl_entities[MAX_EDICTS];
dma_t			dma;
cvar_t			*cl_paused;

#define MAX_LAYERS	12
#define MAX_SOUNDS_FAKE	20			// the fake level's sound table: entries 1 to 19, all alike
#define SPEED			1000
#define LENGTH			1000
#define QUARTER			0x40000000u	// a quarter of a loop, as a 0.32 share

// n quarters of a loop as a 0.32 share, wrapping as a place does
static unsigned quarters (int n)
{
	return QUARTER * (unsigned)n;
}

static cvar_t			fake_paused;
static kpm_layer_t		fake_tables[2][MAX_LAYERS];	// the entry's layers, two places for a change of table
static int				fake_table, fake_count;
static qboolean			fake_presenting;
static cllayer_t		fake_now[MAX_LAYERS];		// what CL_PresentLayer gives each layer
static sfx_t			fake_sfx[MAX_SOUNDS_FAKE];
static sfxcache_t		fake_cache[MAX_SOUNDS_FAKE];
static sfx_t			*fake_precache[MAX_SOUNDS_FAKE];
static int				fake_table_size;
static qboolean			fake_plays;					// what S_SetHoldVoice answers
static int				z_blocks;					// zone blocks made and not freed

typedef struct
{
	int			slot;
	sfx_t		*sfx;
	float		pitch, gain;
	unsigned	place;
} hold_t;

static hold_t			holds[32];
static int				num_holds;

// ---- the engine's calls snd_voice.c makes ----

void *Z_Malloc (int size)
{
	z_blocks++;
	return calloc (1, size);
}

void Z_Free (void *ptr)
{
	z_blocks--;
	free (ptr);
}

int CL_TableSize (restable_t t)
{
	(void)t;
	return fake_table_size;
}

qboolean CL_ModulePresent (clpresent_t *p)
{
	memset (p, 0, sizeof(*p));
	if (!fake_presenting)
		return false;
	p->layers = fake_count ? fake_tables[fake_table] : NULL;
	p->num_layers = fake_count;
	return true;
}

qboolean CL_PresentLayer (const clpresent_t *p, int i, cllayer_t *out)
{
	TEST_CHECK (i >= 0 && i < p->num_layers && p->layers == fake_tables[fake_table]);
	*out = fake_now[i];
	return out->sound > 0;
}

sfxcache_t *S_LoadSound (sfx_t *s)
{
	return s->cache;
}

qboolean S_SetHoldVoice (int slot, sfx_t *sfx, float pitch, float gain, unsigned place)
{
	TEST_CHECK (slot >= 0 && slot < S_HELD_VOICES && num_holds < 32);
	holds[num_holds].slot = slot;
	holds[num_holds].sfx = sfx;
	holds[num_holds].pitch = pitch;
	holds[num_holds].gain = gain;
	holds[num_holds].place = place;
	num_holds++;
	return fake_plays;
}

// ---- the fake level ----

// one update with the current state of the fakes; the pool's calls it made are in holds
static void frame (void)
{
	num_holds = 0;
	S_UpdateModuleVoices ();
}

// a level with the layers table 0 of no layers, presented; any state of an earlier test dropped
static void begin (void)
{
	int		i;

	cl_paused = &fake_paused;
	fake_presenting = false;
	cls.state = ca_active;
	frame ();										// not presenting: the state block is freed
	memset (&cl, 0, sizeof(cl));
	memset (cl_entities, 0, sizeof(cl_entities));
	memset (fake_now, 0, sizeof(fake_now));
	memset (fake_sfx, 0, sizeof(fake_sfx));
	memset (fake_cache, 0, sizeof(fake_cache));
	for (i = 1; i < MAX_SOUNDS_FAKE; i++)
	{
		fake_cache[i].length = LENGTH;
		fake_cache[i].loopstart = -1;
		fake_sfx[i].cache = &fake_cache[i];
		fake_precache[i] = &fake_sfx[i];
	}
	fake_precache[0] = NULL;
	cl.sound_precache = fake_precache;
	cl.sound_prepped = true;
	cls.state = ca_active;
	cls.frametime = 0.25f;
	dma.speed = SPEED;
	memset (&fake_paused, 0, sizeof(fake_paused));
	fake_table_size = MAX_SOUNDS_FAKE;
	fake_table = 0;
	fake_count = 0;
	fake_presenting = true;
	fake_plays = true;
	num_holds = 0;
}

// the end of a test: nothing presented, and the state block gone
static void finish (void)
{
	fake_presenting = false;
	frame ();
	TEST_CHECK (z_blocks == 0 && num_holds == 0 && S_ModuleVoiceEntity () == 0);
}

// layer i has sound, volume and pitch 1, and plays entity
static void layer_is (int i, int sound, float volume, int entity)
{
	memset (&fake_now[i], 0, sizeof(fake_now[i]));
	fake_now[i].sound = sound;
	fake_now[i].entity = entity;
	fake_now[i].volume = volume;
	fake_now[i].pitch = 1;
}

// the hold of the slot, NULL when the pool was not called for it this frame
static const hold_t *hold_of (int slot)
{
	int		i;

	for (i = 0; i < num_holds; i++)
		if (holds[i].slot == slot)
			return &holds[i];
	return NULL;
}

// the slot a layer holds this frame, found by its sound (each layer here has its own sound); -1: none
static int slot_of (int sound)
{
	int		i;

	for (i = 0; i < num_holds; i++)
		if (holds[i].sfx == &fake_sfx[sound])
			return holds[i].slot;
	return -1;
}

// ---- the layers chosen ----

// ten layers with a sound each: the eight loudest are held, in the order of the layers, on slots 0 to 7 as they come
static void test_choose_loudest (void)
{
	static const float	volumes[10] = { 0.5f, 0.1f, 0.9f, 0.2f, 0.8f, 0.3f, 0.7f, 0.4f, 0.6f, 1.0f };
	static const int	chosen[8] = { 0, 2, 4, 5, 6, 7, 8, 9 };	// all but layers 1 (0.1) and 3 (0.2)
	int					i;

	begin ();
	fake_count = 10;
	for (i = 0; i < 10; i++)
		layer_is (i, i + 1, volumes[i], 0);
	frame ();
	TEST_ASSERT (num_holds == S_HELD_VOICES);
	for (i = 0; i < S_HELD_VOICES; i++)
	{
		TEST_CASE_ ("held voice %d", i);
		TEST_CHECK (holds[i].slot == i && holds[i].sfx == &fake_sfx[chosen[i] + 1] && holds[i].gain == volumes[chosen[i]]);
	}
	TEST_CHECK (slot_of (2) == -1 && slot_of (4) == -1);

	// a layer with no sound is never held, even the loudest: the eight others are
	layer_is (9, 0, 1.0f, 0);
	frame ();
	TEST_CHECK (num_holds == S_HELD_VOICES && slot_of (10) == -1);
	TEST_CHECK (slot_of (2) == -1 && slot_of (4) >= 0);			// layer 3 (0.2) is now among the loudest eight, layer 1 (0.1) not

	// fewer layers than voices: each is held
	fake_count = 3;
	frame ();
	TEST_CHECK (num_holds == 3);

	// none of them has a sound: nothing is held
	for (i = 0; i < 3; i++)
		layer_is (i, 0, 1, 0);
	frame ();
	TEST_CHECK (num_holds == 0);
	finish ();
}

// among equal volumes the earlier layers win; a volume of 0 with a sound is a layer like any other
static void test_choose_ties (void)
{
	int		i;

	begin ();
	fake_count = 9;
	for (i = 0; i < 9; i++)
		layer_is (i, i + 1, 0.5f, 0);
	frame ();
	TEST_ASSERT (num_holds == S_HELD_VOICES);
	for (i = 0; i < 8; i++)
		TEST_CHECK_ (slot_of (i + 1) == i, "layer %d on slot %d", i, slot_of (i + 1));
	TEST_CHECK (slot_of (9) == -1);

	for (i = 0; i < 9; i++)										// the same at volume 0
		layer_is (i, i + 1, 0, 0);
	frame ();
	TEST_CHECK (num_holds == S_HELD_VOICES && slot_of (9) == -1 && hold_of (0)->gain == 0);

	layer_is (8, 9, 0.001f, 0);									// the quietest that is not 0 beats the zeros
	frame ();
	TEST_CHECK (num_holds == S_HELD_VOICES && slot_of (9) >= 0 && slot_of (8) == -1);
	finish ();
}

// a held layer keeps its slot while others change; a freed slot is taken by the next layer chosen; a layer returning
// takes a slot no chosen layer keeps
static void test_slots_kept (void)
{
	int		i, freed;

	begin ();
	fake_count = 9;
	for (i = 0; i < 8; i++)
		layer_is (i, i + 1, 0.9f - 0.01f * i, 0);
	layer_is (8, 9, 0.1f, 0);
	frame ();
	for (i = 0; i < 8; i++)
		TEST_CHECK (slot_of (i + 1) == i);
	TEST_CHECK (slot_of (9) == -1);

	// the held layers change their volumes, in another order: the slots stay
	for (i = 0; i < 8; i++)
		layer_is (i, i + 1, 0.2f + 0.01f * i, 0);
	frame ();
	for (i = 0; i < 8; i++)
		TEST_CHECK_ (slot_of (i + 1) == i, "layer %d on slot %d", i, slot_of (i + 1));

	// layer 3 goes quiet (no sound): layer 8, now chosen, takes its slot and no other changes
	layer_is (3, 0, 0, 0);
	layer_is (8, 9, 0.1f, 0);
	frame ();
	TEST_CHECK (num_holds == S_HELD_VOICES && slot_of (9) == 3 && slot_of (4) == -1);
	for (i = 0; i < 8; i++)
		if (i != 3)
			TEST_CHECK_ (slot_of (i + 1) == i, "layer %d on slot %d", i, slot_of (i + 1));

	// layer 3 comes back the loudest: it is chosen, layer 8 (now the quietest) is not, and layer 3 takes the slot layer 8
	// gives up
	layer_is (3, 4, 1.0f, 0);
	layer_is (8, 9, 0.05f, 0);
	frame ();
	TEST_CHECK (num_holds == S_HELD_VOICES && slot_of (9) == -1);
	freed = slot_of (4);
	TEST_CHECK (freed == 3);
	for (i = 0; i < 8; i++)
		if (i != 3)
			TEST_CHECK_ (slot_of (i + 1) == i, "layer %d on slot %d", i, slot_of (i + 1));

	// every layer quiet but two: those two keep theirs, the rest give up theirs, and a later layer takes the lowest free
	for (i = 0; i < 9; i++)
		layer_is (i, 0, 0, 0);
	layer_is (2, 3, 0.5f, 0);
	layer_is (6, 7, 0.4f, 0);
	frame ();
	TEST_CHECK (num_holds == 2 && slot_of (3) == 2 && slot_of (7) == 6);
	layer_is (0, 1, 0.3f, 0);
	layer_is (8, 9, 0.2f, 0);
	frame ();
	TEST_CHECK (num_holds == 4 && slot_of (3) == 2 && slot_of (7) == 6 && slot_of (1) == 0 && slot_of (9) == 1);
	finish ();
}

// ---- what the pool is given ----

// the level's sound table's entry, the layer's volume as the gain; a sound past the table is the NULL sound
static void test_hold_arguments (void)
{
	begin ();
	fake_count = 4;
	layer_is (0, 5, 0.75f, 0);
	layer_is (1, MAX_SOUNDS_FAKE - 1, 0.25f, 0);				// the table's last entry
	layer_is (2, MAX_SOUNDS_FAKE, 0.5f, 0);						// one past the table: no sound, but still a layer
	layer_is (3, 1000000, 0.125f, 0);
	frame ();
	TEST_ASSERT (num_holds == 4);
	TEST_CHECK (holds[0].slot == 0 && holds[0].sfx == fake_precache[5] && holds[0].gain == 0.75f && holds[0].pitch == 1);
	TEST_CHECK (holds[1].sfx == fake_precache[MAX_SOUNDS_FAKE - 1] && holds[1].gain == 0.25f);
	TEST_CHECK (holds[2].sfx == NULL && holds[2].gain == 0.5f);
	TEST_CHECK (holds[3].sfx == NULL && holds[3].gain == 0.125f);

	fake_table_size = 6;										// a smaller table: sound 5 is the last
	frame ();
	TEST_CHECK (holds[0].sfx == fake_precache[5] && holds[1].sfx == NULL);
	fake_table_size = 5;
	frame ();
	TEST_CHECK (holds[0].sfx == NULL);
	finish ();
}

// the pitch is held to the mixer's range: below and above it, at its two ends, and just inside
static void test_pitch_held (void)
{
	static const struct
	{
		float	pitch, expect;
	} cases[] = {
		{ 1, 1 },
		{ 0.25f, 0.25f },
		{ 4, 4 },
		{ 0.2499f, 0.25f },
		{ 4.0001f, 4 },
		{ 0.2501f, 0.2501f },
		{ 3.9999f, 3.9999f },
		{ 0.001f, 0.25f },
		{ 100, 4 },
		{ 1e30f, 4 },
		{ 1e-30f, 0.25f },
		{ 1.5f, 1.5f },
	};
	int		i;

	begin ();
	fake_count = 1;
	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		layer_is (0, 3, 1, 0);
		fake_now[0].pitch = cases[i].pitch;
		frame ();
		TEST_CASE_ ("pitch %g", cases[i].pitch);
		TEST_ASSERT (num_holds == 1);
		TEST_CHECK_ (holds[0].pitch == cases[i].expect, "held at %g", holds[0].pitch);
	}
	finish ();
}

// ---- the places ----

// a frame moves a layer's place on by a share of its loop; the pool gets the place after the move; wrap at the top
static void test_place_advance (void)
{
	int		i;

	begin ();
	fake_count = 1;
	layer_is (0, 3, 1, 0);
	for (i = 1; i <= 8; i++)
	{
		frame ();
		TEST_CASE_ ("frame %d", i);
		TEST_CHECK_ (num_holds == 1 && holds[0].place == quarters (i), "place %#x", holds[0].place);
	}

	// twice the pitch, half the frame time, and the frame that is a whole loop long
	begin ();
	fake_count = 1;
	layer_is (0, 3, 1, 0);
	fake_now[0].pitch = 2;
	frame ();
	TEST_CHECK (holds[0].place == 0x80000000u);
	cls.frametime = 0.125f;
	frame ();
	TEST_CHECK (holds[0].place == 0xC0000000u);
	cls.frametime = 0.5f;
	fake_now[0].pitch = 0.5f;
	frame ();
	TEST_CHECK (holds[0].place == quarters (3) + quarters (1));
	cls.frametime = 1.0f;										// exactly one turn
	fake_now[0].pitch = 1;
	frame ();
	TEST_CHECK (holds[0].place == quarters (3) + quarters (1));
	cls.frametime = 1.25f;										// a turn and a quarter
	frame ();
	TEST_CHECK (holds[0].place == quarters (3) + quarters (2));

	// a loop that starts at 200 of 1000 is 800 samples: a quarter second is 0.3125 of it
	begin ();
	fake_count = 1;
	layer_is (0, 3, 1, 0);
	fake_cache[3].loopstart = 200;
	frame ();
	TEST_CHECK (holds[0].place == 0x50000000u);
	fake_cache[3].loopstart = LENGTH - 1;						// a loop of the last sample: 250 whole turns a frame
	frame ();
	TEST_CHECK (holds[0].place == 0x50000000u);
	fake_cache[3].loopstart = LENGTH;							// a loop start at the end or past it, or below 0, is 0
	frame ();
	TEST_CHECK (holds[0].place == 0x50000000u + quarters (1));
	fake_cache[3].loopstart = LENGTH + 5;
	frame ();
	TEST_CHECK (holds[0].place == 0x50000000u + quarters (2));
	fake_cache[3].loopstart = -1;
	frame ();
	TEST_CHECK (holds[0].place == 0x50000000u + quarters (3));
	fake_cache[3].loopstart = 0;
	frame ();
	TEST_CHECK (holds[0].place == 0x50000000u + quarters (4));

	// each layer has its own place, by its own sound's loop and its own pitch
	begin ();
	fake_count = 2;
	layer_is (0, 3, 1, 0);
	layer_is (1, 4, 1, 0);
	fake_now[1].pitch = 2;
	fake_cache[4].length = 500;									// half the loop: twice as far
	frame ();
	TEST_CHECK (holds[0].place == QUARTER);
	TEST_CHECK (holds[1].place == 0);							// 2 * 0.25 * 1000 / 500 = 1 turn
	cls.frametime = 0.0625f;
	frame ();
	TEST_CHECK (holds[0].place == QUARTER + QUARTER / 4);
	TEST_CHECK (holds[1].place == QUARTER);
	finish ();
}

// a layer not held, quieter than eight others, moves on too and starts there; a sound that does not load, or a frame
// of no time, keeps the place
static void test_place_unheld (void)
{
	int		i;

	begin ();
	fake_count = 9;
	for (i = 0; i < 8; i++)
		layer_is (i, i + 1, 0.9f, 0);
	layer_is (8, 9, 0.1f, 0);
	frame ();
	frame ();
	frame ();
	TEST_CHECK (num_holds == 8 && slot_of (9) == -1);
	layer_is (0, 1, 0.01f, 0);									// layer 8 is now louder than layer 0: chosen
	frame ();
	TEST_CHECK (slot_of (9) == 0 && slot_of (1) == -1);
	TEST_CHECK_ (hold_of (0)->place == quarters (4), "place %#x", hold_of (0)->place);
	TEST_CHECK (hold_of (1)->place == quarters (4));				// the others, held all along, are in step

	// a layer with no sound moves nowhere; one whose sound has no samples keeps its place
	begin ();
	fake_count = 2;
	layer_is (0, 3, 1, 0);
	layer_is (1, 4, 0.5f, 0);
	frame ();
	TEST_CHECK (holds[0].place == QUARTER && holds[1].place == QUARTER);
	fake_sfx[3].cache = NULL;									// the sound does not load
	fake_cache[4].length = 0;									// no samples
	frame ();
	TEST_CHECK (num_holds == 2 && holds[0].place == QUARTER && holds[1].place == QUARTER);
	fake_sfx[3].cache = &fake_cache[3];
	fake_cache[4].length = LENGTH;
	frame ();
	TEST_CHECK (holds[0].place == quarters (2) && holds[1].place == quarters (2));
	layer_is (0, 0, 1, 0);										// no sound: no move, nothing held
	frame ();
	TEST_CHECK (num_holds == 1);
	layer_is (0, 3, 1, 0);										// layer 0 did not move while it had no sound
	frame ();
	TEST_CHECK (holds[0].place == quarters (3) && holds[1].place == quarters (4));
	fake_cache[3].length = -5;									// a sound of no length keeps the place
	frame ();
	TEST_CHECK (holds[0].place == quarters (3));

	// no time passes, or time runs back or is not a number: no move
	fake_cache[3].length = LENGTH;
	cls.frametime = 0;
	frame ();
	TEST_CHECK (holds[0].place == quarters (3));
	cls.frametime = -1;
	frame ();
	TEST_CHECK (holds[0].place == quarters (3));
	cls.frametime = NAN;
	frame ();
	TEST_CHECK (holds[0].place == quarters (3));
	cls.frametime = 0.25f;
	frame ();
	TEST_CHECK (holds[0].place == quarters (4));

	// a pitch of 0 plays, and moves the place, at the mixer's lowest, a quarter of the rate
	fake_now[0].pitch = 0;
	frame ();
	TEST_CHECK (holds[0].place == quarters (4) + QUARTER / 4);
	finish ();
}

// ---- the entity ----

// the entity whose own loop sound a layer plays is named while that layer plays; S_AddLoopSounds leaves it out
static void test_voice_entity (void)
{
	int		i;

	begin ();
	fake_count = 2;
	cl_entities[5].current.sound = 12;
	layer_is (0, 12, 0.5f, 5);									// the entity's own loop sound
	layer_is (1, 7, 0.5f, 0);									// a movement value's
	frame ();
	TEST_CHECK (num_holds == 2 && S_ModuleVoiceEntity () == 5);

	frame ();													// each frame names it again
	TEST_CHECK (S_ModuleVoiceEntity () == 5);
	layer_is (0, 0, 1, 0);
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == 0);					// the layer is gone: nothing to leave out
	layer_is (0, 12, 0.5f, 5);
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == 5);

	cl_entities[5].current.sound = 13;							// the entity's sound changed under the layer's
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == 0);
	layer_is (0, 13, 0.5f, 5);
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == 5);
	cl_entities[5].current.sound = 0;							// the entity plays none
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == 0);
	cl_entities[5].current.sound = 12;
	layer_is (0, 12, 0.5f, 5);

	fake_plays = false;											// the pool does not play it (no samples): the loop plays
	frame ();
	TEST_CHECK (num_holds == 2 && S_ModuleVoiceEntity () == 0);
	fake_plays = true;
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == 5);

	layer_is (0, 12, 0.5f, 0);									// a layer that names no entity
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == 0);

	// a layer that is not chosen (eight louder) names none
	fake_count = 9;
	for (i = 1; i < 9; i++)
		layer_is (i, 7, 0.9f, 0);
	layer_is (0, 12, 0.1f, 5);
	frame ();
	TEST_CHECK (num_holds == S_HELD_VOICES && slot_of (12) == -1 && S_ModuleVoiceEntity () == 0);
	layer_is (0, 12, 0.95f, 5);
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == 5);

	// the entity's index past the entity table's lowest: the last player entity
	fake_count = 1;
	cl_entities[MAX_CLIENTS].current.sound = 15;
	layer_is (0, 15, 1, MAX_CLIENTS);
	frame ();
	TEST_CHECK (S_ModuleVoiceEntity () == MAX_CLIENTS);
	finish ();
}

// ---- not presenting ----

// each guard of S_AddLoopSounds, no module's presentation, and no layers: nothing held, no entity, and the places start
// again when the layers do
static void test_let_go (void)
{
	int		i;

	for (i = 0; i < 6; i++)
	{
		begin ();
		fake_count = 2;
		cl_entities[5].current.sound = 12;
		layer_is (0, 12, 1, 5);
		layer_is (1, 7, 0.5f, 0);
		frame ();
		frame ();
		TEST_CASE_ ("guard %d", i);
		TEST_CHECK (num_holds == 2 && holds[0].place == quarters (2) && S_ModuleVoiceEntity () == 5 && z_blocks == 1);

		switch (i)
		{
		case 0: cls.state = ca_connected; break;
		case 1: cls.state = ca_disconnected; break;
		case 2: fake_paused.value = 1; break;
		case 3: cl.sound_prepped = false; break;
		case 4: fake_presenting = false; break;
		case 5: fake_count = 0; break;
		}
		frame ();
		TEST_CHECK (num_holds == 0 && S_ModuleVoiceEntity () == 0);
		TEST_CHECK (z_blocks == 0);
		frame ();
		TEST_CHECK (num_holds == 0 && S_ModuleVoiceEntity () == 0);

		cls.state = ca_active;										// presented again: new places and the lowest slots
		fake_paused.value = 0;
		cl.sound_prepped = true;
		fake_presenting = true;
		fake_count = 2;
		frame ();
		TEST_CHECK (num_holds == 2 && holds[0].slot == 0 && holds[1].slot == 1);
		TEST_CHECK_ (holds[0].place == QUARTER && holds[1].place == QUARTER, "place %#x", holds[0].place);
		TEST_CHECK (S_ModuleVoiceEntity () == 5);
		finish ();
	}

}

// ---- the state block ----

// the same table and count keep the state; another table pointer or another count makes it again, with the places and
// the slots from the start; no layers free it
static void test_state_resized (void)
{
	int		i;

	begin ();
	fake_count = 2;
	layer_is (0, 3, 1, 0);
	layer_is (1, 4, 0.5f, 0);
	frame ();
	frame ();
	TEST_CHECK (z_blocks == 1 && holds[0].place == quarters (2) && slot_of (3) == 0 && slot_of (4) == 1);

	fake_table = 1;												// another table of the same count
	frame ();
	TEST_CHECK (z_blocks == 1 && holds[0].place == QUARTER && slot_of (3) == 0);
	layer_is (0, 3, 0.1f, 0);									// slots are given again in order
	layer_is (1, 4, 0.9f, 0);
	fake_table = 0;
	frame ();
	TEST_CHECK (z_blocks == 1 && holds[0].place == QUARTER && slot_of (3) == 0 && slot_of (4) == 1);

	fake_count = 3;												// the same table with one layer more
	layer_is (2, 5, 0.5f, 0);
	frame ();
	TEST_CHECK (z_blocks == 1 && num_holds == 3 && holds[0].place == QUARTER && holds[2].place == QUARTER);
	frame ();
	TEST_CHECK (holds[0].place == quarters (2));

	fake_count = 1;												// and one fewer
	frame ();
	TEST_CHECK (z_blocks == 1 && num_holds == 1 && holds[0].place == QUARTER);

	fake_count = 0;												// none: the block is freed
	frame ();
	TEST_CHECK (z_blocks == 0 && num_holds == 0);
	fake_count = 12;											// the largest table the fake has
	for (i = 0; i < 12; i++)
		layer_is (i, 1 + i, 0.5f + 0.01f * i, 0);
	frame ();
	TEST_CHECK (z_blocks == 1 && num_holds == S_HELD_VOICES);
	finish ();
}

TEST_LIST = {
	{ "choose_loudest", test_choose_loudest },
	{ "choose_ties", test_choose_ties },
	{ "slots_kept", test_slots_kept },
	{ "hold_arguments", test_hold_arguments },
	{ "pitch_held", test_pitch_held },
	{ "place_advance", test_place_advance },
	{ "place_unheld", test_place_unheld },
	{ "voice_entity", test_voice_entity },
	{ "let_go", test_let_go },
	{ "state_resized", test_state_resized },
	{ NULL, NULL }
};
