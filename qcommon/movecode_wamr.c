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
// movecode_wamr.c: the WebAssembly runtime seam (movecode_rt.h) on WAMR's fast interpreter, the only engine file that
// includes its headers
//
// The runtime is started at the first load (the system allocator, its log off, the three host calls registered for
// every module) and stays started. A function handle is an index into the module's table of looked-up exports, which is
// looked up again in each new instance, so handles stay good across Mcrt_Reset.
#include "qcommon.h"
#include "kpmovecode.h"
#include "movecode_rt.h"
#include "wasm_export.h"

#define MCRT_MAX_FUNCTIONS	4		// the exports one module's caller can look up
#define MCRT_NAME_BYTES		32		// an export's name, at most, with its terminating 0
#define MCRT_ERROR_BYTES	128		// the runtime's message on a failed load or instantiation

typedef struct
{
	char					name[MCRT_NAME_BYTES];
	int						nresults;
	wasm_function_inst_t	function;	// of the current instance
} mcrtfunction_t;

struct mcrt_s
{
	byte				*data;			// the module's bytes, a copy: the runtime may change them and keeps them until unload
	wasm_module_t		module;
	wasm_module_inst_t	instance;
	wasm_exec_env_t		env;
	mcrt_host_t			host;
	void				*ctx;
	mcrtfunction_t		functions[MCRT_MAX_FUNCTIONS];
	int					numfunctions;
};

static qboolean	mcrt_started;

/*
=================
Mcrt_Why

Text from the runtime, which can quote names from the module, into why: each byte outside printable ASCII as '?'
=================
*/
static void Mcrt_Why (char *why, int whysize, const char *prefix, const char *text)
{
	char	*p;

	snprintf (why, whysize, "%s%s", prefix, text);
	for (p = why ; *p ; p++)
		if ((byte)*p < 0x20 || (byte)*p >= 0x7F)
			*p = '?';
}

/*
==============================================================================

THE HOST CALLS

Raw natives: each argument in its own 64-bit slot, its bits at the slot's start; a result goes back in the first slot.

==============================================================================
*/

static void Mcrt_Args (const uint64_t *slots, uint32_t *args, int count)
{
	int		i;

	for (i = 0 ; i < count ; i++)
		memcpy (&args[i], &slots[i], sizeof(args[i]));
}

// the seam's record of the instance making a host call; NULL (and the call traps) while the instance is still being made
static mcrt_t *Mcrt_Caller (wasm_module_inst_t instance)
{
	mcrt_t	*rt = wasm_runtime_get_custom_data (instance);

	if (!rt)
		wasm_runtime_set_exception (instance, "host call outside a call");
	return rt;
}

static void Mcrt_NativeTrace (wasm_exec_env_t env, uint64_t *slots)
{
	wasm_module_inst_t	instance = wasm_runtime_get_module_inst (env);
	mcrt_t				*rt = Mcrt_Caller (instance);
	uint32_t			args[14], size;
	byte				*memory;

	if (!rt)
		return;
	memory = Mcrt_Memory (rt, &size);
	Mcrt_Args (slots, args, 14);
	if (!memory || rt->host.trace (rt->ctx, args, memory, size))
		wasm_runtime_set_exception (instance, "host call " KPM_IMPORT_TRACE " refused");
}

// a host call on a record in the module's memory, (offset, length): kp_trace_sphere's when sphere, else
// kp_trace_oriented's
static void Mcrt_NativeRecord (wasm_exec_env_t env, const uint64_t *slots, qboolean sphere)
{
	wasm_module_inst_t	instance = wasm_runtime_get_module_inst (env);
	mcrt_t				*rt = Mcrt_Caller (instance);
	uint32_t			args[2], size;
	byte				*memory;
	int					(*call) (void *, const uint32_t *, byte *, uint32_t);

	if (!rt)
		return;
	call = sphere ? rt->host.trace_sphere : rt->host.trace_oriented;
	memory = Mcrt_Memory (rt, &size);
	Mcrt_Args (slots, args, 2);
	if (!memory || call (rt->ctx, args, memory, size))
		wasm_runtime_set_exception (instance, sphere ? "host call " KPM_IMPORT_TRACE_SPHERE " refused" :
			"host call " KPM_IMPORT_TRACE_ORIENTED " refused");
}

static void Mcrt_NativeTraceOriented (wasm_exec_env_t env, uint64_t *slots)
{
	Mcrt_NativeRecord (env, slots, false);
}

static void Mcrt_NativeTraceSphere (wasm_exec_env_t env, uint64_t *slots)
{
	Mcrt_NativeRecord (env, slots, true);
}

