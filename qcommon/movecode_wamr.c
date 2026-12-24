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
// movecode_wamr.c: the WebAssembly runtime seam (movecode_rt.h) on WAMR, the only engine file that includes its headers
#include "qcommon.h"
#include "movecode_rt.h"
#include "wasm_export.h"

mcrt_t *Mcrt_Load (const byte *data, int length, const mcrt_host_t *host, void *ctx, char *why, int whysize)
{
	snprintf (why, whysize, "the WebAssembly runtime is not built");
	return NULL;
}

void Mcrt_Unload (mcrt_t *rt)
{
}

qboolean Mcrt_Reset (mcrt_t *rt, char *why, int whysize)
{
	snprintf (why, whysize, "the WebAssembly runtime is not built");
	return false;
}

int Mcrt_Function (mcrt_t *rt, const char *name, int nresults)
{
	return -1;
}

byte *Mcrt_Memory (mcrt_t *rt, uint32_t *size)
{
	*size = 0;
	return NULL;
}

qboolean Mcrt_GetGlobal (mcrt_t *rt, const char *name, int32_t *value)
{
	return false;
}

qboolean Mcrt_SetGlobal (mcrt_t *rt, const char *name, int32_t value)
{
	return false;
}

qboolean Mcrt_Call (mcrt_t *rt, int function, int32_t *result, char *why, int whysize)
{
	snprintf (why, whysize, "the WebAssembly runtime is not built");
	return false;
}
