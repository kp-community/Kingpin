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
 * gl_target.c: render targets (a colour texture and the framebuffer that draws into it), the framebuffer binding cache,
 * the copy between framebuffers and the full-screen draw (gl_core.h, "render targets").
 */
#include "gl_local.h"
#include "gl_core.h"

static unsigned	glt_read, glt_draw;		// the framebuffers bound for reading and for drawing; 0 is the window
static glbuf_t	glt_screen;				// the full-screen vertices, made at the first draw

/*
 * The full-screen vertices: clip-space x, y, then s, t, for the corners bottom left, bottom right, top right, top left,
 * as the triangles (0,1,2) (0,2,3). The queue and GL_QUADS split a quad the same way, so the diagonal falls on the same
 * pixels.
 */
static const float glt_screen_verts[6][4] = {
	{ -1, -1, 0, 0 }, { 1, -1, 1, 0 }, { 1, 1, 1, 1 },
	{ -1, -1, 0, 0 }, { 1, 1, 1, 1 }, { -1, 1, 0, 1 },
};
static const glvattr_t glt_screen_attrs[] = {
	{ GLA_POSITION, 2, GL_FLOAT, 0, 0 },
	{ GLA_TEXCOORD0, 2, GL_FLOAT, 0, 2 * sizeof (float) },
};
static const glvformat_t glt_screen_format = {
	glt_screen_attrs, sizeof (glt_screen_attrs) / sizeof (glt_screen_attrs[0]), sizeof (glt_screen_verts[0])
};

// Makes t's texture, its pixels not set. Texture unit 0 is left active and holds the texture it held before.
static void GLT_MakeTexture (gltarget_t *t, GLenum internal_format, GLenum filter)
{
	GLenum	type = internal_format == GLC_RGBA16F ? GLC_HALF_FLOAT : GL_UNSIGNED_BYTE;
	GLint	before = 0;

	GL_SelectUnit0 ();
	qglGetIntegerv (GL_TEXTURE_BINDING_2D, &before);
	qglGenTextures (1, &t->texture);
	GL_BindUnit (0, (int) t->texture);
	qglTexImage2D (GL_TEXTURE_2D, 0, internal_format, t->width, t->height, 0, GL_RGBA, type, NULL);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GLC_CLAMP_TO_EDGE);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GLC_CLAMP_TO_EDGE);
	GL_BindUnit (0, before);
}

// t need not be zeroed. A target already made in t is not freed: free it first.
qboolean GLT_Make (gltarget_t *t, int width, int height, GLenum internal_format, GLenum filter)
{
	unsigned	draw = glt_draw;
	qboolean	complete;

	memset (t, 0, sizeof (*t));
	if (width < 1 || height < 1)
		return false;
	GLC_ClearErrors ();			// an earlier error must not be taken for this one
	t->width = width;
	t->height = height;
	GLT_MakeTexture (t, internal_format, filter);
	qglGenFramebuffers (1, &t->fbo);
	GLT_Bind (GLC_DRAW_FRAMEBUFFER, t->fbo);
	qglFramebufferTexture2D (GLC_DRAW_FRAMEBUFFER, GLC_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->texture, 0);
	complete = qglCheckFramebufferStatus (GLC_DRAW_FRAMEBUFFER) == GLC_FRAMEBUFFER_COMPLETE;
	GLT_Bind (GLC_DRAW_FRAMEBUFFER, draw);
	if (qglGetError () == GL_NO_ERROR && complete)
		return true;
	GLT_Free (t);
	GLC_ClearErrors ();
	return false;
}

void GLT_Free (gltarget_t *t)
{
	if (!t->fbo && !t->texture)
		return;
	GLQ_Flush ();		// queued quads may draw into the target or sample its texture
	if (t->fbo)
	{
		qglDeleteFramebuffers (1, &t->fbo);
		// GL binds the window in place of a deleted framebuffer
		if (glt_draw == t->fbo)
			glt_draw = 0;
		if (glt_read == t->fbo)
			glt_read = 0;
	}
	if (t->texture)
		GL_DeleteTexture ((int) t->texture);
	memset (t, 0, sizeof (*t));
}

// Does nothing when the binding is already fbo, or when which is not one of the three framebuffer targets.
void GLT_Bind (GLenum which, unsigned fbo)
{
	qboolean	sets_read = which == GLC_FRAMEBUFFER || which == GLC_READ_FRAMEBUFFER;
	qboolean	sets_draw = which == GLC_FRAMEBUFFER || which == GLC_DRAW_FRAMEBUFFER;

	if ((!sets_read || glt_read == fbo) && (!sets_draw || glt_draw == fbo))
		return;
	if (sets_draw && glt_draw != fbo)
		GLQ_Flush ();
	qglBindFramebuffer (which, fbo);
	if (sets_read)
		glt_read = fbo;
	if (sets_draw)
		glt_draw = fbo;
}

unsigned GLT_DrawBound (void)
{
	return glt_draw;
}

void GLT_Copy (unsigned from, unsigned to, int x, int y, int width, int height)
{
	unsigned	read = glt_read, draw = glt_draw;

	if (width < 1 || height < 1)
		return;
	GLQ_Flush ();
	GLT_Bind (GLC_READ_FRAMEBUFFER, from);
	GLT_Bind (GLC_DRAW_FRAMEBUFFER, to);
	qglBlitFramebuffer (x, y, x + width, y + height, x, y, x + width, y + height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	GLT_Bind (GLC_READ_FRAMEBUFFER, read);
	GLT_Bind (GLC_DRAW_FRAMEBUFFER, draw);
}

// Nothing in the layer caches these enables, so they are set in GL each time.
void GLT_PlainState (void)
{
	GLQ_Flush ();
	qglDisable (GL_DEPTH_TEST);
	qglDisable (GL_BLEND);
	qglDisable (GL_CULL_FACE);
	qglDisable (GL_SCISSOR_TEST);
	qglColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	if (!GLC_IsCoreProfile ())		// a core context has no alpha test
		qglDisable (GL_ALPHA_TEST);
}

void GLT_DrawFullScreen (void)
{
	if (!glt_screen.id)
		GLB_CreateStatic (&glt_screen, GLC_ARRAY_BUFFER, glt_screen_verts, sizeof (glt_screen_verts));
	GLV_SetStream (&glt_screen_format, &glt_screen, 0);
	GLV_Draw (GL_TRIANGLES, 6, 0, NULL, 0);
}

// Binds the window without asking the cache, which may still name a framebuffer deleted elsewhere.
void GLT_Shutdown (void)
{
	GLB_Free (&glt_screen);
	qglBindFramebuffer (GLC_FRAMEBUFFER, 0);
	glt_read = glt_draw = 0;
}
