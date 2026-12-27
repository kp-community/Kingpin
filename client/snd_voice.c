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
 * client while one of the voices plays that sound, so the sound is not played twice.
 *
 * A voice's sound may change from one frame to the next (the entity's loop sound or the movement value changed). The pool then starts the new
 * sound at the same share of its loop as the old one had reached and cross-fades the two (SET_HOLD_FADE_MS), so the change does not click. A change
 * that comes while the last one still fades waits for it, the old sound playing on unchanged meanwhile.
 *
 * The pool mixes ahead (s_mixahead, 0.2 s by default): a change of pitch or volume is heard that much later.
 */
#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "snd_loc.h"
#include "cl_present.h"

static int	s_voice_entity;		// this frame's entity whose loop sound is a voice; 0: none

// the sound table's entry of a voice (the pool loads it, and plays nothing of one with no samples); NULL: silent
static sfx_t *S_VoiceSound (int index)
{
	if (index <= 0 || index >= cl.num_sounds || !cl.sound_precache)
		return NULL;
	return cl.sound_precache[index];
}

// voice i's sound, when the voice is on and its sound loads; NULL: silent
static sfx_t *S_VoicePlays (const clpresent_t *p, int i)
{
	if (!(p->on & (KPM_PRESENT_VOICE0 << i)))
		return NULL;
	return S_VoiceSound (p->voice[i].sound);
}

// the guards of S_AddLoopSounds apply; with any of them, or no module, every voice is let go
void S_UpdateModuleVoices (void)
{
	clpresent_t	p;
	int			i, entity_sound = 0;
	qboolean	present;

	s_voice_entity = 0;
	present = cls.state == ca_active && !cl_paused->value && cl.sound_prepped && CL_ModulePresent (&p);
	if (present && p.voice_entity)
		entity_sound = cl_entities[p.voice_entity].current.sound;
	for (i = 0; i < KPM_MAX_VOICES; i++)
	{
		sfx_t	*sfx = present ? S_VoicePlays (&p, i) : NULL;

		if (S_SetHoldVoice (i, sfx, present ? p.voice[i].pitch : 1.0f, present ? p.voice[i].volume : 0.0f)
			&& entity_sound && p.voice[i].sound == entity_sound)
			s_voice_entity = p.voice_entity;
	}
}

int S_ModuleVoiceEntity (void)
{
	return s_voice_entity;
}
