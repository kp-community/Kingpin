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
// bsplump.h: the header and the lump table of a map file, IBSP or QBSP, and its records as plain integers: facts only, no
// verdict.
//
// The engine's collision loader and the renderer's map loader both start from these facts and each applies its own policy
// and its own messages. This file is compiled into both as the same source, as sha256.c is; nothing is linked across them.
// It keeps no state, calls nothing but memset, memcpy, memcmp, floor and ceil, and refuses nothing: a lump that lies outside the file
// is reported as outside, a record is read as it is, and the caller decides what that means. BSP_ReadHeader reads the
// first 160 bytes of the file; the record readers read the record they are asked for; BSP_ReadBspx reads the directory
// after the lumps.
//
// game/q_shared.h comes first (the types and qfiles.h's records); this header includes qfiles.h itself.
#ifndef BSPLUMP_H
#define BSPLUMP_H

#include <math.h>
#include <string.h>

#include "qfiles.h"

// the record set the facts are computed for; BSP_UNKNOWN (a file whose identifier is neither) has the IBSP record sizes
typedef enum { BSP_IBSP, BSP_QBSP, BSP_UNKNOWN } bsplayout_t;

#define BSP_ERR_SHORT	(-1)	// the file is shorter than the header

typedef struct
{
	int			fileofs, filelen;	// as the header has them, in native byte order
	int			size;				// bytes of one record in the layout asked for (1 for a lump of bytes)
	int			count;				// filelen / size, rounded down; 0 when filelen is negative
	qboolean	inside;				// 0 <= fileofs, 0 <= filelen and fileofs + filelen <= the file's length
	qboolean	whole;				// 0 <= filelen and filelen is a multiple of size
} bsplump_t;

typedef struct bspinfo_s
{
	int			ident, version;		// the first two words of the file as they are: no verdict on either
	bsplayout_t	layout;				// the layout the caller asked for (the ident does not choose it)
	bsplump_t	lumps[HEADER_LUMPS];
} bspinfo_t;

// The facts of the file image data of length bytes. 0, or BSP_ERR_SHORT when length is below the header's size: then
// *out is all zero and data is not read. Only the header is read, so a caller may pass the length of the whole file with
// no more than 160 bytes behind data.
int			BSP_ReadHeader (const void *data, int length, bsplayout_t layout, bspinfo_t *out);

// The size of one record of a lump in a layout: 1 for the lumps of bytes (entities, visibility, lighting, pop); BSP_UNKNOWN
// has the IBSP sizes.
int			BSP_RecordSize (bsplayout_t layout, int lump);

// True when count records of memsize bytes make a size that fits an int: the guard before an allocation sized from a count.
qboolean	BSP_CountFits (int count, int memsize);

// A widened lump's record as plain integers, the same for both layouts. IBSP fields widen with their sign in the file; a
// QBSP unsigned field above INT_MAX reads as -1. Each field says what -1 is. A range from the file is checked as
// first < 0 || num < 0 || first > count - num, never first + num > count.
typedef struct
{
	int			planenum;			// -1 is no plane: refused
	int			children[2];		// -(leaf + 1) for a leaf: -1 is leaf 0
	float		mins[3], maxs[3];
	int			firstface;			// -1 is no face: refused
	int			numfaces;			// -1 is no count: refused
} bspnode_t;

typedef struct
{
	int			contents;			// -1 is refused by the renderer, whose tree marks a node with it
	int			cluster;			// -1 is legal: the leaf is in no cluster
	int			area;				// -1 is no area: refused
	float		mins[3], maxs[3];
	int			firstleafface;		// -1 is no leaf face: refused
	int			numleaffaces;		// -1 is no count: refused
	int			firstleafbrush;		// -1 is no leaf brush: refused
	int			numleafbrushes;		// -1 is no count: refused
} bspleaf_t;

typedef struct
{
	int			planenum;			// -1 is no plane: refused
	int			side;				// 0 the plane's front, any other value (-1 too) its back
	int			firstedge;			// -1 is no surface edge: refused
	int			numedges;			// -1 is no count: refused
	int			texinfo;			// -1 is no texinfo: refused
	byte		styles[MAXLIGHTMAPS];
	int			lightofs;			// -1 is legal: the face has no light samples
} bspface_t;

typedef struct
{
	int			v[2];				// -1 is no vertex: refused
} bspedge_t;

typedef struct
{
	int			planenum;			// -1 is no plane: refused
	int			texinfo;			// -1 is legal: the side has no surface
} bspbrushside_t;

