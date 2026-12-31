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
// cl_lightcore.c: a light placed in the world as the scene draws it, and a map's kp_light entities read into lights
// (cl_lightcore.h). For now no light is placed and a map has none.
#include "cl_lightcore.h"

int CL_LightResolve (const kplight_t *light, const cllightframe_t *frame, const float *style, rlight_t *out,
	vec3_t anchor)
{
	return 0;
}

int CL_LightResolveWorld (const kplight_t *light, const float *style, rlight_t *out)
{
	return 0;
}

int CL_MapLightsParse (const char *entities, kplight_t *out, int max, void (*refused) (int block, const char *key))
{
	return 0;
}
