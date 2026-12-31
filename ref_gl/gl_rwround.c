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

// gl_rwround.c: the rounds of the world's deferred draws (gl_rwround.h)
#include <math.h>
#include <string.h>
#include "gl_rwround.h"

#define RWR_MAX_SIDE	65536		// the widest or tallest page a round covers: larger than any texture a driver makes

// the cells a page of side texels has along that side
static int RWR_Cells (int side)
{
	return (side - 1) / RWR_CELL + 1;
}

int RWR_CellWords (int width, int height)
{
	if (width <= 0 || height <= 0 || width > RWR_MAX_SIDE || height > RWR_MAX_SIDE)
		return 0;
	return (RWR_Cells (width) * RWR_Cells (height) + 31) / 32;
}

// an empty round over a page. A page too large for RWR_CellWords gets no cells: nothing is marked, and every upload
// meets the round
void RWR_Start (rwrround_t *r, unsigned *cells, int width, int height)
{
	r->words = RWR_CellWords (width, height);
	r->cells = r->words ? cells : NULL;
	r->width = width;
	r->height = height;
	r->cols = r->cells ? RWR_Cells (width) : 0;
	RWR_Clear (r);
}

void RWR_Clear (rwrround_t *r)
{
	if (r->cells)
		memset (r->cells, 0, (size_t)r->words * sizeof (unsigned));
}

// the cells rect covers once clamped to the page, as columns x0 .. x1 - 1 and rows y0 .. y1 - 1; 0 when it covers none
static int RWR_CellRange (const rwrround_t *r, rwrrect_t rect, rwrrect_t *cells)
{
	int		x0 = rect.x0 > 0 ? rect.x0 : 0, y0 = rect.y0 > 0 ? rect.y0 : 0;
	int		x1 = rect.x1 < r->width ? rect.x1 : r->width, y1 = rect.y1 < r->height ? rect.y1 : r->height;

	if (x0 >= x1 || y0 >= y1)
		return 0;
	cells->x0 = x0 / RWR_CELL;
	cells->y0 = y0 / RWR_CELL;
	cells->x1 = (x1 - 1) / RWR_CELL + 1;
	cells->y1 = (y1 - 1) / RWR_CELL + 1;
	return 1;
}

int RWR_Meets (const rwrround_t *r, rwrrect_t upload)
{
	rwrrect_t	c;
	int			x, y, i;

	if (!r->cells)
		return 1;
	if (!RWR_CellRange (r, upload, &c))
		return 0;
	for (y = c.y0; y < c.y1; y++)
		for (x = c.x0; x < c.x1; x++)
		{
			i = y * r->cols + x;
			if (r->cells[i >> 5] & (1u << (i & 31)))
				return 1;
		}
	return 0;
}

void RWR_Mark (rwrround_t *r, rwrrect_t footprint)
{
	rwrrect_t	c;
	int			x, y, i;

	if (!r->cells || !RWR_CellRange (r, footprint, &c))
		return;
	for (y = c.y0; y < c.y1; y++)
		for (x = c.x0; x < c.x1; x++)
		{
			i = y * r->cols + x;
			r->cells[i >> 5] |= 1u << (i & 31);
		}
}

rwrrect_t RWR_Footprint (rwrcoords_t c, int width, int height)
{
	rwrrect_t	whole = { 0, 0, width, height }, f;

	// written so that a coordinate that is not a number fails it
	if (!(c.s0 >= 0 && c.s0 <= c.s1 && c.s1 <= 1 && c.t0 >= 0 && c.t0 <= c.t1 && c.t1 <= 1))
		return whole;
	// a bilinear lookup at u reads texels floor (u - 0.5) and the one after it
	f.x0 = (int)floorf (c.s0 * (float)width - 0.5f) - 1;
	f.y0 = (int)floorf (c.t0 * (float)height - 0.5f) - 1;
	f.x1 = (int)floorf (c.s1 * (float)width - 0.5f) + 3;
	f.y1 = (int)floorf (c.t1 * (float)height - 0.5f) + 3;
	if (f.x0 < 0 || f.y0 < 0 || f.x1 > width || f.y1 > height)
		return whole;
	return f;
}
