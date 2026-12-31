/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// snd_dma.c -- main control for any streaming sound output device

#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <inttypes.h>

#include "client.h"
#include "snd_loc.h"
#include "snd_codec.h"

void S_Play(void);
void S_SoundList(void);
void S_Update_();
void S_StopAllSounds(void);
static void S_StopVoices (void);


// =======================================================================
// Internal sound data & structures
// =======================================================================

// only begin attenuating sound volumes when outside the FULLVOLUME range
#define		SOUND_FULLVOLUME	80

#define		SOUND_LOOPATTENUATE	0.003

#define		SND_KEPT_RELEASE_MS	20		// a kept loop displaced by a nearer one fades out over this time
#define		SND_LOOP_VOLUME_MAX	255		// one loop sound's volume a side, at most, however many entities play it

int			s_registration_sequence;

channel_t   channels[MAX_CHANNELS];

qboolean	snd_initialized = false;
int			sound_started=0;
static qboolean	s_commands_added;	// S_Init added its commands; they stay when the device fails to start

dma_t		dma;

vec3_t		listener_origin;
vec3_t		listener_forward;
vec3_t		listener_right;
vec3_t		listener_up;

qboolean	s_registering;

int			soundtime;		// sample PAIRS
int   		paintedtime; 	// sample PAIRS

const snd_listener_t	*s_listener;

// during registration it is possible to have more sounds
// than could actually be referenced during gameplay,
// because we don't want to free anything until we are
// sure we won't need it.

// The sounds are in blocks of SFX_BLOCK, made as names are registered, at addresses that never change and that are
// never freed (a stale sfx_t * after snd_restart points at zeroed memory): S_Shutdown zeroes them and they are reused.
// S_SfxAt and S_SfxSlot run on the main thread only; the loader thread reads sfx->name through a pointer it was given.
#define		SFX_BLOCK		512
static sfx_t	**sfx_blocks;		// the blocks, in order; the array of pointers may move, the blocks do not
static int		num_sfx_blocks;
int			num_sfx;

#define		MAX_PLAYSOUNDS	128
playsound_t	s_playsounds[MAX_PLAYSOUNDS];
playsound_t	s_freeplays;
playsound_t	s_pendingplays;

int			s_beginofs;

cvar_t		*s_volume;
cvar_t		*s_testsound;
cvar_t		*s_loadas8bit;
cvar_t		*s_khz;
cvar_t		*s_show;
cvar_t		*s_mixahead;
cvar_t		*s_reverb_delay;
cvar_t		*s_reverb_count;
cvar_t		*s_reverb_volscale;
cvar_t		*s_reverb_test;
cvar_t		*s_reverb;			// 0: no reverb, 1: the echoes of s_reverb_test (Kingpin 1.21), 2 and up (the default): the room reverb (snd_reverb.c)
cvar_t		*s_async;		// sounds load on a thread (snd_async.c), as the community patch
cvar_t		*s_skip_silence;


int		s_rawend;
portable_samplepair_t	s_rawsamples[MAX_RAW_SAMPLES];


/*
===============================================================================

s_capture: the mixer's output into a WAV file

While `s_capture FILE` is set, every sample pair the mixer paints is appended to FILE (in the game directory) as 16-bit stereo PCM
at the mixer rate, clamped exactly as S_TransferPaintBuffer clamps it for the device, and FILE.log gets one line per sound that
starts (painted time, volume, attenuation, entity, channel, name). The mixer's clock then comes from the client's frame time
(cls.frametime, which `fixedtime` makes exact) instead of the device's play position, so a timedemo with fixedtime paints the
same samples at the same times on every run and on every build: two captures are compared byte for byte. The device still
plays what is painted (out of step with real time, which is expected). Setting the cvar to "" closes the file. The header
is rewritten after every block, so a capture whose game is killed is still a valid WAV file.
===============================================================================
*/
cvar_t		*s_capture;
cvar_t		*s_models;		// custom model sounds (S_RegisterSexedSound)
static FILE	*s_capfile;
static FILE	*s_caplog;
static unsigned	s_capbytes;
static double	s_capclock;		// the virtual device position (sample pairs) while capturing
qboolean	s_capturing;

static void S_CapPut32 (byte *p, unsigned v)
{
	p[0] = v & 255; p[1] = (v >> 8) & 255; p[2] = (v >> 16) & 255; p[3] = v >> 24;
}

static void S_CaptureHeader (void)
{
	byte	h[44];

	memcpy (h, "RIFF", 4);
	S_CapPut32 (h + 4, 36 + s_capbytes);
	memcpy (h + 8, "WAVEfmt ", 8);
	S_CapPut32 (h + 16, 16);
	h[20] = 1; h[21] = 0;		// PCM
	h[22] = 2; h[23] = 0;		// stereo
	S_CapPut32 (h + 24, dma.speed);
	S_CapPut32 (h + 28, dma.speed * 4);
	h[32] = 4; h[33] = 0;
	h[34] = 16; h[35] = 0;
	memcpy (h + 36, "data", 4);
	S_CapPut32 (h + 40, s_capbytes);
	fseek (s_capfile, 0, SEEK_SET);
	fwrite (h, 1, 44, s_capfile);
	fseek (s_capfile, 0, SEEK_END);
}

static void S_CaptureClose (void)
{
	if (s_capfile)
	{
		S_CaptureHeader ();
		fclose (s_capfile);
		Com_Printf ("s_capture: closed, %u sample pairs\n", s_capbytes / 4);
	}
	if (s_caplog)
		fclose (s_caplog);
	s_capfile = NULL;
	s_caplog = NULL;
	s_capturing = false;
}

// once a frame: opens or closes the capture when the cvar changed, and advances the virtual clock
static void S_CaptureFrame (void)
{
	char	path[MAX_OSPATH];

	if (s_capture->modified)
	{
		s_capture->modified = false;
		S_CaptureClose ();
		if (s_capture->string[0])
		{
			Com_sprintf (path, sizeof(path), "%s/%s", FS_Gamedir (), s_capture->string);
			s_capfile = FS_fopen (path, "wb");
			if (!s_capfile)
			{
				Com_Printf ("s_capture: cannot write %s\n", path);
				return;
			}
			Com_sprintf (path, sizeof(path), "%s/%s.log", FS_Gamedir (), s_capture->string);
			s_caplog = FS_fopen (path, "w");
			s_capbytes = 0;
			S_CaptureHeader ();
			s_capclock = soundtime;
			s_capturing = true;
			Com_Printf ("s_capture: writing %s/%s (%i Hz, the mixer clock follows the frame time)\n", FS_Gamedir (), s_capture->string, dma.speed);
		}
	}
	if (s_capturing)
		s_capclock += cls.frametime * dma.speed;
}

// S_PaintChannels: the block about to be transferred
void S_CaptureWrite (portable_samplepair_t *pb, int count)
{
	short	out[2 * 512];
	int		i, n, k, val;

	if (!s_capfile)
		return;
	if (!s_capbytes)
		Com_Printf ("s_capture: the first sample is painted time %i\n", paintedtime);	// log times -> sample numbers of the file
	while (count > 0)
	{
		n = count > 512 ? 512 : count;
		for (i = 0; i < n; i++)
			for (k = 0; k < 2; k++)
			{
				val = (k ? pb[i].right : pb[i].left) >> 8;
				if (val > 0x7fff)
					val = 0x7fff;
				else if (val < (short)0x8000)
					val = (short)0x8000;
				out[i * 2 + k] = val;
			}
		fwrite (out, 4, n, s_capfile);
		s_capbytes += n * 4;
		pb += n;
		count -= n;
	}
	S_CaptureHeader ();
	if (s_caplog)
		fflush (s_caplog);	// the harness kills the game at the end of a timedemo
}

