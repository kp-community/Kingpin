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
// kplight.c: a light's rule, its wire text and the text a game library or a map writes it in (kplight.h, whose
// comments are their contracts). For now every light is refused and no text is read.
#include "kplight.h"

qboolean KL_Valid (const kplight_t *light, qboolean world, const char **bad)
{
	if (bad)
		*bad = NULL;
	return false;
}

int KL_Text (const kplight_t *lights, int count, char *text, size_t size)
{
	return 0;
}

int KL_ParseText (const char *text, size_t n, kplight_t *lights, int max)
{
	return 0;
}

int KL_FromPairs (const char *const (*pairs)[2], int count, qboolean world, kplight_t *light, const char **bad)
{
	if (bad)
		*bad = NULL;
	return 0;
}

int KL_ParseBlocks (const char *text, int (*each) (const char *const (*pairs)[2], int count, void *user), void *user)
{
	return -1;
}
