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
// sv_sound.c: a game library's sounds, the extension KP_DRAFT_SOUND_1 (game/kp_sound.h).
//
// The table is offered at start-up. Start checks a record and sends its sound as gi.sound does, with the additions for
// KPNP clients; every failure is a status, never the server's error. Whether the loaded library has looked the
// extension up decides whether a level declares kp.sound's KP_sound fields. Called on the main thread only.

#include "server.h"
#include "../game/kp_sound.h"

// true for a value from lo to hi; false for one outside it and for a value that is not a number
static qboolean SV_SoundInRange (double v, double lo, double hi)
{
	return v >= lo && v <= hi;
}

// whether entity is the number of one of the library's entities in use (the world always is)
static qboolean SV_SoundEntityGood (int32_t entity)
{
	if (!SV_GameLoaded () || !ge->edicts || entity < 0 || entity >= ge->num_edicts || entity >= MAX_EDICTS)
		return false;
	return entity == 0 || EDICT_NUM (entity)->inuse;
}

// whether sound is an index of the level's sound table whose name is set
static qboolean SV_SoundIndexGood (int32_t sound)
{
	return sound >= 1 && sound < SV_TableSize (RT_SOUNDS) && SV_TableName (RT_SOUNDS, sound)[0];
}

// whether each coordinate of a positioned sound's origin is a number within KP_SOUND_ORIGIN_MAX
static qboolean SV_SoundOriginGood (const float *origin)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (!SV_SoundInRange (origin[i], -KP_SOUND_ORIGIN_MAX, KP_SOUND_ORIGIN_MAX))
			return false;
	return true;
}

// whether every member but the entity is within the range the header gives it, tested in the header's order
static qboolean SV_SoundValuesGood (const kp_sound_t *s)
{
	return SV_SoundIndexGood (s->sound)
		&& SV_SoundInRange (s->channel, 0, KP_SOUND_CHANNEL_MAX)
		&& SV_SoundInRange (s->volume, 0, 1)
		&& SV_SoundInRange (s->attenuation, 0, SV_SOUND_ATTENUATION_MAX)
		&& SV_SoundInRange (s->timeofs, SV_SOUND_TIMEOFS_MIN, SV_SOUND_TIMEOFS_MAX)
		&& (s->positioned == 0 || s->positioned == 1)
		&& (!s->positioned || SV_SoundOriginGood (s->origin))
		&& SV_SoundInRange (s->start_ms, 0, KP_SOUND_START_MAX_MS)
		&& (!s->lowpass_hz || SV_SoundInRange (s->lowpass_hz, KP_SOUND_LOWPASS_MIN, KP_SOUND_LOWPASS_MAX))
		&& SV_SoundInRange (s->dry, 0, KP_SOUND_DRY_MAX);
}

// the bytes of a library's record Start reads: as far as both its size and the server's record reach, cut back to a
// whole member (each member added after the first size is one 4-byte value)
static uint32_t SV_SoundReadSize (uint32_t size)
{
	uint32_t	n = size < sizeof(kp_sound_t) ? size : (uint32_t)sizeof(kp_sound_t);

	return n - n % (uint32_t)sizeof(int32_t);
}

// Start: the record's whole members within both sizes, checked in the header's order, then sent as gi.sound sends a
// sound, with the additions, when the frame has room for it
static int32_t KP_EXT_CALL SV_SoundStart (const kp_sound_t *sound)
{
	kp_sound_t		s;
	msgk_sound_t	out;

	if (!sound || sound->size < KP_SOUND_SIZE_MIN)
		return KP_SOUND_BAD_VALUE;
	memset (&s, 0, sizeof(s));
	memcpy (&s, sound, SV_SoundReadSize ((uint32_t)sound->size));	// size is at least KP_SOUND_SIZE_MIN here
	if (!SV_SoundEntityGood (s.entity))
		return KP_SOUND_BAD_ENTITY;
	if (!SV_SoundValuesGood (&s))
		return KP_SOUND_BAD_VALUE;
	if (!SV_SoundFits ((s.channel & CHAN_RELIABLE) != 0))
		return KP_SOUND_NO_ROOM;

	memset (&out, 0, sizeof(out));
	out.index = (uint32_t)s.sound;
	out.volume = s.volume;
	out.attenuation = s.attenuation;
	out.offset = s.timeofs;
	if (s.positioned)
	{
		out.flags = MSGK_SOUND_POSITIONED;
		VectorCopy (s.origin, out.origin);
	}
	out.start_ms = (uint32_t)s.start_ms;
	out.lowpass_hz = (uint32_t)s.lowpass_hz;
	out.dry = (uint32_t)s.dry;
	out.play_flags = s.flags & KP_SOUND_FLAGS_ALL;
	SV_SendSound (EDICT_NUM (s.entity), s.channel, &out);
	return KP_SOUND_OK;
}

static const kp_sound_draft1_t	sound_table = { sizeof(kp_sound_draft1_t), SV_SoundStart };

void SV_SoundRegister (void)
{
	SV_RegisterExtension (KP_SOUND_DRAFT1, &sound_table);
}

qboolean SV_SoundUsed (void)
{
	return SV_ExtensionRequested (KP_SOUND_DRAFT1);
}
