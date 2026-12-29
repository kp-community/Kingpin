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
 * gl_glstate.h (include after gl_local.h): the blend function and the fog, tracked on the CPU instead of read back with
 * glGet* (gl_glstate.c). The matrices are gl_matrix.c's (gl_core.h).
 */
#ifndef GL_GLSTATE_H
#define GL_GLSTATE_H

void		GLS_Install (void);			// after QGL_Init: wraps the qgl blend, enable / disable and fog colour entry points
void		GLS_Reset (void);			// a new context: GL's initial state
void		GLS_BlendFunc (GLenum *src, GLenum *dst);
int			GLS_FogOn (void);
const float	*GLS_FogColor (void);

#endif
