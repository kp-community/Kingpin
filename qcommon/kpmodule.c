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
 * kpmodule.c: calls the engine parts of the downstream modules (kpmodule.h) through the list the build generates
 * (kp_modules.h, KP_ENGINE_MODULE_LIST; empty unless the build input names outside folders).
 */
#include "qcommon.h"
#include "kpmodule.h"
#include "kp_modules.h"

static const kpmodule_t	*const modules[] = { KP_ENGINE_MODULE_LIST NULL };
static int				started;		// modules[0 .. started-1] have had their start-up call

void KP_ModulesStartup (void)
{
	while (modules[started])
	{
		started++;		// first: a module whose start-up ends in an error still gets its shutdown call
		if (modules[started - 1]->Startup)
			modules[started - 1]->Startup ();
	}
}

// in reverse order; the count is cleared first, so a second call (or one from inside a module's shutdown) does nothing
void KP_ModulesShutdown (void)
{
	int		i = started;

	started = 0;
	while (i-- > 0)
		if (modules[i]->Shutdown)
			modules[i]->Shutdown ();
}

void KP_ModulesRendererLoaded (void)
{
	int		i;

	for (i = 0 ; i < started && modules[i] ; i++)	// started never passes the list's end
		if (modules[i]->RendererRestart)
			modules[i]->RendererRestart ();
}

void KP_ModulesGameFolderChange (void)
{
	int		i;

	for (i = 0 ; i < started && modules[i] ; i++)
		if (modules[i]->GameFolderChange)
			modules[i]->GameFolderChange ();
}
