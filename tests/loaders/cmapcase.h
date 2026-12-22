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
// the cmap loader's case (cmapcase.c), shared by kphost and kpcmodel
#ifndef KP_CMAPCASE_H
#define KP_CMAPCASE_H

#include <stdio.h>

// qcommon.h comes first: this header needs its types

const char *QuotedText (const char *text);		// a message with the quotes and line ends made harmless

// the last error's message, so quoted
const char *CmapCase_Quoted (void);

// the verdict line of a refused load
void CmapCase_WriteDrop (FILE *results, const char *name);

// the collision map's counts, the checksum, the entity string and the contents above and below the origin, as the rest of
// a result line
void CmapCase_WriteMap (FILE *results, unsigned checksum, const cmodel_t *world);

// one load; false when an ERR_DROP refused the map (the error's message is com_drop_msg)
qboolean CmapCase_Load (const char *file, unsigned *checksum, cmodel_t **world);

// the case: flushmap 1, the load, and its result line
void CmapCase_Run (FILE *results, const char *name, const char *file);

// the cached map: the map, then the same name with flushmap 0 after its file is moved aside, then with flushmap 1
void CmapCase_RunCache (FILE *results, const char *name, const char *file);

#endif
