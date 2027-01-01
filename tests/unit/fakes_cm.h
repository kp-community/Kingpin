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
// the collision model of a unit test (fakes_cm.c): a wall and boxes, whose traces the test can work out by hand. Needs qcommon.h first.
#ifndef KP_UNIT_FAKES_CM_H
#define KP_UNIT_FAKES_CM_H

// the map: solid with the contents fake_wall_contents where x >= fake_wall_x, empty elsewhere
extern float	fake_wall_x;
extern int		fake_wall_contents;

// a slab in front of it: the contents fake_slab_contents where fake_slab_x <= x <= fake_slab_x2; a trace hits what it reaches first
extern float	fake_slab_x, fake_slab_x2;
extern int		fake_slab_contents;

// the last box CM_HeadnodeForBox was given
extern vec3_t	fake_box_mins, fake_box_maxs;

// the shaped traces (CM_ShapeTrace, CM_TransformedShapeTrace, CM_EntityShapeTrace) record each call. A trace hits only
// where the test gave an answer: for its head node (the map is head node 0), or for CM_EntityShapeTrace for the
// origin of its entity
#define FAKE_MAX_SHAPECALLS	32
typedef struct
{
	qboolean	transformed;		// the call gave origin and angles (CM_TransformedShapeTrace, CM_EntityShapeTrace)
	int			headnode;			// -1 for CM_EntityShapeTrace
	cmentshape_t	entity;			// CM_EntityShapeTrace: the entity's shape; kind CM_ENTSHAPE_NONE for the others
	vec3_t		origin, angles;
	cmobox_t	box;				// the shape's box; all zeros for a sphere or a capsule
	qboolean	sphere;				// the shape has no box and no segment: a sphere, of radius 0 too
	qboolean	capsule;			// the shape has a segment: a capsule
	cmsegment_t	segment;			// a capsule's segment; all zeros for the others
	float		radius;				// a sphere's or a capsule's radius; 0 for a box
	vec3_t		start, end;
	int			mask;
} fake_shapecall_t;

extern fake_shapecall_t	fake_shapecalls[FAKE_MAX_SHAPECALLS];	// in the order made, since FakeCM_Reset
extern int				fake_shapecall_count;

void FakeCM_ShapeAnswer (int headnode, float fraction, int contents);	// a trace through head node hits at this fraction
void FakeCM_ShapeSolid (int headnode, qboolean allsolid);	// that answer starts in solid; allsolid: it never leaves
// the same for CM_EntityShapeTrace against the entity at origin
void FakeCM_EntityShapeAnswer (const vec3_t origin, float fraction, int contents);
void FakeCM_EntityShapeSolid (const vec3_t origin, qboolean allsolid);

// CM_EntityShapeBounds records each call and answers the entity's mins..maxs about origin, not turned
#define FAKE_MAX_BOUNDSCALLS	32
typedef struct
{
	cmentshape_t	entity;
	vec3_t			origin, angles;
} fake_boundscall_t;

extern fake_boundscall_t	fake_boundscalls[FAKE_MAX_BOUNDSCALLS];	// in the order made, since FakeCM_Reset
extern int					fake_boundscall_count;

void FakeCM_Reset (void);										// no wall, no boxes
int FakeCM_Box (vec3_t mins, vec3_t maxs, int contents);		// an inline model's head node: a box with these contents

#endif
