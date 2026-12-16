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
 * snd_sdl.c: the SDL3 sound device.
 *
 * The mixer paints into a ring of 16-bit stereo sound at the s_khz rate, ahead of the play position. SDL's audio thread
 * calls SNDDMA_Callback when the device needs more; it takes the sound at the play position, which SDL converts to the
 * device's format, and moves the position on.
 */
#include "../client/client.h"
#include "../client/snd_loc.h"
#include "sdl_local.h"
#include <SDL3/SDL.h>
#include <stdatomic.h>

#define SNDDMA_DEVICE_FRAMES	"512"	// the device period asked for (SDL's hint; an environment setting wins)

static short			snd_sdl_ring[SNDDMA_BUFFER_SIZE / sizeof (short)];
static atomic_int		snd_sdl_pos;		// the play position in the ring, in bytes
static SDL_AudioStream	*snd_sdl_stream;
static qboolean			snd_sdl_locked;		// the main thread holds the stream's lock
static cvar_t			*s_focus;

// SDL's audio thread: gives the stream the BYTES it needs (whole sample frames). What was taken is cleared: when the mixer
// stops painting (a long stall) the device plays silence, not the ring over and over.
static void SDLCALL SNDDMA_Callback (void *userdata, SDL_AudioStream *stream, int bytes, int total)
{
	int		pos = snd_sdl_pos;
	int		chunk;

	for ( ; bytes > 0; bytes -= chunk)
	{
		chunk = SDL_min (bytes, SNDDMA_BUFFER_SIZE - pos);
		SDL_PutAudioStreamData (stream, (byte *)snd_sdl_ring + pos, chunk);
		memset ((byte *)snd_sdl_ring + pos, 0, chunk);
		pos = (pos + chunk) % SNDDMA_BUFFER_SIZE;
	}
	snd_sdl_pos = pos;
}

qboolean SNDDMA_Init (void)
{
	SDL_AudioSpec	spec, device;
	int				period = 0;

	s_focus = Cvar_Get ("s_focus", "1", CVAR_ARCHIVE);

	memset (&dma, 0, sizeof (dma));
	dma.channels = 2;
	dma.samplebits = 16;
	dma.speed = S_DeviceSpeed ();
	dma.samples = SNDDMA_BUFFER_SIZE / (dma.samplebits / 8);
	dma.submission_chunk = 1;

	if (!SDL_InitSubSystem (SDL_INIT_AUDIO))
	{
		Com_Printf ("SDL audio: %s\n", SDL_GetError ());
		return false;
	}
	SDL_SetHintWithPriority (SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, SNDDMA_DEVICE_FRAMES, SDL_HINT_DEFAULT);

	memset (&spec, 0, sizeof (spec));
	spec.format = SDL_AUDIO_S16;
	spec.channels = dma.channels;
	spec.freq = dma.speed;
	snd_sdl_stream = SDL_OpenAudioDeviceStream (SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, SNDDMA_Callback, NULL);
	if (!snd_sdl_stream)
	{
		Com_Printf ("SDL audio: %s\n", SDL_GetError ());
		SDL_QuitSubSystem (SDL_INIT_AUDIO);
		return false;
	}

	if (SDL_GetAudioDeviceFormat (SDL_GetAudioStreamDevice (snd_sdl_stream), &device, &period))
		Com_Printf ("SDL audio: %s, %d Hz stereo 16-bit; device %d Hz, %d channels, period %d frames\n",
				SDL_GetCurrentAudioDriver (), dma.speed, device.freq, device.channels, period);

	memset (snd_sdl_ring, 0, sizeof (snd_sdl_ring));
	snd_sdl_pos = 0;
	dma.buffer = (byte *)snd_sdl_ring;
	S_Activate (ActiveApp);
	SDL_ResumeAudioStreamDevice (snd_sdl_stream);		// SDL opens it paused
	return true;
}

void SNDDMA_Shutdown (void)
{
	dma.buffer = NULL;
	if (!snd_sdl_stream)
		return;
	SNDDMA_Submit ();		// not left locked by an error in the middle of painting
	SDL_DestroyAudioStream (snd_sdl_stream);
	snd_sdl_stream = NULL;
	SDL_QuitSubSystem (SDL_INIT_AUDIO);
}

// the play position in mono samples inside the ring
int SNDDMA_GetDMAPos (void)
{
	return snd_sdl_pos / (dma.samplebits / 8);
}

// the mixer and the clear write the ring between these two. SDL runs the callback with the stream's lock held, so the
// callback waits for the mixer. Nothing in between may call an SDL function that takes the device's lock: the audio
// thread takes that lock before the stream's. An engine error between the two (a longjmp) leaves the lock held; the
// next SNDDMA_BeginPainting does not take it again (it is recursive, so one Submit would not release it), and its
// Submit does
void SNDDMA_BeginPainting (void)
{
	if (snd_sdl_stream && !snd_sdl_locked)
		snd_sdl_locked = SDL_LockAudioStream (snd_sdl_stream);
}

void SNDDMA_Submit (void)
{
	if (snd_sdl_locked)
	{
		SDL_UnlockAudioStream (snd_sdl_stream);
		snd_sdl_locked = false;
	}
}

// the device goes on playing while the window is not active: muted then, unless s_focus is 0
void S_Activate (qboolean active)
{
	if (snd_sdl_stream)
		SDL_SetAudioStreamGain (snd_sdl_stream, !active && s_focus->value ? 0.0f : 1.0f);
}
