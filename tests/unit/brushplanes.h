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
// brushplanes.h: a convex brush given as its planes, as the shapes' clips take it (qcommon/cmhull.h), and the brushes
// the collision unit tests share. game/q_shared.h comes first.
#ifndef BRUSHPLANES_H
#define BRUSHPLANES_H

#define MAX_SIDES	24

// a brush given as planes: numsides x (normal, dist)
typedef struct
{
	float	planes[4 * MAX_SIDES];
	int		numsides;
} brush_t;

static inline void add_plane (brush_t *b, float x, float y, float z, float dist)
{
	float	*p = b->planes + 4 * b->numsides++;

	p[0] = x;
	p[1] = y;
	p[2] = z;
	p[3] = dist;
}

// the box brush mins..maxs, sides +x, -x, +y, -y, +z, -z (cmworld.py's order); skip: a side to leave out (-1: none)
static inline void box_brush (brush_t *b, const vec3_t mins, const vec3_t maxs, int skip)
{
	int		i;
	vec3_t	n;

	b->numsides = 0;
	for (i=0 ; i<6 ; i++)
	{
		if (i == skip)
			continue;
		VectorClear (n);
		n[i >> 1] = (i & 1) ? -1 : 1;
		add_plane (b, n[0], n[1], n[2], (i & 1) ? -mins[i >> 1] : maxs[i >> 1]);
	}
}

// cmw_wedge's *1: x >= 0, z >= 0, y within 64, 0.6 x + 0.8 z <= 76.8
static inline void wedge_brush (brush_t *b)
{
	b->numsides = 0;
	add_plane (b, -1, 0, 0, 0);
	add_plane (b, 0, 0, -1, 0);
	add_plane (b, 0, 1, 0, 64);
	add_plane (b, 0, -1, 0, 64);
	add_plane (b, 0.6f, 0, 0.8f, 76.8f);
}

#endif
