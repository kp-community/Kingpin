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
 * gl_module.c: calls the renderer parts of the downstream modules (qcommon/kpmodule.h) through the list the build
 * generates (ref_modules.h, REF_MODULE_LIST; empty unless the build input names outside folders).
 */
#include "gl_local.h"
#include "../qcommon/kpmodule.h"
#include "ref_modules.h"

static const refmodule_t	*const modules[] = { REF_MODULE_LIST NULL };
static int					started;		// modules[0 .. started-1] have had their start-up call

// at the end of a successful R_Init
void R_ModulesStartup (void)
{
	while (modules[started])
	{
		started++;		// first: a module whose start-up ends in an error still gets its shutdown call
		if (modules[started - 1]->Startup)
			modules[started - 1]->Startup ();
	}
}

// first in R_Shutdown, in reverse order; nothing after a failed R_Init
void R_ModulesShutdown (void)
{
	int		i = started;

	started = 0;
	while (i-- > 0)
		if (modules[i]->Shutdown)
			modules[i]->Shutdown ();
}
