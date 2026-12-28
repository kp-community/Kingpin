/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// world.c -- world query functions

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "server.h"
#include <stddef.h>

/*
===============================================================================

ENTITY AREA CHECKING

FIXME: this use of "area" is different from the bsp file use
===============================================================================
*/

// (type *)STRUCT_FROM_LINK(link_t *link, type, member)
// ent = STRUCT_FROM_LINK(link,entity_t,order)
// FIXME: remove this mess!
#define	STRUCT_FROM_LINK(l,t,m) ((t *)((byte *)l - offsetof(t, m)))

#define	EDICT_FROM_AREA(l) STRUCT_FROM_LINK(l,edict_t,area)

typedef struct areanode_s
{
	int		axis;		// -1 = leaf node
	float	dist;
	struct areanode_s	*children[2];
	link_t	trigger_edicts;
	link_t	solid_edicts;
} areanode_t;

#define	AREA_DEPTH	4
#define	AREA_NODES	32

areanode_t	sv_areanodes[AREA_NODES];
int			sv_numareanodes;

float	*area_mins, *area_maxs;
edict_t	**area_list;
int		area_count, area_maxcount;
int		area_type;

static qboolean	sv_hull_reported[MAX_EDICTS];	// entities SV_HullForEntity has reported on this map


// ClearLink is used for new headnodes
void ClearLink (link_t *l)
{
	l->prev = l->next = l;
}

void RemoveLink (link_t *l)
{
	l->next->prev = l->prev;
	l->prev->next = l->next;
}

void InsertLinkBefore (link_t *l, link_t *before)
{
	l->next = before;
	l->prev = before->prev;
	l->prev->next = l;
	l->next->prev = l;
}

/*
===============
SV_CreateAreaNode

Builds a uniformly subdivided tree for the given world size
===============
*/
areanode_t *SV_CreateAreaNode (int depth, vec3_t mins, vec3_t maxs)
{
	areanode_t	*anode;
	vec3_t		size;
	vec3_t		mins1, maxs1, mins2, maxs2;

	anode = &sv_areanodes[sv_numareanodes];
	sv_numareanodes++;

	ClearLink (&anode->trigger_edicts);
	ClearLink (&anode->solid_edicts);
	
	if (depth == AREA_DEPTH)
	{
		anode->axis = -1;
		anode->children[0] = anode->children[1] = NULL;
		return anode;
	}
	
	VectorSubtract (maxs, mins, size);
	if (size[0] > size[1])
		anode->axis = 0;
	else
		anode->axis = 1;
	
	anode->dist = 0.5 * (maxs[anode->axis] + mins[anode->axis]);
	VectorCopy (mins, mins1);	
	VectorCopy (mins, mins2);	
	VectorCopy (maxs, maxs1);	
	VectorCopy (maxs, maxs2);	
	
	maxs1[anode->axis] = mins2[anode->axis] = anode->dist;
	
	anode->children[0] = SV_CreateAreaNode (depth+1, mins2, maxs2);
	anode->children[1] = SV_CreateAreaNode (depth+1, mins1, maxs1);

	return anode;
}

/*
===============
SV_ClearWorld

===============
*/
void SV_ClearWorld (void)
{
	memset (sv_areanodes, 0, sizeof(sv_areanodes));
	sv_numareanodes = 0;
	memset (sv_hull_reported, 0, sizeof(sv_hull_reported));
	SV_CreateAreaNode (0, sv.models[1]->mins, sv.models[1]->maxs);
	SV_AntilagClear ();
	SV_EntityShapesClear ();
}


/*
===============
SV_UnlinkEdict

===============
*/
void SV_UnlinkEdict (edict_t *ent)
{
	if (!ent->area.prev)
		return;		// not linked in anywhere
	RemoveLink (&ent->area);
	ent->area.prev = ent->area.next = NULL;
}


