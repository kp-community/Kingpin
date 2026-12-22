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
// bsplump.h: the header and the lump table of a map file, IBSP or QBSP: facts only, no verdict.
//
// The engine's collision loader and the renderer's map loader both start from these facts and each applies its own policy
// and its own messages. This file is compiled into both as the same source, as sha256.c is; nothing is linked across them.
// It reads the first 160 bytes of the file and nothing else, calls nothing but memset, keeps no state and refuses nothing:
// a lump that lies outside the file is reported as outside, and the caller decides what that means.
//
// game/q_shared.h comes first (the types and qfiles.h's records); this header includes qfiles.h itself.
#ifndef BSPLUMP_H
#define BSPLUMP_H

#include <string.h>

#include "qfiles.h"

typedef enum { BSP_IBSP, BSP_QBSP } bsplayout_t;	// the record set the facts are computed for

#define BSP_ERR_SHORT	(-1)	// the file is shorter than the header

typedef struct
{
	int			fileofs, filelen;	// as the header has them, in native byte order
	int			size;				// bytes of one record in the layout asked for (1 for a lump of bytes)
	int			count;				// filelen / size, rounded down; 0 when filelen is negative
	qboolean	inside;				// 0 <= fileofs, 0 <= filelen and fileofs + filelen <= the file's length
	qboolean	whole;				// 0 <= filelen and filelen is a multiple of size
} bsplump_t;

typedef struct
{
	int			ident, version;		// the first two words of the file as they are: no verdict on either
	bsplayout_t	layout;				// the layout the caller asked for (the ident does not choose it)
	bsplump_t	lumps[HEADER_LUMPS];
} bspinfo_t;

// The facts of the file image data of length bytes. 0, or BSP_ERR_SHORT when length is below the header's size: then
// *out is all zero and data is not read. Only the header is read, so a caller may pass the length of the whole file with
// no more than 160 bytes behind data.
int			BSP_ReadHeader (const void *data, int length, bsplayout_t layout, bspinfo_t *out);

// The size of one record of a lump in a layout: 1 for the lumps of bytes (entities, visibility, lighting, pop).
int			BSP_RecordSize (bsplayout_t layout, int lump);

// True when count records of memsize bytes make a size that fits an int: the guard before an allocation sized from a count.
qboolean	BSP_CountFits (int count, int memsize);

// Little-endian fields of a file image, read byte by byte: no alignment is needed and the host's byte order does not matter.
static inline unsigned int BSP_UInt (const byte *p)
{
	return (unsigned int)p[0] | (unsigned int)p[1] << 8 | (unsigned int)p[2] << 16 | (unsigned int)p[3] << 24;
}

static inline int BSP_Int (const byte *p)
{
	return (int)BSP_UInt (p);
}

static inline unsigned int BSP_UShort (const byte *p)
{
	return (unsigned int)p[0] | (unsigned int)p[1] << 8;
}

static inline int BSP_Short (const byte *p)
{
	return (short)BSP_UShort (p);
}

static inline float BSP_Float (const byte *p)
{
	unsigned int	bits = BSP_UInt (p);
	float			f;

	memcpy (&f, &bits, sizeof(f));
	return f;
}

#endif
