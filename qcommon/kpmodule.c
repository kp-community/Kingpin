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
#include <stddef.h>
#include "qcommon.h"
#include "kpmodule.h"
#ifndef KP_NO_DOWNSTREAM_MODULES
#include "kp_modules.h"
#else				// a test host built without the modules' files (cmake/downstream.cmake, kp_downstream_test_host)
#define KP_ENGINE_MODULE_LIST
#define KP_ENGINE_MODULE_DEFAULTS
#endif

typedef void	(*kpcall_t) (void);

static const kpmodule_t	*const modules[] = { KP_ENGINE_MODULE_LIST NULL };
static const char		*const defaults[] = { KP_ENGINE_MODULE_DEFAULTS NULL };	// the modules' defaults files
static int				started;		// modules[0 .. started-1] have had their start-up call

// the call at offset in module m: NULL when the module was built without that member, or left it out
static kpcall_t KP_ModuleCall (const kpmodule_t *m, size_t offset)
{
	kpcall_t	call = NULL;

	if (m->size > 0 && (size_t)m->size >= offset + sizeof (call))
		memcpy (&call, (const char *)m + offset, sizeof (call));
	return call;
}

// the call at offset in every started module, in list order
static void KP_ModulesNotify (size_t offset)
{
	int			i;
	kpcall_t	call;

	for (i = 0 ; i < started && modules[i] ; i++)	// started never passes the list's end
		if ((call = KP_ModuleCall (modules[i], offset)) != NULL)
			call ();
}

void KP_ModulesStartup (void)
{
	kpcall_t	call;

	while (modules[started])
	{
		started++;		// first: a game-folder change the start-up makes reaches this module too
		if ((call = KP_ModuleCall (modules[started - 1], offsetof (kpmodule_t, Startup))) != NULL)
			call ();
	}
}

// in reverse order; the count is cleared first, so a second call (or one from inside a module's shutdown) does nothing
void KP_ModulesShutdown (void)
{
	int			i = started;
	kpcall_t	call;

	started = 0;
	while (i-- > 0)
		if ((call = KP_ModuleCall (modules[i], offsetof (kpmodule_t, Shutdown))) != NULL)
			call ();
}

// queues the modules' defaults files, in list order (Qcommon_Init: after default.cfg, before config.cfg)
void KP_ModulesDefaults (void)
{
	int		i;

	for (i = 0 ; defaults[i] ; i++)
		Cbuf_AddText (va ("exec %s\n", defaults[i]));
}

void KP_ModulesRendererLoaded (void)
{
	KP_ModulesNotify (offsetof (kpmodule_t, RendererLoaded));
}

void KP_ModulesGameFolderChanged (void)
{
	KP_ModulesNotify (offsetof (kpmodule_t, GameFolderChanged));
}

void KP_ModulesMapRegistering (void)
{
	KP_ModulesNotify (offsetof (kpmodule_t, MapRegistering));
}