static void S_CaptureLog (playsound_t *ps)
{
	if (s_caplog)
		fprintf (s_caplog, "%i vol %g attn %g ent %i chan %i %s\n", paintedtime, ps->volume, ps->attenuation, ps->entnum, ps->entchannel,
			ps->sfx ? ps->sfx->name : "?");
}

// a set voice's start (the stock line's fields, then the set's: snd_setplay.c)
void S_CaptureLogLine (const char *line)
{
	if (s_caplog)
		fprintf (s_caplog, "%s\n", line);
}


// ====================================================================
// User-setable variables
// ====================================================================


void S_SoundInfo_f(void)
{
	if (!sound_started)
	{
		Com_Printf ("sound system not started\n");
		return;
	}
	
    Com_Printf("%5d stereo\n", dma.channels - 1);
    Com_Printf("%5d samples\n", dma.samples);
    Com_Printf("%5d samplepos\n", dma.samplepos);
    Com_Printf("%5d samplebits\n", dma.samplebits);
    Com_Printf("%5d submission_chunk\n", dma.submission_chunk);
    Com_Printf("%5d speed\n", dma.speed);
    Com_Printf("0x%" PRIxPTR " dma buffer\n", (uintptr_t)dma.buffer);
}



// the resampler (snd_codec.c) stops the game this way when it runs out of memory
static void S_CodecFatal (const char *msg)
{
	if (S_AsyncIsLoader ())
		S_AsyncFatal (msg);		// the main thread stops the game
	Com_Error (ERR_FATAL, "%s", msg);
}

/*
================
S_DeviceSpeed

The device rate for s_khz. 1999 set 44100 for s_khz 44 and then overwrote it with 11025 (an "if" where an "else if"
belonged); 48 is new. Kingpin's reverb (CL_UpdateReverb) stays a 22 kHz-only effect, as in 1999.
================
*/
int S_DeviceSpeed (void)
{
	if (s_khz->value == 48)
		return 48000;
	if (s_khz->value == 44)
		return 44100;
	if (s_khz->value == 22)
		return 22050;
	return 11025;
}

/*
================
S_RemoveCommands

Removes the commands S_Init adds
================
*/
static void S_RemoveCommands (void)
{
	if (!s_commands_added)
		return;
	s_commands_added = false;

	Cmd_RemoveCommand("play");
	Cmd_RemoveCommand("stopsound");
	Cmd_RemoveCommand("soundlist");
	Cmd_RemoveCommand("soundinfo");
	Cmd_RemoveCommand("s_setlist");
	Cmd_RemoveCommand("s_setplay");
}

/*
================
S_Init
================
*/
// Shutdown sound engine
void S_Init (void)
{
	cvar_t	*cv;

	snd_fatal = S_CodecFatal;
	Com_Printf("\n------- sound initialization -------\n");

	cv = Cvar_Get ("s_initsound", "1", 0);
	if (!cv->value)
		Com_Printf ("not initializing.\n");
	else
	{
		s_volume = Cvar_Get ("s_volume", "0.7", CVAR_ARCHIVE);
		if (cl_physical_memory->value < 128.0f)
		{
			// Kingpin: low memory machines default to 8 bit, 11 kHz sound
			s_loadas8bit = Cvar_Get ("s_loadas8bit", "1", 0);
			s_khz = Cvar_Get ("s_khz", "11", 0);
			Cvar_ForceSet ("s_loadas8bit", "1");
			Cvar_ForceSet ("s_khz", "11");
		}
		else
		{
			s_loadas8bit = Cvar_Get ("s_loadas8bit", "0", 0);
			s_khz = Cvar_Get ("s_khz", "22", 0);
		}
		s_mixahead = Cvar_Get ("s_mixahead", "0.2", CVAR_ARCHIVE);
		s_show = Cvar_Get ("s_show", "0", 0);
		s_testsound = Cvar_Get ("s_testsound", "0", 0);
		s_reverb_delay = Cvar_Get ("s_reverb_delay", "1500", 0);
		s_reverb_count = Cvar_Get ("s_reverb_count", "4", 0);
		s_reverb_volscale = Cvar_Get ("s_reverb_volscale", "0.4", 0);
		s_reverb_test = Cvar_Get ("s_reverb_test", "0", 0);
		s_reverb = Cvar_Get ("s_reverb", "2", CVAR_ARCHIVE);
		s_capture = Cvar_Get ("s_capture", "", 0);
		s_async = Cvar_Get ("s_async", "1", 0);	// as the community patch (not saved): 0 = the loader thread is not used
		s_models = Cvar_Get ("s_models", "1", CVAR_ARCHIVE);	// as the community patch's "custom model sounds"
		s_skip_silence = Cvar_Get ("s_skip_silence", "0", CVAR_ARCHIVE);
		S_SpatialInit ();				// s_doppler, s_spatial_eq
		s_capture->modified = true;		// a +set s_capture on the command line starts with the first frame
		S_SetInit ();					// sound sets (s_sets, the set voice pool)

		Cmd_AddCommand("play", S_Play);
		Cmd_AddCommand("stopsound", S_StopAllSounds);
		Cmd_AddCommand("soundlist", S_SoundList);
		Cmd_AddCommand("soundinfo", S_SoundInfo_f);
		s_commands_added = true;

		if (!SNDDMA_Init())
			return;

		S_InitScaletable ();

		sound_started = 1;
		num_sfx = 0;

		soundtime = 0;
		paintedtime = 0;

		Com_DPrintf ("sound sampling rate: %i\n", dma.speed);
		// the device in one structured event (the init steps are debug)
		KPLOG (LA_SOUND, LL_DEBUG, "sound.init", "rate=%d bits=%d channels=%d", dma.speed, dma.samplebits, dma.channels);

		S_StopAllSounds ();
	}

	Com_Printf("------------------------------------\n");
}


// =======================================================================
// Shutdown sound engine
// =======================================================================

void S_Shutdown(void)
{
	int		i;
	sfx_t	*sfx;

	S_RemoveCommands ();

	if (!sound_started)
		return;

	S_AsyncFlush ();			// the loader thread uses no sound after this
	S_AsyncShutdown ();
	S_StopVoices ();
	S_CaptureClose ();
	SNDDMA_Shutdown();

	sound_started = 0;

	// free all sounds
	S_SetRegistration ();		// the sets first (they point at sounds)
	for (i=0 ; i < num_sfx ; i++)
	{
		sfx = S_SfxAt (i);
		if (!sfx->name[0])
			continue;
		if (sfx->cache)
			Z_Free (sfx->cache);
		memset (sfx, 0, sizeof(*sfx));
	}

	num_sfx = 0;
}


// =======================================================================
// Load a sound
// =======================================================================

// the sound at index i, 0 <= i < num_sfx (every loop over the table)
sfx_t *S_SfxAt (int i)
{
	return &sfx_blocks[i / SFX_BLOCK][i % SFX_BLOCK];
}

