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
// The few services of the rest of the engine that the collision map (qcommon/cmodel.c) and the shared Quake II code
// (game/q_shared.c) call, for kpcmodel (cmrun.c): files below the program's folder, variables, memory, and the errors
// as the engine's own leave a load (an ERR_DROP goes back to the abortframe). The engine's files are compiled as they
// are; nothing of them is copied here.
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../qcommon/qcommon.h"
#include "cmquery.h"

jmp_buf	abortframe;
char	com_drop_msg[256];

_Noreturn void Com_Error (int code, char *fmt, ...)
{
	va_list	args;

	va_start (args, fmt);
	vsnprintf (com_drop_msg, sizeof (com_drop_msg), fmt, args);
	va_end (args);
	if (code == ERR_DROP)
		longjmp (abortframe, -1);
	fprintf (stderr, "kpcmodel: fatal error: %s\n", com_drop_msg);
	exit (2);
}

_Noreturn void Sys_Error (char *error, ...)
{
	va_list	args;

	fprintf (stderr, "kpcmodel: ");
	va_start (args, error);
	vfprintf (stderr, error, args);
	va_end (args);
	fputc ('\n', stderr);
	exit (2);
}

// no server runs in this host
int Com_ServerState (void)
{
	return 0;
}

void Com_Printf (char *fmt, ...)
{
	(void)fmt;
}

void Com_DPrintfArea (int area, char *fmt, ...)
{
	(void)area;
	(void)fmt;
}

// ---- variables: the few the collision map reads (flushmap, map_noareas) ----

static cvar_t	*cvars;

static cvar_t *Find (const char *name)
{
	cvar_t	*v;

	for (v = cvars; v; v = v->next)
		if (!strcmp (v->name, name))
			return v;
	return NULL;
}

static cvar_t *Make (const char *name, const char *value)
{
	cvar_t	*v = calloc (1, sizeof (*v));

	if (!v)
		Sys_Error ("out of memory");
	v->name = strdup (name);
	v->string = strdup (value);
	v->value = (float)atof (value);
	v->next = cvars;
	cvars = v;
	return v;
}

cvar_t *Cvar_Get (char *var_name, char *value, int flags)
{
	cvar_t	*v = Find (var_name);

	(void)flags;
	return v ? v : Make (var_name, value);
}

cvar_t *Cvar_Set (char *var_name, char *value)
{
	cvar_t	*v = Find (var_name);

	if (!v)
		return Make (var_name, value);
	free (v->string);
	v->string = strdup (value);
	v->value = (float)atof (value);
	return v;
}

float Cvar_VariableValue (char *var_name)
{
	cvar_t	*v = Find (var_name);

	return v ? v->value : 0;
}

// ---- files: below the game folder main, in the folder the program runs in ----

int FS_LoadFile (char *path, void **buffer)
{
	char	full[512];
	FILE	*f;
	long	size;
	void	*data;

	if (buffer)
		*buffer = NULL;
	snprintf (full, sizeof (full), "main/%s", path);
	f = fopen (full, "rb");
	if (!f)
		return -1;
	if (fseek (f, 0, SEEK_END) || (size = ftell (f)) < 0 || fseek (f, 0, SEEK_SET))
		Sys_Error ("cannot size %s", full);
	data = malloc ((size_t)size + 1);
	if (!data || fread (data, 1, (size_t)size, f) != (size_t)size)
		Sys_Error ("cannot read %s", full);
	fclose (f);
	((char *)data)[size] = 0;
	if (buffer)
		*buffer = data;
	else
		free (data);
	return (int)size;
}

void FS_FreeFile (void *buffer)
{
	free (buffer);
}

void FS_Read (void *buffer, int len, FILE *f)
{
	if (fread (buffer, 1, (size_t)len, f) != (size_t)len)
		Com_Error (ERR_FATAL, "FS_Read: short read");
}

// ---- memory ----

void *Z_Malloc (int size)
{
	void	*p = calloc (1, (size_t)size);

	if (!p)
		Sys_Error ("out of memory");
	return p;
}

void Z_Free (void *ptr)
{
	free (ptr);
}
