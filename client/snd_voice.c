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
// snd_voice.c -- a movement module's voices (snd_loc.h): each frame's voices of the client's own player
// (CL_ModulePresent) held in the set pool's voices (S_SetHoldVoice)
#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "snd_loc.h"

// the voices are not played yet: none is held and no entity's loop sound is left out

void S_UpdateModuleVoices (void)
{
}

int S_ModuleVoiceEntity (void)
{
	return 0;
}