// the slot a new sound name takes: an empty one, or the next past num_sfx, in a new block when the blocks are all
// used; -1 when there is no memory for a block
static int S_SfxSlot (void)
{
	int		i;

	for (i=0 ; i < num_sfx ; i++)
		if (!S_SfxAt (i)->name[0])
			return i;
	if (num_sfx == num_sfx_blocks * SFX_BLOCK)
	{
		sfx_t	**blocks = realloc (sfx_blocks, (num_sfx_blocks + 1) * sizeof(*blocks));
		sfx_t	*block;

		if (!blocks)
			return -1;
		sfx_blocks = blocks;
		block = calloc (SFX_BLOCK, sizeof(*block));
		if (!block)
			return -1;
		sfx_blocks[num_sfx_blocks++] = block;
	}
	return num_sfx;
}

// frees every sound the current registration has not registered (while a map registers its sounds: the earlier map's)
// and detaches every set, which is read again as its sound loads
static void S_DropUnregistered (void)
{
	int		i;
	sfx_t	*sfx;

	S_AsyncFlush ();
	S_SetRegistration ();	// every set is read again (the load loop of S_EndRegistration attaches them)
	for (i=0 ; i < num_sfx ; i++)
	{
		sfx = S_SfxAt (i);
		if (!sfx->name[0] || sfx->registration_sequence == s_registration_sequence)
			continue;
		if (sfx->cache)	// it is possible to have a leftover
			Z_Free (sfx->cache);	// from a server that didn't finish loading
		memset (sfx, 0, sizeof(*sfx));
	}
}

/*
==================
S_FindName

==================
*/
sfx_t *S_FindName (char *name, qboolean create)
{
	int		i;
	sfx_t	*sfx;

	if (!name)
		Com_Error (ERR_FATAL, "S_FindName: NULL\n");
	// a name from a server, a demo or a file: an empty or over-long one is no sound
	if (!name[0])
	{
		Com_Printf ("WARNING: empty sound name ignored\n");
		return NULL;
	}
	if (strlen(name) >= MAX_QPATH)
	{
		Com_Printf ("WARNING: sound name too long, ignored: %s\n", name);
		return NULL;
	}

	// see if already loaded
	for (i=0 ; i < num_sfx ; i++)
		if (!strcmp(S_SfxAt (i)->name, name))
			return S_SfxAt (i);

	if (!create)
		return NULL;

	// a table that cannot grow (no memory) while a map registers its sounds first drops the earlier map's sounds, as the
	// end of the registration does; a name that still has no slot is not loaded
	i = S_SfxSlot ();
	if (i < 0 && s_registering)
	{
		S_DropUnregistered ();
		i = S_SfxSlot ();
	}
	if (i < 0)
	{
		Com_Printf ("WARNING: no memory for the sound table (%i sounds), %s is not loaded\n", num_sfx, name);
		return NULL;
	}
	if (i == num_sfx)
		num_sfx++;

	sfx = S_SfxAt (i);
	memset (sfx, 0, sizeof(*sfx));
	strcpy (sfx->name, name);
	sfx->registration_sequence = s_registration_sequence;

	return sfx;
}

/*
S_FindName for a set's layer and `use` names, NULL without a message when the table is full (the set parser reports
the set as rejected). The name is checked by the set parser (under MAX_QPATH, not empty).
*/
sfx_t *S_FindNameTry (char *name)
{
	sfx_t	*sfx = S_FindName (name, false);

	if (sfx || S_SfxSlot () < 0)
		return sfx;
	return S_FindName (name, true);
}


/*
=====================
S_BeginRegistration

=====================
*/
static void S_ModelSoundsClear (void);

void S_BeginRegistration (void)
{
	S_AsyncFlush ();			// the sounds of the last map are freed
	S_ModelSoundsClear ();		// a map (or game directory) change may bring other files
	s_registration_sequence++;
	s_registering = true;
}

/*
==================
S_RegisterSound

==================
*/
sfx_t *S_RegisterSound (char *name)
{
	sfx_t	*sfx;

	if (!sound_started)
		return NULL;

	sfx = S_FindName (name, true);
	if (!sfx)
		return NULL;
	sfx->registration_sequence = s_registration_sequence;

	// the sound is loaded when it is first played (S_StartSound), or by S_EndRegistration

	return sfx;
}


/*
=====================
S_LoadAllSounds

Loads the data of every named sound that is not loaded; the main thread reads each from the file system. How many it loaded
(0 with no sound started)
=====================
*/
int S_LoadAllSounds (void)
{
	int		i, loaded = 0, had;
	sfx_t	*sfx;

	if (!sound_started)
		return 0;
	for (i=0 ; i < num_sfx ; i++)
	{
		sfx = S_SfxAt (i);
		if (!sfx->name[0])
			continue;
		had = sfx->cache != NULL;
		if (S_LoadSound (sfx) && !had)
			loaded++;
	}
	return loaded;
}

/*
=====================
S_EndRegistration

=====================
*/
void S_EndRegistration (void)
{
	int		i;
	sfx_t	*sfx;
	int		size;

	S_DropUnregistered ();	// free any sounds not from this registration sequence

	// make sure the others are paged in
	for (i=0 ; i < num_sfx ; i++)
	{
		sfx = S_SfxAt (i);
		if (sfx->cache)
		{
			size = sfx->cache->length*sfx->cache->width;
			Com_PageInMemory ((byte *)sfx->cache, size);
		}
	}

	S_LoadAllSounds ();	// load everything in

	s_registering = false;
}

/*
=====================
S_FreeSounds

Frees the data and the sets of every sound and the model sounds' cache; the names stay, and each sound loads again when it next plays
=====================
*/
void S_FreeSounds (void)
{
	int		i;
	sfx_t	*sfx;

	if (!sound_started)
		return;

	S_AsyncFlush ();
	S_ModelSoundsClear ();		// the model sounds' existence may be another answer from the new files
	S_SetRegistration ();
	for (i=0 ; i < num_sfx ; i++)
	{
		sfx = S_SfxAt (i);
		if (sfx->cache)
		{
			Z_Free (sfx->cache);
			sfx->cache = NULL;
		}
		sfx->kp_refused = false;
	}
}


//=============================================================================

/*
=================
S_PickChannel

Returns an emptied channel for a new sound: the one already playing on (entnum, entchannel), unless entchannel is 0,
else the one with the least left to play. Another entity's sound never takes a channel that plays the listener's own;
NULL when no channel can be taken
=================
*/
channel_t *S_PickChannel(int entnum, int entchannel)
{
    int			ch_idx;
    int			first_to_die;
    int			life_left;
	channel_t	*ch;

	if (entchannel<0)
		Com_Error (ERR_DROP, "S_PickChannel: entchannel<0");

// Check for replacement sound, or find the best one to replace
    first_to_die = -1;
    life_left = 0x7fffffff;
    for (ch_idx=0 ; ch_idx < MAX_CHANNELS ; ch_idx++)
    {
		if (entchannel != 0		// channel 0 never overrides
		&& channels[ch_idx].entnum == entnum
		&& channels[ch_idx].entchannel == entchannel)
		{	// always override sound from same entity
			first_to_die = ch_idx;
			break;
		}

		// don't let monster sounds override player sounds
		if (channels[ch_idx].entnum == cl.playernum+1 && entnum != cl.playernum+1 && channels[ch_idx].sfx)
			continue;

		if (channels[ch_idx].end - paintedtime < life_left)
		{
			life_left = channels[ch_idx].end - paintedtime;
			first_to_die = ch_idx;
		}
   }

	if (first_to_die == -1)
		return NULL;

	ch = &channels[first_to_die];
	S_FreePitchCopy (ch->sfx);
	memset (ch, 0, sizeof(*ch));

    return ch;
}       

