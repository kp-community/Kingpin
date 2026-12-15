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
 * cd_null.c: the CD audio interface (client/cdaudio.h) without a CD drive. The music still plays: as in
 * win32/cd_win.c, CDAudio_Play asks the Ogg music (client/snd_music.c) first and CDAudio_Stop stops it, and the `cd`
 * command hands play / loop / stop / pause / resume / info to it; what the music does not take (a track with no Ogg file,
 * nothing playing, the drive's own subcommands) prints "No CD in player.", as Windows does without a disc. The cvars the
 * Windows CD code registers are registered here too (cd_nocd is in the options menu and the config; the music reads
 * cd_loopcount and cd_looptrack).
 */
#include "../client/client.h"

static void CD_f (void)
{
	if (Cmd_Argc () < 2 || S_MusicCommand (Cmd_Argv (1), Cmd_Argv (2)))
		return;
	Com_Printf ("No CD in player.\n");
}

void CDAudio_Play (int track, qboolean looping)
{
	S_MusicPlay (track, looping);
}

void CDAudio_Stop (void)
{
	S_MusicStop ();
}

void CDAudio_Update (void)
{
}

int CDAudio_Init (void)
{
	Cvar_Get ("cd_nocd", "0", CVAR_ARCHIVE);
	Cvar_Get ("cd_loopcount", "4", 0);
	Cvar_Get ("cd_looptrack", "6", 0);
	Cmd_AddCommand ("cd", CD_f);
	return 0;
}

void CDAudio_Shutdown (void)
{
	S_MusicStop ();
}

void CDAudio_Activate (qboolean active)
{
}
