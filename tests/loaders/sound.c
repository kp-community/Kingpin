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
// the engine's sound loader inside the headless test host (kphost --loader-cases, tests/README.md, "The loader tests"):
// the `sound` loader runs S_LoadSound on a sound/ file of the case folder, as the mixer asks for a sound, and reports
// what the sound's cache holds: its length in samples, sample width, loop start, rate and whether it is stereo (the
// 1999 path for a mono 8 or 16 bit file, the float path for anything else), or the line the engine printed when it
// refused the file. The mixer's rate and the 8 bit setting are the host's (dma.speed, s_loadas8bit).
#include <stdio.h>
#include <string.h>
#include "../../client/client.h"
#include "../../client/snd_loc.h"

static char	console[1024];

static void Flush (int target, char *buffer)
{
	(void)target;
	(void)buffer;
}

// a message with the quotes and line ends made harmless
static const char *Quoted (const char *text)
{
	static char	quoted[1100];
	size_t		i;

	for (i = 0; text[i] && i + 1 < sizeof (quoted); i++)
		quoted[i] = (text[i] == '"' || text[i] == '\\' || text[i] == '\n') ? ' ' : text[i];
	quoted[i] = 0;
	return quoted;
}

// file: sound/NAME; the results file gets one line
void Loader_RunSound (FILE *results, const char *name, const char *file)
{
	sfx_t		sfx;
	sfxcache_t	*sc;

	memset (&sfx, 0, sizeof (sfx));
	snprintf (sfx.name, sizeof (sfx.name), "%s", file + strlen ("sound/"));
	console[0] = 0;
	Com_BeginRedirect (1, console, sizeof (console), Flush);
	sc = S_LoadSound (&sfx);
	Com_EndRedirect ();
	if (!sc)
	{
		fprintf (results, "result %s verdict=none msg=\"%s\"\n", name, Quoted (console));
		return;
	}
	fprintf (results, "result %s verdict=ok length=%d width=%d loopstart=%d speed=%d stereo=%d dmaspeed=%d\n", name,
		sc->length, sc->width, sc->loopstart, sc->speed, sc->stereo, dma.speed);
	Z_Free (sc);
}