void S_FreePitchCopy (sfx_t *sfx)
{
	if (sfx && sfx->kp_scale != 0.0f && sfx->kp_scale != 1.0f)
	{
		Z_Free (sfx->cache);
		Z_Free (sfx);
	}
}

/*
=================
S_SpatializeOrigin

Used for spatializing channels and autosounds
=================
*/
void S_SpatializeOrigin (vec3_t origin, float master_vol, float dist_mult, int *left_vol, int *right_vol)
{
    vec_t		dot;
    vec_t		dist;
    vec_t		lscale, rscale, scale;
    vec3_t		source_vec;

	if (cls.state != ca_active)
	{
		*left_vol = *right_vol = 255;
		return;
	}

// calculate stereo seperation and distance attenuation
	VectorSubtract(origin, listener_origin, source_vec);

	dist = VectorNormalize(source_vec);
	dist -= SOUND_FULLVOLUME;
	if (dist < 0)
		dist = 0;			// close enough to be at full volume
	dist *= dist_mult;		// different attenuation levels
	
	dot = DotProduct(listener_right, source_vec);

	if (dma.channels == 1 || !dist_mult)
	{ // no attenuation = no spatialization
		rscale = 1.0;
		lscale = 1.0;
	}
	else
	{
		rscale = 0.5 * (1.0 + dot);
		lscale = 0.5*(1.0 - dot);
	}

	// add in distance effect
	scale = (1.0 - dist) * rscale;
	*right_vol = (int) (master_vol * scale);
	if (*right_vol < 0)
		*right_vol = 0;

	scale = (1.0 - dist) * lscale;
	*left_vol = (int) (master_vol * scale);
	if (*left_vol < 0)
		*left_vol = 0;
}

/*
=================
S_Spatialize
=================
*/
void S_Spatialize(channel_t *ch)
{
	vec3_t		origin;

	// anything coming from the view entity will always be full volume
	if (ch->entnum == cl.playernum+1)
	{
		ch->leftvol = ch->master_vol;
		ch->rightvol = ch->master_vol;
		return;
	}

	if (ch->fixed_origin)
	{
		VectorCopy (ch->origin, origin);
	}
	else
		CL_GetEntitySoundOrigin (ch->entnum, origin);

	S_SpatializeOrigin (origin, ch->master_vol, ch->dist_mult, &ch->leftvol, &ch->rightvol);
}           


/*
=================
S_AllocPlaysound
=================
*/
playsound_t *S_AllocPlaysound (void)
{
	playsound_t	*ps;

	ps = s_freeplays.next;
	if (ps == &s_freeplays)
		return NULL;		// no free playsounds

	// unlink from freelist
	ps->prev->next = ps->next;
	ps->next->prev = ps->prev;
	ps->evtag = 0;			// not an event unless S_StartEventAt says so
	ps->start_ms = ps->lowpass_hz = ps->dry = ps->flags = 0;	// nothing added unless S_StartSoundParams says so
	
	return ps;
}


/*
=================
S_FreePlaysound
=================
*/
void S_FreePlaysound (playsound_t *ps)
{
	// unlink from channel
	ps->prev->next = ps->next;
	ps->next->prev = ps->prev;

	// add to free list
	ps->sfx = NULL;
	ps->next = s_freeplays.next;
	s_freeplays.next->prev = ps;
	ps->prev = &s_freeplays;
	s_freeplays.next = ps;
}



// the cache of a sound as recorded: a private pitch copy's original (S_ScaleSfx keeps its name), else its own
static const sfxcache_t *S_RecordedCache (sfx_t *sfx)
{
	sfx_t	*original;

	if (sfx->kp_scale == 0.0f || sfx->kp_scale == 1.0f)
		return sfx->cache;
	original = S_FindName (sfx->name, false);
	return original && original->cache ? original->cache : sfx->cache;
}

// the sample a stock voice starts on in the sound it plays; -1 when a sound without a loop has ended by then
static int S_PlaysoundStartPos (const playsound_t *ps, const sfxcache_t *sc)
{
	int		ms = S_StartMs (ps->start_ms, ps->flags, sc->onset_ms);

	return ms > 0 ? SndDsp_StartPos (sc->length, sc->loopstart, S_RecordedCache (ps->sfx)->length, dma.speed, ms) : 0;
}

// a new voice takes what its start added; while S_Update runs it gets its first targets at once
static void S_VoiceAdditions (channel_t *ch, const playsound_t *ps, const sfxcache_t *sc)
{
	snd_voice_t	*v = &ch->voice;

	v->start_lowpass_hz = ps->lowpass_hz;
	v->targets.cutoff = (float)ps->lowpass_hz;
	v->start_dry = v->targets.dry = ps->dry;
	v->start_flags = ps->flags;
	if (s_listener)
		S_SpatialTargets (ch, s_listener);
	S_VoiceStart (ch, sc, paintedtime);
}

/*
===============
S_IssuePlaysound

Starts a playsound on a channel, at its start position; a start past the end of a sound without a loop plays nothing.
Called by the mixer only (S_PaintChannels), when it reaches the playsound's begin
===============
*/
void S_IssuePlaysound (playsound_t *ps)
{
	channel_t	*ch;
	sfxcache_t	*sc;
	int			pos;

	if (s_show->value)
		Com_Printf ("Issue %i\n", ps->begin);
	sc = ps->sfx->name[0] ? S_LoadSound (ps->sfx) : NULL;
	pos = sc ? S_PlaysoundStartPos (ps, sc) : -1;
	// pick a channel to play on
	ch = pos >= 0 ? S_PickChannel(ps->entnum, ps->entchannel) : NULL;
	if (!ch)
	{
		S_FreePitchCopy (ps->sfx);		// a private pitch copy no voice plays
		S_FreePlaysound (ps);
		return;
	}
	S_SetStockStart (ps->entnum, ps->entchannel);	// a set voice on this slot ends (an empty pool without sets)

	// spatialize
	if (ps->attenuation == ATTN_STATIC)
		ch->dist_mult = ps->attenuation * 0.001;
	else
		ch->dist_mult = ps->attenuation * 0.0005;
	ch->master_vol = ps->volume;
	ch->entnum = ps->entnum;
	ch->entchannel = ps->entchannel;
	ch->sfx = ps->sfx;
	VectorCopy (ps->origin, ch->origin);
	ch->fixed_origin = ps->fixed_origin;

	S_Spatialize(ch);

	if (s_capturing)
		S_CaptureLog (ps);

	ch->pos = pos;
	ch->end = paintedtime + sc->length - pos;
	S_VoiceAdditions (ch, ps, sc);

	// free the playsound
	S_FreePlaysound (ps);
}

/*
s_models (custom model sounds, as the community patch): whether sound/actors/player/<model>/<sound> exists, cached per
path so the file system is asked once per model and sound (the cache is cleared at each map's registration). A full
cache asks the file system every time (no wrong answer).
*/
#define MODELSND_HASH	512

typedef struct
{
	char	path[MAX_QPATH];		// "" = free
	int		exists;
} modelsnd_t;

static modelsnd_t	modelsnd[MODELSND_HASH];

static void S_ModelSoundsClear (void)
{
	memset (modelsnd, 0, sizeof(modelsnd));
}

