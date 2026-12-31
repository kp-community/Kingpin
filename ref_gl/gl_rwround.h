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
 * gl_rwround.h: the rounds of the world's deferred draws (gl_rworld.c). The surfaces lit by dynamic lights share one
 * lightmap page; a round uploads several of their lightmaps into it and then draws them, as long as no upload overwrites
 * texels an earlier draw of the round reads. A round marks the texels its draws read in cells of RWR_CELL texels a side.
 * No GL and no host calls: the unit tests call it directly.
 */
#ifndef GL_RWROUND_H
#define GL_RWROUND_H

typedef struct { int x0, y0, x1, y1; } rwrrect_t;		// lightmap texels x0 <= x < x1, y0 <= y < y1
typedef struct { float s0, t0, s1, t1; } rwrcoords_t;	// the least and greatest lightmap coordinates of a draw (0 .. 1)

#define RWR_CELL	16		// texels a side of the cells a round marks; testing whole cells can end a round early, never late

typedef struct
{
	unsigned	*cells;		// a bit a cell, row by row; room the caller owns (RWR_CellWords)
	int			words;		// the words of cells (0 without cells)
	int			cols, width, height;	// cells in a row; the page's size in texels
} rwrround_t;

int       RWR_CellWords (int width, int height);	// the words of cells a round over a page of width x height texels needs
void      RWR_Start (rwrround_t *r, unsigned *cells, int width, int height);	// an empty round over such a page
void      RWR_Clear (rwrround_t *r);					// empty again
int       RWR_Meets (const rwrround_t *r, rwrrect_t upload);	// 1 when upload, clamped to the page, covers a marked cell
void      RWR_Mark (rwrround_t *r, rwrrect_t footprint);		// the cells footprint covers, clamped to the page, marked

// the texels a draw with coordinates c reads from a page of width x height texels: its bilinear reach and one more texel
// each side; the whole page when that reaches past the page's edge (the lookup wraps there), or a coordinate is
// outside the page or not a finite number
rwrrect_t RWR_Footprint (rwrcoords_t c, int width, int height);

#endif
