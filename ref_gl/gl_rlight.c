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

static const char *const rl_reason_text[] =
{
	"",
	"the set's size is below the end of keys",
	"light_size is below the end of flare_origin",
	"count or num_keys is below 0",
	"the light records or the keys pass 2^31 bytes",
	"lights or keys is NULL with a count above 0",
	"a key is below 0",
	"a kind or a flag that is not defined",
	"a number that is not finite or is out of range",
	"a spot's forward and up are not unit vectors at right angles",
	"holder is below 0",
	"the flare's size or origin is out of range",
	"the cookie is not a live image"
};
_Static_assert (sizeof (rl_reason_text) / sizeof (rl_reason_text[0]) == RL_NUM_REASONS, "a text for each reason");

// the lines printed besides the reasons, each by its bit of s_logged after the reasons'
enum { LIGHT_LOG_MEMORY = RL_NUM_REASONS, LIGHT_LOG_SCRAP, LIGHT_LOG_COUNT };
_Static_assert (LIGHT_LOG_COUNT <= 32, "one bit of s_logged for each line");

static rlight_t		*s_lights;		// the lights kept for the next RenderFrame; a refused light is not among them
static int			s_num_lights;
static int			s_lights_room;
static int			*s_keys;
static int			s_num_keys;
static int			s_keys_room;
static unsigned		s_logged;		// the lines already printed

// prints a line, the first time only: line which (a reason, or LIGHT_LOG_*), about the light at index (-1: no light)
static void Light_Print (int which, int index, const char *why)
{
	if (s_logged & (1u << which))
		return;
	s_logged |= 1u << which;
	if (index < 0)
		RLOGF (LA_RENDER, LL_DEBUG, "lights: %s\n", why);
	else
		RLOGF (LA_RENDER, LL_DEBUG, "lights: light %d: %s\n", index, why);
}

// array, or a larger copy of it, holding count entries of size bytes each; *room is how many it holds. NULL, with the
// array kept as it was, when there is no memory
static void *Light_Grow (void *array, int *room, int count, size_t size)
{
	void	*grown;

	if (count <= *room)
		return array;
	if ((size_t)count > SIZE_MAX / size)
		return NULL;
	grown = realloc (array, (size_t)count * size);
	if (grown)
		*room = count;
	return grown;
}

// 1 when light number index is kept. A point light's cookie is cleared, since nothing checks it, and so is a cookie
// packed with the small pictures, which a spot cannot use: it is drawn as a round spot. A refused light's reason is
// printed
static int Light_Accept (rlight_t *light, int index)
{
	image_t			*cookie = light->cookie;
	rl_reason_t		why;

	if (!RL_LightValid (light, &why))
	{
		Light_Print ((int)why, index, rl_reason_text[why]);
		return 0;
	}
	if (light->kind != RLIGHT_SPOT || !cookie)
	{
		light->cookie = NULL;
		return 1;
	}
	if (!GL_ImageIsLive (cookie))
	{
		Light_Print (RL_LIGHT_COOKIE, index, rl_reason_text[RL_LIGHT_COOKIE]);
		return 0;
	}
	if (cookie->scrap)
	{
		Light_Print (LIGHT_LOG_SCRAP, index, "its cookie is packed with the small pictures: drawn as a round spot");
		light->cookie = NULL;
	}
	return 1;
}

int R_SetLights (const rlights_t *lights)
{
	rl_reason_t		why;
	rlight_t		light, *grown_lights;
	int				i, *grown_keys;

	RL_FrameEnd ();
	if (!lights)
		return RLIGHTS_KEPT;
	why = RL_Check (lights);
	if (why != RL_OK)
	{
		Light_Print ((int)why, -1, rl_reason_text[why]);
		return RLIGHTS_REFUSED;
	}
	grown_lights = Light_Grow (s_lights, &s_lights_room, lights->count, sizeof (*s_lights));
	if (grown_lights)
		s_lights = grown_lights;
	grown_keys = Light_Grow (s_keys, &s_keys_room, lights->num_keys, sizeof (*s_keys));
	if (grown_keys)
		s_keys = grown_keys;
	if (!grown_lights || !grown_keys)
	{
		Light_Print (LIGHT_LOG_MEMORY, -1, "no memory");
		return RLIGHTS_REFUSED;
	}
	for (i = 0; i < lights->count; i++)
	{
		RL_LightAt (lights, i, &light);
		if (Light_Accept (&light, i))
			s_lights[s_num_lights++] = light;
	}
	if (lights->num_keys > 0)
		memcpy (s_keys, lights->keys, (size_t)lights->num_keys * sizeof (*s_keys));
	s_num_keys = lights->num_keys;
	return RLIGHTS_KEPT;
}

void RL_FrameEnd (void)
{
	s_num_lights = 0;
	s_num_keys = 0;
}

void RL_Shutdown (void)
{
	RL_FrameEnd ();
	free (s_lights);
	s_lights = NULL;
	s_lights_room = 0;
	free (s_keys);
	s_keys = NULL;
	s_keys_room = 0;
	s_logged = 0;
}
