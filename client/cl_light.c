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
// cl_light.c: the scene's lights: the map's kp_light entities, the lights the server's entities carry and the modules'
// (the frame events' light calls, kpframe.h), handed to the renderer before each RenderFrame. The scene's list grows
// as it needs, and is kept from scene to scene.
#include <float.h>
#include <limits.h>
#include <math.h>
#include "client.h"
#include "cl_lightcore.h"

#define	CL_LIGHT_LEAFS		256		// the leaves a map light's box is looked up in; a light that touches more is always added
#define	CL_LIGHT_FIRST_ROOM	16		// a growing array's first room

// where a scene light came from: the members of kpscenelight_t that describe it
typedef struct
{
	int		number, kind, light, index, owner;
} lightsource_t;

typedef struct
{
	rlight_t		light;
	lightsource_t	source;
	qboolean		hidden;
} scenelight_t;

// the scene's lights, and the cl.prep_serial they were added under
static scenelight_t	*cl_scenelights;
static int			cl_numscenelights, cl_scenelights_room;
static int			cl_scenelights_serial;
static int			cl_lights_answer;		// what the renderer answered of the last set sent (CL_VideoSetLights)

// what is sent: the lights not hidden, nearest the view first
typedef struct
{
	float	distance;		// squared
	int		index;
} lightorder_t;

static lightorder_t	*cl_lightorder;
static rlight_t		*cl_sentlights;
static int			cl_lightorder_room, cl_sentlights_room;

// the map's lights, read for the cl.prep_serial in cl_maplights_serial, and the clusters each one's box touches
// (count -1: always added) in cl_maplight_clusters
typedef struct
{
	int		first, count;
} maplightpvs_t;

static kplight_t		*cl_maplights;
static maplightpvs_t	*cl_maplightpvs;
static int				cl_nummaplights;
static int				*cl_maplight_clusters;
static int				cl_nummaplight_clusters, cl_maplight_clusters_room;
static int				cl_maplights_serial;

// the cookies' pictures by name, registered once each between two CL_PrepMap calls (image NULL: none or missing)
typedef struct
{
	char			name[MAX_QPATH];
	struct image_s	*image;
} lightcookie_t;

static lightcookie_t	*cl_lightcookies;
static int				cl_numlightcookies, cl_lightcookies_room;

/*
==============================================================================

MEMORY

==============================================================================
*/

// array (holding held elements of size bytes, in room of *room) with room for need: the same array, or a larger one
// with its elements, the room doubled as often as it takes; NULL, with array kept, when that would pass what one
// allocation takes
static void *CL_LightRoom (void *array, int held, int need, int *room, size_t size)
{
	void	*grown;
	int		more = *room ? *room : CL_LIGHT_FIRST_ROOM;

	if (need <= *room)
		return array;
	while (more < need)
	{
		if (more > INT_MAX / 2)
			return NULL;
		more *= 2;
	}
	if ((size_t)more > (size_t)INT_MAX / size)
		return NULL;
	grown = Z_Malloc ((int)((size_t)more * size));
	if (held)
		memcpy (grown, array, (size_t)held * size);
	if (array)
		Z_Free (array);
	*room = more;
	return grown;
}

/*
==============================================================================

COOKIES, STYLES AND THE MAP

==============================================================================
*/

// the picture of a cookie's name for the current renderer, registered the first time the name is asked for
static struct image_s *CL_LightCookie (const char *name)
{
	lightcookie_t	*cookie, *grown;
	int				i;

	if (!name[0] || strlen (name) >= MAX_QPATH)
		return NULL;
	for (i = 0; i < cl_numlightcookies; i++)
		if (!strcmp (cl_lightcookies[i].name, name))
			return cl_lightcookies[i].image;
	grown = CL_LightRoom (cl_lightcookies, cl_numlightcookies, cl_numlightcookies + 1, &cl_lightcookies_room,
		sizeof(*cl_lightcookies));
	if (!grown)
		return NULL;
	cl_lightcookies = grown;
	cookie = &cl_lightcookies[cl_numlightcookies++];
	strcpy (cookie->name, name);
	cookie->image = CL_RegisterLightImage (name);
	return cookie->image;
}

// the colour light style style + 1 (0: none) gives this scene, as the renderer is given it
static const float *CL_LightStyle (unsigned style)
{
	static const float	white[3] = {1, 1, 1};

	if (!style || style > MAX_LIGHTSTYLES || !cl.refdef.lightstyles)
		return white;		// before the level's first scene too
	return cl.refdef.lightstyles[style - 1].rgb;
}