static qboolean S_ModelSoundExists (char *path)
{
	unsigned	h = 0;
	int			i, slot;
	char		*c;

	for (c = path; *c; c++)
		h = h * 31 + (unsigned char)*c;
	for (i = 0; i < MODELSND_HASH; i++)
	{
		slot = (h + i) & (MODELSND_HASH - 1);
		if (!modelsnd[slot].path[0])
		{
			CL_CopyString (modelsnd[slot].path, path, sizeof(modelsnd[slot].path));
			modelsnd[slot].exists = FS_LoadFile (va ("sound/%s", path), NULL) != -1;
			return modelsnd[slot].exists;
		}
		if (!strcmp (modelsnd[slot].path, path))
			return modelsnd[slot].exists;
	}
	return FS_LoadFile (va ("sound/%s", path), NULL) != -1;
}

// Start a sound effect
struct sfx_s *S_RegisterSexedSound (entity_state_t *ent, char *base)
{
	int				n;
	char			*p;
	char			model[MAX_QPATH];
	char			sexedFilename[MAX_QPATH];

	// determine what model the client is using
	model[0] = 0;
	n = CS_PLAYERSKINS + ent->number - 1;
	if (cl.configstrings[n][0])
	{
		p = strchr(cl.configstrings[n], '\\');
		if (p)
		{
			p += 1;
			strncpy(model, p, sizeof(model) - 1);
			model[sizeof(model) - 1] = 0;
			p = strchr(model, '/');
			if (p)
				*p = 0;
		}
	}

	// s_models: the model's own sound when it has one
	if (s_models && s_models->value && model[0] && !strchr (model, '.') && !strchr (model, ':'))
	{
		Com_sprintf (sexedFilename, sizeof(sexedFilename), "actors/player/%s/%s", model, base+1);
		if (S_ModelSoundExists (sexedFilename))
			return S_FindName (sexedFilename, true);
	}

	// if we can't figure it out, they're male
	if (strstr (model, "female"))

	// see if we already know of the model specific sound
	Com_sprintf (sexedFilename, sizeof(sexedFilename), "actors/player/%s/%s", "female", base+1);
	else
		Com_sprintf (sexedFilename, sizeof(sexedFilename), "actors/player/%s/%s", "male", base+1);

	return S_FindName (sexedFilename, true);
}


// =======================================================================
// Start a sound effect
// =======================================================================

/*
====================
S_StartSound

Starts a sound with nothing added to it (S_StartSoundParams); with origin NULL it follows its entity
====================
*/
void S_StartSound(vec3_t origin, int entnum, int entchannel, sfx_t *sfx, float fvol, float attenuation, float timeofs)
{
	snd_start_t	start;

	memset (&start, 0, sizeof(start));
	if (origin)
	{
		VectorCopy (origin, start.origin);
		start.positioned = true;
	}
	start.entnum = entnum;
	start.entchannel = entchannel;
	start.sfx = sfx;
	start.volume = fvol;
	start.attenuation = attenuation;
	start.timeofs = timeofs;
	S_StartSoundParams (&start);
}

// what a start added (each 0 for none), kept with its playsound until a voice starts (S_IssuePlaysound)
static void S_PlaysoundAdditions (playsound_t *ps, const snd_start_t *st)
{
	ps->start_ms = st->start_ms;
	ps->lowpass_hz = st->lowpass_hz;
	ps->dry = st->dry;
	ps->flags = st->flags;
}

/*
====================
S_StartSoundParams

Checks a start, loads its sound (or queues it for the loader thread) and queues it for the mixer. A start that is not
positioned follows its entity; entity channel 0 never replaces a playing sound
====================
*/
void S_StartSoundParams (const snd_start_t *start)
{
	// a copy, because the sound and the delay are changed below
	snd_start_t	st = *start;
	sfxcache_t	*sc;
	int			vol;
	playsound_t	*ps, *sort;
	int			startsample;

	if (!sound_started || CL_DemoGoingBack ())
		return;			// (a demo that is wound back plays no sound)

	if (!st.sfx)
		return;

	if (st.sfx->name[0] == '*')
	{
		st.sfx = S_RegisterSexedSound(&cl_entities[st.entnum].current, st.sfx->name);
		if (!st.sfx)
			return;
	}

	// while the view weapon's model declares animation events, a sound it lists with `mute sound` is not played
	// for the listener's own entity (the events replace it). No declaration: nothing is muted.
	if (st.entnum == cl.playernum+1 && CL_AnimMuted (st.sfx->name))
		return;

	// make sure the sound is loaded; s_async: S_Update starts it when the loader thread has it
	if (!st.sfx->cache && S_AsyncQueue (&st))
		return;
	sc = S_LoadSound (st.sfx);
	if (!sc)
		return;		// couldn't load the sound's data

	// a sound with a set plays its layers (snd_setplay.c); every other sound takes the code below
	if (st.sfx->kp_set)
	{
		S_SetTrigger (&st);
		return;
	}

	vol = st.volume*255;

	// make the playsound_t
	ps = S_AllocPlaysound ();
	if (!ps)
		return;

	// Kingpin: pitch scale (a negative timeofs asks for -timeofs)
	if (st.timeofs < 0)
		ps->kp_scale = -st.timeofs;
	else
		ps->kp_scale = 1.0f;

	if (ps->kp_scale != 0 && ps->kp_scale != 1.0f)
		st.sfx = S_ScaleSfx (st.sfx, ps->kp_scale);

	if (st.timeofs < 0)
		st.timeofs = 0;

	// a brush model's sound follows the entity (CL_GetEntitySoundOrigin) rather than the sent origin
	if (st.positioned && !(st.entnum >= 1 && st.entnum < MAX_EDICTS
		&& cl_entities[st.entnum].serverframe == cl.frame.serverframe
		&& cl_entities[st.entnum].current.solid == 31))
	{
		VectorCopy (st.origin, ps->origin);
		ps->fixed_origin = true;
	}
	else
		ps->fixed_origin = false;

	ps->entnum = st.entnum;
	ps->entchannel = st.entchannel;
	ps->attenuation = st.attenuation;
	ps->volume = vol;
	ps->sfx = st.sfx;
	S_PlaysoundAdditions (ps, &st);

	// drift s_beginofs
	startsample = (double)cl.frame.servertime * dma.speed * 0.001 + s_beginofs;
	if (startsample < paintedtime)
	{
		startsample = paintedtime;
		s_beginofs = startsample - ((double)cl.frame.servertime * dma.speed * 0.001);
	}
	else if (startsample > paintedtime + 0.3 * dma.speed)
	{
		startsample = paintedtime + 0.1 * dma.speed;
		s_beginofs = startsample - ((double)cl.frame.servertime * dma.speed * 0.001);
	}
	else
	{
		s_beginofs-=10;
	}

	if (!st.timeofs)
		ps->begin = paintedtime;
	else
		ps->begin = startsample + st.timeofs * dma.speed;

	// sort into the pending sound list
	for (sort = s_pendingplays.next ; sort != &s_pendingplays && sort->begin < ps->begin ; sort = sort->next)
		;

	ps->next = sort;
	ps->prev = sort->prev;

	ps->next->prev = ps;
	ps->prev->next = ps;
}


/*
==================
S_StartLocalSound
==================
*/
void S_StartLocalSound (char *sound)
{
	sfx_t	*sfx;

	if (!sound_started)
		return;
		
	sfx = S_RegisterSound (sound);
	if (!sfx)
	{
		Com_Printf ("S_StartLocalSound: can't cache %s\n", sound);
		return;
	}
	S_StartSound (NULL, cl.playernum+1, 0, sfx, 1, 1, 0);
}


