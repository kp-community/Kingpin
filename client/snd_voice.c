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
 * snd_voice.c: the voices of a movement module (qcommon/kpmovecode.h, client/cl_present.h), such as an engine, tyres and wind.
 *
 * Each frame, S_UpdateModuleVoices (from S_Update, before S_AddLoopSounds) asks CL_ModulePresent for the client's own player's voices and holds
 * each one in the set pool (S_SetHoldVoice, snd_setplay.c): looped, unspatialized, at the pitch and volume of the frame. A voice's sound is an
 * entry of the level's sound table that the level registered; it is loaded on demand as an entity's loop sound is, and a voice whose sound is
 * not in the table, does not load or has no samples is silent. A slot that is not held lets go (the pool does it when a frame passes without
 * the call). S_ModuleVoiceEntity names the entity whose own loop sound is one of the voices, which S_AddLoopSounds then leaves out for this
 * client, so the sound is not played twice.
 *
 * The pool mixes ahead (s_mixahead, 0.2 s by default): a change of pitch or volume is heard that much later.
 */
#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "snd_loc.h"
#include "cl_present.h"

static int	s_voice_entity;		// this frame's entity whose loop sound is a voice; 0: none

// the sound table's entry of a voice, loaded; NULL: silent
static sfx_t *S_VoiceSound (int index)
{
	sfx_t		*sfx;
	sfxcache_t	*sc;

	if (index <= 0 || index >= cl.num_sounds || !cl.sound_precache)
		return NULL;
	sfx = cl.sound_precache[index];
	if (!sfx)
		return NULL;
	sc = sfx->cache ? sfx->cache : S_LoadSound (sfx);
	if (!sc || sc->length <= 0)
		return NULL;
	return sfx;
}

void S_UpdateModuleVoices (void)
{
	clpresent_t	p;
	int			i, held = 0;

	s_voice_entity = 0;
	if (cls.state != ca_active || cl_paused->value || !cl.sound_prepped || !CL_ModulePresent (&p))
		return;
	for (i = 0; i < KPM_MAX_VOICES; i++)
	{
		sfx_t	*sfx = (p.on & (KPM_PRESENT_VOICE0 << i)) ? S_VoiceSound (p.voice[i].sound) : NULL;

		S_SetHoldVoice (i, sfx, p.voice[i].pitch, p.voice[i].volume);
		if (sfx)
			held++;
	}
	if (held)
		s_voice_entity = p.voice_entity;
}

int S_ModuleVoiceEntity (void)
{
	return s_voice_entity;
}