static void CL_MapLightRefused (int block, const char *key)
{
	Com_Printf ("The map's kp_light entity %d is not used: %s\n", block,
		key ? key : "a key is given twice, or it has too many keys");
}

// the clusters the box of a map light's range touches, appended to cl_maplight_clusters; a light whose box touches
// none, or too many leaves to list, is always added
static void CL_MapLightClusters (const kplight_t *light, maplightpvs_t *pvs)
{
	int		leafs[CL_LIGHT_LEAFS], count, topnode, cluster, i;
	int		*grown;
	vec3_t	mins, maxs;

	pvs->first = cl_nummaplight_clusters;
	pvs->count = -1;
	for (i = 0; i < 3; i++)
	{
		mins[i] = light->offset[i] - light->range;
		maxs[i] = light->offset[i] + light->range;
	}
	count = CM_BoxLeafnums (mins, maxs, leafs, CL_LIGHT_LEAFS, &topnode);
	if (count >= CL_LIGHT_LEAFS)
		return;
	for (i = 0; i < count; i++)
	{
		cluster = CM_LeafCluster (leafs[i]);
		grown = cluster < 0 ? NULL : CL_LightRoom (cl_maplight_clusters, cl_nummaplight_clusters,
			cl_nummaplight_clusters + 1, &cl_maplight_clusters_room, sizeof(int));
		if (!grown)
			continue;
		cl_maplight_clusters = grown;
		cl_maplight_clusters[cl_nummaplight_clusters++] = cluster;
	}
	if (cl_nummaplight_clusters > pvs->first)
		pvs->count = cl_nummaplight_clusters - pvs->first;
}

// the kp_light entities of the loaded map, each with the clusters its range touches
static void CL_MapLightsRead (void)
{
	const char	*entities = CM_EntityString ();
	int			count = CL_MapLightsParse (entities, NULL, 0, NULL);
	int			i;

	if (count <= 0 || (size_t)count > (size_t)INT_MAX / sizeof(kplight_t))
		return;
	cl_maplights = Z_Malloc (count * (int)sizeof(kplight_t));
	cl_maplightpvs = Z_Malloc (count * (int)sizeof(maplightpvs_t));
	cl_nummaplights = CL_MapLightsParse (entities, cl_maplights, count, CL_MapLightRefused);
	for (i = 0; i < cl_nummaplights; i++)
		CL_MapLightClusters (&cl_maplights[i], &cl_maplightpvs[i]);
}

// a map prepared again (CL_PrepMap, after a map change or a renderer's restart): its lights read again and the cookies
// asked of the renderer again
static void CL_LightsPrepared (void)
{
	if (cl_maplights)
		Z_Free (cl_maplights);
	if (cl_maplightpvs)
		Z_Free (cl_maplightpvs);
	if (cl_maplight_clusters)
		Z_Free (cl_maplight_clusters);
	if (cl_lightcookies)
		Z_Free (cl_lightcookies);
	cl_maplights = NULL;
	cl_maplightpvs = NULL;
	cl_maplight_clusters = NULL;
	cl_lightcookies = NULL;
	cl_nummaplights = cl_nummaplight_clusters = cl_maplight_clusters_room = 0;
	cl_numlightcookies = cl_lightcookies_room = 0;
	cl_maplights_serial = cl.prep_serial;
	CL_MapLightsRead ();
}

// the view's PVS this scene, or NULL when the view is in no cluster or the map has none: every map light is added
static const byte *CL_ViewPVS (void)
{
	int		cluster;

	if (CM_NumClusters () <= 0)
		return NULL;
	cluster = CM_LeafCluster (CM_PointLeafnum (cl.refdef.vieworg));
	return cluster < 0 ? NULL : CM_ClusterPVS (cluster);
}

// whether the view's PVS (NULL: all) has a cluster map light i's range touches
static qboolean CL_MapLightSeen (int i, const byte *pvs)
{
	const maplightpvs_t	*at = &cl_maplightpvs[i];
	int					j, cluster;

	if (!pvs || at->count < 0)
		return true;
	for (j = 0; j < at->count; j++)
	{
		cluster = cl_maplight_clusters[at->first + j];
		if (pvs[cluster >> 3] & (1 << (cluster & 7)))
			return true;
	}
	return false;
}

/*
==============================================================================

THE SCENE'S LIGHTS

==============================================================================
*/