static void Mcrt_NativePointContents (wasm_exec_env_t env, uint64_t *slots)
{
	wasm_module_inst_t	instance = wasm_runtime_get_module_inst (env);
	mcrt_t				*rt = Mcrt_Caller (instance);
	uint32_t			args[3];
	int32_t				result = 0;

	if (!rt)
		return;
	Mcrt_Args (slots, args, 3);
	if (rt->host.pointcontents (rt->ctx, args, &result))
	{
		wasm_runtime_set_exception (instance, "host call " KPM_IMPORT_POINTCONTENTS " refused");
		return;
	}
	memset (&slots[0], 0, sizeof(slots[0]));
	memcpy (&slots[0], &result, sizeof(result));
}

static NativeSymbol	mcrt_natives[] = {
	{ KPM_IMPORT_TRACE, (void *)Mcrt_NativeTrace, "(ffffffffffffii)", NULL },
	{ KPM_IMPORT_POINTCONTENTS, (void *)Mcrt_NativePointContents, "(fff)i", NULL },
	{ KPM_IMPORT_TRACE_ORIENTED, (void *)Mcrt_NativeTraceOriented, "(ii)", NULL },
	{ KPM_IMPORT_TRACE_SPHERE, (void *)Mcrt_NativeTraceSphere, "(ii)", NULL },
};

/*
==============================================================================

INSTANCES

==============================================================================
*/

static qboolean Mcrt_Start (char *why, int whysize)
{
	RuntimeInitArgs	init;

	if (mcrt_started)
		return true;
	wasm_runtime_set_log_level (WASM_LOG_LEVEL_FATAL);	// the runtime prints nothing: its failures come back as text
	memset (&init, 0, sizeof(init));
	init.mem_alloc_type = Alloc_With_System_Allocator;
	if (!wasm_runtime_full_init (&init))
	{
		snprintf (why, whysize, "the WebAssembly runtime did not start");
		return false;
	}
	if (!wasm_runtime_register_natives_raw (KPM_IMPORT_MODULE, mcrt_natives,
		(uint32_t)(sizeof(mcrt_natives) / sizeof(mcrt_natives[0]))))
	{
		wasm_runtime_destroy ();
		snprintf (why, whysize, "the WebAssembly runtime did not take the host calls");
		return false;
	}
	mcrt_started = true;
	return true;
}

// an exported function with no parameters and nresults i32 results (0 or 1), or NULL
static wasm_function_inst_t Mcrt_Lookup (wasm_module_inst_t instance, const char *name, int nresults)
{
	wasm_function_inst_t	function = wasm_runtime_lookup_function (instance, name);
	wasm_valkind_t			type;

	if (!function || wasm_func_get_param_count (function, instance) != 0
		|| wasm_func_get_result_count (function, instance) != (uint32_t)nresults)
		return NULL;
	if (nresults)
	{
		wasm_func_get_result_types (function, instance, &type);
		if (type != WASM_I32)
			return NULL;
	}
	return function;
}

static void Mcrt_FreeInstance (mcrt_t *rt)
{
	if (rt->env)
		wasm_runtime_destroy_exec_env (rt->env);
	if (rt->instance)
		wasm_runtime_deinstantiate (rt->instance);
	rt->env = NULL;
	rt->instance = NULL;
}

// a new instance of the loaded module (no heap for the module, MCRT_STACK_BYTES of interpreter stack), its functions
// looked up again; on a failure, no instance
static qboolean Mcrt_Instantiate (mcrt_t *rt, char *why, int whysize)
{
	char	error[MCRT_ERROR_BYTES] = "";
	int		i;

	rt->instance = wasm_runtime_instantiate (rt->module, MCRT_STACK_BYTES, 0, error, sizeof(error));
	if (!rt->instance)
	{
		Mcrt_Why (why, whysize, "instantiation: ", error);
		return false;
	}
	wasm_runtime_set_custom_data (rt->instance, rt);
	rt->env = wasm_runtime_create_exec_env (rt->instance, MCRT_STACK_BYTES);
	if (!rt->env)
	{
		snprintf (why, whysize, "no interpreter stack for the module");
		Mcrt_FreeInstance (rt);
		return false;
	}
	for (i = 0 ; i < rt->numfunctions ; i++)
	{
		rt->functions[i].function = Mcrt_Lookup (rt->instance, rt->functions[i].name, rt->functions[i].nresults);
		if (!rt->functions[i].function)
		{
			snprintf (why, whysize, "the new instance has no function %s", rt->functions[i].name);
			Mcrt_FreeInstance (rt);
			return false;
		}
	}
	return true;
}

