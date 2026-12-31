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
// cl_light.c: the scene's lights: the map's kp_light entities, the lights the server's entities carry and the modules'
// (the frame events' light calls, kpframe.h), handed to the renderer before each RenderFrame. For now the scene has
// none.
#include "client.h"
#include "cl_lightcore.h"

void CL_LightsClear (void)
{
}

void CL_AddMapLights (void)
{
}

void CL_AddEntityLights (int number, int light, const cllightframe_t *frame)
{
}

void CL_LightsSend (void)
{
}

int KP_SceneAddLight (const rlight_t *light)
{
	return 0;
}

int KP_SceneLightCount (void)
{
	return 0;
}

rlight_t *KP_SceneLight (int index, kpscenelight_t *info)
{
	return NULL;
}

void KP_SceneLightHide (int index)
{
}

int KP_SceneLightsDrawn (void)
{
	return 0;
}
