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
/*
 * snd_voice.c: the layers of a movement module (qcommon/kpmovecode.h, client/cl_present.h), such as an engine, tyres
 * and wind.
 *
 * Each frame, S_UpdateModuleVoices (from S_Update, before S_AddLoopSounds) asks CL_ModulePresent for the client's own
 * player's layers, evaluates each (CL_PresentLayer) and holds the loudest S_HELD_VOICES of them in the set pool
 * (S_SetHoldVoice, snd_setplay.c): looped, unspatialized, at the frame's pitch and volume. A layer keeps its slot while
 * it is held, and a slot that is not held lets go (the pool does it when a frame passes without the call).
 *
 * Every layer that has a sound moves its place in its loop on at its pitch, held or not, and a layer that starts again
 * starts there, so the layers stay in step. A layer's sound is an entry of the level's sound table; it is loaded on
 * demand as an entity's loop sound is, and one that is not in the table, does not load or has no samples is silent and
 * keeps its place.
 *
 * S_ModuleVoiceEntity names the entity whose own loop sound the layers play in its place (CL_PresentLoopEntity).
 * S_AddLoopSounds leaves that loop out whether the layer is heard or not, so the layer's volume alone says how loud
 * the sound is. The cut-off (a layer's lowpass) is not played: this client has no filter for each voice.
 *
 * A layer's sound may change from one frame to the next (the entity's loop sound, the movement value or the pick of a
 * name changed). The pool then starts the new sound at the same share of its loop as the old one had reached and
 * cross-fades the two. The pool mixes ahead (s_mixahead, 0.2 s by default): a change of pitch or volume is heard that
 * much later.
 */
#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "snd_loc.h"
#include "cl_present.h"
#include "snd_hold.h"

// one layer's state from frame to frame, and its evaluation this frame
typedef struct
{
	unsigned	place;			// its place in its loop, a 0.32 share
	int			slot;			// the held voice it plays on; -1: none
	cllayer_t	now;			// this frame's sound, volume and pitch
	qboolean	chosen;			// it is one of the loudest this frame
} slayer_t;

static struct
{
	const kpm_layer_t	*layers;	// the entry's layers table that state was made for; NULL: none
	int					count;
	slayer_t			*state;		// count of them
	int					voice_entity;	// this frame's entity whose loop sound the layers play in its place; 0: none
} s_layers;

// the level's sound of that index, which the pool loads; NULL: the index is not in the sound table
static sfx_t *S_VoiceSound (int index)
{
	if (index <= 0 || index >= CL_TableSize (RT_SOUNDS))
		return NULL;
	return cl.sound_precache[index];
}

// the states of the count layers of a table: last frame's while the table and count are the same, else new ones;
// NULL: no layers
static slayer_t *S_VoiceState (const kpm_layer_t *layers, int count)
{
	int		i;

	if (layers == s_layers.layers && count == s_layers.count)
		return s_layers.state;
	if (s_layers.state)
		Z_Free (s_layers.state);
	s_layers.layers = layers;
	s_layers.count = count;
	s_layers.state = count ? Z_Malloc (count * (int)sizeof(slayer_t)) : NULL;
	for (i = 0; i < count; i++)
		s_layers.state[i].slot = -1;
	return s_layers.state;
}

// moves s's place on by dt seconds at pitch through sfx's loop; it stays when sfx is NULL or has no samples
static void S_VoiceAdvance (slayer_t *s, sfx_t *sfx, float pitch, float dt)
{
	sfxcache_t	*sc = sfx ? S_LoadSound (sfx) : NULL;
	double		turns;
	int			loop;

	if (!sc || sc->length <= 0 || !(dt > 0))
		return;
	loop = S_HoldLoop (sc->loopstart, sc->length);
	turns = fmod ((double)pitch * dt * dma.speed / (sc->length - loop), 1.0) * 4294967296.0;
	s->place += turns < 4294967296.0 ? (unsigned)turns : 0;		// an infinite dt gives no number: no move
}

// marks the loudest S_HELD_VOICES of the count layers that have a sound, the earlier first among equals
static void S_VoiceChoose (slayer_t *state, int count)
{
	int		i, k, best;

	for (i = 0; i < count; i++)
		state[i].chosen = false;
	for (k = 0; k < S_HELD_VOICES; k++)
	{
		best = -1;
		for (i = 0; i < count; i++)
			if (state[i].now.sound && !state[i].chosen && (best < 0 || state[i].now.volume > state[best].now.volume))
				best = i;
		if (best < 0)
			return;
		state[best].chosen = true;
	}
}

// a chosen layer keeps its slot or takes a free one; a layer that is not chosen gives its slot up
static void S_VoiceSlots (slayer_t *state, int count)
{
	qboolean	taken[S_HELD_VOICES] = { false };
	int			i, next = 0;

	for (i = 0; i < count; i++)
	{
		if (!state[i].chosen)
			state[i].slot = -1;
		else if (state[i].slot >= 0)
			taken[state[i].slot] = true;
	}
	for (i = 0; i < count; i++)
	{
		if (!state[i].chosen || state[i].slot >= 0)
			continue;
		while (taken[next])
			next++;				// there are as many slots as chosen layers at most
		state[i].slot = next;
		taken[next] = true;
	}
}

// evaluates p's layers, each pitch held to the mixer's range, moves each one's place on by dt seconds at that pitch and
// holds the loudest
static void S_VoiceHold (const clpresent_t *p, slayer_t *state, float dt)
{
	slayer_t	*s;
	int			i;

	for (i = 0; i < p->num_layers; i++)
	{
		s = &state[i];
		CL_PresentLayer (p, i, &s->now);
		if (s->now.pitch < S_HOLD_MIN_PITCH)
			s->now.pitch = S_HOLD_MIN_PITCH;
		else if (s->now.pitch > S_HOLD_MAX_PITCH)
			s->now.pitch = S_HOLD_MAX_PITCH;
		S_VoiceAdvance (s, S_VoiceSound (s->now.sound), s->now.pitch, dt);
	}

	S_VoiceChoose (state, p->num_layers);
	S_VoiceSlots (state, p->num_layers);
	for (i = 0; i < p->num_layers; i++)
	{
		s = &state[i];
		if (s->chosen)
			S_SetHoldVoice (s->slot, S_VoiceSound (s->now.sound), s->now.pitch, s->now.volume, s->place);
	}
}

// every layer is let go while S_AddLoopSounds plays nothing (not in the game, paused, the sounds not ready) and while
// no module presents the player
void S_UpdateModuleVoices (void)
{
	clpresent_t	p;
	slayer_t	*state;

	s_layers.voice_entity = 0;
	if (cls.state != ca_active || cl_paused->value || !cl.sound_prepped || !CL_ModulePresent (&p))
	{
		S_VoiceState (NULL, 0);
		return;
	}
	s_layers.voice_entity = CL_PresentLoopEntity (&p);
	state = S_VoiceState (p.layers, p.num_layers);
	if (state)
		S_VoiceHold (&p, state, cls.frametime);
}

int S_ModuleVoiceEntity (void)
{
	return s_layers.voice_entity;
}
