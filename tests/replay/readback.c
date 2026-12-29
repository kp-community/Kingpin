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
// a shot: the finished frame as the renderer's own screenshot command writes it, hashed and optionally kept as a TGA
#include <stdlib.h>
#include "kpreplay.h"
#include "../../qcommon/sha256.h"

#define TILE			32
#define FNV_OFFSET		2166136261u
#define FNV_PRIME		16777619u
#define TGA_HEADER		18
#define TGA_TRUECOLOR	2
#define TGA_TOP_LEFT	0x20		// attribute bit: the rows start at the top

rr_buf_t	shot_hashes;

static void HashLine (int number, const unsigned char *rgb, int w, int h)
{
	char		hex[SHA256_HEX];
	int			tx, ty, x, y;
	uint32_t	fnv;

	SHA256_Of (rgb, (size_t)w * h * 3, hex);
	RR_Printf (&shot_hashes, "shot %d %dx%d frame=%.16s tiles=", number, w, h, hex);
	for (ty = 0; ty < h; ty += TILE)
		for (tx = 0; tx < w; tx += TILE)
		{
			fnv = FNV_OFFSET;
			for (y = ty; y < ty + TILE && y < h; y++)
				for (x = tx * 3; x < (tx + TILE) * 3 && x < w * 3; x++)
					fnv = (fnv ^ rgb[(size_t)y * w * 3 + x]) * FNV_PRIME;
			RR_Printf (&shot_hashes, "%04x", (unsigned)((fnv ^ (fnv >> 16)) & 0xffff));
		}
	RR_Printf (&shot_hashes, "\n");
}

// the file the screenshot command writes: <gamedir>/scrnshot/kingpin000.tga (imports.c sets the cvars that pick the
// name and the format)
static void ShotPath (char *path, size_t size)
{
	snprintf (path, size, "%s/scrnshot/kingpin000.tga", Imp_Gamedir ());
}

// the whole file, or NULL; *size is its length
static unsigned char *ReadFile (const char *path, size_t *size)
{
	FILE			*f = fopen (path, "rb");
	unsigned char	*data = NULL;
	long			length;

	if (!f)
		return NULL;
	if (!fseek (f, 0, SEEK_END) && (length = ftell (f)) > 0 && !fseek (f, 0, SEEK_SET)
		&& (data = malloc ((size_t)length)) != NULL)
	{
		*size = (size_t)length;
		if (fread (data, 1, *size, f) != *size)
		{
			free (data);
			data = NULL;
		}
	}
	fclose (f);
	return data;
}

// the picture of an uncompressed, bottom-up true-colour TGA: its width and height, and where its rows start; NULL when
// the file is anything else
static const unsigned char *TGAPixels (const unsigned char *file, size_t size, int *w, int *h)
{
	if (size < TGA_HEADER || file[2] != TGA_TRUECOLOR || file[16] != 24 || file[17] & TGA_TOP_LEFT || file[0])
		return NULL;
	*w = file[12] | file[13] << 8;
	*h = file[14] | file[15] << 8;
	return *w > 0 && *h > 0 && size == TGA_HEADER + (size_t)*w * *h * 3 ? file + TGA_HEADER : NULL;
}

// --pictures: the renderer's file, kept as <out>/kpshot_<n>.tga
static void KeepTGA (int number, const unsigned char *file, size_t size)
{
	char	path[MAX_PATH_TEXT];
	FILE	*f;

	snprintf (path, sizeof (path), "%s/kpshot_%d.tga", opt.out, number);
	f = fopen (path, "wb");
	if (!f)
		return;
	fwrite (file, 1, size, f);
	fclose (f);
}

void Shot_Take (int number)
{
	char			path[MAX_PATH_TEXT];
	size_t			size = 0, i;
	int				w, h;
	unsigned char	*file, *rgb;
	const unsigned char	*bgr;

	if (!Imp_Screenshot ())
	{
		printf ("shot %d: the renderer has no screenshot command\n", number);
		return;
	}
	ShotPath (path, sizeof (path));
	file = ReadFile (path, &size);
	remove (path);
	bgr = file ? TGAPixels (file, size, &w, &h) : NULL;
	if (!bgr)
	{
		printf ("shot %d: no picture in %s\n", number, path);
		free (file);
		return;
	}
	rgb = malloc ((size_t)w * h * 3);
	if (!rgb)
	{
		free (file);
		return;
	}
	for (i = 0; i < (size_t)w * h * 3; i += 3)
	{
		rgb[i] = bgr[i + 2];
		rgb[i + 1] = bgr[i + 1];
		rgb[i + 2] = bgr[i];
	}
	HashLine (number, rgb, w, h);
	if (opt.pictures)
		KeepTGA (number, file, size);
	free (rgb);
	free (file);
}
