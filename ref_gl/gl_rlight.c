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
 * gl_rlight.c: the scene's lights in the renderer: the set the host gives before a RenderFrame
 * (refexport_t.SetLights), kept until that frame ends. For now every set is refused and nothing is kept.
 */
#include "gl_local.h"

int R_SetLights (const rlights_t *lights)
{
	return 0;
}

void RL_FrameEnd (void)
{
}
