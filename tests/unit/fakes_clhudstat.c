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
// the movement module the client predicts with, as cl_hudstat.c asks for it and the test sets it (fake_client_module)
#include "../../qcommon/qcommon.h"
#include "../../qcommon/movelevel.h"
#include "fakes_clhudstat.h"

fake_client_module_t	fake_client_module;

qboolean Movelevel_ClientRuns (qboolean predict, int pm_type)
{
	return predict && fake_client_module.runs && pm_type == fake_client_module.mode;
}

qboolean Movelevel_ClientStateWords (int *floats, int *ints)
{
	*floats = fake_client_module.floats;
	*ints = fake_client_module.ints;
	return fake_client_module.runs;
}
