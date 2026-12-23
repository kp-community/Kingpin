/*
gl_lpaint.c -- light paint: patches of light painted into the world lightmaps

Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or modify it under the terms of the GNU
General Public License as published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version. See LICENSE.
*/

#include "gl_local.h"
#include "gl_prof.h"
#include "gl_rmodel.h"
#include "gl_core.h"
#include "gl_rmgpu.h"

/*
===============
LP_PaintSurface

Paints light into (or out of) the stored lightmap of a surface around the
point of the source projected onto it. The map's own light is the copy
ownOffset bytes on in the same lighting data: paint never darkens a sample
below a quarter of it. Returns whether any sample changed.
===============
*/
qboolean LP_PaintSurface (lightpaint_t *paint, msurface_t *surf, float planeDist, int ownOffset)
{
	int			sampleW, sampleH, styleSize;
	int			sampleS, sampleT, channel, styleNum;
	int			distS, distT, sampleDist;
	float		posS, posT;
	float		brightness, sum;
	vec3_t		impact, impactST;
	mtexinfo_t	*texinfo;
	byte		*styleMap, *texel;
	float		axisScale[2];
	int			axis, value, darkest;
	qboolean	changed = false;

	if (!surf->samples)
		return false;

	sampleW = (surf->extents[0]>>4)+1;
	sampleH = (surf->extents[1]>>4)+1;
	styleSize = sampleW*sampleH;
	texinfo = surf->texinfo;
	R_TexAxisScale (texinfo, axisScale);

	for (axis = 0; axis < 3; axis++)
		impact[axis] = paint->origin[axis] - surf->plane->normal[axis]*planeDist;

	impactST[0] = DotProduct (impact, texinfo->vecs[0]) + texinfo->vecs[0][3] - surf->texturemins[0];
	impactST[1] = DotProduct (impact, texinfo->vecs[1]) + texinfo->vecs[1][3] - surf->texturemins[1];

	styleMap = surf->samples;
	for (styleNum = 0; styleNum < MAXLIGHTMAPS && surf->styles[styleNum] != 255; styleNum++, styleMap += styleSize*3)
	{
		texel = styleMap;
		for (sampleT = 0, posT = 0; sampleT < sampleH; sampleT++, posT += 16)
		{
			distT = R_TexAxisInt (fabs (impactST[1] - posT) * axisScale[1]);

			for (sampleS = 0, posS = 0; sampleS < sampleW; sampleS++, posS += 16, texel += 3)
			{
				distS = R_TexAxisInt (fabs (impactST[0] - posS) * axisScale[0]);

				// cheap distance estimate: the larger axis plus half the smaller
				if (distS > distT)
					sampleDist = distS + (distT>>1);
				else
					sampleDist = distT + (distS>>1);

				if (sampleDist >= paint->radius)
					continue;

				if (!texel)
				{
					Com_Printf ("!!\nNULL pfBL\n!!\n");
					continue;
				}

				brightness = (paint->radius - sampleDist) / paint->radius * paint->kp_param[0];

				for (channel = 0; channel < 3; channel++)
				{
					if (brightness > 0)
					{
						sum = texel[channel] + brightness * paint->kp_param[1+channel] * 255.0f;
						value = (int)(sum > 255 ? 255 : sum);
					}
					else
						value = texel[channel] + (int)(texel[channel] * paint->kp_param[1+channel] * brightness);

					darkest = texel[ownOffset + channel] >> 2;
					if (value < darkest)
						value = darkest;
					if (value != texel[channel])
					{
						texel[channel] = (byte)value;
						changed = true;
					}
				}
			}
		}
	}
	return changed;
}


