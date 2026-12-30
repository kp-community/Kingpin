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

// gl_rwlist.c: the rounds of the world's deferred draws (gl_rwlist.h)
#include <math.h>
#include <string.h>
#include "gl_rwlist.h"

#define RWL_MAX_SIDE	65536		// the widest or tallest page a round covers: larger than any texture a driver makes

// the cells a page of side texels has along that side
static int RWL_Cells (int side)
{
	return (side - 1) / RWL_CELL + 1;
}

int RWL_CellWords (int width, int height)
{
	if (width <= 0 || height <= 0 || width > RWL_MAX_SIDE || height > RWL_MAX_SIDE)
		return 0;
	return (RWL_Cells (width) * RWL_Cells (height) + 31) / 32;
}

// cells NULL (RWL_CellWords gave 0): the round marks nothing, and every upload meets it
void RWL_Start (rwlround_t *r, unsigned *cells, int width, int height)
{
	r->cells = RWL_CellWords (width, height) ? cells : NULL;
	r->width = width;
	r->height = height;
	r->cols = r->cells ? RWL_Cells (width) : 0;
	r->rows = r->cells ? RWL_Cells (height) : 0;
	RWL_Clear (r);
}

void RWL_Clear (rwlround_t *r)
{
	if (r->cells)
		memset (r->cells, 0, (size_t)RWL_CellWords (r->width, r->height) * sizeof (unsigned));
}

// the cells rect covers once clamped to the page, as columns x0 .. x1 - 1 and rows y0 .. y1 - 1; 0 when it covers none
static int RWL_CellRange (const rwlround_t *r, rwlrect_t rect, rwlrect_t *cells)
{
	int		x0 = rect.x0 > 0 ? rect.x0 : 0, y0 = rect.y0 > 0 ? rect.y0 : 0;
	int		x1 = rect.x1 < r->width ? rect.x1 : r->width, y1 = rect.y1 < r->height ? rect.y1 : r->height;

	if (x0 >= x1 || y0 >= y1)
		return 0;
	cells->x0 = x0 / RWL_CELL;
	cells->y0 = y0 / RWL_CELL;
	cells->x1 = (x1 - 1) / RWL_CELL + 1;
	cells->y1 = (y1 - 1) / RWL_CELL + 1;
	return 1;
}

int RWL_Meets (const rwlround_t *r, rwlrect_t upload)
{
	rwlrect_t	c;
	int			x, y, i;

	if (!r->cells)
		return 1;
	if (!RWL_CellRange (r, upload, &c))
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

void RWL_Mark (rwlround_t *r, rwlrect_t footprint)
{
	rwlrect_t	c;
	int			x, y, i;

	if (!r->cells || !RWL_CellRange (r, footprint, &c))
		return;
	for (y = c.y0; y < c.y1; y++)
		for (x = c.x0; x < c.x1; x++)
		{
			i = y * r->cols + x;
			r->cells[i >> 5] |= 1u << (i & 31);
		}
}

rwlrect_t RWL_Footprint (rwlcoords_t c, int width, int height)
{
	rwlrect_t	whole = { 0, 0, width, height }, f;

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
