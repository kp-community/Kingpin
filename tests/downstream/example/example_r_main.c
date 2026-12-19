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
 * example_r_main.c: the renderer part of the example module. Each call prints a "downstream:" line through the
 * renderer's import table, which the tests read for the order of the calls.
 */
#include "ref_gl/gl_local.h"
#include "qcommon/kpmodule.h"

static void EXAMPLE_RefStartup (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_startup\n");
}

static void EXAMPLE_RefShutdown (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_shutdown\n");
}

static void EXAMPLE_RefAssetSourcesChanged (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_assetsources\n");
}

static void EXAMPLE_RefMapRegistering (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_mapregistering\n");
}

const refmodule_t	EXAMPLE_RefModule = {
	REFMODULE_INIT,
	.Startup = EXAMPLE_RefStartup,
	.Shutdown = EXAMPLE_RefShutdown,
	.AssetSourcesChanged = EXAMPLE_RefAssetSourcesChanged,
	.MapRegistering = EXAMPLE_RefMapRegistering,
};
