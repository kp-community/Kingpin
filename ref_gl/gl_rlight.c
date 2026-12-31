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
 * (refexport_t.SetLights), kept until that frame ends.
 */
#include "gl_local.h"
#include "gl_rlightcore.h"

static const char *const rl_reason_text[RL_NUM_REASONS] =
{
	"",
	"the set is smaller than its members",
	"light_size is below the end of flare_origin",
	"count or num_keys is below 0",
	"the light records pass 2^31 bytes",
	"lights or keys is NULL with a count above 0",
	"a key is below 0",
	"a light has a kind or a flag that is not defined",
	"a light has a number that is not finite or is out of range",
	"a spot's forward and up are not unit vectors at right angles",
	"a light's holder is below 0",
	"a light's flare size or origin is out of range",
	"a light's cookie is not a live image"
};

static rlight_t		*s_lights;		// the frame's lights that passed
static int			s_num_lights;
static int			s_lights_room;
static int			*s_keys;
static int			s_num_keys;
static int			s_keys_room;
static unsigned		s_said;			// the reasons already printed

static void Light_Refuse (rl_reason_t why)
{
	if (s_said & (1u << why))
		return;
	s_said |= 1u << why;
	RLOGF (LA_RENDER, LL_DEBUG, "lights: %s\n", rl_reason_text[why]);
}

// room for count entries of size bytes each in *array, which has room for *room now; 0 when there is none
static int Light_Grow (void **array, int *room, int count, size_t size)
{
	void	*grown;

	if (count <= *room)
		return 1;
	grown = realloc (*array, (size_t)count * size);
	if (!grown)
		return 0;
	*array = grown;
	*room = count;
	return 1;
}

// the host's record at index, which are light_size bytes apart; members past the host's size are 0
static void Light_Fetch (const rlights_t *set, int index, rlight_t *light)
{
	size_t	have = (size_t)set->light_size < sizeof (*light) ? (size_t)set->light_size : sizeof (*light);

	memset (light, 0, sizeof (*light));
	memcpy (light, (const byte *)set->lights + (size_t)index * (size_t)set->light_size, have);
}

// whether the light is kept, saying why when it is not
static int Light_Accept (rlight_t *light)
{
	rl_reason_t		why;

	if (!RL_LightValid (light, &why))
	{
		Light_Refuse (why);
		return 0;
	}
	if (light->kind != RLIGHT_SPOT)
		light->cookie = NULL;
	else if (light->cookie && !GL_ImageIsLive (light->cookie))
	{
		Light_Refuse (RL_LIGHT_COOKIE);
		return 0;
	}
	return 1;
}

int R_SetLights (const rlights_t *lights)
{
	rl_reason_t		why;
	rlight_t		light;
	int				i;

	RL_FrameEnd ();
	if (!lights)
		return 1;
	why = RL_Check (lights);
	if (why != RL_OK)
	{
		Light_Refuse (why);
		return 0;
	}
	if (!Light_Grow ((void **)&s_lights, &s_lights_room, lights->count, sizeof (*s_lights))
		|| !Light_Grow ((void **)&s_keys, &s_keys_room, lights->num_keys, sizeof (*s_keys)))
	{
		RLOGF (LA_RENDER, LL_DEBUG, "lights: no memory\n");
		return 0;
	}
	for (i = 0; i < lights->count; i++)
	{
		Light_Fetch (lights, i, &light);
		if (Light_Accept (&light))
			s_lights[s_num_lights++] = light;
	}
	if (lights->num_keys > 0)
		memcpy (s_keys, lights->keys, (size_t)lights->num_keys * sizeof (*s_keys));
	s_num_keys = lights->num_keys;
	return 1;
}

void RL_FrameEnd (void)
{
	s_num_lights = 0;
	s_num_keys = 0;
}