// LP_MarkSurfaces' step at a node whose plane the source's radius spans: the surfaces on it that face the source
static void LP_PaintNode (lightpaint_t *paint, const mnode_t *node, const model_t *model, float planeDist)
{
	msurface_t	*surf;
	int			surfNum;

	surf = model->surfaces + node->firstsurface;
	for (surfNum = 0; surfNum < node->numsurfaces; surfNum++, surf++)
	{
		// only the side that faces the source
		if (planeDist < 0)
		{
			if (!(surf->flags & SURF_PLANEBACK))
				continue;
		}
		else if (surf->flags & SURF_PLANEBACK)
			continue;

		// light-emitting surfaces keep their light
		if ((surf->texinfo->flags & SURF_LIGHT) || (surf->flags & SURF_LIGHT))
			continue;

		// no lightmap: sky, water, and translucent faces drawn flat
		if (!R_SurfaceHasLightmap (surf))
			continue;

		if (LP_PaintSurface (paint, surf, planeDist, model->lightsize))
		{
			surf->flags |= SURF_RECACHE;		// lightmap changed: rebuilt before the surface is next drawn
			WL_SurfaceChanged (surf);
		}
		OVL_LightPaint (paint, surf);
	}
}

/*
===============
LP_MarkSurfaces

Finds the surfaces within the radius of a paint source that face it and
paints them. The walk goes from node down, on the model's walk stack: a node
whose plane the radius spans is painted, then its child 0, then its child 1
===============
*/
void LP_MarkSurfaces (lightpaint_t *paint, mnode_t *node, model_t *model)
{
	mwalk_t		*walk = model->walk;
	int			top = 0;
	cplane_t	*nodePlane;
	float		planeDist;

	for (;;)
	{
		if (node->contents != -1)
		{
			// a leaf: on to the child 1 that waits on the stack
			if (!top)
				return;
			node = walk[--top].node;
			continue;
		}

		nodePlane = node->plane;
		planeDist = DotProduct (paint->origin, nodePlane->normal) - nodePlane->dist;
		if (planeDist > paint->radius)
		{
			node = node->children[0];
			continue;
		}
		if (planeDist < -paint->radius)
		{
			node = node->children[1];
			continue;
		}

		// the radius spans this node's plane: its surfaces, then child 0, while child 1 waits on the stack
		LP_PaintNode (paint, node, model, planeDist);
		if (top > model->nodedepth)
		{
			ri.Sys_Error (ERR_DROP, "LP_MarkSurfaces: the walk is deeper than the node tree of %s", model->name);
			return;
		}
		walk[top++].node = node->children[1];
		node = node->children[0];
	}
}

void LP_ApplyFrame (void)
{
	int		paintNum;

	for (paintNum = 0; paintNum < r_newrefdef.num_lightpaints; paintNum++)
		LP_MarkSurfaces (&r_newrefdef.lightpaints[paintNum], r_worldmodel->nodes, r_worldmodel);
}

/*
=================
LP_LoadMapFile

The map's light paint file (maps/NAME.pnt): 18-byte records, each painting
light into the surfaces around a point
=================
*/
#define PNT_RECORD_SIZE		18

void LP_LoadMapFile (model_t *mod)
{
	char			pntName[MAX_QPATH];
	char			*extension;
	byte			*fileData, *record;
	int				fileLen, numRecords, recordNum, axis;
	lightpaint_t	paint;
	float			coord;

	strncpy (pntName, mod->name, sizeof(pntName) - 1);
	pntName[sizeof(pntName) - 1] = 0;

	extension = strstr (pntName, ".bsp");
	if (!extension || (extension - pntName) + 4 >= sizeof(pntName))
		return;
	strcpy (extension + 1, "pnt");

	fileLen = ri.FS_LoadFile (pntName, (void **)&fileData);
	if (!fileData)
		return;

	// each record: origin (3 floats), radius, one unused byte, colour (3 bytes), signed brightness
	numRecords = fileLen / PNT_RECORD_SIZE;
	for (recordNum = 0, record = fileData; recordNum < numRecords; recordNum++, record += PNT_RECORD_SIZE)
	{
		memset (&paint, 0, sizeof(paint));
		for (axis = 0; axis < 3; axis++)
		{
			memcpy (&coord, record + axis * 4, 4);
			paint.origin[axis] = LittleFloat (coord);
		}
		paint.radius = record[12];
		paint.kp_param[1] = record[14] * (1.0f / 255.0f);
		paint.kp_param[2] = record[15] * (1.0f / 255.0f);
		paint.kp_param[3] = record[16] * (1.0f / 255.0f);
		paint.kp_param[0] = (record[17] - 127.0f) * (1.0f / 127.0f);

		LP_MarkSurfaces (&paint, loadmodel->nodes, loadmodel);
	}

	ri.FS_FreeFile (fileData);
}
