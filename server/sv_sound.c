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
// The table is offered at start-up. Start answers UNAVAILABLE: the server does not serve the call yet. Whether the
// loaded library has looked the extension up decides whether a level declares kp.sound's KP_sound fields. Called on
// the main thread only.

#include "server.h"
#include "../game/kp_sound.h"

static int32_t KP_EXT_CALL SV_SoundStart (const kp_sound_t *sound)
{
	return KP_SOUND_UNAVAILABLE;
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
