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
// cl_juniorcore.c: the level's junior lights (cl_juniorcore.h)
#include "client.h"
#include "cl_juniorcore.h"

void CL_JuniorsClear (kp_junior_t *pool, int *count)
{
	memset (pool, 0, MAX_JUNIOR_STRINGS * sizeof(*pool));
	*count = 0;
}

qboolean CL_JuniorStore (kp_junior_t *pool, int *count, int entry, const char *s, qboolean by_index)
{
	kp_junior_t	*light;
	int			k, intensity, style;

	if (by_index)
		k = entry;
	else if (*count < MAX_JUNIOR_STRINGS)
		k = *count;
	else
		return false;

	light = &pool[k];
	memset (light, 0, sizeof(*light));		// a short or empty string leaves the missing values 0
	intensity = style = 0;
	sscanf (s, "%f %f %f %f %f %f %i %i", &light->org[0], &light->org[1], &light->org[2], &light->color[0],
		&light->color[1], &light->color[2], &intensity, &style);
	light->intensity = (float)intensity;
	light->style = (byte)style;
	if (*count < k + 1)
		*count = k + 1;
	return true;
}

void CL_JuniorLighting (model_lighting_t *out, unsigned lightbits, const kp_junior_t *pool, int count)
{
	const kp_junior_t	*light;
	int					i, idx;

	out->num_dir_lights = 0;
	for (i = 0; i < MAX_MODEL_DIR_LIGHTS; i++)
	{
		idx = (int)((lightbits >> (i * 10)) & 0x3ff) - 1;
		if (idx < 0 || idx >= count)
			return;

		light = &pool[idx];
		out->light_indexes[i] = idx;
		VectorCopy (light->org, out->light_orgs[i]);
		VectorCopy (light->color, out->light_colors[i]);
		out->light_intensities[i] = light->intensity;
		out->light_styles[i] = light->style;
		out->num_dir_lights++;
	}
}
