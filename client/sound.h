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

#ifndef CLIENT_SOUND_H
#define CLIENT_SOUND_H

#include "cl_world.h"

struct sfx_s;

// a sound to start (S_StartSoundParams): S_StartSound's values, then what a start can add to them, each 0 for none.
// The additions are a server's KP_sound fields, checked before they are put here, or the client's own. Zero the
// record before filling it
typedef struct
{
	vec3_t			origin;			// where it plays when positioned
	qboolean		positioned;		// true: at origin; false: at its entity, which it follows
	int				entnum;
	int				entchannel;		// 0 never replaces a playing sound
	struct sfx_s	*sfx;
	float			volume;			// 0 to 1
	float			attenuation;
	float			timeofs;		// a delay in seconds, or below 0 Kingpin's voice pitch
	int				start_ms;		// the milliseconds of the sound skipped at its start
	int				lowpass_hz;		// the cut-off of a low-pass filter it plays through
	int				dry;			// how much of it the room reverb does not hear, 0 to 255
	int				flags;			// SND_START_FIXED_PITCH, SND_START_UNOCCLUDED, SND_START_SKIP_SILENCE
} snd_start_t;

// snd_start_t.flags: the bits of the KP_sound.flags field (game/kp_sound.h)
#define SND_START_FIXED_PITCH		0x01	// the client's Doppler shift leaves it alone
#define SND_START_UNOCCLUDED		0x02	// walls and doors do not muffle it
#define SND_START_SKIP_SILENCE		0x04	// it starts at its first real audio

// where the listener is, once a frame (S_Update): the view, how it moves and the world around it. world is borrowed
// for the call and kept by no one; NULL while the client is not in a level
typedef struct
{
	vec3_t				origin;
	vec3_t				forward, right, up;
	vec3_t				velocity;		// units a second, measured over at least SND_LISTENER_VEL_MS; zero on a cut
	qboolean			underwater;
	const cl_world_t	*world;
} snd_listener_t;

#define SND_LISTENER_VEL_MS		50		// the client time the listener's velocity is measured over, at least
#define SND_TELEPORT_STEP		256		// a move longer than this in one frame (units) is a cut, not a velocity

void S_Init (void);
int S_LogFields (char *buf, int size);	// the sound device as logfmt fields for the startup event (cl_main.c)

// the client's reverb measurement (CL_UpdateReverb) sets these; snd_dma.c defines them
extern cvar_t	*s_khz;
extern cvar_t	*s_reverb;				// 0: none, 1: the echoes of s_reverb_test, 2 and up: the room reverb
extern cvar_t	*s_reverb_test;
extern cvar_t	*s_reverb_delay;
extern cvar_t	*s_reverb_count;
extern cvar_t	*s_reverb_volscale;
void S_Shutdown (void);

// if origin is NULL, the sound will be dynamically sourced from the entity
void S_StartSound (vec3_t origin, int entnum, int entchannel, struct sfx_s *sfx, float fvol,  float attenuation, float timeofs);
void S_StartSoundParams (const snd_start_t *start);	// the one start: S_StartSound fills the record and calls it
void S_StartLocalSound (char *s);
// the view weapon's animation events on time (snd_setplay.c)
void		S_EventClockSample (void);
qboolean	S_EventLead (float *lead_ms);
double		S_EventSample (double T);
int			S_EventPainted (void);
void		S_EventDrift (void);
int			S_StartEventAt (struct sfx_s *sfx, float fvol, int begin, double T, int obs, const char *kind, int shift);
int			S_CancelEvent (int tag);
void S_StartWorldSound (vec3_t origin, struct sfx_s *sfx, float fvol);	// a casing impact, from the world at origin, on the mixer's clock without moving the start drift
qboolean CL_AnimMuted (const char *sound);								// cl_anim.c
qboolean CL_AnimEventsActive (void);								// cl_anim.c
void S_SetRegisterClientSounds (void);										// snd_setplay.c

void S_RawSamples (int samples, int rate, int width, int channels, byte *data);

void S_StopAllSounds(void);
void S_ClearBuffer (void);		// silences the sound device's buffer; the sounds that play go on
void S_Update (const snd_listener_t *listener);

void S_Activate (qboolean active);

// snd_reverb.c: once a client frame; on = the room reverb is wanted. Measures the room around the listener.
void S_ReverbListener (qboolean on, vec3_t org, qboolean underwater);

void S_BeginRegistration (void);
struct sfx_s *S_RegisterSound (char *sample);
void S_EndRegistration (void);
int S_LoadAllSounds (void);	// loads every named sound that is not loaded, on the calling thread; how many it loaded
void S_FreeSounds (void);		// frees every sound's data and set and the model sounds' cache; the names stay, and each loads again when it next plays

struct sfx_s *S_FindName (char *name, qboolean create);
struct sfx_s *S_ScaleSfx (struct sfx_s *sfx, float scale);	// pitch-scaled private copy of a sound (S_StartSound)

// snd_music.c: CD tracks as music/TrackNN.ogg or music/NN.ogg
void		S_MusicInit (void);
qboolean	S_MusicPlay (int track, qboolean looping);	// CDAudio_Play's job: true = an Ogg track plays
void		S_MusicStop (void);
void		S_MusicUpdate (void);
qboolean	S_MusicCommand (char *command, char *arg);	// the ogg command's work

// the sound code makes callbacks to the client for entitiy position
// information, so entities can be dynamically re-spatialized
extern	vec3_t	listener_origin;
void CL_GetEntitySoundOrigin (int ent, vec3_t org);

#endif // CLIENT_SOUND_H
