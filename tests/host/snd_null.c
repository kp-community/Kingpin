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
// the null sound device: 16-bit stereo at the rate s_khz asks for, a ring the mixer paints into, played at the virtual
// clock's pace with no thread
#include "../../client/client.h"
#include "../../client/snd_loc.h"
#include "host.h"

#define RING_SAMPLES	32768		// mono samples, a power of two

static byte		ring[RING_SAMPLES * 2];		// 16-bit samples

qboolean SNDDMA_Init (void)
{
	memset (ring, 0, sizeof(ring));
	dma.channels = 2;
	dma.samplebits = 16;
	dma.speed = S_DeviceSpeed ();
	dma.samples = RING_SAMPLES;
	dma.submission_chunk = 1;
	dma.samplepos = 0;
	dma.buffer = ring;
	return true;
}

// the mono sample the device plays now
int SNDDMA_GetDMAPos (void)
{
	return (int)((long long)host_time * dma.speed / 1000 * dma.channels & (dma.samples - 1));
}

void SNDDMA_Shutdown (void)
{
	dma.buffer = NULL;
}

void SNDDMA_BeginPainting (void)
{
}

void SNDDMA_Submit (void)
{
}
