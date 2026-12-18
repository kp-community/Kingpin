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
// the collision queries of a case (cmquery.c)
#ifndef KP_CMQUERY_H
#define KP_CMQUERY_H

#include <stdio.h>

// runs the queries file of the case NAME on the map the case's file is loaded as (map); one "answer NAME N ..." line each
// into results.
// Returns the number of queries run, or -1 when the queries file is missing
int CmQuery_Run (FILE *results, const char *name, const char *map, const char *queries_path);

// one case of the manifest: its queries file on its map (the file's name), the result line written after the answers
void CmQuery_RunCase (FILE *results, const char *name, const char *file);

#endif
