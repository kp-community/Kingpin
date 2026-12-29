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
// the collision queries of a case (cmquery.c), and the error exit the loader programs catch an ERR_DROP with
#ifndef KP_CMQUERY_H
#define KP_CMQUERY_H

#include <setjmp.h>
#include <stdio.h>

// where Com_Error's ERR_DROP jumps to: common.c's in kphost, cmfakes.c's in kpcmodel (qcommon.h declares com_drop_msg,
// the error's message)
extern jmp_buf	abortframe;

// one case of the manifest: the queries file beside its file (the map) run on that map, an "answer NAME N ..." line for
// each query into results, then the case's result line
void CmQuery_RunCase (FILE *results, const char *name, const char *file);

// with times above 0, each case's queries run that many times more after the run that is answered, with no answers; the
// result line then adds repeat=N and seconds=S, the time the queries of those runs took on a monotonic clock, the loads
// left out
void CmQuery_SetRepeat (int times);

#endif
