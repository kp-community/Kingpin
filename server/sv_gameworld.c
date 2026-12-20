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

/*
================
SV_MDXObjectCount

Reads the MDX header of a file of len bytes into hdr and returns how many sub-objects PF_GetObjectBounds copies the
boxes of (the first MAX_MODELPART_OBJECTS), or -1 when the file does not hold the header or those boxes.
================
*/
static int SV_MDXObjectCount (const byte *buf, int len, dmdx_t *hdr)
{
	int		i, n;

	if (len < (int)sizeof(dmdx_t))
		return -1;
	for (i = 0; i < (int)(sizeof(dmdx_t) / 4); i++)
		((int *)hdr)[i] = LittleLong (((const int *)buf)[i]);

	n = hdr->num_subobjects < MAX_MODELPART_OBJECTS ? hdr->num_subobjects : MAX_MODELPART_OBJECTS;
	if (n < 0 || (n > 0 && (hdr->num_frames < 0 || hdr->ofs_bboxframes < 0
		|| hdr->ofs_bboxframes + (int64_t)n * hdr->num_frames * (int)sizeof(dmdxbbox_t) > len)))
		return -1;
	return n;
}

void __cdecl PF_GetObjectBounds (char *mdx_filename, model_part_t *model_part)
{
	byte	*srck;
	void	*buf;
	int		i8;
	byte	*datak;
	void	**bounds;
	int		*numbounds;
	dmdx_t	hdr;
	int		len, nobjects;
	void	*memj;

	for (i8 = 0; i8 < sv.num_objectbounds_cached; i8++)
	{
		if (!strcmp (mdx_filename, sv.objectbounds_names[i8]))
		{
			if (sv.objectbounds_refused[i8])
				return;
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

	if (strlen (mdx_filename) >= MAX_QPATH)
	{
		Com_Printf ("MDX_GetObjectBounds: MDX file name \"%s\" is too long\nUsing simple collision detection.\n\n", mdx_filename);
		return;
	}

	strcpy (sv.objectbounds_names[sv.num_objectbounds_cached], mdx_filename);
	len = FS_LoadFile (mdx_filename, &buf);
	if (!buf)
	{
		Com_Printf ("MDX_GetObjectBounds: Unable to find MDX file \"%s\"\nUsing simple collision detection.\n\n", mdx_filename);
		sv.objectbounds_refused[sv.num_objectbounds_cached++] = true;
		return;
	}

	numbounds = ge->GetNumObjectBounds ();
	bounds = ge->GetObjectBoundsPointer ();
	datak = buf;
	nobjects = SV_MDXObjectCount (buf, len, &hdr);
	if (nobjects < 0)
	{
		Com_Printf ("MDX_GetObjectBounds: MDX file \"%s\" is damaged\nUsing simple collision detection.\n\n", mdx_filename);
		FS_FreeFile (buf);
		sv.objectbounds_refused[sv.num_objectbounds_cached++] = true;
		return;
	}

	for (i8 = 0; i8 < 8; i8++)
		model_part->object_bounds[i8] = 0;

	if (*numbounds > 0x800)
	{
		Com_Printf ("MDX_GetObjectBounds: Out of ObjectBounds items\n\n");
		FS_FreeFile (buf);
		return;
	}

	sv.objectbounds_refused[sv.num_objectbounds_cached] = false;
	memset (sv.objectbounds_index[sv.num_objectbounds_cached], 0, 0x20);
	// the original game loops over every sub-object, but objectbounds_index and model_part->object_bounds hold
	// MAX_MODELPART_OBJECTS (8) entries and the game's bounds array 0x800; models/props/truck/1st.mdx and last.mdx
	// have 25 sub-objects, which overflowed both. Keep the first 8 (the only ones the 8-bit part masks can address).
	if (hdr.num_subobjects > MAX_MODELPART_OBJECTS)
		Com_DPrintf ("MDX_GetObjectBounds: %s has %i sub-objects, using the first %i\n", mdx_filename, hdr.num_subobjects, MAX_MODELPART_OBJECTS);
	for (i8 = 0; i8 < nobjects && *numbounds < 0x800; i8++)
	{
		memj = Z_TagMalloc (hdr.num_frames * (int)sizeof(dmdxbbox_t), 0x2fe);
		srck = datak + hdr.ofs_bboxframes + i8 * hdr.num_frames * sizeof(dmdxbbox_t);
		memcpy (memj, srck, hdr.num_frames * sizeof(dmdxbbox_t));
		bounds[*numbounds] = memj;
		model_part->object_bounds[i8] = *numbounds + 1;
		sv.objectbounds_index[sv.num_objectbounds_cached][i8] = model_part->object_bounds[i8];
		(*numbounds)++;
	}

	model_part->objectbounds_filename = Z_TagMalloc (strlen (mdx_filename) + 1, 0x2fe);
	strcpy (model_part->objectbounds_filename, mdx_filename);
	sv.num_objectbounds_cached++;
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
	if ( mask && (cluster == -1 || !(mask[cluster>>3] & (1<<(cluster&7)) ) ) )
		return false;		// more than one bounce away
	if (!CM_AreasConnected (area1, area2))
		return false;		// a door blocks hearing

	return true;
}
