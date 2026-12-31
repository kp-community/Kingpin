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
 * gl_rlightcore.c: the checks of the scene's lights (gl_rlightcore.h). For now no light passes.
 */
#include "gl_rlightcore.h"

rl_reason_t RL_Check (const rlights_t *set)
{
	return RL_OK;
}

int RL_LightValid (const rlight_t *light, rl_reason_t *reason)
{
	if (reason)
		*reason = RL_LIGHT_KIND;
	return 0;
}