/*
==================
S_ClearLockedBuffer

Silences the raw samples and the dma buffer, which must already be locked
==================
*/
static void S_ClearLockedBuffer (void)
{
	int		clear;

	s_rawend = 0;

	if (dma.samplebits == 8)
		clear = 0x80;
	else
		clear = 0;

	if (dma.buffer)
		memset(dma.buffer, clear, dma.samples * dma.samplebits/8);
}

/*
==================
S_ClearBuffer
==================
*/
void S_ClearBuffer (void)
{
	if (!sound_started)
		return;

	SNDDMA_BeginPainting ();
	S_ClearLockedBuffer ();
	SNDDMA_Submit ();
}

/*
==================
S_StopVoices

Stops every playing sound, but leaves the dma buffer as it is
==================
*/
static void S_StopVoices (void)
{
	playsound_t	*ps;
	int			i;

	s_listener = NULL;
	if (s_pendingplays.next)
		for (ps = s_pendingplays.next; ps != &s_pendingplays; ps = ps->next)
			S_FreePitchCopy (ps->sfx);
	for (i = 0; i < MAX_CHANNELS; i++)
		S_FreePitchCopy (channels[i].sfx);

	// clear all the playsounds
	memset(s_playsounds, 0, sizeof(s_playsounds));
	s_freeplays.next = s_freeplays.prev = &s_freeplays;
	s_pendingplays.next = s_pendingplays.prev = &s_pendingplays;

	for (i=0 ; i<MAX_PLAYSOUNDS ; i++)
	{
		s_playsounds[i].prev = &s_freeplays;
		s_playsounds[i].next = s_freeplays.next;
		s_playsounds[i].prev->next = &s_playsounds[i];
		s_playsounds[i].next->prev = &s_playsounds[i];
	}

	// clear all the channels
	memset(channels, 0, sizeof(channels));
	S_SetStopAll ();		// the set voices and their pending starts
}

/*
==================
S_StopAllSounds
==================
*/
void S_StopAllSounds(void)
{
	if (!sound_started)
		return;

	S_AsyncFlush ();
	S_StopVoices ();
	S_ClearBuffer ();
	S_ReverbStop ();
}

/*
===============================================================================

Entity loop sounds. Every frame each loop sound plays once on a fresh channel, its entities' volumes summed (merged),
from the place paintedtime gives. While s_doppler or s_spatial_eq is on, the loop sounds of the nearest entities
instead play unmerged on kept channels (channel_t.kept_loop), at most SND_KEPT_LOOPS: each keeps its voice from frame
to frame, so its pitch and filter can move.

===============================================================================
*/

// the frame's entity state i
static entity_state_t *S_FrameEntity (int i)
{
	return &cl_parse_entities[(cl.frame.parse_entities + i) & (MAX_PARSE_ENTITIES-1)];
}

// the sound of a loop sound index, loaded; NULL when it is not one of the level's or has no samples to loop
static sfx_t *S_LoopSfx (int sound)
{
	sfx_t	*sfx;

	if (!sound || (unsigned)sound >= (unsigned)cl.num_sounds)
		return NULL;
	sfx = cl.sound_precache[sound];
	if (!sfx)
		return NULL;		// bad sound effect
	if (!sfx->cache)
		S_LoadSound (sfx);	// Kingpin: load the loop sound on demand
	if (!sfx->cache || sfx->cache->length <= 0)
		return NULL;		// (a sound of no samples, which resampling can leave, cannot loop)
	if (sfx->kp_set)
		S_SetLoopNote (sfx);	// an entity loop sound plays its plain file
	return sfx;
}

// s_doppler or s_spatial_eq asks for kept loops
static qboolean S_KeptLoopsOn (void)
{
	return S_DopplerFactor () > 0 || S_SpatialEq ();
}

static void S_FreeKeptLoops (void)
{
	int		i;

	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].kept_loop)
			memset (&channels[i], 0, sizeof(channels[i]));
}

// the kept channel playing entity entnum's loop sound sfx, not one fading out; NULL when there is none
static channel_t *S_KeptChannel (int entnum, const sfx_t *sfx)
{
	int		i;

	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].kept_loop && !channels[i].voice.rel_len && channels[i].entnum == entnum && channels[i].sfx == sfx)
			return &channels[i];
	return NULL;
}

// whether the frame's entity i may play its loop sound on a kept channel; *dist gets its distance. It must be audible
// and not the listener's own. With s_spatial_eq off it must also be moving, unless it is kept already
static qboolean S_KeptLoopCandidate (int i, int sound, float *dist)
{
	const entity_state_t	*ent = S_FrameEntity (i);
	centity_t				*cent = &cl_entities[ent->number];
	sfx_t					*sfx = S_LoopSfx (sound);
	vec3_t					org, d;
	int						left, right;

	if (!sfx || ent->number == cl.playernum+1)
		return false;
	CL_GetEntitySoundOrigin (ent->number, org);
	S_SpatializeOrigin (org, 255.0, SOUND_LOOPATTENUATE, &left, &right);
	if (!left && !right)
		return false;
	if (!S_SpatialEq () && VectorCompare (cent->prev.origin, cent->current.origin)
		&& !S_KeptChannel (ent->number, sfx))
		return false;
	VectorSubtract (org, listener_origin, d);
	*dist = VectorLength (d);
	return true;
}

// the frame's entities whose loop sounds play on kept channels, nearest first, at most SND_KEPT_LOOPS. Returns how many
static int S_KeptLoopPicks (const int *sounds, int count, int *picks)
{
	float	dist[SND_KEPT_LOOPS], d;
	int		i, k, n = 0;

	for (i = 0 ; i < count ; i++)
	{
		if (!S_KeptLoopCandidate (i, sounds[i], &d) || (n == SND_KEPT_LOOPS && d >= dist[n - 1]))
			continue;
		if (n < SND_KEPT_LOOPS)
			n++;
		for (k = n - 1 ; k > 0 && dist[k - 1] > d ; k--)
		{
			dist[k] = dist[k - 1];
			picks[k] = picks[k - 1];
		}
		dist[k] = d;
		picks[k] = i;
	}
	return n;
}

// decides what becomes of a kept channel this frame: it stays when its entity is picked again, fades out when nearer
// entities took its place, and is freed when its entity no longer plays the sound
static void S_KeptLoopCheck (channel_t *ch, int *sounds, int count, const int *picks, int npicks)
{
	int		i;

	if (ch->voice.rel_len)
	{
		if (ch->voice.rel_left <= 0)
			memset (ch, 0, sizeof(*ch));		// faded out
		return;
	}
	for (i = 0 ; i < npicks ; i++)
		if (S_FrameEntity (picks[i])->number == ch->entnum && S_LoopSfx (sounds[picks[i]]) == ch->sfx)
		{
			sounds[picks[i]] = 0;
			return;
		}
	for (i = 0 ; i < count ; i++)
		if (S_FrameEntity (i)->number == ch->entnum && S_LoopSfx (sounds[i]) == ch->sfx)
		{
			ch->voice.rel_len = ch->voice.rel_left = 1 + SND_KEPT_RELEASE_MS * dma.speed / 1000;
			return;
		}
	memset (ch, 0, sizeof(*ch));
}

