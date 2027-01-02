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
 * gl_ublock.c: the frame uniform block KpFrame of the shared GL layer (gl_core.h): the projection, view, fog, time and
 * viewport that every GLSL 3.30 program reads, bound to GLF_FRAME_BINDING.
 *
 * The setters store a value in the block. The viewport setter also sets GL's viewport, and outside a core context the
 * fog setter also sets GL's fog, for the fixed-function code. GLF_Commit copies the projection and view from the matrix
 * stacks and, when anything in the block changed, writes it to the next free place of a stream ring (gl_buffer.c) and
 * binds that range. Draws already issued keep reading their own copy, so the driver need not wait for them.
 */
#include <limits.h>
#include "gl_local.h"
#include "gl_core.h"

#define GLF_RING_BYTES	(64 << 10)		// room for about 250 blocks before the ring starts again

static glframe_t	glf_frame;
static glbuf_t		glf_ring;
static int			glf_offset_align;	// a bound range's offset must be a multiple of this (the driver's value)
static qboolean		glf_dirty;		// a value changed since the last upload

// The set of blocks GLF_SetBlocks last uploaded. It has a ring of its own, so the frame block's uploads never wrap over it.
static struct
{
	glbuf_t	ring;
	int		binding, first_offset, stride, aligned_stride, count;
} glf_blocks;

void GLF_Init (void)
{
	GLint	vp[4];
	int		i;

	qglGetIntegerv (GL_VIEWPORT, vp);	// the context's own, until the first frame sets one
	for (i = 0; i < 4; i++)
		glf_frame.viewport[i] = (float)vp[i];
	qglGetIntegerv (GLC_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &glf_offset_align);
	GLB_CreateStream (&glf_ring, GLC_UNIFORM_BUFFER, GLF_RING_BYTES);
	// so the binding names the buffer before the first commit binds a range
	qglBindBufferBase (GLC_UNIFORM_BUFFER, GLF_FRAME_BINDING, glf_ring.id);
	glf_dirty = true;
}

void GLF_Shutdown (void)
{
	GLB_Free (&glf_ring);
	GLB_Free (&glf_blocks.ring);
	memset (&glf_blocks, 0, sizeof (glf_blocks));
}

// v clamped to 0..1, as GL clamps a fog colour; not a number gives 0
static float Fog_Clamp (float v)
{
	if (!(v > 0))
		return 0;
	return v < 1 ? v : 1;
}

// Stores GL_EXP fog of the given colour, clamped as GL clamps it, and density, or none, in the frame block; outside a
// core context it sets GL's own fog to match.
void GLF_SetFog (qboolean on, const float *rgb, float density)
{
	const double	log2_e = 1.44269504088896340736;
	int				i;

	GLQ_Flush ();
	glf_dirty = true;
	glf_frame.fog_on = on ? 1.0f : 0.0f;
	if (on)
	{
		for (i = 0; i < 3; i++)
			glf_frame.fog_color[i] = Fog_Clamp (rgb[i]);
		glf_frame.fog_color[3] = 1;
		glf_frame.fog_density = density;
		glf_frame.fog_exp2 = (float) (density * log2_e);
	}
	if (GLC_IsCoreProfile ())
		return;
	if (!on)
	{
		qglDisable (GL_FOG);
		return;
	}
	qglEnable (GL_FOG);
	qglFogi (GL_FOG_MODE, GL_EXP);
	qglFogfv (GL_FOG_COLOR, glf_frame.fog_color);
	qglFogf (GL_FOG_DENSITY, density);
	qglHint (GL_FOG_HINT, GL_DONT_CARE);
	qglFogf (GL_FOG_START, 1);
	qglFogf (GL_FOG_END, 5);
}

void GLF_SetTime (float seconds)
{
	GLQ_Flush ();
	glf_dirty = true;
	glf_frame.time = seconds;
}