/*
===============
SV_EntityAbsBounds

The abs box: the bounds of the entity's shape when it collides as one, a turned SOLID_BSP model's reach, else its box
===============
*/
static void SV_EntityAbsBounds (edict_t *ent)
{
	const cmentshape_t	*shape;

	shape = SV_EntityShape (ent);
	if (shape)
		CM_EntityShapeBounds (shape, ent->s.origin, ent->s.angles, ent->absmin, ent->absmax);
	else if (ent->solid == SOLID_BSP &&
	(ent->s.angles[0] || ent->s.angles[1] || ent->s.angles[2]) )
	{	// expand for rotation
		float		max, v;
		int			i;

		max = 0;
		for (i=0 ; i<3 ; i++)
		{
			v =fabs( ent->mins[i]);
			if (v > max)
				max = v;
			v =fabs( ent->maxs[i]);
			if (v > max)
				max = v;
		}
		for (i=0 ; i<3 ; i++)
		{
			ent->absmin[i] = ent->s.origin[i] - max;
			ent->absmax[i] = ent->s.origin[i] + max;
		}
	}
	else
	{	// normal
		VectorAdd (ent->s.origin, ent->mins, ent->absmin);	
		VectorAdd (ent->s.origin, ent->maxs, ent->absmax);
	}

	// because movement is clipped an epsilon away from an actual edge,
	// we must fully check even when bounding boxes don't quite touch
	ent->absmin[0] -= 1;
	ent->absmin[1] -= 1;
	ent->absmin[2] -= 1;
	ent->absmax[0] += 1;
	ent->absmax[1] += 1;
	ent->absmax[2] += 1;
}

/*
===============
SV_LinkEdict

===============
*/
#define MAX_TOTAL_ENT_LEAFS		128
void SV_LinkEdict (edict_t *ent)
{
	areanode_t	*node;
	int			leafs[MAX_TOTAL_ENT_LEAFS];
	int			clusters[MAX_TOTAL_ENT_LEAFS];
	int			num_leafs;
	int			i, j, k;
	int			area;
	int			topnode;

	if (ent->area.prev)
		SV_UnlinkEdict (ent);	// unlink from old position
		
	if (ent == ge->edicts)
		return;		// don't add the world

	if (!ent->inuse)
		return;

	// set the size
	VectorSubtract (ent->maxs, ent->mins, ent->size);
	
	// encode the size into the entity_state for client prediction
	if (ent->solid == SOLID_BBOX && !(ent->svflags & SVF_DEADMONSTER))
	{	// assume that x/y are equal and symetric
		i = ent->maxs[0]/8;
		if (i<1)
			i = 1;
		if (i>31)
			i = 31;

		// z is not symetric
		j = (-ent->mins[2])/8;
		if (j<1)
			j = 1;
		if (j>31)
			j = 31;

		// and z maxs can be negative...
		k = (ent->maxs[2]+32)/8;
		if (k<1)
			k = 1;
		if (k>63)
			k = 63;

		ent->s.solid = (k<<10) | (j<<5) | i;
	}
	else if (ent->solid == SOLID_BSP)
	{
		ent->s.solid = 31;		// a solid_bbox will never create this value
	}
	else
		ent->s.solid = 0;

	SV_EntityAbsBounds (ent);

// link to PVS leafs
	ent->num_clusters = 0;
	ent->areanum = 0;
	ent->areanum2 = 0;

	//get all leafs, including solids
	num_leafs = CM_BoxLeafnums (ent->absmin, ent->absmax,
		leafs, MAX_TOTAL_ENT_LEAFS, &topnode);

	// set areas
	for (i=0 ; i<num_leafs ; i++)
	{
		clusters[i] = CM_LeafCluster (leafs[i]);
		area = CM_LeafArea (leafs[i]);
		if (area)
		{	// doors may legally straggle two areas,
			// but nothing should evern need more than that
			if (ent->areanum && ent->areanum != area)
			{
				if (ent->areanum2 && ent->areanum2 != area && sv.state == ss_loading)
					Com_DPrintf ("Object touching 3 areas at %f %f %f\n",
					ent->absmin[0], ent->absmin[1], ent->absmin[2]);
				ent->areanum2 = area;
			}
			else
				ent->areanum = area;
		}
	}

	if (num_leafs >= MAX_TOTAL_ENT_LEAFS)
	{	// assume we missed some leafs, and mark by headnode
		ent->num_clusters = -1;
		ent->headnode = topnode;
	}
	else
	{
		ent->num_clusters = 0;
		for (i=0 ; i<num_leafs ; i++)
		{
			if (clusters[i] == -1)
				continue;		// not a visible leaf
			for (j=0 ; j<i ; j++)
				if (clusters[j] == clusters[i])
					break;
			if (j == i)
			{
				if (ent->num_clusters == MAX_ENT_CLUSTERS)
				{	// assume we missed some leafs, and mark by headnode
					ent->num_clusters = -1;
					ent->headnode = topnode;
					break;
				}

				ent->clusternums[ent->num_clusters++] = clusters[i];
			}
		}
	}

	// if first time, make sure old_origin is valid
	if (!ent->linkcount)
	{
		VectorCopy (ent->s.origin, ent->s.old_origin);
	}
	ent->linkcount++;

	if (ent->solid == SOLID_NOT)
		return;

// find the first node that the ent's box crosses
	node = sv_areanodes;
	while (1)
	{
		if (node->axis == -1)
			break;
		if (ent->absmin[node->axis] > node->dist)
			node = node->children[0];
		else if (ent->absmax[node->axis] < node->dist)
			node = node->children[1];
		else
			break;		// crosses the node
	}
	
	// link it in	
	if (ent->solid == SOLID_TRIGGER)
		InsertLinkBefore (&ent->area, &node->trigger_edicts);
	else
		InsertLinkBefore (&ent->area, &node->solid_edicts);

}


