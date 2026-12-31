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
 * movecode_rt.h: what the movement module bridge (movecode.c) needs from a WebAssembly runtime; private to the movecode
 * unit. One implementation, movecode_wamr.c, which is the only engine file that includes the runtime's own headers.
 *
 * Main thread only. The runtime itself is started at the first Mcrt_Load and stays started. Nothing here prints or calls
 * Com_Error: a failure is returned with its reason in why (at most whysize bytes, always terminated).
 *
 * A call left by longjmp (the engine's error path, taken from inside a host call) leaves the instance's interpreter in the
 * middle of that call: Mcrt_Reset must make a new instance before the next Mcrt_Call.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef MOVECODE_RT_H
#define MOVECODE_RT_H

#include <stdint.h>

#define MCRT_STACK_BYTES	65536	// the interpreter's stack for one call into a module

typedef struct mcrt_s mcrt_t;

// the module's four imports (kpmovecode.h), answered by the bridge: 0, or -1 to trap the call. args are the raw bits
// of the call's arguments in order; memory and memsize are the module's memory at the time of the call
typedef struct
{
	int		(*trace) (void *ctx, const uint32_t args[14], byte *memory, uint32_t memsize);
	int		(*pointcontents) (void *ctx, const uint32_t args[3], int32_t *result);
	int		(*trace_oriented) (void *ctx, const uint32_t args[2], byte *memory, uint32_t memsize);
	int		(*trace_sphere) (void *ctx, const uint32_t args[2], byte *memory, uint32_t memsize);
} mcrt_host_t;

// parses and validates the whole module in data (length bytes; not kept), instantiates it with no heap for the module
// and an interpreter stack of MCRT_STACK_BYTES, and links its four imports to host, which is called with ctx. NULL:
// why says why
mcrt_t		*Mcrt_Load (const byte *data, int length, const mcrt_host_t *host, void *ctx, char *why, int whysize);

// frees the instance and the loaded module (NULL is allowed)
void		Mcrt_Unload (mcrt_t *rt);

// replaces the instance with a new one of the same loaded module: memory, globals and the interpreter as at Mcrt_Load.
// false: why says why, rt has no instance (every call below fails) and can only be unloaded
qboolean	Mcrt_Reset (mcrt_t *rt, char *why, int whysize);

// an exported function with no parameters and nresults i32 results (0 or 1; kpmovecode.h's exports are all of this
// kind): its handle (0 or more), or -1 when the module exports no function of that name and type. A handle stays good
// across Mcrt_Reset
int			Mcrt_Function (mcrt_t *rt, const char *name, int nresults);

// the module's memory: its base, and its size in *size. Both stay the same until Mcrt_Reset or Mcrt_Unload
byte		*Mcrt_Memory (mcrt_t *rt, uint32_t *size);

// an exported mutable i32 global, read or written. false: there is no such global
qboolean	Mcrt_GetGlobal (mcrt_t *rt, const char *name, int32_t *value);
qboolean	Mcrt_SetGlobal (mcrt_t *rt, const char *name, int32_t value);

// calls the function; its result (if it has one) goes to *result. false: the call trapped (the runtime's message in why)
qboolean	Mcrt_Call (mcrt_t *rt, int function, int32_t *result, char *why, int whysize);

#endif