// Record i of a widened lump of the file image data, in info's layout (BSP_UNKNOWN reads IBSP records). The caller has
// checked that the lump is inside the file and whole, and that 0 <= i < its count. BSP_LeafFace and BSP_LeafBrush return
// the face or brush number (-1 is none: refused).
void		BSP_Node (const bspinfo_t *info, const void *data, int i, bspnode_t *out);
void		BSP_Leaf (const bspinfo_t *info, const void *data, int i, bspleaf_t *out);
void		BSP_Face (const bspinfo_t *info, const void *data, int i, bspface_t *out);
void		BSP_Edge (const bspinfo_t *info, const void *data, int i, bspedge_t *out);
void		BSP_BrushSide (const bspinfo_t *info, const void *data, int i, bspbrushside_t *out);
int			BSP_LeafFace (const bspinfo_t *info, const void *data, int i);
int			BSP_LeafBrush (const bspinfo_t *info, const void *data, int i);

// The layout of a file by its identifier: BSP_IBSP, BSP_QBSP, or BSP_UNKNOWN (also for a file shorter than 4 bytes).
bsplayout_t	BSP_Layout (const void *data, int length);

// The BSPX directory some compilers write after the lumps. It starts at the end of the lump that ends last (the header's
// end when no lump is inside the file), rounded up to 4: the four bytes BSPX, a count, then for each entry a name of
// BSPX_NAMELEN bytes and its offset and length. Returns the number of entries, of which the first max are written to out
// (each name ends with a zero byte after its BSPX_NAMELEN bytes); 0 when the file holds no directory; BSP_ERR_BSPX when it
// starts one that does not lie in the file (no count, or more entries than the bytes after it hold). An entry's range is
// a fact (inside), as a lump's is.
#define BSP_ERR_BSPX	(-2)
#define BSPX_NAMELEN	24
typedef struct
{
	char		name[BSPX_NAMELEN + 1];
	int			fileofs, filelen;	// as the directory has them, in native byte order
	qboolean	inside;				// 0 <= fileofs, 0 <= filelen and fileofs + filelen <= the file's length
} bspxlump_t;
int			BSP_ReadBspx (const void *data, int length, const bspinfo_t *info, bspxlump_t *out, int max);

// The first entry of the BSPX directory whose name is name (at most BSPX_NAMELEN characters, the rest of the entry's
// name zero bytes) into *out: 1; 0 when the file has no directory or no such entry; BSP_ERR_BSPX when the directory is
// damaged (as BSP_ReadBspx). Whether the entry lies in the file is out->inside.
int			BSP_FindBspx (const void *data, int length, const bspinfo_t *info, const char *name, bspxlump_t *out);

// True for an IBSP file whose lumps all lie in the file as whole records and whose counts are within what the clients that
// join with protocol 32 can load (the limits of bsplump.c); false for every other layout. The server's test of whether a
// map is one clients of protocol 32 can play calls it; the renderer compiles it unused.
qboolean	BSP_FitsOriginal (const bspinfo_t *info);

// True when every face with a lightmap (its texinfo has neither SURF_SKY nor SURF_WARP) of the IBSP file image data has
// extents and a lightmap the original game's renderer can build: below 128 luxels wide, at most 128 high and at most 867
// in all (the limits of bsplump.c). The file's lumps must all be inside it and whole (BSP_FitsOriginal says so); the
// records are the file's, so every index a face leads to is tested against its lump's count, and a face that names
// something outside does not fit. The server's test calls it; the renderer compiles it unused.
qboolean	BSP_LightmapsFitOriginal (const bspinfo_t *info, const void *data);

// The extents of a face on one texture axis, from the coordinates of its vertexes. A coordinate is a vertex's position
// dotted with the axis (four floats: the direction and the offset); the coordinates of a face must all be numbers inside
// MAX_SURFACE_COORD texels, so that their cells of 16 texels fit an int. The renderer's CalcSurfaceExtents and
// BSP_LightmapsFitOriginal both use these, so that they cannot disagree.
#define	MAX_SURFACE_COORD	100000000.0f

typedef struct
{
	float		mins, maxs;			// the lowest and the highest coordinate added
	qboolean	bad;				// a coordinate that is not a number, or out of range, was added
} bspaxis_t;

static inline float BSP_TexCoord (const float *position, const float *axis)
{
	return position[0] * axis[0] + position[1] * axis[1] + position[2] * axis[2] + axis[3];
}

// the coordinate of a face's next vertex (first: of its first one)
static inline void BSP_AxisAdd (bspaxis_t *a, float coord, qboolean first)
{
	if (!(coord > -MAX_SURFACE_COORD && coord < MAX_SURFACE_COORD))
		a->bad = true;
	if (first || coord < a->mins)
		a->mins = coord;
	if (first || coord > a->maxs)
		a->maxs = coord;
}

// The texture mins and the extents of the axis, both multiples of 16 (the grid of lightmap luxels the face's coordinates
// fall in); false, and neither set, when a coordinate was bad.
static inline qboolean BSP_AxisExtents (const bspaxis_t *a, int *texturemins, int *extents)
{
	int		lo, hi;

	if (a->bad)
		return false;
	lo = (int)floor (a->mins / 16);
	hi = (int)ceil (a->maxs / 16);
	*texturemins = lo * 16;
	*extents = (hi - lo) * 16;
	return true;
}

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
