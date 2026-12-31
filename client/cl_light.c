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
#define	CL_LIGHT_FIRST_ROOM	16		// the elements a growing array first has room for
#define	CL_LIGHT_BLOCK		64		// the scene's lights are kept in blocks of this many, which never move

// a map light's origin is held to the renderer's bound. Both are whole numbers, compared as integers because a
// static assert needs an integer expression (as kppose.c compares its bounds)
#define SAME_WHOLE(a, b)	((int)(a) == (int)(b))
_Static_assert (SAME_WHOLE (KL_MAX_ORIGIN, RLIGHT_MAX_COORD), "a map light's origin and the renderer's bound agree");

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

// the scene's lights, and the cl.prep_serial they were added under. A module may hold a pointer to one while it adds
// more (kpframe.h), so they are kept in blocks that are never moved or freed
static scenelight_t	**cl_scenelight_blocks;
static int			cl_numscenelight_blocks, cl_scenelight_blocks_room;
static int			cl_numscenelights;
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

// the map's lights, read when cl.prep_serial was cl_maplights_serial. Light i's clusters are count entries of
// cl_maplight_clusters from first (count -1: the light is always added)
typedef struct
{
	int		first, count;
} maplightclusters_t;

static kplight_t			*cl_maplights;
static maplightclusters_t	*cl_maplight_spans;
static int					cl_nummaplights;
static int					*cl_maplight_clusters;
static int					cl_num_maplight_clusters, cl_maplight_clusters_room;
static int					cl_maplights_serial;

// each cookie name asked for since the map was prepared, with its picture (NULL: missing or refused)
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

// makes room for need elements of size bytes in a growing array that has room for *room and uses held. Returns the
// array, or a larger one with the same elements, its room doubled until it fits; NULL, with the array as it was, when
// that would pass an int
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

// the colour of a light's style this scene (style: 0 none, else the light style + 1)
static const float *CL_LightStyle (unsigned style)
{
	static const float	white[3] = {1, 1, 1};

	return style && style <= MAX_LIGHTSTYLES ? r_lightstyles[style - 1].rgb : white;
}

static void CL_MapLightRefused (int block, const char *key)
{
	Com_Printf ("Map entity %d is not used as a kp_light: %s\n", block,
		key ? key : "a key is given twice, or it has more than 64 keys");
}

// lists the clusters the box of a map light's range touches in cl_maplight_clusters. A light whose box touches none,
// or more leaves than are looked up, or whose list cannot grow, is always added
static void CL_MapLightClusters (const kplight_t *light, maplightclusters_t *span)
{
	int		leafs[CL_LIGHT_LEAFS], count, topnode, cluster, i;
	int		*grown;
	vec3_t	mins, maxs;

	span->first = cl_num_maplight_clusters;
	span->count = -1;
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
		if (cluster < 0 || (cl_num_maplight_clusters > span->first
			&& cl_maplight_clusters[cl_num_maplight_clusters - 1] == cluster))
			continue;		// no cluster, or the one listed last: most leaves of a cluster are neighbours
		grown = CL_LightRoom (cl_maplight_clusters, cl_num_maplight_clusters, cl_num_maplight_clusters + 1,
			&cl_maplight_clusters_room, sizeof(int));
		if (!grown)
		{
			cl_num_maplight_clusters = span->first;
			return;
		}
		cl_maplight_clusters = grown;
		cl_maplight_clusters[cl_num_maplight_clusters++] = cluster;
	}
	if (cl_num_maplight_clusters > span->first)
		span->count = cl_num_maplight_clusters - span->first;
}

// reads the kp_light entities of the loaded map, each with the clusters its range touches
static void CL_MapLightsRead (void)
{
	const char	*entities = CM_EntityString ();
	int			count = CL_MapLightsParse (entities, NULL, 0, CL_MapLightRefused);
	int			i;

	if (count <= 0 || (size_t)count > (size_t)INT_MAX / sizeof(kplight_t))
		return;
	cl_maplights = Z_Malloc (count * (int)sizeof(kplight_t));
	cl_maplight_spans = Z_Malloc (count * (int)sizeof(maplightclusters_t));
	cl_nummaplights = CL_MapLightsParse (entities, cl_maplights, count, NULL);
	for (i = 0; i < cl_nummaplights; i++)
		CL_MapLightClusters (&cl_maplights[i], &cl_maplight_spans[i]);
}

