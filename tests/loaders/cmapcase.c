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
// the cmap loader's case, in the programs that run it: CM_LoadMap on the case's file, then the collision map's counts, its
// checksum and its entity string, or the refusal (kphost, engine.c; kpcmodel, cmrun.c)
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "../../qcommon/qcommon.h"
#include "../../qcommon/sha256.h"
#include "cmapcase.h"
#include "cmquery.h"

// the collision map's counts (cmodel.c)
extern int	numplanes, numnodes, numleafs, numclusters, numareas, numareaportals, numcmodels;
extern int	numtexinfo, numbrushsides, numbrushes, numleafbrushes, numvisibility;

// a message with the quotes and line ends made harmless
const char *QuotedText (const char *text)
{
	static char	quoted[2048];
	size_t		i;

	for (i = 0; text[i] && i + 1 < sizeof (quoted); i++)
		quoted[i] = (text[i] == '"' || text[i] == '\\' || text[i] == '\n') ? ' ' : text[i];
	quoted[i] = 0;
	return quoted;
}

// the last error's message
const char *CmapCase_Quoted (void)
{
	return QuotedText (com_drop_msg);
}

void CmapCase_WriteDrop (FILE *results, const char *name)
{
	fprintf (results, "result %s verdict=drop level=1 msg=\"%s\"\n", name, CmapCase_Quoted ());
}

// the contents of the points one unit above and below the world's first plane's origin, found through the world's head
// node (the leaf in front and the leaf behind a map whose head node splits on z = 0, as the generated maps' do)
void CmapCase_WriteMap (FILE *results, unsigned checksum, const cmodel_t *world)
{
	char	hex[SHA256_HEX];
	char	*ents = CM_EntityString ();
	vec3_t	above = {0, 0, 1}, below = {0, 0, -1};

	SHA256_Of (ents, strlen (ents), hex);
	fprintf (results, " numtexinfo=%d numplanes=%d numbrushsides=%d numbrushes=%d numleafbrushes=%d numareaportals=%d"
		" numareas=%d numvisibility=%d numleafs=%d numclusters=%d numnodes=%d numcmodels=%d checksum=%u entlen=%d entsha=%.16s",
		numtexinfo, numplanes, numbrushsides, numbrushes, numleafbrushes, numareaportals, numareas, numvisibility,
		numleafs, numclusters, numnodes, numcmodels, checksum, (int)strlen (ents), hex);
	fprintf (results, " contents_above=%x contents_below=%x", (unsigned)CM_PointContents (above, world->headnode),
		(unsigned)CM_PointContents (below, world->headnode));
}

// one load; false when an ERR_DROP refused the map (the error's message is com_drop_msg)
qboolean CmapCase_Load (const char *file, unsigned *checksum, cmodel_t **world)
{
	if (setjmp (abortframe))
		return false;
	*world = CM_LoadMap ((char *)file, false, checksum);
	return true;
}

void CmapCase_Run (FILE *results, const char *name, const char *file)
{
	unsigned	checksum;
	cmodel_t	*world;

	Cvar_Set ("flushmap", "1");
	if (!CmapCase_Load (file, &checksum, &world))
	{
		CmapCase_WriteDrop (results, name);
		return;
	}
	fprintf (results, "result %s verdict=ok", name);
	CmapCase_WriteMap (results, checksum, world);
	fprintf (results, "\n");
}

// the map, then the same name again with flushmap 0 after its file is moved aside (the loaded map answers, with the
// same checksum), then with flushmap 1 (the file is read again, and it is not there); true when the file was moved
static qboolean RunCacheSteps (FILE *results, const char *name, const char *file, const char *path, const char *away)
{
	unsigned	first, second, third;
	cmodel_t	*world;
	qboolean	moved;

	Cvar_Set ("flushmap", "1");
	if (!CmapCase_Load (file, &first, &world))
	{
		CmapCase_WriteDrop (results, name);
		return false;
	}
	Cvar_Set ("flushmap", "0");
	moved = !rename (path, away);
	if (!CmapCase_Load (file, &second, &world))
	{
		CmapCase_WriteDrop (results, name);
		return moved;
	}
	fprintf (results, "result %s verdict=ok", name);
	CmapCase_WriteMap (results, first, world);
	fprintf (results, " checksum_again=%u", second);
	Cvar_Set ("flushmap", "1");
	if (CmapCase_Load (file, &third, &world))
		fprintf (results, " after_flush=loaded\n");
	else
		fprintf (results, " after_flush=drop after_flush_msg=\"%s\"\n", CmapCase_Quoted ());
	return moved;
}

// the case, then the file put back where it was: the case runs once for each program that runs the group
void CmapCase_RunCache (FILE *results, const char *name, const char *file)
{
	char	path[MAX_OSPATH], away[MAX_OSPATH];

	Com_sprintf (path, sizeof (path), "main/%s", file);		// the programs run in the game folder
	Com_sprintf (away, sizeof (away), "%s.away", path);
	if (RunCacheSteps (results, name, file, path, away) && rename (away, path))
		Sys_Error ("cannot put back %s", path);
}
