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
 * viewport that every GLSL 3.30 program reads, in one buffer bound to GLF_FRAME_BINDING.
 *
 * The setters keep the values and GL's own fog and viewport equal to them, for the fixed-function code. GLF_Commit builds
 * the matrices from the projection and view stacks and uploads the block when anything in it changed.
 */
#include "gl_local.h"
#include "gl_core.h"

// the C struct is the std140 block byte for byte
_Static_assert (sizeof (glframe_t) == 240, "KpFrame is 240 bytes");
_Static_assert (offsetof (glframe_t, projection) == 0 && offsetof (glframe_t, view) == 64
	&& offsetof (glframe_t, view_projection) == 128 && offsetof (glframe_t, fog_color) == 192
	&& offsetof (glframe_t, fog_density) == 208 && offsetof (glframe_t, fog_on) == 212
	&& offsetof (glframe_t, time) == 216 && offsetof (glframe_t, pad0) == 220
	&& offsetof (glframe_t, viewport) == 224, "KpFrame members at their std140 offsets");

static glframe_t	glf_frame;
static unsigned		glf_buffer;
static qboolean		glf_dirty;		// a value changed since the last upload

void GLF_Init (void)
{
	qglGenBuffers (1, &glf_buffer);
	qglBindBufferBase (GLC_UNIFORM_BUFFER, GLF_FRAME_BINDING, glf_buffer);
	qglBufferData (GLC_UNIFORM_BUFFER, sizeof (glf_frame), NULL, GLC_DYNAMIC_DRAW);
	glf_dirty = true;
}

void GLF_Shutdown (void)
{
	if (glf_buffer)
	{
		qglBindBufferBase (GLC_UNIFORM_BUFFER, GLF_FRAME_BINDING, 0);
		qglDeleteBuffers (1, &glf_buffer);
	}
	glf_buffer = 0;
}

// GL_EXP fog of the given colour and density, or none
void GLF_SetFog (qboolean on, const float *rgb, float density)
{
	GLQ_Flush ();
	glf_dirty = true;
	glf_frame.fog_on = on ? 1.0f : 0.0f;
	if (!on)
	{
		qglDisable (GL_FOG);
		return;
	}
	VectorCopy (rgb, glf_frame.fog_color);
	glf_frame.fog_color[3] = 1;
	glf_frame.fog_density = density;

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

// takes the projection and view stacks' tops into the block, which is then due for upload when they changed
static void Frame_TakeMatrices (void)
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

// Uploads the block if anything in it changed since the last upload; GLF_FRAME_BINDING keeps the buffer GLF_Init gave it.
void GLF_Commit (void)
{
	if (!glf_buffer)
		return;
	Frame_TakeMatrices ();
	if (!glf_dirty)
		return;
	qglBindBuffer (GLC_UNIFORM_BUFFER, glf_buffer);
	qglBufferData (GLC_UNIFORM_BUFFER, sizeof (glf_frame), &glf_frame, GLC_DYNAMIC_DRAW);
	glf_dirty = false;
}

const glframe_t *GLF_Frame (void)
{
	Frame_TakeMatrices ();
	return &glf_frame;
}

unsigned GLF_Buffer (void)
{
	return glf_buffer;
}
