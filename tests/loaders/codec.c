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
// the sound file readers of the engine (client/snd_codec.c, compiled into kploader as it is) on a file: kploader's `wav`
// and `ogg` loaders (tests/README.md, "The loader tests"). They run on every platform: the readers have no engine
// dependencies.
//
//   wav  SND_WavInfo, the whole-file check: the values it gives (and a hash of the floats SND_WavFloats makes), or why
//        it refuses the file
//   ogg  SND_OggDecode: why it refuses the file, or the size of what it decodes
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../client/snd_codec.h"

// FNV-1a over bytes, as the picture loaders hash pixels
static unsigned long long Hash (const unsigned char *data, size_t size)
{
	unsigned long long	h = 14695981039346656037ULL;
	size_t				i;

	for (i = 0; i < size; i++)
		h = (h ^ data[i]) * 1099511628211ULL;
	return h;
}

// a message as a result line holds it: quotes and line ends made harmless
static void Refusal (FILE *results, const char *name, const char *reason)
{
	char	text[512];
	size_t	i;

	for (i = 0; reason[i] && i + 1 < sizeof (text); i++)
		text[i] = (reason[i] == '"' || reason[i] == '\\' || reason[i] == '\n') ? ' ' : reason[i];
	text[i] = 0;
	fprintf (results, "result %s verdict=none msg=\"%s\"", name, text);
}

void Codec_Wav (FILE *results, const char *name, const unsigned char *data, int len)
{
	snd_wavinfo_t	w;
	const char		*why = SND_WavInfo (data, len, &w);
	float			*pcm;

	if (why)
	{
		Refusal (results, name, why);
		return;
	}
	fprintf (results, "result %s verdict=ok format=%d channels=%d rate=%d bits=%d frames=%d loopstart=%d dataofs=%d retail=%d",
		name, w.format, w.channels, w.rate, w.bits, w.frames, w.loopstart, w.dataofs, w.retail);
	pcm = SND_WavFloats (data, &w);
	if (!pcm)
	{
		fprintf (results, " floats=none");
		return;
	}
	fprintf (results, " floats=%016llx", Hash ((const unsigned char *)pcm, sizeof (float) * w.frames * w.channels));
	free (pcm);
}

void Codec_Ogg (FILE *results, const char *name, const unsigned char *data, int len)
{
	float		*pcm = NULL;
	int			frames = 0, channels = 0, rate = 0;
	const char	*why = SND_OggDecode (data, len, &pcm, &frames, &channels, &rate);

	if (why)
	{
		Refusal (results, name, why);
		return;
	}
	fprintf (results, "result %s verdict=ok frames=%d channels=%d rate=%d", name, frames, channels, rate);
	free (pcm);
}