void GLF_SetViewport (int x, int y, int width, int height)
{
	GLQ_Flush ();
	glf_dirty = true;
	glf_frame.viewport[0] = (float)x;
	glf_frame.viewport[1] = (float)y;
	glf_frame.viewport[2] = (float)width;
	glf_frame.viewport[3] = (float)height;
	qglViewport (x, y, width, height);
}

static qboolean Matrix_Same (const float *a, const float *b)
{
	int i;

	for (i = 0; i < 16; i++)
		if (a[i] != b[i])
			return false;
	return true;
}

// Copies the current projection and view into the block and marks it for upload, if either changed.
static void Frame_CopyMatrices (void)
{
	const float *projection = GLM_Top (GLM_PROJECTION);
	const float *view = GLM_Top (GLM_VIEW);
	double view_d[16];
	int i;

	if (Matrix_Same (glf_frame.projection, projection) && Matrix_Same (glf_frame.view, view))
		return;
	memcpy (glf_frame.projection, projection, sizeof (glf_frame.projection));
	memcpy (glf_frame.view, view, sizeof (glf_frame.view));
	memcpy (glf_frame.view_projection, projection, sizeof (glf_frame.view_projection));
	for (i = 0; i < 16; i++)
		view_d[i] = view[i];
	GLM_Mul (glf_frame.view_projection, view_d);
	glf_dirty = true;
}

// Writes the block to the ring and binds that copy, if anything in it changed since the last upload.
void GLF_Commit (void)
{
	int		offset;

	Frame_CopyMatrices ();
	if (!glf_dirty)
		return;
	memcpy (GLB_StreamAlloc (&glf_ring, sizeof (glf_frame), glf_offset_align, &offset), &glf_frame, sizeof (glf_frame));
	GLB_StreamCommit (&glf_ring);
	qglBindBufferRange (GLC_UNIFORM_BUFFER, GLF_FRAME_BINDING, glf_ring.id, offset, sizeof (glf_frame));
	glf_dirty = false;
}

const glframe_t *GLF_Frame (void)
{
	Frame_CopyMatrices ();
	return &glf_frame;
}

unsigned GLF_Buffer (void)
{
	return glf_ring.id;
}

// Copies count blocks of stride bytes into the blocks' ring, each at an offset glBindBufferRange can bind. Returns
// false, with no set held, if the arguments are invalid or allocation fails.
qboolean GLF_SetBlocks (int binding, const void *data, int stride, int count)
{
	const byte	*in = (const byte *) data;
	int			aligned = stride, bytes, offset, i;
	byte		*out;

	glf_blocks.count = 0;
	if (stride < 1 || count < 1 || stride > INT_MAX / 8)
		return false;
	if (glf_offset_align > 1)
		aligned = (stride + glf_offset_align - 1) / glf_offset_align * glf_offset_align;
	if (count > (INT_MAX / 4) / aligned)
		return false;
	bytes = aligned * (count - 1) + stride;
	if (glf_blocks.ring.size < bytes)
	{
		GLB_Free (&glf_blocks.ring);
		if (!GLB_TryCreateStream (&glf_blocks.ring, GLC_UNIFORM_BUFFER, bytes * 2 > GLF_RING_BYTES ? bytes * 2 : GLF_RING_BYTES))
			return false;
	}
	out = (byte *) GLB_StreamAlloc (&glf_blocks.ring, bytes, glf_offset_align, &offset);
	if (!out)
		return false;
	for (i = 0; i < count; i++)
		memcpy (out + (size_t) i * aligned, in + (size_t) i * stride, stride);
	GLB_StreamCommit (&glf_blocks.ring);
	glf_blocks.binding = binding;
	glf_blocks.first_offset = offset;
	glf_blocks.stride = stride;
	glf_blocks.aligned_stride = aligned;
	glf_blocks.count = count;
	return true;
}

void GLF_UseBlock (int binding, int index)
{
	if (binding != glf_blocks.binding || index < 0 || index >= glf_blocks.count)
		return;
	qglBindBufferRange (GLC_UNIFORM_BUFFER, binding, glf_blocks.ring.id,
		glf_blocks.first_offset + index * glf_blocks.aligned_stride, glf_blocks.stride);
}
