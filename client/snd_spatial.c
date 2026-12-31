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
// snd_spatial.c: sets each playing voice's targets once a frame (S_Update), from the listener and the world around it:
// Doppler on looping sounds (s_doppler), and occlusion, air absorption and water (s_spatial_eq), through the world view
// the listener record lends. Both settings are 0 by default, and then every voice stays neutral. For now no voice's
// targets change.
#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "snd_loc.h"

#define SND_TRACE_MS			64		// a voice's occlusion is traced at most once in this much client time
#define SND_RAY_SPREAD			24		// the side rays pass this many units to each side of the source
#define SND_RAY_NEAR_SOURCE		4		// a ray stopped within this many units of the source is not blocked
#define SND_TRACES_PER_FRAME	24		// the rays cast in a frame over all voices, at most
#define SND_QUIET_VOL			16		// a voice whose louder side is below this (of 255) is not traced or filtered
#define SND_DOPPLER_NEAR		64		// a source nearer than this (units) is not shifted

cvar_t	*s_doppler;
cvar_t	*s_spatial_eq;

void S_SpatialInit (void)
{
	s_doppler = Cvar_Get ("s_doppler", "0", CVAR_ARCHIVE);
	s_spatial_eq = Cvar_Get ("s_spatial_eq", "0", CVAR_ARCHIVE);
}

void S_SpatialTargets (channel_t *ch, const snd_listener_t *listener)
{
}
