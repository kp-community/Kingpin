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
// kpbspfacts: the facts qcommon/bsplump.c reports for map files, for run.py bspfacts to check against its own arithmetic.
// kpbspfacts FILE... reads each file whole and prints two lines for it, one for each layout:
//   FILE LAYOUT RESULT IDENT VERSION  then, when RESULT is 0, for each of the 19 lumps  OFS,LEN,SIZE,COUNT,INSIDE,WHOLE
// (LAYOUT 0 is IBSP and 1 QBSP; the numbers are decimal; the line of a file shorter than the header ends at RESULT -1).
// The program judges nothing: a file it cannot read ends it, every other file is only reported.
#include <stdio.h>
#include <stdlib.h>
#include "../../game/q_shared.h"
#include "../../qcommon/bsplump.h"

// the whole file in a block of exactly its length (so a read past it is seen under a sanitizer); NULL when it cannot be read
static byte *ReadFile (const char *path, int *length)
{
	FILE	*f = fopen (path, "rb");
	byte	*data;
	long	size;

	if (!f)
		return NULL;
	fseek (f, 0, SEEK_END);
	size = ftell (f);
	fseek (f, 0, SEEK_SET);
	data = malloc (size ? size : 1);
	if (data && fread (data, 1, size, f) != (size_t)size)
	{
		free (data);
		data = NULL;
	}
	fclose (f);
	*length = (int)size;
	return data;
}

static void PrintFacts (const char *path, const byte *data, int length, bsplayout_t layout)
{
	bspinfo_t	info;
	int			result = BSP_ReadHeader (data, length, layout, &info);
	int			i;

	printf ("%s %d %d %d %d", path, (int)layout, result, info.ident, info.version);
	for (i = 0; result == 0 && i < HEADER_LUMPS; i++)
	{
		const bsplump_t	*l = &info.lumps[i];

		printf (" %d,%d,%d,%d,%d,%d", l->fileofs, l->filelen, l->size, l->count, l->inside, l->whole);
	}
	printf ("\n");
}

int main (int argc, char **argv)
{
	int		i;

	for (i = 1; i < argc; i++)
	{
		int		length;
		byte	*data = ReadFile (argv[i], &length);

		if (!data)
		{
			fprintf (stderr, "kpbspfacts: cannot read %s\n", argv[i]);
			return 1;
		}
		PrintFacts (argv[i], data, length, BSP_IBSP);
		PrintFacts (argv[i], data, length, BSP_QBSP);
		free (data);
	}
	return 0;
}
