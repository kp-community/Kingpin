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
#include <stddef.h>
#include "gl_local.h"
#include "../qcommon/kpmodule.h"
#ifndef KP_NO_DOWNSTREAM_MODULES
#include "ref_modules.h"
#else				// a test host built without the modules' files (cmake/downstream.cmake, kp_downstream_test_host)
#define REF_MODULE_LIST
#endif

typedef void	(*refcall_t) (void);

static const refmodule_t	*const modules[] = { REF_MODULE_LIST NULL };
static int					started;		// modules[0 .. started-1] have had their start-up call

// the call at offset in module m: NULL when the module was built without that member, or left it out
static refcall_t R_ModuleCall (const refmodule_t *m, size_t offset)
{
	refcall_t	call = NULL;

	if (m->size > 0 && (size_t)m->size >= offset + sizeof (call))
		memcpy (&call, (const char *)m + offset, sizeof (call));
	return call;
}

// the call at offset in every started module, in list order
static void R_ModulesNotify (size_t offset)
{
	int			i;
	refcall_t	call;

	for (i = 0 ; i < started && modules[i] ; i++)	// started never passes the list's end
		if ((call = R_ModuleCall (modules[i], offset)) != NULL)
			call ();
}

// at the end of a successful R_Init
void R_ModulesStartup (void)
{
	refcall_t	call;

	while (modules[started])
	{
		started++;
		if ((call = R_ModuleCall (modules[started - 1], offsetof (refmodule_t, Startup))) != NULL)
			call ();
	}
}

// first in R_Shutdown, in reverse order; nothing after a failed R_Init
void R_ModulesShutdown (void)
{
	int			i = started;
	refcall_t	call;

	started = 0;
	while (i-- > 0)
		if ((call = R_ModuleCall (modules[i], offsetof (refmodule_t, Shutdown))) != NULL)
			call ();
}

// at the end of GL_FreeImages: the asset sources have changed
void R_ModulesAssetSourcesChanged (void)
{
	R_ModulesNotify (offsetof (refmodule_t, AssetSourcesChanged));
}

// first in R_EndRegistration, before anything unregistered is freed
void R_ModulesMapRegistering (void)
{
	R_ModulesNotify (offsetof (refmodule_t, MapRegistering));
}
