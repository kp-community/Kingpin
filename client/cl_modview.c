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
// cl_modview.c -- the scene's side of a movement module's presentation (cl_modview.h)
#include "client.h"
#include "cl_present.h"
#include "cl_modview.h"

// the camera, the field of view and the smoke are not drawn yet: each leaves the view as it is

/*
===============
CL_ModuleChase
===============
*/
void CL_ModuleChase (const clpresent_t *p, const player_state_t *ps)
{
}

/*
===============
CL_ModuleFov
===============
*/
float CL_ModuleFov (const clpresent_t *p, float fov)
{
	return fov;
}

/*
===============
CL_ModuleEffects
===============
*/
void CL_ModuleEffects (void)
{
}