// a copy of light joins the scene's lights, with where it came from: 1, or 0 when the list cannot grow
static int CL_SceneLightAdd (const rlight_t *light, const lightsource_t *source)
{
	scenelight_t	*entry = CL_LightRoom (cl_scenelights, cl_numscenelights, cl_numscenelights + 1,
		&cl_scenelights_room, sizeof(*cl_scenelights));

	if (!entry)
		return 0;
	cl_scenelights = entry;
	entry = &cl_scenelights[cl_numscenelights++];
	entry->light = *light;
	entry->source = *source;
	entry->hidden = false;
	return 1;
}

void CL_LightsClear (void)
{
	cl_numscenelights = 0;
	cl_scenelights_serial = cl.prep_serial;
	if (cl_maplights_serial != cl.prep_serial)
		CL_LightsPrepared ();
}

void CL_AddMapLights (void)
{
	const byte		*pvs;
	lightsource_t	source = {.kind = KP_SCENE_LIGHT_MAP};
	rlight_t		out;

	if (!cl_nummaplights)
		return;
	pvs = CL_ViewPVS ();
	for (source.number = 0; source.number < cl_nummaplights; source.number++)
	{
		const kplight_t	*light = &cl_maplights[source.number];

		if (!CL_MapLightSeen (source.number, pvs) || !CL_LightResolveWorld (light, CL_LightStyle (light->style), &out))
			continue;
		out.cookie = light->kind == KL_KIND_SPOT ? CL_LightCookie (light->cookie) : NULL;
		CL_SceneLightAdd (&out, &source);
	}
}

// how far the map lies along a converging light's aim line, up to the light's furthest distance: the line
// CL_LightResolve aims along, the view's when the frame has one, else from the entity's origin along its direction
static float CL_ConvergeDistance (const kplight_t *light, const cllightframe_t *frame)
{
	vec3_t	start, angles, forward, end;
	trace_t	trace;

	if (frame->view)
	{
		VectorCopy (frame->view, start);
		VectorCopy ((frame->view + 3), angles);
	}
	else
	{
		VectorCopy (frame->origin, start);
		VectorSet (angles, frame->direction[PITCH], frame->direction[YAW], 0);
	}
	AngleVectors (angles, forward, NULL, NULL);
	VectorMA (start, light->converge[1], forward, end);
	if (!isfinite (end[0]) || !isfinite (end[1]) || !isfinite (end[2]))		// the start too: end is made from it
		return light->converge[1];
	trace = CM_BoxTrace (start, end, vec3_origin, vec3_origin, 0, MASK_SOLID);
	return trace.fraction * light->converge[1];
}

// the light stops one unit short of where the map lies between anchor and its origin, and its flare moves with it
static void CL_LightWallStop (const vec3_t anchor, rlight_t *light)
{
	vec3_t	start, dir, stop, shift;
	float	length;
	trace_t	trace;

	VectorCopy (anchor, start);
	VectorSubtract (light->origin, start, dir);
	length = VectorNormalize (dir);
	if (length <= 0)
		return;
	trace = CM_BoxTrace (start, light->origin, vec3_origin, vec3_origin, 0, MASK_SOLID);
	if (trace.allsolid || trace.fraction >= 1)
		return;
	length = trace.fraction * length - 1;
	VectorMA (start, length > 0 ? length : 0, dir, stop);
	VectorSubtract (stop, light->origin, shift);
	VectorCopy (stop, light->origin);
	VectorAdd (light->flare_origin, shift, light->flare_origin);
}

// one of an entity's lights (source says which), placed by frame and kept short of the map's walls
static void CL_EntityLightAdd (const lightsource_t *source, const kplight_t *light, const cllightframe_t *frame)
{
	cllightframe_t	aimed;
	rlight_t		out;
	vec3_t			anchor;

	if (light->aim == KL_AIM_CONVERGE && frame->direction)
	{
		aimed = *frame;
		aimed.converge_distance = CL_ConvergeDistance (light, frame);
		frame = &aimed;
	}
	if (!CL_LightResolve (light, frame, CL_LightStyle (light->style), &out, anchor))
		return;
	CL_LightWallStop (anchor, &out);
	out.cookie = light->kind == KL_KIND_SPOT ? CL_LightCookie (light->cookie) : NULL;
	out.holder = source->number + 1;
	CL_SceneLightAdd (&out, source);
}

// each light of the number, placed by frame. Each light with aim converge is placed by its own copy of frame, whose
// converge_distance is that light's trace
void CL_AddEntityLights (int number, int light, const cllightframe_t *frame)
{
	lightsource_t	source = {number, KP_SCENE_LIGHT_SERVER, light, 0, 0};
	int				count;
	const kplight_t	*lights = CL_LightNumber (light, &count);

	for (source.index = 0; source.index < count; source.index++)
		CL_EntityLightAdd (&source, &lights[source.index], frame);
}