/*
====================
SV_AreaEdicts_r

====================
*/
void SV_AreaEdicts_r (areanode_t *node)
{
	link_t		*l, *next, *start;
	edict_t		*check;

	// touch linked edicts
	if (area_type == AREA_SOLID)
		start = &node->solid_edicts;
	else
		start = &node->trigger_edicts;

	for (l=start->next  ; l != start ; l = next)
	{
		next = l->next;
		check = EDICT_FROM_AREA(l);

		if (check->solid == SOLID_NOT)
			continue;		// deactivated
		if (check->absmin[0] > area_maxs[0]
		|| check->absmin[1] > area_maxs[1]
		|| check->absmin[2] > area_maxs[2]
		|| check->absmax[0] < area_mins[0]
		|| check->absmax[1] < area_mins[1]
		|| check->absmax[2] < area_mins[2])
			continue;		// not touching

		if (area_count == area_maxcount)
		{
			Com_Printf ("SV_AreaEdicts: MAXCOUNT\n");
			return;
		}

		area_list[area_count] = check;
		area_count++;
	}
	
	if (node->axis == -1)
		return;		// terminal node

	// recurse down both sides
	if ( area_maxs[node->axis] > node->dist )
		SV_AreaEdicts_r ( node->children[0] );
	if ( area_mins[node->axis] < node->dist )
		SV_AreaEdicts_r ( node->children[1] );
}

/*
================
SV_AreaEdicts
================
*/
int SV_AreaEdicts (vec3_t mins, vec3_t maxs, edict_t **list,
	int maxcount, int areatype)
{
	area_mins = mins;
	area_maxs = maxs;
	area_list = list;
	area_count = 0;
	area_maxcount = maxcount;
	area_type = areatype;

	SV_AreaEdicts_r (sv_areanodes);

	// the bounds and the list are the caller's, and only the walk reads them
	area_mins = area_maxs = NULL;
	area_list = NULL;
	return area_count;
}



typedef struct
{
	vec3_t		boxmins, boxmaxs;// enclose the test object along entire move
	float		*mins, *maxs;	// size of the moving object
	float		*start, *end;
	trace_t		trace;
	edict_t		*passedict;
	int			contentmask;
	const cmshape_t	*shape;		// the shape that moves (a box with axes of its own or a sphere); NULL: mins, maxs
	qboolean	no_boxes;		// clip the brush models only
} moveclip_t;


static const cmshape_t	sv_point = { NULL, 0 };	// a shape of no size: CM_EntityShapeTrace's point

/*
=============
SV_EntityContents

The contents of one entity at p: its shape's when it collides as one, else its hull's
=============
*/
static int SV_EntityContents (edict_t *hit, vec3_t p, int headnode)
{
	const cmentshape_t	*shape;
	trace_t				trace;

	shape = SV_EntityShape (hit);
	if (!shape)
		return CM_TransformedPointContents (p, headnode, hit->s.origin, hit->s.angles);
	trace = CM_EntityShapeTrace (p, p, &sv_point, shape, hit->s.origin, hit->s.angles, MASK_ALL);
	return trace.startsolid ? trace.contents : 0;
}

/*
=============
SV_PointContents
=============
*/
int SV_PointContents (vec3_t p)
{
	edict_t		*touch[MAX_EDICTS], *hit;
	int			i, num;
	int			contents;
	int			headnode;

	// get base contents from world
	contents = CM_PointContents (p, sv.models[1]->headnode);

	// or in contents from all the other entities
	num = SV_AreaEdicts (p, p, touch, MAX_EDICTS, AREA_SOLID);

	for (i=0 ; i<num ; i++)
	{
		hit = touch[i];

		// might intersect, so do an exact clip
		if (!SV_HullForEntity (hit, &headnode))
			continue;

		contents |= SV_EntityContents (hit, p, headnode);
	}

	return contents;
}



