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
// the client's queries on its copy of the world (cl_world.c): traces against the map and the solid entities of one
// snapshot, and the contents of a point. Needs qcommon.h first (cmshape_t, cmentshape_t). Everything pointed to is
// borrowed for the call and kept by no one.
#ifndef CL_WORLD_H
#define CL_WORLD_H

// the solid entities of one snapshot
typedef struct
{
	const entity_state_t	*ents;			// a ring of entity states
	int						ring_mask;		// its size less one (a power of two)
	int						first, count;	// the snapshot's range in the ring
	struct cmodel_s *const	*models;		// inline models by modelindex
	int						num_models;		// its entries: a solid entity's model index at or past it is not solid
	const float				*origins;		// where the range's entities are: three floats (x, y, z) each, in the
											// range's order; NULL: their states' origins
	const cmentshape_t		*shapes;		// a ring beside ents (the same ring_mask): each entity's shape; NULL: none
} cl_world_t;

// what a trace stops at
typedef struct
{
	int		world_mask;		// contents the map stops it at
	int		ent_mask;		// contents the solid entities stop it at
	int		ignore;			// entity number left out; 0 = none
} cl_clip_t;

trace_t	CL_WorldTrace (const cl_world_t *w, vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, const cl_clip_t *clip);
int		CL_WorldPointContents (const cl_world_t *w, vec3_t point);

// as CL_WorldTrace, for a shape: a box with axes of its own or a sphere (CM_ShapeTrace)
trace_t	CL_WorldShapeTrace (const cl_world_t *w, const vec3_t start, const vec3_t end, const cmshape_t *shape,
			const cl_clip_t *clip);

// as CL_WorldTrace, but through the world's see-through brushes and the entities drawn with alpha surfaces (up to eight of them)
trace_t	CL_WorldTraceThroughAlpha (const cl_world_t *w, vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, const cl_clip_t *clip);

#endif