// starts a kept channel for the frame's entity i, at the place the merged sound has reached, and gives it its first
// targets at once
static void S_StartKeptLoop (int i, int *sounds)
{
	sfx_t		*sfx = S_LoopSfx (sounds[i]);
	channel_t	*ch = S_PickChannel (0, 0);

	if (!ch)
		return;
	ch->entnum = S_FrameEntity (i)->number;
	ch->sfx = sfx;
	ch->master_vol = 255;
	ch->dist_mult = SOUND_LOOPATTENUATE;
	ch->autosound = ch->kept_loop = true;
	ch->pos = paintedtime % sfx->cache->length;
	ch->end = paintedtime + sfx->cache->length - ch->pos;
	S_Spatialize (ch);
	if (s_listener)
		S_SpatialTargets (ch, s_listener);
	sounds[i] = 0;
}

// scales a side's volume v down when one loop sound's volumes on that side sum to more than SND_LOOP_VOLUME_MAX, so
// that together they come to it
static int S_LoopShare (int v, int sum)
{
	return sum > SND_LOOP_VOLUME_MAX ? (int)((long long)v * SND_LOOP_VOLUME_MAX / sum) : v;
}

/*
Keeps one loop sound within SND_LOOP_VOLUME_MAX a side, its kept loops and its merged channel counted together.
*left and *right are the merged channel's volumes (0 when it has none) and come back scaled down; the kept loops'
volumes are scaled down in place
*/
static void S_LoopShares (const sfx_t *sfx, int *left, int *right)
{
	int		i, sum_left = *left, sum_right = *right;

	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].kept_loop && channels[i].sfx == sfx)
		{
			sum_left += channels[i].leftvol;
			sum_right += channels[i].rightvol;
		}
	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].kept_loop && channels[i].sfx == sfx)
		{
			channels[i].leftvol = S_LoopShare (channels[i].leftvol, sum_left);
			channels[i].rightvol = S_LoopShare (channels[i].rightvol, sum_right);
		}
	*left = S_LoopShare (*left, sum_left);
	*right = S_LoopShare (*right, sum_right);
}

// whether the merge plays sfx this frame
static qboolean S_LoopMerged (const sfx_t *sfx)
{
	int		i;

	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].autosound && !channels[i].kept_loop && channels[i].sfx == sfx)
			return true;
	return false;
}

// a sound that only kept loops play is held to the same volume a side (S_LoopShares)
static void S_KeptLoopsAlone (void)
{
	int		i, left, right;

	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].kept_loop && !S_LoopMerged (channels[i].sfx))
		{
			left = right = 0;
			S_LoopShares (channels[i].sfx, &left, &right);
		}
}

// the kept loops of the frame; the sounds they play are set to 0 in sounds[], so the merge leaves them out
static void S_AddKeptLoops (int *sounds, int count)
{
	int		picks[SND_KEPT_LOOPS], npicks, i;

	if (!S_KeptLoopsOn ())
	{
		S_FreeKeptLoops ();
		return;
	}
	npicks = S_KeptLoopPicks (sounds, count, picks);
	for (i = 0 ; i < MAX_CHANNELS ; i++)
		if (channels[i].kept_loop)
			S_KeptLoopCheck (&channels[i], sounds, count, picks, npicks);
	for (i = 0 ; i < npicks ; i++)
		if (sounds[picks[i]])
			S_StartKeptLoop (picks[i], sounds);
}

/*
==================
S_AddLoopSounds

Starts the frame's entity loop sounds: the kept loops, then one merged channel for each other loop sound, one sound no
louder than SND_LOOP_VOLUME_MAX a side however many entities play it. Paused, not in a level or before the level's
sounds are prepared, none plays
==================
*/
void S_AddLoopSounds (void)
{
	int			i, j;
	int			sounds[MAX_PARSE_ENTITIES];	// the sound of each entity state of the frame (at most MAX_PARSE_ENTITIES)
	int			left, right, left_total, right_total;
	channel_t	*ch;
	sfx_t		*sfx;
	sfxcache_t	*sc;
	int			count;
	vec3_t		org;

	if (cl_paused->value || cls.state != ca_active || !cl.sound_prepped)
	{
		S_FreeKeptLoops ();
		return;
	}

	count = cl.frame.num_entities;		// the frame's entities, read once for the loops below
	for (i=0 ; i<count ; i++)
		sounds[i] = S_FrameEntity (i)->sound;
	S_AddKeptLoops (sounds, count);

	for (i=0 ; i<count ; i++)
	{
		sfx = S_LoopSfx (sounds[i]);
		if (!sfx)
			continue;
		sc = sfx->cache;

		// find the total contribution of all sounds of this type
		CL_GetEntitySoundOrigin (S_FrameEntity (i)->number, org);
		S_SpatializeOrigin (org, 255.0, SOUND_LOOPATTENUATE,
			&left_total, &right_total);
		for (j=i+1 ; j<count ; j++)
		{
			if (sounds[j] != sounds[i])
				continue;
			sounds[j] = 0;	// don't check this again later

			CL_GetEntitySoundOrigin (S_FrameEntity (j)->number, org);
			S_SpatializeOrigin (org, 255.0, SOUND_LOOPATTENUATE,
				&left, &right);
			left_total += left;
			right_total += right;
		}

		if (left_total == 0 && right_total == 0)
			continue;		// not audible

		// allocate a channel
		ch = S_PickChannel(0, 0);
		if (!ch)
			break;

		S_LoopShares (sfx, &left_total, &right_total);	// at most SND_LOOP_VOLUME_MAX a side, kept loops of it included
		ch->leftvol = left_total;
		ch->rightvol = right_total;
		ch->autosound = true;	// remove next frame
		ch->sfx = sfx;
		ch->pos = paintedtime % sc->length;
		ch->end = paintedtime + sc->length - ch->pos;
	}
	S_KeptLoopsAlone ();
}

//=============================================================================

/*
============
S_RawSamples

Cinematic streaming and voice over network
============
*/
void S_RawSamples (int samples, int rate, int width, int channels, byte *data)
{
	int		i;
	int		src, dst;
	float	scale;

	if (!sound_started)
		return;

	if (s_rawend < paintedtime)
		s_rawend = paintedtime;
	scale = (float)rate / dma.speed;

//Com_Printf ("%i < %i < %i\n", soundtime, paintedtime, s_rawend);
	if (channels == 2 && width == 2)
	{
		if (scale == 1.0)
		{	// optimized case
			for (i=0 ; i<samples ; i++)
			{
				dst = s_rawend&(MAX_RAW_SAMPLES-1);
				s_rawend++;
				s_rawsamples[dst].left =
				    ((short *)data)[i*2] * 256;
				s_rawsamples[dst].right =
				    ((short *)data)[i*2+1] * 256;
			}
		}
		else
		{
			for (i=0 ; ; i++)
			{
				src = i*scale;
				if (src >= samples)
					break;
				dst = s_rawend&(MAX_RAW_SAMPLES-1);
				s_rawend++;
				s_rawsamples[dst].left =
				    ((short *)data)[src*2] * 256;
				s_rawsamples[dst].right =
				    ((short *)data)[src*2+1] * 256;
			}
		}
	}
	else if (channels == 1 && width == 2)
	{
		for (i=0 ; ; i++)
		{
			src = i*scale;
			if (src >= samples)
				break;
			dst = s_rawend&(MAX_RAW_SAMPLES-1);
			s_rawend++;
			s_rawsamples[dst].left =
			    ((short *)data)[src] * 256;
			s_rawsamples[dst].right =
			    ((short *)data)[src] * 256;
		}
	}
	else if (channels == 2 && width == 1)
	{
		for (i=0 ; ; i++)
		{
			src = i*scale;
			if (src >= samples)
				break;
			dst = s_rawend&(MAX_RAW_SAMPLES-1);
			s_rawend++;
			s_rawsamples[dst].left =
			    ((char *)data)[src*2] * 65536;
			s_rawsamples[dst].right =
			    ((char *)data)[src*2+1] * 65536;
		}
	}
	else if (channels == 1 && width == 1)
	{
		for (i=0 ; ; i++)
		{
			src = i*scale;
			if (src >= samples)
				break;
			dst = s_rawend&(MAX_RAW_SAMPLES-1);
			s_rawend++;
			s_rawsamples[dst].left =
			    (((byte *)data)[src]-128) * 65536;
			s_rawsamples[dst].right = (((byte *)data)[src]-128) * 65536;
		}
	}
}

