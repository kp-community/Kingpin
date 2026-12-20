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

static const kpmodule_t	*const modules[] = { KP_ENGINE_MODULE_LIST NULL };
static const char		*const defaults[] = { KP_ENGINE_MODULE_DEFAULTS NULL };	// the modules' defaults files
static int				started;		// modules[0 .. started-1] have had their start-up call
static int				calling = -1;	// the module whose call is running, -1 outside the modules' calls
static void				(*detach[8]) (int module);	// the extension points' removals (KP_ModulesAddDetach)
static int				numdetach;

// true when module m was built with the member and gave it
#define KP_HAS(m, member)	((m)->size > 0 && (size_t)(m)->size >= offsetof (kpmodule_t, member) + sizeof ((m)->member) \
								&& (m)->member)

// module i's member, with i as the calling module (KP_ModuleCalling) for its duration; calls can nest
#define KP_CALL(i, member) \
	do { \
		int	c_ = calling; \
		calling = (i); \
		modules[i]->member (); \
		calling = c_; \
	} while (0)

// the member in every started module, in list order (started never passes the list's end)
#define KP_NOTIFY(member) \
	do { \
		int	i_; \
		for (i_ = 0 ; i_ < started && modules[i_] ; i_++) \
			if (KP_HAS (modules[i_], member)) \
				KP_CALL (i_, member); \
	} while (0)

// the module whose call is running, -1 outside the modules' calls: an extension point records it with a registration
int KP_ModuleCalling (void)
{
	return calling;
}

// an extension point's removal of what a module still has registered, run after that module's Shutdown call
// (KP-RFC 0001 section 7.2, Detach); a point adds its removal once, with its first registration (modules register in
// their Startup, before the client and the server have started)
void KP_ModulesAddDetach (void (*remove) (int module))
{
	if (numdetach == (int)(sizeof (detach) / sizeof (detach[0])))
		Com_Error (ERR_FATAL, "KP_ModulesAddDetach: too many extension points");
	detach[numdetach++] = remove;
}

void KP_ModulesStartup (void)
{
	while (modules[started])
	{
		int		i = started++;	// first: a game-folder change the start-up makes reaches it too

		if (KP_HAS (modules[i], Startup))
			KP_CALL (i, Startup);
	}
}

// in reverse order, each module's registrations removed after its call; the count is cleared first, so a second call
// (or one from inside a module's shutdown) does nothing
void KP_ModulesShutdown (void)
{
	int		i = started, d;

	started = 0;
	while (i-- > 0)
	{
		if (KP_HAS (modules[i], Shutdown))
			KP_CALL (i, Shutdown);
		for (d = 0 ; d < numdetach ; d++)
			detach[d] (i);
	}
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
	KP_NOTIFY (RendererLoaded);
}

void KP_ModulesGameFolderChanged (void)
{
	KP_NOTIFY (GameFolderChanged);
}

void KP_ModulesMapRegistering (void)
{
	KP_NOTIFY (MapRegistering);
}

void KP_ModulesAssetSourcesChanged (void)
{
	KP_NOTIFY (AssetSourcesChanged);
}
