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
 * readback.c: a shot. The finished back buffer of the renderer's context is read before EndFrame swaps it, hashed and,
 * with --pictures, written as <out>/kpshot_<n>.tga. Its hash line (RGB rows, bottom-up as read back):
 *   shot <n> <w>x<h> frame=<first 16 hex of the SHA-256> tiles=<4 hex per 32x32 tile, rows from the bottom>
 * The tile hashes (16-bit FNV-1a) say which parts of a frame that differs have changed.
 */
#include <stdlib.h>
#include "kpreplay.h"
#include "../../qcommon/sha256.h"

#define TILE			32
#define FNV_OFFSET		2166136261u
#define FNV_PRIME		16777619u
#define TGA_HEADER		18
#define TGA_TRUECOLOR	2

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

// an uncompressed true-colour TGA, bottom-up as read back (the RGB rows are turned into BGR in place)
static void WriteTGA (int number, unsigned char *rgb, int w, int h)
{
	unsigned char	hdr[TGA_HEADER] = { 0 }, t;
	char			path[MAX_PATH_TEXT];
	size_t			i, size = (size_t)w * h * 3;
	FILE			*f;

	for (i = 0; i < size; i += 3)
	{
		t = rgb[i];
		rgb[i] = rgb[i + 2];
		rgb[i + 2] = t;
	}
	hdr[2] = TGA_TRUECOLOR;
	hdr[12] = w & 255;
	hdr[13] = (unsigned char)(w >> 8);
	hdr[14] = h & 255;
	hdr[15] = (unsigned char)(h >> 8);
	hdr[16] = 24;
	snprintf (path, sizeof (path), "%s/kpshot_%d.tga", opt.out, number);
	f = fopen (path, "wb");
	if (!f)
		return;
	fwrite (hdr, 1, sizeof (hdr), f);
	fwrite (rgb, 1, size, f);
	fclose (f);
}

void Shot_Take (int number)
{
	int				w = vid_width, h = vid_height;
	unsigned char	*rgb = w > 0 && h > 0 ? Host_ReadBack (w, h) : NULL;

	if (!rgb)
	{
		printf ("shot %d: the frame could not be read back\n", number);
		return;
	}
	HashLine (number, rgb, w, h);
	if (opt.pictures)
		WriteTGA (number, rgb, w, h);
	free (rgb);
}
