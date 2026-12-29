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
 * gl_ublock.c: the frame uniform block KpFrame of the shared GL layer (gl_core.h).
 *
 * The values are kept here and GL's fog and viewport are set from them. The block has no buffer yet: nothing reads it.
 */
#include "gl_local.h"
#include "gl_core.h"

static glu_frame_t	glu_frame;

void GLU_Init (void)
{
}

void GLU_Shutdown (void)
{
}

// GL_EXP fog of the given colour and density, or none
void GLU_SetFog (qboolean on, const float *rgb, float density)
{
	glu_frame.fog_on = on ? 1.0f : 0.0f;
	if (!on)
	{
		qglDisable (GL_FOG);
		return;
	}
	VectorCopy (rgb, glu_frame.fog_color);
	glu_frame.fog_color[3] = 1;
	glu_frame.fog_density = density;

	qglEnable (GL_FOG);
	qglFogi (GL_FOG_MODE, GL_EXP);
	qglFogfv (GL_FOG_COLOR, glu_frame.fog_color);
	qglFogf (GL_FOG_DENSITY, density);
	qglHint (GL_FOG_HINT, GL_DONT_CARE);
	qglFogf (GL_FOG_START, 1);
	qglFogf (GL_FOG_END, 5);
}

void GLU_SetTime (float seconds)
{
	glu_frame.time = seconds;
}

void GLU_SetViewport (int x, int y, int width, int height)
{
	glu_frame.viewport[0] = (float)x;
	glu_frame.viewport[1] = (float)y;
	glu_frame.viewport[2] = (float)width;
	glu_frame.viewport[3] = (float)height;
	qglViewport (x, y, width, height);
}

void GLU_Commit (void)
{
}

const glu_frame_t *GLU_Frame (void)
{
	return &glu_frame;
}
