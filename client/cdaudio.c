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
 * cdaudio.c: the CD audio interface (cdaudio.h) without a CD drive. The game asks for a CD track by number (the level's
 * configstring); the track plays from music/TrackNN.ogg or music/NN.ogg (snd_music.c). There is no `cd` command and no
 * audio-CD playback. The three cvars stay: cd_nocd is in the options menu and the config, and the music reads cd_loopcount
 * and cd_looptrack.
 */
#include "client.h"

void CDAudio_Play (int track, qboolean looping)
{
	S_MusicPlay (track, looping);
}

void CDAudio_Stop (void)
{
	S_MusicStop ();
}

int CDAudio_Init (void)
{
	Cvar_Get ("cd_nocd", "0", CVAR_ARCHIVE);
	Cvar_Get ("cd_loopcount", "4", 0);
	Cvar_Get ("cd_looptrack", "6", 0);
	return 0;
}

void CDAudio_Shutdown (void)
{
	S_MusicStop ();
}
