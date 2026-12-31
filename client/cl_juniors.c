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
// cl_juniors.c: the level's junior lights (cl_juniors.h)
#include "client.h"
#include "cl_juniors.h"

void CL_JuniorsClear (kp_junior_t *pool, int *count)
{
	memset (pool, 0, MAX_JUNIOR_STRINGS * sizeof(*pool));
	*count = 0;
}

qboolean CL_JuniorStore (kp_junior_t *pool, int *count, int slot, const char *s)
{
	kp_junior_t	*light;
	int			intensity, style;

	if (slot < 0 || slot >= MAX_JUNIOR_STRINGS)
		return false;

	light = &pool[slot];
	memset (light, 0, sizeof(*light));		// a short or empty string leaves the missing values 0
	intensity = style = 0;
	sscanf (s, "%f %f %f %f %f %f %i %i", &light->org[0], &light->org[1], &light->org[2], &light->color[0],
		&light->color[1], &light->color[2], &intensity, &style);
	light->intensity = (float)intensity;
	light->style = (byte)style;
	if (*count < slot + 1)
		*count = slot + 1;
	return true;
}

void CL_JuniorLighting (model_lighting_t *out, unsigned lightbits, const kp_junior_t *pool, int count)
{
	const kp_junior_t	*light;
	int					i, slot;

	out->num_dir_lights = 0;
	for (i = 0; i < MAX_MODEL_DIR_LIGHTS; i++)
	{
		slot = (int)((lightbits >> (i * 10)) & 0x3ff) - 1;
		if (slot < 0 || slot >= count)
			return;

		light = &pool[slot];
		out->light_indexes[i] = slot;
		VectorCopy (light->org, out->light_orgs[i]);
		VectorCopy (light->color, out->light_colors[i]);
		out->light_intensities[i] = light->intensity;
		out->light_styles[i] = light->style;
		out->num_dir_lights++;
	}
}
