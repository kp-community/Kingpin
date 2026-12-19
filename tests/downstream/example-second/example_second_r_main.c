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
 * example_second_r_main.c: the renderer part of the example's second module: a "downstream:" line for each call.
 */
#include "ref_gl/gl_local.h"
#include "qcommon/kpmodule.h"

static void EXAMPLE_SecondRefStartup (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example_second r_startup\n");
}

static void EXAMPLE_SecondRefShutdown (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example_second r_shutdown\n");
}

const refmodule_t	EXAMPLE_SecondRefModule = {
	REFMODULE_INIT,
	.Startup = EXAMPLE_SecondRefStartup,
	.Shutdown = EXAMPLE_SecondRefShutdown,
};