// the inline model of the map an entity's model index names, or NULL (an index that names another model, or none)
cmodel_t *SV_InlineModel (const edict_t *ent)
{
	return (unsigned)ent->s.modelindex < (unsigned)sv.num_models ? sv.models[ent->s.modelindex] : NULL;
}

/*
================
SV_HullForEntity

Fills in a headnode that can be used for testing or clipping an
object of mins/maxs size.
Returns false for a SOLID_BSP entity whose model index names no
brush model of the map: it has no hull and is not solid.
================
*/
qboolean SV_HullForEntity (edict_t *ent, int *headnode)
{
	cmodel_t	*model;

// decide which clipping hull to use, based on the size
	if (ent->solid == SOLID_BSP)
	{	// explicit hulls in the BSP model
		model = SV_InlineModel (ent);

		if (!model)
		{
			int		n = NUM_FOR_EDICT (ent);

			if (n >= 0 && n < MAX_EDICTS && !sv_hull_reported[n])
			{
				sv_hull_reported[n] = true;
				Com_Printf ("WARNING: entity %i is SOLID_BSP, but model index %i is not a brush model: not solid\n",
					n, ent->s.modelindex);
			}
			return false;
		}

		*headnode = model->headnode;
		return true;
	}

	// create a temp hull from bounding box sizes

	*headnode = CM_HeadnodeForBox (ent->mins, ent->maxs);
	return true;
}


//===========================================================================

/*
====================
SV_ClipToEntity

The clip moved through one entity: its shape when it collides as one, against the clip's shape or its box made upright;
else its hull, turned by its angles when it is SOLID_BSP, against the clip's shape when it has one, else the box.
====================
*/
static trace_t SV_ClipToEntity (const moveclip_t *clip, edict_t *touch, int headnode)
{
	const cmentshape_t	*entity;
	cmobox_t			box;
	cmshape_t			upright = { &box, 0 };
	float				*angles;

	entity = SV_EntityShape (touch);
	if (entity)
	{
		if (!clip->shape)
			CMO_Upright (&box, clip->mins, clip->maxs);
		return CM_EntityShapeTrace (clip->start, clip->end, clip->shape ? clip->shape : &upright, entity,
			touch->s.origin, touch->s.angles, clip->contentmask);
	}
	angles = touch->s.angles;
	if (touch->solid != SOLID_BSP)
		angles = vec3_origin;	// boxes don't rotate
	if (clip->shape)
		return CM_TransformedShapeTrace (clip->start, clip->end, clip->shape, headnode, clip->contentmask,
			touch->s.origin, angles);
	return CM_TransformedBoxTrace (clip->start, clip->end, clip->mins, clip->maxs, headnode, clip->contentmask,
		touch->s.origin, angles);
}

/*
====================
SV_ClipMoveToEntities

====================
*/
void SV_ClipMoveToEntities ( moveclip_t *clip )
{
	int			i, num;
	edict_t		*touchlist[MAX_EDICTS], *touch;
	trace_t		trace;
	int			headnode;

	num = SV_AreaEdicts (clip->boxmins, clip->boxmaxs, touchlist
		, MAX_EDICTS, AREA_SOLID);

	// be careful, it is possible to have an entity in this
	// list removed before we get to it (killtriggered)
	for (i=0 ; i<num ; i++)
	{
		touch = touchlist[i];
		if (touch->solid == SOLID_NOT)
			continue;
		if (touch == clip->passedict)
			continue;
		if (clip->no_boxes && touch->solid != SOLID_BSP)
			continue;
		if (clip->trace.allsolid)
			return;
		if (clip->passedict)
		{
		 	if (touch->owner == clip->passedict)
				continue;	// don't clip against own missiles
			if (clip->passedict->owner == touch)
				continue;	// don't clip against owner
		}

		if ( !(clip->contentmask & CONTENTS_DEADMONSTER)
		&& (touch->svflags & SVF_DEADMONSTER) )
				continue;

		// might intersect, so do an exact clip
		if (!SV_HullForEntity (touch, &headnode))
			continue;

		trace = SV_ClipToEntity (clip, touch, headnode);

		if (trace.allsolid || trace.startsolid ||
		trace.fraction < clip->trace.fraction)
		{
			trace.ent = touch;
		 	if (clip->trace.startsolid)
			{
				clip->trace = trace;
				clip->trace.startsolid = true;
			}
			else
				clip->trace = trace;
		}
		else if (trace.startsolid)
			clip->trace.startsolid = true;
	}
}


