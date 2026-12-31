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
// unit tests of the stock channels' allocation (client/snd_dma.c, S_PickChannel): how many sounds play at once, and
// which one a new sound cuts when every channel is taken
#include "acutest.h"
#include "../../client/client.h"
#include "../../client/snd_loc.h"
#include "fakes.h"

#define FIRST_ENTITY	2			// the first entity that makes a sound; entity 1 is the listener's own
#define SOUNDS			64			// how many sounds must play at once: one for each stock channel

// empty stand-ins for what snd_dma.c takes from the client and the other sound files; S_PickChannel calls none of the
// functions
client_state_t	cl;
client_static_t	cls;
centity_t		cl_entities[MAX_EDICTS];
entity_state_t	cl_parse_entities[MAX_PARSE_ENTITIES];
cvar_t			*cl_paused;
cvar_t			*cl_physical_memory;

qboolean CL_AnimMuted (const char *sound) { return false; }
void CL_CopyString (char *dst, const char *src, int size) { }
qboolean CL_DemoGoingBack (void) { return false; }
void CL_GetEntitySoundOrigin (int ent, vec3_t org) { }
void Cmd_AddCommand (char *cmd_name, xcommand_t function) { }
void Cmd_RemoveCommand (char *cmd_name) { }
int Cmd_Argc (void) { return 0; }
char *Cmd_Argv (int arg) { return ""; }
void Com_DPrintfArea (int area, char *fmt, ...) { }
cvar_t *Cvar_ForceSet (char *var_name, char *value) { return NULL; }
char *FS_Gamedir (void) { return "."; }
int FS_LoadFile (char *path, void **buffer) { return -1; }
qboolean FS_NameInGame (const char *name) { return false; }
FILE *FS_fopen (const char *path, const char *mode) { return NULL; }
qboolean SNDDMA_Init (void) { return false; }
int SNDDMA_GetDMAPos (void) { return 0; }
void SNDDMA_Shutdown (void) { }
void SNDDMA_BeginPainting (void) { }
void SNDDMA_Submit (void) { }
void S_AsyncFatal (const char *msg) { }
void S_AsyncFlush (void) { }
qboolean S_AsyncIsLoader (void) { return false; }
qboolean S_AsyncQueue (vec3_t origin, int entnum, int entchannel, sfx_t *sfx, float fvol, float attenuation, float timeofs) { return false; }
void S_AsyncShutdown (void) { }
void S_AsyncUpdate (void) { }
void S_EventClockSample (void) { }
void S_InitScaletable (void) { }
sfxcache_t *S_LoadSound (sfx_t *s) { return NULL; }
int S_ModuleVoiceEntity (void) { return 0; }
void S_MusicFill (int endtime) { }
void S_PaintChannels (int endtime) { }
void S_ReverbStop (void) { }
struct sfx_s *S_ScaleSfx (struct sfx_s *sfx, float scale) { return sfx; }
void S_SetInit (void) { }
void S_SetLoopNote (sfx_t *sfx) { }
void S_SetRegistration (void) { }
void S_SetStockStart (int entnum, int entchannel) { }
void S_SetStopAll (void) { }
void S_SetTrigger (vec3_t origin, int entnum, int entchannel, sfx_t *sfx, float fvol, float attenuation, float timeofs) { }
void S_SetUpdate (void) { }
void S_UpdateModuleVoices (void) { }
void Z_Free (void *ptr) { }
void (*snd_fatal) (const char *msg);

static sfx_t	sfx;

// empties every channel and sets the painted time to 0
static void channels_reset (void)
{
	memset (channels, 0, sizeof(channels));
	memset (&sfx, 0, sizeof(sfx));
	sfx.kp_scale = 1;		// not a pitch copy, which S_PickChannel would free with its channel
	paintedtime = 0;
}

// starts a sound of entity entnum on its channel 1 that plays until sample end, filling the channel as S_IssuePlaysound
// does; returns the channel
static channel_t *sound_start (int entnum, int end)
{
	channel_t	*ch = S_PickChannel (entnum, 1);

	if (ch)
	{
		ch->sfx = &sfx;
		ch->entnum = entnum;
		ch->entchannel = 1;
		ch->end = end;
	}
	return ch;
}

// sounds from different entities, started together, each get a channel of their own: none cuts another
static void test_sounds_at_once (void)
{
	channel_t	*ch[SOUNDS];
	int			i;

	channels_reset ();
	for (i = 0 ; i < SOUNDS ; i++)
		ch[i] = sound_start (FIRST_ENTITY + i, 1000 + i);
	for (i = 0 ; i < SOUNDS ; i++)
		TEST_CHECK_ (ch[i] && ch[i]->entnum == FIRST_ENTITY + i, "sound %i still plays", i + 1);
}

// with every channel taken, one more sound cuts the one nearest its end (here a channel in the middle, not the first)
static void test_full_cuts_nearest_end (void)
{
	channel_t	*nearest = NULL;
	int			i;

	channels_reset ();
	for (i = 0 ; i < SOUNDS ; i++)
	{
		if (i == SOUNDS / 2)
			nearest = sound_start (FIRST_ENTITY + i, 1000);
		else
			sound_start (FIRST_ENTITY + i, 2000 + i);
	}
	TEST_ASSERT (nearest != NULL);
	TEST_CHECK (sound_start (FIRST_ENTITY + SOUNDS, 3000) == nearest);
	TEST_CHECK (nearest->entnum == FIRST_ENTITY + SOUNDS);
}

TEST_LIST = {
	{ "sounds_at_once", test_sounds_at_once },
	{ "full_cuts_nearest_end", test_full_cuts_nearest_end },
	{ NULL, NULL }
};
