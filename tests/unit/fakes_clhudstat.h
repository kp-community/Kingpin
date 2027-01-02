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
// the fakes of the client's stat bindings test (fakes_clhudstat.c)
#ifndef FAKES_CLHUDSTAT_H
#define FAKES_CLHUDSTAT_H

// the module the client predicts with: whether it runs one, the one movement type it runs, and its record's float and
// integer words
typedef struct
{
	qboolean	runs;
	int			mode;
	int			floats, ints;
} fake_client_module_t;

extern fake_client_module_t	fake_client_module;

#endif
