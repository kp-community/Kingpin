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
// the test host's asset sources (assets.c): a registration of the host's own, whose AssetSourcesAssembling does what the
// cvar host_assets says (tests/README.md, "The asset source tests")
#ifndef ASSETS_H
#define ASSETS_H

#include <stddef.h>

// the spec the registration follows in place of the variable host_assets (for a run that starts the engine with it)
void	Assets_SetSpec (const char *spec);

// registers the host's AssetSourcesAssembling once (a second call does nothing); before Qcommon_Init for a run whose first
// assemblies are to see it
void	Assets_Register (void);

// the commands host_assets SPEC (the registration follows that spec from the next assembly), host_reassemble (the call, and
// what it returned) and host_look NAME... (name=length:sha8 of FS_LoadFile), for a scene's cl lines
void	Assets_AddCommands (void);

// the host's registration, the spec as host_assets and the assembly of the list. dir is the folder the spec's paths are below
void	Assets_Setup (const char *spec, const char *dir);

// the registration and the spec gone, the counters kept for Assets_Stats until the next Assets_Setup
void	Assets_Teardown (void);

// " asm=N has=N load=N release=N thread=N reentry=N failed=N" written to out: the assemblies, the calls of the source (thread:
// those not made by the main thread), what the lookups of a source or an assembly made (reentry: the last), the operations of the
// spec that were refused
void	Assets_Stats (char *out, size_t size);

// the game folder (the gamedir variable) the last assembly saw
const char	*Assets_LastGame (void);

// the calling thread is not the main thread: the source's calls it makes are counted as the thread's
void	Assets_ThisIsAThread (void);

// the calls the source got from a thread other than the main thread
int		Assets_ThreadCalls (void);

#endif