/*
==================
SV_TraceBounds
==================
*/
void SV_TraceBounds (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, vec3_t boxmins, vec3_t boxmaxs)
{
#if 0
// debug to test against everything
boxmins[0] = boxmins[1] = boxmins[2] = -9999;
boxmaxs[0] = boxmaxs[1] = boxmaxs[2] = 9999;
#else
	int		i;
	
	for (i=0 ; i<3 ; i++)
	{
		if (end[i] > start[i])
		{
			boxmins[i] = start[i] + mins[i] - 1;
			boxmaxs[i] = end[i] + maxs[i] + 1;
		}
		else
		{
			boxmins[i] = end[i] + mins[i] - 1;
			boxmaxs[i] = start[i] + maxs[i] + 1;
		}
	}
#endif
}

/*
==================
SV_Trace

Moves the given mins/maxs volume through the world from start to end.

Passedict and edicts owned by passedict are explicitly not checked.

==================
*/
trace_t SV_Trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, edict_t *passedict, int contentmask)
{
	moveclip_t	clip;
	qboolean	rewound;

	if (!mins)
		mins = vec3_origin;
	if (!maxs)
		maxs = vec3_origin;

	memset ( &clip, 0, sizeof ( moveclip_t ) );

	// clip to world
	clip.trace = CM_BoxTrace (start, end, mins, maxs, 0, contentmask);
	clip.trace.ent = ge->edicts;
	if (clip.trace.fraction == 0)
		return clip.trace;		// blocked by the world

	clip.contentmask = contentmask;
	clip.start = start;
	clip.end = end;
	clip.mins = mins;
	clip.maxs = maxs;
	clip.passedict = passedict;

	// create the bounding box of the entire move
	SV_TraceBounds ( start, mins, maxs, end, clip.boxmins, clip.boxmaxs );

	// clip to other solid entities, with the other players where this player saw them (sv_antilag)
	rewound = SV_AntilagBegin (passedict, start, mins, maxs, contentmask);
	SV_ClipMoveToEntities ( &clip );
	if (rewound)
		SV_AntilagEnd (&clip.trace);

	return clip.trace;
}

// the shape's bounds along the world's axes about its origin: a box's from CMO_Body, a sphere's its radius each way
static void SV_ShapeBounds (const cmshape_t *shape, vec3_t mins, vec3_t maxs)
{
	cmobody_t	body;

	if (shape->box)
	{
		CMO_Body (shape->box, &body);
		VectorCopy (body.bounds[0], mins);
		VectorCopy (body.bounds[1], maxs);
		return;
	}
	VectorSet (mins, -shape->radius, -shape->radius, -shape->radius);
	VectorSet (maxs, shape->radius, shape->radius, shape->radius);
}

/*
==================
SV_ShapeClip

Moves the shape (a box with axes of its own or a sphere) through the map and the solid entities, with passedict as
gi.trace's pass entity; no_boxes: the brush models only
==================
*/
static trace_t SV_ShapeClip (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, edict_t *passedict,
	qboolean no_boxes)
{
	moveclip_t	clip;
	vec3_t		from, to, mins, maxs;

	VectorCopy (start, from);
	VectorCopy (end, to);

	memset (&clip, 0, sizeof (moveclip_t));

	// clip to world
	clip.trace = CM_ShapeTrace (from, to, shape, 0, mask);
	clip.trace.ent = ge->edicts;
	if (clip.trace.fraction == 0)
		return clip.trace;		// blocked by the world

	clip.contentmask = mask;
	clip.start = from;
	clip.end = to;
	clip.shape = shape;
	clip.passedict = passedict;
	clip.no_boxes = no_boxes;

	SV_ShapeBounds (shape, mins, maxs);
	SV_TraceBounds (from, mins, maxs, to, clip.boxmins, clip.boxmaxs);
	SV_ClipMoveToEntities (&clip);

	return clip.trace;
}

