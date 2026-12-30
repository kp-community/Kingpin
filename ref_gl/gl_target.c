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
 * gl_target.c: render targets (a colour texture and the framebuffer that draws into it), the one framebuffer binding,
 * the copy between framebuffers and the full-screen draw (gl_core.h, "render targets").
 */
#include "gl_local.h"
#include "gl_core.h"

qboolean GLT_Make (gltarget_t *t, int width, int height, GLenum internal_format, GLenum filter)
{
	(void) t; (void) width; (void) height; (void) internal_format; (void) filter;
	return false;
}

void GLT_Free (gltarget_t *t)
{
	(void) t;
}

void GLT_Bind (GLenum which, unsigned fbo)
{
	qglBindFramebuffer (which, fbo);
}

unsigned GLT_DrawBound (void)
{
	return 0;
}

void GLT_Copy (unsigned from, unsigned to, int x, int y, int width, int height)
{
	(void) from; (void) to; (void) x; (void) y; (void) width; (void) height;
}

void GLT_PlainState (void)
{
}

void GLT_DrawFullScreen (void)
{
}

void GLT_Shutdown (void)
{
}
