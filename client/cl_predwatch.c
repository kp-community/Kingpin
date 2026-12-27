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
// cl_predwatch.c: the client's prediction watch (cl_predwatch.h)
#include "../qcommon/qcommon.h"
#include "cl_predwatch.h"

void CL_PredWatchCheck (predwatch_t *w, const predcheck_t *c)
{
}

void CL_PredWatchStep (predwatch_t *w, const predstep_t *s)
{
}

void CL_PredWatchClear (predwatch_t *w)
{
	memset (w, 0, sizeof(*w));
}
