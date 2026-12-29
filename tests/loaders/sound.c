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
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../client/client.h"
#include "../../client/snd_loc.h"
#include "../../client/cl_sys.h"
#include "assets.h"

static char	console[1024];

static void Flush (int target, char *buffer)
{
	(void)target;
	(void)buffer;
}

const char *QuotedText (const char *text);	// cmapcase.c: a message with the quotes and line ends made harmless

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
		fprintf (results, "result %s verdict=none msg=\"%s\"\n", name, QuotedText (console));
		return;
	}
	fprintf (results, "result %s verdict=ok length=%d width=%d loopstart=%d speed=%d stereo=%d dmaspeed=%d\n", name,
		sc->length, sc->width, sc->loopstart, sc->speed, sc->stereo, dma.speed);
	Z_Free (sc);
}

// ---- the sound loader thread and the asset sources (qcommon/kpassets.h, tests/loaders/assets.c) ----

typedef struct
{
	snd_load_t	ld;
	char		name[MAX_QPATH];
	sfxcache_t	*cache;
	qboolean	refused;
	atomic_int	done;
} threadload_t;

static void LoadThread (void *arg)
{
	threadload_t	*t = arg;

	Assets_ThisIsAThread ();
	t->cache = S_LoadSoundThread (&t->ld, t->name, &t->refused);
	atomic_store (&t->done, 1);
}

// The sound the case names (args sound=sound/NAME) loaded as s_async loads it, with the asset sources the spec lays down
// (paths below main): once by the loader's own function on a thread of its own, which says whether the walk met a module
// source before a hit (onmain: the thread's load is dropped), what it logged and whether it called a source; then through
// the queue, the thread and S_AsyncUpdate as a sound played in a game is, with what the main thread made of it
void Loader_RunSoundAsync (FILE *results, const char *name, const char *sound, const char *spec)
{
	static char	console[2048];
	char		stats[160];
	threadload_t	*t = calloc (1, sizeof (*t));
	void		*thread;
	sfx_t		*sfx;
	cvar_t		*async = Cvar_Get ("s_async", "0", 0);
	char		saved[32];
	int			saved_state = cls.state;

	if (!t)
		return;
	snprintf (t->name, sizeof (t->name), "%s", sound + strlen ("sound/"));
	if (spec[0])
		Assets_Setup (spec, "main");
	Com_BeginRedirect (1, console, sizeof (console), Flush);
	thread = Sys_ThreadStart (LoadThread, t);
	if (thread)
	{
		while (!atomic_load (&t->done))
			Sys_SleepMs (1);
		Sys_ThreadRelease (thread);
	}
	fprintf (results, "result %s verdict=ok how=%s tlength=%d tloop=%d tlog=%d", name, t->ld.onmain ? "onmain" : t->cache ? "loaded" : "none",
		t->cache ? ((sfxcache_t *)t->cache)->length : -1, t->cache ? ((sfxcache_t *)t->cache)->loopstart : -1, t->ld.loglen);
	free (t->cache);

	snprintf (saved, sizeof (saved), "%s", async->string);
	Cvar_Set ("s_async", "1");
	cls.state = ca_active;
	sfx = S_RegisterSound (t->name);
	if (sfx)
	{
		S_StartSound (NULL, 5, 0, sfx, 1, 1, 0);
		S_AsyncWait ();
		S_AsyncUpdate ();
	}
	fprintf (results, " length=%d loopstart=%d speed=%d width=%d", sfx && sfx->cache ? sfx->cache->length : -1,
		sfx && sfx->cache ? sfx->cache->loopstart : -1, sfx && sfx->cache ? sfx->cache->speed : -1,
		sfx && sfx->cache ? sfx->cache->width : -1);
	S_StopAllSounds ();
	cls.state = saved_state;
	Cvar_Set ("s_async", saved);
	Com_EndRedirect ();
	if (spec[0])
	{
		Assets_Stats (stats, sizeof (stats));
		fprintf (results, "%s", stats);
		Assets_Teardown ();
		FS_SetGamedir ("");
	}
	fprintf (results, " console=\"%s\"\n", QuotedText (console));
	free (t);
}