//=============================================================================

// a channel that S_Update drops before spatializing: a regenerated merged loop, or a displaced kept loop whose fade ended
static qboolean S_ChannelDone (const channel_t *ch)
{
	return (ch->autosound && !ch->kept_loop)
		|| (ch->kept_loop && ch->voice.rel_len && ch->voice.rel_left <= 0);
}

/*
============
S_Update

Called once each time through the main loop, with the frame's listener
============
*/
void S_Update (const snd_listener_t *listener)
{
	int			i;
	int			total;
	channel_t	*ch;

	if (!sound_started)
		return;

	S_AsyncUpdate ();
	S_CaptureFrame ();

	// if the laoding plaque is up, clear everything
	// out to make sure we aren't looping a dirty
	// dma buffer while loading
	if (cls.disable_screen)
	{
		S_ClearBuffer ();
		return;
	}

	// rebuild scale tables if volume is modified
	if (s_volume->modified)
		S_InitScaletable ();

	s_listener = listener;
	VectorCopy(listener->origin, listener_origin);
	VectorCopy(listener->forward, listener_forward);
	VectorCopy(listener->right, listener_right);
	VectorCopy(listener->up, listener_up);

	// update spatialization for dynamic sounds	
	ch = channels;
	for (i=0 ; i<MAX_CHANNELS; i++, ch++)
	{
		if (!ch->sfx)
			continue;
		if (S_ChannelDone (ch))
		{	// autosounds are regenerated fresh each frame; a released kept loop is done
			memset (ch, 0, sizeof(*ch));
			continue;
		}
		S_Spatialize(ch);         // respatialize channel
		if (!ch->leftvol && !ch->rightvol)
		{
			S_FreePitchCopy (ch->sfx);
			memset (ch, 0, sizeof(*ch));
			continue;
		}
		S_SpatialTargets (ch, listener);
	}

	S_SetUpdate (listener);		// the set voices

	// add loopsounds
	S_AddLoopSounds ();

	//
	// debugging output
	//
	if (s_show->value)
	{
		total = 0;
		ch = channels;
		for (i=0 ; i<MAX_CHANNELS; i++, ch++)
			if (ch->sfx && (ch->leftvol || ch->rightvol) )
			{
				Com_Printf ("%3i %3i %s\n", ch->leftvol, ch->rightvol, ch->sfx->name);
				total++;
			}
		
		Com_Printf ("----(%i)---- painted: %i\n", total, paintedtime);
	}

// mix some sound
	S_Update_();
	s_listener = NULL;
	S_EventClockSample ();		// soundtime and cl.time of this frame, for the view weapon's events
}

void GetSoundtime(void)
{
	int		samplepos;
	static	int		buffers;
	static	int		oldsamplepos;
	int		fullsamples;
	
	if (s_capturing)
	{	// s_capture: the clock follows the frame time, not the device
		soundtime = (int)s_capclock;
		return;
	}

	fullsamples = dma.samples / dma.channels;

// it is possible to miscount buffers if it has wrapped twice between
// calls to S_Update.  Oh well.
	samplepos = SNDDMA_GetDMAPos();

	if (samplepos < oldsamplepos)
	{
		buffers++;					// buffer wrapped
		
		if (paintedtime > 0x40000000)
		{	// time to chop things off to avoid 32 bit limits
			buffers = 0;
			paintedtime = fullsamples;
			S_StopVoices ();
			S_ClearLockedBuffer ();
		}
	}
	oldsamplepos = samplepos;

	soundtime = buffers*fullsamples + samplepos/dma.channels;
}


void S_Update_(void)
{
	unsigned        endtime;
	int				samps;

	if (!sound_started)
		return;

	SNDDMA_BeginPainting ();

	if (!dma.buffer)
	{
		SNDDMA_Submit ();
		return;
	}

// Updates DMA time
	GetSoundtime();

// check to make sure that we haven't overshot
	if (paintedtime < soundtime)
	{
		Com_DPrintf ("S_Update_ : overflow\n");
		paintedtime = soundtime;
	}

// mix ahead of current position
	endtime = soundtime + s_mixahead->value * dma.speed;
//endtime = (soundtime + 4096) & ~4095;

	// mix to an even submission block size
	endtime = (endtime + dma.submission_chunk-1)
		& ~(dma.submission_chunk-1);
	samps = dma.samples >> (dma.channels-1);
	if (endtime - soundtime > samps)
		endtime = soundtime + samps;

	S_MusicFill (endtime);		// Ogg music into the raw-sample stream (snd_music.c)

	S_PaintChannels (endtime);

	SNDDMA_Submit ();
}

/*
===============================================================================

console functions

===============================================================================
*/

void S_Play(void)
{
	int 	i;
	char name[256];
	sfx_t	*sfx;
	
	i = 1;
	while (i<Cmd_Argc())
	{
		if (!FS_NameInGame (Cmd_Argv(i)))
			return;
		if (!strrchr(Cmd_Argv(i), '.'))
		{
			strcpy(name, Cmd_Argv(i));
			strcat(name, ".wav");
		}
		else
			strcpy(name, Cmd_Argv(i));
		sfx = S_RegisterSound(name);
		S_StartSound(NULL, cl.playernum+1, 0, sfx, 1.0, 1.0, 0);
		i++;
	}
}

void S_SoundList(void)
{
	int		i;
	sfx_t	*sfx;
	sfxcache_t	*sc;
	int		size, total;

	total = 0;
	for (i=0 ; i<num_sfx ; i++)
	{
		sfx = S_SfxAt (i);
		if (!sfx->name[0])
			continue;
		sc = sfx->cache;
		if (sc)
		{
			size = sc->length*sc->width*(sc->stereo+1);
			total += size;
			if (sc->loopstart >= 0)
				Com_Printf ("L");
			else
				Com_Printf (" ");
			Com_Printf("(%2db) %6i : %s\n",sc->width*8,  size, sfx->name);
		}
		else
		{
			if (sfx->name[0] == '*')
				Com_Printf("  placeholder : %s\n", sfx->name);
			else
				Com_Printf("  not loaded  : %s\n", sfx->name);
		}
	}
	Com_Printf ("Total resident: %i\n", total);
}

/*
================
S_LogFields

the sound device as logfmt fields for the engine's startup event
================
*/
int S_LogFields (char *buf, int size)
{
	if (!sound_started)
		Com_sprintf (buf, size, "sound=off");
	else
		Com_sprintf (buf, size, "sound_rate=%d sound_bits=%d sound_channels=%d", dma.speed, dma.samplebits, dma.channels);
	return (int)strlen (buf);
}
