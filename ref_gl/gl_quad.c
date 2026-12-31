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
 * gl_quad.c: the quad and triangle queue of the shared GL layer (gl_core.h).
 *
 * Callers write vertices straight into a stream ring (gl_buffer.c), made at the first request. The queue holds one run:
 * vertices of one state, back to back in the ring, drawn as triangles with one GLV_Draw. A request with another state,
 * or one the ring has no room left for, draws the run first. A quad takes six vertices of the ring: its caller writes
 * four, and the next call of the queue spreads them into the triangles (0,1,2) (0,2,3).
 */
#include "gl_local.h"
#include "gl_core.h"

#define GLQ_RING_BYTES	(4 << 20)		// about 19,000 quads
#define GLQ_QUAD_BYTES	((int) sizeof (glqvert_t) * 6)

static const glvattr_t glq_attrs[] = {
	{ GLA_POSITION, 3, GL_FLOAT, 0, offsetof (glqvert_t, xyz) },
	{ GLA_TEXCOORD0, 2, GL_FLOAT, 0, offsetof (glqvert_t, st) },
	{ GLA_COLOR, 4, GL_FLOAT, 0, offsetof (glqvert_t, rgba) },
};
static const glvformat_t glq_format = { glq_attrs, sizeof (glq_attrs) / sizeof (glq_attrs[0]), sizeof (glqvert_t) };

static glbuf_t     glq_ring;
static glqstate_t  glq_state;			// the run's state
static int         glq_offset;			// the run's first byte in the ring
static int         glq_verts;			// the run's vertices, 0 when nothing is queued
static glqvert_t  *glq_spread;			// the last GLQ_Quads block while it still holds four vertices a quad; NULL once spread
static int         glq_spread_quads;

qboolean GLQ_IsEmpty (void)
{
	return !glq_verts;
}

int GLQ_MaxQuads (void)
{
	return GLQ_RING_BYTES / GLQ_QUAD_BYTES;
}

// Rewrites the last GLQ_Quads block in place, from four vertices a quad to the six of its two triangles. Works from the
// last quad back, so no vertex is overwritten before it is read.
static void Spread_Quads (void)
{
	int q;

	for (q = glq_spread_quads - 1; q >= 0; q--)
	{
		glqvert_t  v[4];
		glqvert_t *out = glq_spread + q * 6;

		memcpy (v, glq_spread + q * 4, sizeof (v));
		out[0] = v[0];
		out[1] = v[1];
		out[2] = v[2];
		out[3] = v[0];
		out[4] = v[2];
		out[5] = v[3];
	}
	glq_spread = NULL;
	glq_spread_quads = 0;
}

static qboolean Same_State (const glqstate_t *a, const glqstate_t *b)
{
	if (a->texnum != b->texnum || a->env != b->env)
		return false;
	if ((a->env & GLE_ATEST) && a->alpha_ref != b->alpha_ref)
		return false;
	return a->blend_src == b->blend_src && a->blend_dst == b->blend_dst
		&& a->depth_test == b->depth_test && a->depth_write == b->depth_write;
}

// Returns room for verts vertices (bytes long) after the queued run, drawing the run first when st differs from it or the
// ring is full.
static glqvert_t *Queue_Verts (const glqstate_t *st, int verts, int bytes)
{
	glqvert_t *p;
	int        off;

	if (!glq_ring.id)
		GLB_CreateStream (&glq_ring, GLC_ARRAY_BUFFER, GLQ_RING_BYTES);
	Spread_Quads ();
	if (glq_verts && (!Same_State (st, &glq_state) || glq_ring.head + bytes > glq_ring.size))
		GLQ_Flush ();
	p = (glqvert_t *) GLB_StreamAlloc (&glq_ring, bytes, sizeof (glqvert_t), &off);
	if (!glq_verts)
	{
		glq_state = *st;
		glq_offset = off;
	}
	glq_verts += verts;
	return p;
}

glqvert_t *GLQ_Quads (const glqstate_t *st, int quads)
{
	glqvert_t *p;

	if (quads < 1 || quads > GLQ_MaxQuads ())
		ri.Sys_Error (ERR_FATAL, "GLQ_Quads: %i quads (1 to %i)", quads, GLQ_MaxQuads ());
	p = Queue_Verts (st, quads * 6, quads * GLQ_QUAD_BYTES);
	glq_spread = p;
	glq_spread_quads = quads;
	return p;
}

glqvert_t *GLQ_Tris (const glqstate_t *st, int tris)
{
	if (tris < 1 || tris > GLQ_MaxQuads () * 2)
		ri.Sys_Error (ERR_FATAL, "GLQ_Tris: %i triangles (1 to %i)", tris, GLQ_MaxQuads () * 2);
	return Queue_Verts (st, tris * 3, tris * 3 * (int) sizeof (glqvert_t));
}

// the run's texture, program, blending and depth state
static void Apply_State (const glqstate_t *st)
{
	GL_SelectTexture (GL_TEXTURE0_SGIS);
	if (st->env & GLE_TEXTURE)
		GL_Bind (st->texnum);
	GLE_Use (st->env, st->alpha_ref);
	if (st->blend_src == GL_ONE && st->blend_dst == GL_ZERO)
		qglDisable (GL_BLEND);
	else
	{
		qglEnable (GL_BLEND);
		qglBlendFunc (st->blend_src, st->blend_dst);
	}
	if (st->depth_test)
		qglEnable (GL_DEPTH_TEST);
	else
		qglDisable (GL_DEPTH_TEST);
	qglDepthMask (st->depth_write ? GL_TRUE : GL_FALSE);
}

// Undoes what Apply_State set, so every flush leaves blending, the depth test and the alpha test off and depth writes on.
static void Restore_State (const glqstate_t *st)
{
	if (st->blend_src != GL_ONE || st->blend_dst != GL_ZERO)
	{
		qglDisable (GL_BLEND);
		qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);	// the function fixed-function code expects (GL_SetDefaultState)
	}
	if (st->depth_test)
		qglDisable (GL_DEPTH_TEST);
	if (!st->depth_write)
		qglDepthMask (GL_TRUE);
	if (st->env & GLE_ATEST)
		GLE_Use (st->env & ~GLE_ATEST, 0);		// the same program with no alpha test
}

void GLQ_Flush (void)
{
	int verts = glq_verts;

	if (!verts)
		return;
	glq_verts = 0;		// the calls below flush too, and must find nothing queued
	Spread_Quads ();
	GLB_StreamCommit (&glq_ring);
	Apply_State (&glq_state);
	// the attribute pointers always name the ring's start, so GLV_Draw need not set them again; the draw starts at the
	// run's first vertex
	GLV_SetStream (&glq_format, &glq_ring, 0);
	GLV_Draw (GL_TRIANGLES, verts, 0, NULL, glq_offset / (int) sizeof (glqvert_t));
	Restore_State (&glq_state);
	if (GLV_LegacyDepth () > 0)		// a draw inside a bracket leaves the vertex state as fixed-function code expects
		GLV_Reset ();
}

void GLQ_Shutdown (void)
{
	glq_verts = 0;
	glq_spread = NULL;
	glq_spread_quads = 0;
	GLB_Free (&glq_ring);
}
