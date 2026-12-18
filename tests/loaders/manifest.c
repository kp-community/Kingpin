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
// the lines of the loader tests' manifest, for kploader (ref.c), kphost (engine.c) and kpcmodel (cmrun.c)
#include <stdio.h>
#include <string.h>
#include "manifest.h"

const char *Manifest_Field (const char *line, const char *key)
{
	static char	value[2048];
	size_t		n = strlen (key);
	const char	*p = line;

	while ((p = strstr (p, key)) != NULL)
	{
		if ((p == line || p[-1] == ' ') && p[n] == '=')
		{
			snprintf (value, sizeof (value), "%.*s", (int)strcspn (p + n + 1, " \r\n"), p + n + 1);
			return value;
		}
		p += n;
	}
	return NULL;
}