// The sound sound= registered as a module registers one (S_RegisterSound) and loaded under the asset sources assets= lays down,
// then the host's spec becomes then and KP_AssetSourcesReassemble is called, with a map in play when map is set. What the sound
// holds is written before the call, right after it, and once it is started (the handle is the one the registration gave):
// the data's length (-1: none), and whether it was refused; what the call returned and printed
void Loader_RunSoundReassemble (FILE *results, const char *name, const char *sound, const char *spec, const char *then,
	qboolean map)
{
	static char	console[2048];
	char		stats[160], saved[32];
	cvar_t		*async = Cvar_Get ("s_async", "0", 0);
	int			saved_state = cls.state, returned, len[3], refused[3];
	sfx_t		*sfx;

	snprintf (saved, sizeof (saved), "%s", async->string);
	Cvar_Set ("s_async", "0");
	Assets_Setup (spec, "main");
	console[0] = 0;
	Com_BeginRedirect (1, console, sizeof (console), Flush);
	sfx = S_RegisterSound ((char *)sound + strlen ("sound/"));
	if (!sfx)
	{
		Com_EndRedirect ();
		fprintf (results, "result %s verdict=none msg=\"no sound\"\n", name);
		Assets_Teardown ();
		return;
	}
	S_LoadSound (sfx);
	len[0] = sfx->cache ? sfx->cache->length : -1;
	refused[0] = sfx->kp_refused;

	Cvar_Set ("host_assets", (char *)then);
	if (map)
		cls.state = ca_active;
	returned = KP_AssetSourcesReassemble ();
	len[1] = sfx->cache ? sfx->cache->length : -1;
	refused[1] = sfx->kp_refused;

	cls.state = ca_active;
	S_StartSound (NULL, 5, 0, sfx, 1, 1, 0);
	len[2] = sfx->cache ? sfx->cache->length : -1;
	refused[2] = sfx->kp_refused;
	S_StopAllSounds ();
	cls.state = saved_state;
	cl.map_check = false;
	Com_EndRedirect ();
	fprintf (results, "result %s verdict=ok returned=%d before=%d after=%d started=%d refused=%d%d%d same=%d", name, returned,
		len[0], len[1], len[2], refused[0], refused[1], refused[2], S_RegisterSound ((char *)sound + strlen ("sound/")) == sfx);
	Assets_Stats (stats, sizeof (stats));
	fprintf (results, "%s console=\"%s\"\n", stats, QuotedText (console));
	Assets_Teardown ();
	FS_SetGamedir ("");
	Cvar_Set ("s_async", saved);
}

// The sound a player's model gives (S_RegisterSexedSound, with custom model sounds on) before and after a reassembly that brings
// sound/actors/player/<model>/<base>: the existence of the model's sound is cached, and the reassembly clears the cache. then is
// the spec after the call; what it returned and the names of the two sounds are written
struct sfx_s *S_RegisterSexedSound (entity_state_t *ent, char *base);	// snd_dma.c; not in sound.h

void Loader_RunSoundModel (FILE *results, const char *name, const char *spec, const char *then)
{
	static const char	base[] = "*pain25_1.wav";
	char		before[MAX_QPATH], after[MAX_QPATH];
	int			returned;
	entity_state_t	ent;
	cvar_t		*models = Cvar_Get ("s_models", "1", 0);
	char		saved[32];

	snprintf (saved, sizeof (saved), "%s", models->string);
	Cvar_Set ("s_models", "1");
	Assets_Setup (spec, "main");
	memset (&ent, 0, sizeof (ent));
	ent.number = 1;
	strcpy (cl.configstrings[CS_PLAYERSKINS], "bob\\mdlx/skin");
	snprintf (before, sizeof (before), "%s", S_RegisterSexedSound (&ent, (char *)base)->name);
	Cvar_Set ("host_assets", (char *)then);
	returned = KP_AssetSourcesReassemble ();
	snprintf (after, sizeof (after), "%s", S_RegisterSexedSound (&ent, (char *)base)->name);
	cl.configstrings[CS_PLAYERSKINS][0] = 0;
	cl.map_check = false;
	fprintf (results, "result %s verdict=ok returned=%d before=%s after=%s\n", name, returned, before, after);
	Assets_Teardown ();
	FS_SetGamedir ("");
	Cvar_Set ("s_models", saved);
}
