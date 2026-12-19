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

// fmt_image.h: the image decoders the engine and the renderer share (qcommon/fmt_image.c, compiled into both). Each takes the
// bytes of a file and its length and gives pixels, size and a reason; none reads a file, prints or raises an error.
#ifndef FMT_IMAGE_H
#define FMT_IMAGE_H

// PNG or JPEG: RGBA8, top row first, malloc'ed (free with free); NULL on failure, with *reason (if not NULL) pointing at a short text.
unsigned char *IMG_DecodePNGJPEG (const unsigned char *buf, int len, int *width, int *height, const char **reason);

// the status of a TGA decode or check
enum { IMG_TGA_OK, IMG_TGA_BAD_TYPE, IMG_TGA_BAD_FORMAT, IMG_TGA_BAD_SIZE, IMG_TGA_SHORT, IMG_TGA_NOMEM };

// the 18-byte header of a TGA file: IMG_TGA_OK for a file IMG_DecodeTGA decodes, else what is wrong with it. *width and
// *height are the header's for IMG_TGA_OK and IMG_TGA_BAD_SIZE, else 0; *info is the image type of IMG_TGA_BAD_TYPE.
int IMG_CheckTGA (const unsigned char *buf, int len, int *width, int *height, unsigned *info);

// TGA type 2 and 10, 24 and 32 bits: *pixels is RGBA8, top row first, malloc'ed, allocated once the file is known to hold them.
// IMG_TGA_SHORT: the file ends early (or is shorter than a header): no pixels, and *width and *height are the header's (0 if
// there is none). *info is the image type of IMG_TGA_BAD_TYPE and the byte count of IMG_TGA_NOMEM.
int IMG_DecodeTGA (const unsigned char *buf, int len, unsigned char **pixels, int *width, int *height, unsigned *info);

// the status of IMG_DecodePCX
enum { IMG_PCX_OK, IMG_PCX_BAD_HEADER, IMG_PCX_MALFORMED, IMG_PCX_NOMEM };

// PCX, 8 bits, run-length: *pixels is width x height palette indices and *palette the 768 bytes of RGB, both malloc'ed. After
// IMG_PCX_BAD_HEADER the size is not set; after IMG_PCX_MALFORMED (a run that goes past the file) it is, and there are no pixels.
int IMG_DecodePCX (const unsigned char *buf, int len, unsigned char **pixels, unsigned char **palette, int *width, int *height);

// WAL: 1 when the size is at least 1 x 1 and the first mip level, which starts at buf + *offset, lies inside the file.
int IMG_CheckWAL (const unsigned char *buf, int len, int *width, int *height, int *offset);

#endif	// FMT_IMAGE_H