// after CL_PrepMap (a new map, or the renderer restarted): forgets the map's lights and the cookies' pictures, then
// reads the map's lights again
static void CL_MapLightsReload (void)
{
	if (cl_maplights)
		Z_Free (cl_maplights);
	if (cl_maplight_spans)
		Z_Free (cl_maplight_spans);
	if (cl_maplight_clusters)
		Z_Free (cl_maplight_clusters);
	if (cl_lightcookies)
		Z_Free (cl_lightcookies);
	cl_maplights = NULL;
	cl_maplight_spans = NULL;
	cl_maplight_clusters = NULL;
	cl_lightcookies = NULL;
	cl_nummaplights = cl_num_maplight_clusters = cl_maplight_clusters_room = 0;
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
	const maplightclusters_t	*span = &cl_maplight_spans[i];
	int							j, cluster;

	if (!pvs || span->count < 0)
		return true;
	for (j = 0; j < span->count; j++)
	{
		cluster = cl_maplight_clusters[span->first + j];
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

static scenelight_t *CL_SceneLightAt (int i)
{
	return &cl_scenelight_blocks[i / CL_LIGHT_BLOCK][i % CL_LIGHT_BLOCK];
}

// a copy of light joins the scene's lights, with where it came from: 1, or 0 when the list cannot grow
static int CL_SceneLightAdd (const rlight_t *light, const lightsource_t *source)
{
	scenelight_t	**blocks, *entry;

	if (cl_numscenelights == cl_numscenelight_blocks * CL_LIGHT_BLOCK)
	{
		if (cl_numscenelights > INT_MAX - CL_LIGHT_BLOCK)
			return 0;
		blocks = CL_LightRoom (cl_scenelight_blocks, cl_numscenelight_blocks, cl_numscenelight_blocks + 1,
			&cl_scenelight_blocks_room, sizeof(*cl_scenelight_blocks));
		if (!blocks)
			return 0;
		cl_scenelight_blocks = blocks;
		cl_scenelight_blocks[cl_numscenelight_blocks++] = Z_Malloc (CL_LIGHT_BLOCK * (int)sizeof(scenelight_t));
	}
	entry = CL_SceneLightAt (cl_numscenelights++);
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
		CL_MapLightsReload ();
}

void CL_AddMapLights (void)
{
	const byte		*pvs;
	lightsource_t	source = {.kind = KP_SCENE_LIGHT_MAP};
	rlight_t		out;
	int				i;

	if (!cl_nummaplights)
		return;
	pvs = CL_ViewPVS ();
	for (i = 0; i < cl_nummaplights; i++)
	{
		const kplight_t	*light = &cl_maplights[i];

		if (!CL_MapLightSeen (i, pvs) || !CL_LightResolveWorld (light, CL_LightStyle (light->style), &out))
			continue;
		out.cookie = light->kind == KL_KIND_SPOT ? CL_LightCookie (light->cookie) : NULL;
		source.number = i;
		CL_SceneLightAdd (&out, &source);
	}
}

// how far along its aim line a converging light meets the map, at most its furthest distance
static float CL_ConvergeDistance (const kplight_t *light, const cllightframe_t *frame)
{
	vec3_t	start, forward, end;
	trace_t	trace;

	CL_LightAimLine (frame, start, forward);
	VectorMA (start, light->converge[1], forward, end);
	if (!isfinite (end[0]) || !isfinite (end[1]) || !isfinite (end[2]))		// end is not finite when start is not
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
	rlight_t	out;
	vec3_t		anchor;
	float		distance = 0;

	if (light->aim == KL_AIM_CONVERGE && frame->direction)
		distance = CL_ConvergeDistance (light, frame);
	if (!CL_LightResolve (light, frame, distance, CL_LightStyle (light->style), &out, anchor))
		return;
	CL_LightWallStop (anchor, &out);
	out.cookie = light->kind == KL_KIND_SPOT ? CL_LightCookie (light->cookie) : NULL;
	out.holder = source->number + 1;
	CL_SceneLightAdd (&out, source);
}

// adds each light of light number light to the scene, placed by frame
void CL_AddEntityLights (int number, int light, const cllightframe_t *frame)
{
	lightsource_t	source = {number, KP_SCENE_LIGHT_SERVER, light, 0, 0};
	int				count, i;
	const kplight_t	*lights = CL_LightNumber (light, &count);

	for (i = 0; i < count; i++)
	{
		source.index = i;
		CL_EntityLightAdd (&source, &lights[i], frame);
	}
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
		if (CL_SceneLightAt (i)->hidden)
			continue;
		VectorSubtract (CL_SceneLightAt (i)->light.origin, cl.refdef.vieworg, to);
		cl_lightorder[n].distance = DotProduct (to, to);
		if (!(cl_lightorder[n].distance <= FLT_MAX))
			cl_lightorder[n].distance = FLT_MAX;		// a module's origin that is not a number: last
		cl_lightorder[n++].index = i;
	}
	qsort (cl_lightorder, n, sizeof(*cl_lightorder), CL_LightOrder);
	for (i = 0; i < n; i++)
		cl_sentlights[i] = CL_SceneLightAt (cl_lightorder[i].index)->light;
	return n;
}

// sends the scene's lights, or none when the map was prepared again since the scene was built: its cookies are the
// old renderer's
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
		CL_SceneLightInfo (CL_SceneLightAt (index), info);
	return &CL_SceneLightAt (index)->light;
}

void KP_SceneLightHide (int index)
{
	if (KP_FrameEventsInScene () && index >= 0 && index < cl_numscenelights)
		CL_SceneLightAt (index)->hidden = true;
}

int KP_SceneLightsDrawn (void)
{
	return cl_lights_answer == 2;
}