/*
==================
SV_MoveShapeTrace

Moves the shape (a box with axes of its own or a sphere) through the map and the solid entities, under the rules of
gi.trace: the entity of the player in slot mover is the pass entity (it and what it owns are not clipped, nor its
owner). A mover outside the players' slots is no player's command: no entity box is clipped, the brush models still.
The game library's pm.trace is not asked, and the other players are where they are now (no lag compensation).
==================
*/
trace_t SV_MoveShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	if (mover >= 0 && mover < maxclients->value)
		return SV_ShapeClip (start, end, shape, mask, EDICT_NUM (mover + 1), false);
	return SV_ShapeClip (start, end, shape, mask, NULL, true);
}

/*
==================
SV_TouchHullForEntity
==================
*/
qboolean SV_TouchHullForEntity (edict_t *ent, int *headnode)
{
	cmodel_t	*model;

	if (ent->solid != SOLID_TRIGGER)
		return SV_HullForEntity (ent, headnode);
	model = SV_InlineModel (ent);
	*headnode = model ? model->headnode : CM_HeadnodeForBox (ent->mins, ent->maxs);
	return true;
}

/*
==================
SV_MoverShape

ent's volume as a mover (Touching's first entity, Sweep): its shape when it has one and its angles are finite, a box
along its own axes in box, or a sphere about the ball's centre, which offset takes from the origin (zeros for a box);
NULL for its box, upright
==================
*/
static const cmshape_t *SV_MoverShape (const edict_t *ent, cmshape_t *shape, cmobox_t *box, vec3_t offset)
{
	const cmentshape_t	*own;
	vec3_t				axis[3], centre;
	int					i;

	VectorClear (offset);
	own = SV_EntityShapeRecord ((int)NUM_FOR_EDICT (ent));
	if (own->kind == CM_ENTSHAPE_NONE
		|| !isfinite (ent->s.angles[0]) || !isfinite (ent->s.angles[1]) || !isfinite (ent->s.angles[2]))
		return NULL;
	CM_EntityAxes (ent->s.angles, axis);
	if (own->kind == CM_ENTSHAPE_BOX)
	{
		memcpy (box->axis, axis, sizeof(box->axis));
		VectorCopy (own->mins, box->mins);
		VectorCopy (own->maxs, box->maxs);
		shape->box = box;
		shape->radius = 0;
		return shape;
	}
	for (i = 0 ; i < 3 ; i++)
		centre[i] = 0.5f * (own->mins[i] + own->maxs[i]);
	for (i = 0 ; i < 3 ; i++)
		offset[i] = centre[0] * axis[0][i] + centre[1] * axis[1][i] + centre[2] * axis[2][i];
	shape->box = NULL;
	shape->radius = 0.5f * (own->maxs[0] - own->mins[0]);
	return shape;
}

/*
==================
SV_EntitiesTouch

A position test of ent's volume at its origin against other, through every contents bit and no pass entity rule
==================
*/
qboolean SV_EntitiesTouch (edict_t *ent, edict_t *other)
{
	moveclip_t	clip;
	cmshape_t	shape;
	cmobox_t	box;
	vec3_t		offset, centre;
	int			headnode;

	if (!other->area.prev || other->solid == SOLID_NOT)
		return false;
	if (!SV_TouchHullForEntity (other, &headnode))
		return false;

	memset (&clip, 0, sizeof (moveclip_t));
	clip.shape = SV_MoverShape (ent, &shape, &box, offset);
	VectorAdd (ent->s.origin, offset, centre);
	clip.start = clip.end = centre;
	clip.mins = ent->mins;
	clip.maxs = ent->maxs;
	clip.contentmask = MASK_ALL;
	return SV_ClipToEntity (&clip, other, headnode).startsolid;
}

/*
==================
SV_SweepEntity

ent's volume from its origin to end: gi.trace's box sweep when it moves as its box, else its shape's, with ent as the
pass entity and no lag compensation; a ball's sweep runs from its centre and endpos is taken back to the origin
==================
*/
trace_t SV_SweepEntity (edict_t *ent, const vec3_t end, int contentmask)
{
	cmshape_t	shape;
	cmobox_t	box;
	vec3_t		offset, from, to;
	trace_t		trace;

	if (!SV_MoverShape (ent, &shape, &box, offset))
	{
		VectorCopy (end, to);
		return SV_Trace (ent->s.origin, ent->mins, ent->maxs, to, ent, contentmask);
	}
	VectorAdd (ent->s.origin, offset, from);
	VectorAdd (end, offset, to);
	trace = SV_ShapeClip (from, to, &shape, contentmask, ent, false);
	if (trace.fraction == 1)
		VectorCopy (end, trace.endpos);
	else
		VectorSubtract (trace.endpos, offset, trace.endpos);
	return trace;
}