/*
=================
Mcrt_Load
=================
*/
mcrt_t *Mcrt_Load (const byte *data, int length, const mcrt_host_t *host, void *ctx, char *why, int whysize)
{
	char	error[MCRT_ERROR_BYTES] = "";
	mcrt_t	*rt;

	if (!data || length <= 0)
	{
		snprintf (why, whysize, "an empty module");
		return NULL;
	}
	if (!Mcrt_Start (why, whysize))
		return NULL;
	rt = Z_Malloc (sizeof(*rt));
	rt->data = Z_Malloc (length);
	memcpy (rt->data, data, length);
	rt->host = *host;
	rt->ctx = ctx;
	rt->module = wasm_runtime_load (rt->data, (uint32_t)length, error, sizeof(error));
	if (!rt->module)
	{
		Mcrt_Why (why, whysize, "", error);
		Mcrt_Unload (rt);
		return NULL;
	}
	if (!Mcrt_Instantiate (rt, why, whysize))
	{
		Mcrt_Unload (rt);
		return NULL;
	}
	return rt;
}

/*
=================
Mcrt_Unload
=================
*/
void Mcrt_Unload (mcrt_t *rt)
{
	if (!rt)
		return;
	Mcrt_FreeInstance (rt);
	if (rt->module)
		wasm_runtime_unload (rt->module);
	Z_Free (rt->data);
	Z_Free (rt);
}

/*
=================
Mcrt_Reset
=================
*/
qboolean Mcrt_Reset (mcrt_t *rt, char *why, int whysize)
{
	Mcrt_FreeInstance (rt);
	return Mcrt_Instantiate (rt, why, whysize);
}

/*
=================
Mcrt_Function
=================
*/
int Mcrt_Function (mcrt_t *rt, const char *name, int nresults)
{
	mcrtfunction_t	*f;

	if (!rt->instance || rt->numfunctions == MCRT_MAX_FUNCTIONS || strlen (name) >= MCRT_NAME_BYTES || nresults < 0
		|| nresults > 1)
		return -1;
	f = &rt->functions[rt->numfunctions];
	f->function = Mcrt_Lookup (rt->instance, name, nresults);
	if (!f->function)
		return -1;
	snprintf (f->name, sizeof(f->name), "%s", name);
	f->nresults = nresults;
	return rt->numfunctions++;
}

/*
=================
Mcrt_Memory
=================
*/
byte *Mcrt_Memory (mcrt_t *rt, uint32_t *size)
{
	wasm_memory_inst_t	memory;
	uint64_t			bytes;

	*size = 0;
	if (!rt->instance)
		return NULL;
	memory = wasm_runtime_get_default_memory (rt->instance);
	if (!memory)
		return NULL;
	bytes = wasm_memory_get_cur_page_count (memory) * wasm_memory_get_bytes_per_page (memory);
	if (bytes > UINT32_MAX)
		return NULL;
	*size = (uint32_t)bytes;
	return wasm_memory_get_base_address (memory);
}

// an exported mutable i32 global's value, or NULL
static void *Mcrt_Global (mcrt_t *rt, const char *name)
{
	wasm_global_inst_t	global;

	if (!rt->instance || !wasm_runtime_get_export_global_inst (rt->instance, name, &global) || global.kind != WASM_I32 || !global.is_mutable)
		return NULL;
	return global.global_data;
}

/*
=================
Mcrt_GetGlobal
=================
*/
qboolean Mcrt_GetGlobal (mcrt_t *rt, const char *name, int32_t *value)
{
	void	*data = Mcrt_Global (rt, name);

	if (!data)
		return false;
	memcpy (value, data, sizeof(*value));
	return true;
}

/*
=================
Mcrt_SetGlobal
=================
*/
qboolean Mcrt_SetGlobal (mcrt_t *rt, const char *name, int32_t value)
{
	void	*data = Mcrt_Global (rt, name);

	if (!data)
		return false;
	memcpy (data, &value, sizeof(value));
	return true;
}

/*
=================
Mcrt_Call
=================
*/
qboolean Mcrt_Call (mcrt_t *rt, int function, int32_t *result, char *why, int whysize)
{
	static const char	prefix[] = "Exception: ";	// the runtime's, before each message
	uint32_t			cells[1] = { 0 };			// the arguments in, the result out
	const char			*exception;

	if (!rt->instance || function < 0 || function >= rt->numfunctions)
	{
		snprintf (why, whysize, "no function %d", function);
		return false;
	}
	wasm_runtime_clear_exception (rt->instance);
	if (!wasm_runtime_call_wasm (rt->env, rt->functions[function].function, 0, cells))
	{
		exception = wasm_runtime_get_exception (rt->instance);
		if (!exception)
			exception = "the call failed";
		else if (!strncmp (exception, prefix, sizeof(prefix) - 1))
			exception += sizeof(prefix) - 1;
		Mcrt_Why (why, whysize, "", exception);
		wasm_runtime_clear_exception (rt->instance);
		return false;
	}
	if (result && rt->functions[function].nresults)
		*result = (int32_t)cells[0];
	return true;
}
