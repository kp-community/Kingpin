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
// sv_gameworld.c -- the game imports that work on the world: object bounds, inline models, PVS and PHS tests

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "server.h"

void PF_ClearObjectBoundsCached (void)
{
  sv.num_objectbounds_cached = 0;
}

void __cdecl PF_GetObjectBounds (char *mdx_filename, model_part_t *model_part)
{
	byte	*srck;
	void	*buf;
	int		i8;
	byte	*datak;
	void	**bounds;
	int		*numbounds;
	int		*hdrn;
	void	*memj;

	for (i8 = 0; i8 < sv.num_objectbounds_cached; i8++)
	{
		if (!strcmp (mdx_filename, sv.objectbounds_names[i8]))
		{
			memcpy (model_part->object_bounds, sv.objectbounds_index[i8], 0x20);
			model_part->objectbounds_filename = Z_TagMalloc (strlen (mdx_filename) + 1, 0x2fe);
			strcpy (model_part->objectbounds_filename, mdx_filename);
			return;
		}
	}

	if (sv.num_objectbounds_cached >= 256)
	{
		Com_Printf ("MDX_GetObjectBounds: Reached MAX_MODELS limit, unable to load object-bounds\n\n");
		return;
	}

	FS_LoadFile (mdx_filename, &buf);
	if (!buf)
	{
		Com_Printf ("MDX_GetObjectBounds: Unable to find MDX file \"%s\"\nUsing simple collision detection.\n\n", mdx_filename);
		return;
	}

	numbounds = ge->GetNumObjectBounds ();
	bounds = ge->GetObjectBoundsPointer ();
	hdrn = malloc (0x5c);
	datak = buf;
	for (i8 = 0; i8 < 0x17u; i8++)
		hdrn[i8] = LittleLong (((int *)buf)[i8]);

	for (i8 = 0; i8 < 8; i8++)
		model_part->object_bounds[i8] = 0;

	if (*numbounds > 0x800)
	{
		Com_Printf ("MDX_GetObjectBounds: Out of ObjectBounds items\n\n");
		return;
	}

	strcpy (sv.objectbounds_names[sv.num_objectbounds_cached], mdx_filename);
	memset (sv.objectbounds_index[sv.num_objectbounds_cached], 0, 0x20);
	// the original game loops over every sub-object, but objectbounds_index and model_part->object_bounds hold
	// MAX_MODELPART_OBJECTS (8) entries and the game's bounds array 0x800; models/props/truck/1st.mdx and last.mdx
	// have 25 sub-objects, which overflowed both. Keep the first 8 (the only ones the 8-bit part masks can address).
	if (hdrn[12] > MAX_MODELPART_OBJECTS)
		Com_DPrintf ("MDX_GetObjectBounds: %s has %i sub-objects, using the first %i\n", mdx_filename, hdrn[12], MAX_MODELPART_OBJECTS);
	for (i8 = 0; i8 < hdrn[12] && i8 < MAX_MODELPART_OBJECTS && *numbounds < 0x800; i8++)
	{
		memj = Z_TagMalloc (hdrn[9] * 0x18, 0x2fe);
		srck = datak + hdrn[20] + i8 * 0x18 * hdrn[9];
		memcpy (memj, srck, hdrn[9] * 0x18);
		bounds[*numbounds] = memj;
		model_part->object_bounds[i8] = *numbounds + 1;
		sv.objectbounds_index[sv.num_objectbounds_cached][i8] = model_part->object_bounds[i8];
		(*numbounds)++;
	}

	model_part->objectbounds_filename = Z_TagMalloc (strlen (mdx_filename) + 1, 0x2fe);
	strcpy (model_part->objectbounds_filename, mdx_filename);
	sv.num_objectbounds_cached++;
	free (hdrn);
	FS_FreeFile (buf);
}

/*
=================
PF_setmodel

Also sets mins and maxs for inline bmodels
=================
*/
void PF_setmodel (edict_t *ent, char *name)
{
	int		i;
	cmodel_t	*mod;

	if (!name)
		Com_Error (ERR_DROP, "PF_setmodel: NULL");

	i = SV_ModelIndex (name);
		
//	ent->model = name;
	ent->s.modelindex = i;

// if it is an inline model, get the size information for it
	if (name[0] == '*')
	{
		mod = CM_InlineModel (name);
		VectorCopy (mod->mins, ent->mins);
		VectorCopy (mod->maxs, ent->maxs);
		SV_LinkEdict (ent);
	}

}

/*
=================
PF_inPVS

Also checks portalareas so that doors block sight
=================
*/
qboolean PF_inPVS (vec3_t p1, vec3_t p2)
{
	int		leafnum;
	int		cluster;
	int		area1, area2;
	byte	*mask;

	leafnum = CM_PointLeafnum (p1);
	cluster = CM_LeafCluster (leafnum);
	area1 = CM_LeafArea (leafnum);
	mask = CM_ClusterPVS (cluster);

	leafnum = CM_PointLeafnum (p2);
	cluster = CM_LeafCluster (leafnum);
	area2 = CM_LeafArea (leafnum);
	// cluster -1 (the point is inside a solid or outside the map) is in no PVS or PHS
	if ( mask && (cluster == -1 || !(mask[cluster>>3] & (1<<(cluster&7)) ) ) )
		return false;
	if (!CM_AreasConnected (area1, area2))
		return false;		// a door blocks sight
	return true;
}


/*
=================
PF_inPHS

Also checks portalareas so that doors block sound
=================
*/
qboolean PF_inPHS (vec3_t p1, vec3_t p2)
{
	int		leafnum;
	int		cluster;
	int		area1, area2;
	byte	*mask;

	leafnum = CM_PointLeafnum (p1);
	cluster = CM_LeafCluster (leafnum);
	area1 = CM_LeafArea (leafnum);
	mask = CM_ClusterPHS (cluster);

	leafnum = CM_PointLeafnum (p2);
	cluster = CM_LeafCluster (leafnum);
	area2 = CM_LeafArea (leafnum);
	// cluster -1 (the point is inside a solid or outside the map) is in no PVS or PHS
	if ( mask && (cluster == -1 || !(mask[cluster>>3] & (1<<(cluster&7)) ) ) )
		return false;		// more than one bounce away
	if (!CM_AreasConnected (area1, area2))
		return false;		// a door blocks hearing

	return true;
}