static int CL_LightOrder (const void *a, const void *b)
{
	const lightorder_t	*x = a, *y = b;

	if (x->distance != y->distance)
		return x->distance < y->distance ? -1 : 1;
	return x->index - y->index;
}

// the scene's lights that are not hidden into cl_sentlights, nearest the view first and equal distances in the list's
// order: their count
static int CL_LightsSorted (void)
{
	lightorder_t	*order = CL_LightRoom (cl_lightorder, 0, cl_numscenelights, &cl_lightorder_room,
		sizeof(*cl_lightorder));
	rlight_t		*sent;
	vec3_t			to;
	int				i, n;

	if (!order)
		return 0;
	cl_lightorder = order;
	sent = CL_LightRoom (cl_sentlights, 0, cl_numscenelights, &cl_sentlights_room, sizeof(rlight_t));
	if (!sent)
		return 0;
	cl_sentlights = sent;
	for (i = n = 0; i < cl_numscenelights; i++)
	{
		if (cl_scenelights[i].hidden)
			continue;
		VectorSubtract (cl_scenelights[i].light.origin, cl.refdef.vieworg, to);
		cl_lightorder[n].distance = DotProduct (to, to);
		if (!(cl_lightorder[n].distance <= FLT_MAX))
			cl_lightorder[n].distance = FLT_MAX;		// a module's origin that is not a number: last
		cl_lightorder[n++].index = i;
	}
	qsort (cl_lightorder, n, sizeof(*cl_lightorder), CL_LightOrder);
	for (i = 0; i < n; i++)
		cl_sentlights[i] = cl_scenelights[cl_lightorder[i].index].light;
	return n;
}

// lights a renderer restarted since the scene was built would not know (its cookies) are not sent
void CL_LightsSend (void)
{
	rlights_t	set = {sizeof(set), sizeof(rlight_t)};

	set.count = cl_scenelights_serial == cl.prep_serial && cl_numscenelights ? CL_LightsSorted () : 0;
	if (!set.count)
	{
		cl_lights_answer = CL_VideoSetLights (NULL);
		return;
	}
	set.lights = cl_sentlights;
	set.num_keys = cl.refdef.num_entities;
	set.keys = r_entity_keys;
	cl_lights_answer = CL_VideoSetLights (&set);
}

/*
==============================================================================

THE FRAME EVENTS' LIGHT CALLS (kpframe.h)

==============================================================================
*/

int KP_SceneAddLight (const rlight_t *light)
{
	int				upstream;
	lightsource_t	source = {.kind = KP_SCENE_LIGHT_MODULE};

	source.owner = KP_FrameEventsCalling (&upstream);
	if (!light || !KP_FrameEventsInScene ())
		return 0;
	return CL_SceneLightAdd (light, &source);
}

int KP_SceneLightCount (void)
{
	return KP_FrameEventsInScene () ? cl_numscenelights : 0;
}

// only the members that lie within info's size are filled
static void CL_SceneLightInfo (const scenelight_t *entry, kpscenelight_t *info)
{
	if (info->size >= (int)KP_MEMBER_END (kpscenelight_t, number))
		info->number = entry->source.number;
	if (info->size >= (int)KP_MEMBER_END (kpscenelight_t, kind))
		info->kind = entry->source.kind;
	if (info->size >= (int)KP_MEMBER_END (kpscenelight_t, light))
		info->light = entry->source.light;
	if (info->size >= (int)KP_MEMBER_END (kpscenelight_t, index))
		info->index = entry->source.index;
	if (info->size >= (int)KP_MEMBER_END (kpscenelight_t, owner))
		info->owner = entry->source.owner;
	if (info->size >= (int)KP_MEMBER_END (kpscenelight_t, hidden))
		info->hidden = entry->hidden;
}

rlight_t *KP_SceneLight (int index, kpscenelight_t *info)
{
	if (!KP_FrameEventsInScene () || index < 0 || index >= cl_numscenelights)
		return NULL;
	if (info && info->size <= (int)sizeof(*info))
		CL_SceneLightInfo (&cl_scenelights[index], info);
	return &cl_scenelights[index].light;
}

void KP_SceneLightHide (int index)
{
	if (KP_FrameEventsInScene () && index >= 0 && index < cl_numscenelights)
		cl_scenelights[index].hidden = true;
}

int KP_SceneLightsDrawn (void)
{
	return cl_lights_answer == 2;
}
