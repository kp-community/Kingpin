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

static const refmodule_t	*const modules[] = { REF_MODULE_LIST NULL };
static int					started;		// modules[0 .. started-1] have had their start-up call

// true when module m was built with the member and gave it
#define R_HAS(m, member)	((m)->size > 0 && (size_t)(m)->size >= offsetof (refmodule_t, member) + sizeof ((m)->member) \
								&& (m)->member)

// the member in every started module, in list order (started never passes the list's end)
#define R_NOTIFY(member) \
	do { \
		int	i_; \
		for (i_ = 0 ; i_ < started && modules[i_] ; i_++) \
			if (R_HAS (modules[i_], member)) \
				modules[i_]->member (); \
	} while (0)

// at the end of a successful R_Init
void R_ModulesStartup (void)
{
	while (modules[started])
	{
		const refmodule_t	*m = modules[started++];

		if (R_HAS (m, Startup))
			m->Startup ();
	}
}

// first in R_Shutdown, in reverse order; nothing after a failed R_Init
void R_ModulesShutdown (void)
{
	int		i = started;

	started = 0;
	while (i-- > 0)
		if (R_HAS (modules[i], Shutdown))
			modules[i]->Shutdown ();
}

// at the end of GL_FreeImages: the asset sources have changed
void R_ModulesAssetSourcesChanged (void)
{
	R_NOTIFY (AssetSourcesChanged);
}

// first in R_EndRegistration, before anything unregistered is freed
void R_ModulesMapRegistering (void)
{
	R_NOTIFY (MapRegistering);
}
