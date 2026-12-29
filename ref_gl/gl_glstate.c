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
 * gl_glstate.c: the blend function, the fog switch and the fog colour, tracked on the CPU instead of read back with
 * glGet* on per-frame paths (a glGet* makes a threaded driver finish the work it has queued). The qgl entry points of
 * glBlendFunc, glEnable / glDisable and glFogfv are wrapped once after QGL_Init: every call still goes to GL, and a copy
 * is kept here. The matrices are tracked the same way in gl_matrix.c.
 */
#include "gl_local.h"
#include "gl_glstate.h"

static GLenum	gls_bsrc = GL_ONE, gls_bdst = GL_ZERO;
static int		gls_fog;
static float	gls_fogcolor[4];

static void (APIENTRY *o_BlendFunc) (GLenum, GLenum);
static void (APIENTRY *o_Enable) (GLenum);
static void (APIENTRY *o_Disable) (GLenum);
static void (APIENTRY *o_Fogfv) (GLenum, const GLfloat *);

static void APIENTRY w_BlendFunc (GLenum s, GLenum d)
{
	gls_bsrc = s;
	gls_bdst = d;
	o_BlendFunc (s, d);
}

static void APIENTRY w_Enable (GLenum c)
{
	if (c == GL_FOG)
		gls_fog = 1;
	o_Enable (c);
}

static void APIENTRY w_Disable (GLenum c)
{
	if (c == GL_FOG)
		gls_fog = 0;
	o_Disable (c);
}

static void APIENTRY w_Fogfv (GLenum p, const GLfloat *v)
{
	if (p == GL_FOG_COLOR)
		memcpy (gls_fogcolor, v, sizeof (gls_fogcolor));
	o_Fogfv (p, v);
}

#define WRAP(name)	do { if (qgl##name && qgl##name != w_##name) { o_##name = qgl##name; qgl##name = w_##name; } } while (0)

void GLS_Install (void)
{
	WRAP (BlendFunc); WRAP (Enable); WRAP (Disable); WRAP (Fogfv);
}

// a new context: GL's initial state
void GLS_Reset (void)
{
	gls_bsrc = GL_ONE;
	gls_bdst = GL_ZERO;
	gls_fog = 0;
	memset (gls_fogcolor, 0, sizeof (gls_fogcolor));
}

void GLS_BlendFunc (GLenum *s, GLenum *d)
{
	*s = gls_bsrc;
	*d = gls_bdst;
}

int GLS_FogOn (void)
{
	return gls_fog;
}

const float *GLS_FogColor (void)
{
	return gls_fogcolor;
}
