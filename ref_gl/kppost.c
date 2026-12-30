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

/*
 * kppost.c: post passes (kppost.h): the passes modules add, run over the view and over the whole picture.
 */
#include "gl_local.h"
#include "gl_core.h"

int KP_PostPassAdd (const kppostpass_t *pass, void *user)
{
	(void) pass; (void) user;
	return 0;
}

void KP_PostPassRemove (int handle)
{
	(void) handle;
}

void KP_PostPassesRun (const kppostframe_t *frame)
{
	(void) frame;
}

void KP_PostPassesClear (void)
{
}
