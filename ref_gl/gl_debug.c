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
 * gl_debug.c: the driver's own debug messages (gl_debug).
 *
 * With gl_debug 1 or 2 and a driver that has KHR_debug or ARB_debug_output (core in OpenGL 4.3; an extension on most
 * drivers, Mesa among them), the driver is asked for a debug context at start (glw_sdl.c) and its messages go to the
 * log as "gl.debug" events: source, type, severity and id, and the message. They are written as the driver produces
 * them (synchronous output: the callback runs on the thread of the OpenGL call that caused it, which is the only
 * thread the log may be written from). 1: severity high and medium; 2: low and notifications too (at the info level).
 *
 * A message that repeats (the same source, type, severity, id and text, every frame) is logged GLD_REPEATS times and then
 * counted only: the log says so once, and the totals go to the log when the renderer shuts down.
 *
 * The KP_GL_CHECKS build (test-only, CMakeLists.txt) also reads KP_GL_CORE: with it set to 1 the window adapters ask for an
 * OpenGL 3.3 core debug context, every message is taken, and each error is also printed to the console as a "gl debug:" line,
 * which tests/replay/run.py --gl-core counts.
 */
#define R_LOG_AREA	LA_VIDEO		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_core.h"

cvar_t	*gl_debug;

// KHR_debug's values (ARB_debug_output has the same ones, but not GL_DEBUG_OUTPUT: its output has no switch)
#define GLD_DEBUG_OUTPUT				0x92E0
#define GLD_DEBUG_OUTPUT_SYNCHRONOUS	0x8242
#define GLD_SEVERITY_HIGH				0x9146
#define GLD_SEVERITY_MEDIUM				0x9147
#define GLD_SEVERITY_LOW				0x9148

#define GLD_REPEATS		3		// times one message is logged
#define GLD_MAX_KEYS	128		// different messages remembered; others after the first GLD_REPEATS of them are counted only
#define GLD_MAX_TEXT	512

static void (APIENTRY *qglDebugMessageCallback) (glc_debugproc, const void *);

typedef struct
{
	GLenum		source, type, severity;
	GLuint		id;
	unsigned	hash;		// of the text: a driver may give one id to many messages
	int			count;
} gld_key_t;

static gld_key_t	gld_keys[GLD_MAX_KEYS];
static int			gld_nkeys;
static int			gld_total, gld_logged, gld_suppressed, gld_ignored, gld_overflow;
static int			gld_level;		// gl_debug as the renderer started; 0: not hooked
static qboolean		gld_output;		// GL_DEBUG_OUTPUT was enabled (KHR_debug)

static const char *GLD_SourceName (GLenum source)
{
	switch (source)
	{
	case 0x8246: return "api";
	case 0x8247: return "window";
	case 0x8248: return "shader_compiler";
	case 0x8249: return "third_party";
	case 0x824A: return "application";
	}
	return "other";
}

static const char *GLD_TypeName (GLenum type)
{
	switch (type)
	{
	case 0x824C: return "error";
	case 0x824D: return "deprecated";
	case 0x824E: return "undefined";
	case 0x824F: return "portability";
	case 0x8250: return "performance";
	case 0x8268: return "marker";
	case 0x8269: return "push_group";
	case 0x826A: return "pop_group";
	}
	return "other";
}

static const char *GLD_SeverityName (GLenum severity)
{
	switch (severity)
	{
	case GLD_SEVERITY_HIGH: return "high";
	case GLD_SEVERITY_MEDIUM: return "medium";
	case GLD_SEVERITY_LOW: return "low";
	}
	return "notification";
}

#ifdef KP_GL_CHECKS
// the window adapters' request for a core debug context (glw_imp.c, glw_sdl.c)
qboolean GLD_CoreRequested (void)
{
	const char	*value = getenv ("KP_GL_CORE");

	return value && !strcmp (value, "1");
}

// the first line of the renderer's log in this build: run.py needs it to know the checks are in, and the context they got
static void GLD_ChecksReport (void)
{
	GLint	mask = 0;

	if (GLC_Version (3, 2))
		qglGetIntegerv (0x9126 /* GL_CONTEXT_PROFILE_MASK */, &mask);
	ri.Con_Printf (PRINT_ALL, "...gl checks build, context: %s\n", mask & 1 ? "core" : "compatibility");
}

// an error, a deprecated feature or undefined behaviour, as a console line
static void GLD_ChecksPrint (GLenum type, GLenum severity, GLuint id, const char *text)
{
	if (type == 0x824C || type == 0x824D || type == 0x824E)
		ri.Con_Printf (PRINT_ALL, "gl debug: type=%s severity=%s id=%u: %s\n", GLD_TypeName (type), GLD_SeverityName (severity), id, text);
}
#endif

// the message's entry in the table of what has been seen; NULL when it is new and the table is full
static gld_key_t *GLD_Find (GLenum source, GLenum type, GLuint id, GLenum severity, unsigned hash)
{
	int			i;
	gld_key_t	*k;

	for (i = 0; i < gld_nkeys; i++)
	{
		k = &gld_keys[i];
		if (k->id == id && k->hash == hash && k->source == source && k->type == type && k->severity == severity)
			return k;
	}
	if (gld_nkeys == GLD_MAX_KEYS)
		return NULL;
	k = &gld_keys[gld_nkeys++];
	k->source = source;
	k->type = type;
	k->severity = severity;
	k->id = id;
	k->hash = hash;
	k->count = 0;
	return k;
}

// the driver's text (length -1: NUL-terminated) into text, cut to GLD_MAX_TEXT - 1 characters, without the line ends some
// drivers add; returns its hash (FNV-1a)
static unsigned GLD_Text (char *text, const glc_char *message, GLsizei length)
{
	int			n, i;
	unsigned	hash = 2166136261u;

	if (length < 0)
		n = (int)strnlen (message, GLD_MAX_TEXT - 1);
	else
		n = length < GLD_MAX_TEXT - 1 ? length : GLD_MAX_TEXT - 1;
	memcpy (text, message, n);
	text[n] = 0;
	while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r'))
		text[--n] = 0;
	for (i = 0; i < n; i++)
		hash = (hash ^ (unsigned char)text[i]) * 16777619u;
	return hash;
}

static void APIENTRY GLD_Message (GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const glc_char *message, const void *user)
{
	gld_key_t	*k;
	char		text[GLD_MAX_TEXT];
	unsigned	hash;
	int			level;

	gld_total++;
	if (gld_level < 2 && severity != GLD_SEVERITY_HIGH && severity != GLD_SEVERITY_MEDIUM)
	{
		gld_ignored++;
		return;
	}

	hash = GLD_Text (text, message, length);

	k = GLD_Find (source, type, id, severity, hash);
	if (!k)
	{	// the table is full: what is new is logged GLD_REPEATS times in all, then counted
		if (++gld_overflow > GLD_REPEATS)
		{
			gld_suppressed++;
			return;
		}
	}
	else if (++k->count > GLD_REPEATS)
	{
		gld_suppressed++;
		return;
	}

#ifdef KP_GL_CHECKS
	GLD_ChecksPrint (type, severity, id, text);
#endif
	level = severity == GLD_SEVERITY_HIGH ? LL_ERROR : severity == GLD_SEVERITY_MEDIUM ? LL_WARN : LL_INFO;
	RLOG (LA_VIDEO, level, "gl.debug", "source=%s type=%s severity=%s id=%u msg=%s", GLD_SourceName (source), GLD_TypeName (type),
		GLD_SeverityName (severity), id, KPLOG_RQ (text));
	gld_logged++;
	if (k && k->count == GLD_REPEATS)
		RLOG (LA_VIDEO, LL_INFO, "gl.debug.limit", "source=%s type=%s severity=%s id=%u note=\"logged %d times, the repeats are only counted\"",
			GLD_SourceName (source), GLD_TypeName (type), GLD_SeverityName (severity), id, GLD_REPEATS);
}

// 0: off; 1 or 2 as gl_debug says; in the checks build with a core context requested, 2 (every message)
static int GLD_RequestedLevel (void)
{
	int	level = !gl_debug || gl_debug->value <= 0 ? 0 : gl_debug->value >= 2 ? 2 : 1;

#ifdef KP_GL_CHECKS
	if (GLD_CoreRequested ())
		level = 2;
#endif
	return level;
}

/*
GLD_Init

After the context exists (R_Init, with the other entry points): hooks the driver's debug output when gl_debug asks for it and the
driver has it. Says on the console which. gl_debug is read here only: a change takes effect at vid_restart.
*/
void GLD_Init (void)
{
	const char	*name = NULL;
	qboolean	khr;
	int			level;

	gld_level = 0;
	gld_output = false;
	gld_nkeys = gld_total = gld_logged = gld_suppressed = gld_ignored = gld_overflow = 0;
#ifdef KP_GL_CHECKS
	GLD_ChecksReport ();
#endif
	level = GLD_RequestedLevel ();
	if (!level)
		return;

	khr = GLC_Version (4, 3) || GLC_Extension ("GL_KHR_debug");
	if (khr)
		name = "glDebugMessageCallback";		// KHR_debug's names have no suffix in desktop OpenGL (OpenGL ES's have KHR)
	else if (GLC_Extension ("GL_ARB_debug_output"))
		name = "glDebugMessageCallbackARB";
	if (name)
		*(void **)&qglDebugMessageCallback = QGL_GetProcAddress (name);
	if (!name || !qglDebugMessageCallback)
	{
		ri.Con_Printf (PRINT_ALL, "...gl_debug: the driver has no KHR_debug or ARB_debug_output\n");
		return;
	}

	gld_level = level;
	qglDebugMessageCallback (GLD_Message, NULL);
	if (khr)
	{
		qglEnable (GLD_DEBUG_OUTPUT);
		gld_output = true;
	}
	qglEnable (GLD_DEBUG_OUTPUT_SYNCHRONOUS);	// the callback runs on the calling thread: the log is written from that one only
	ri.Con_Printf (PRINT_ALL, "...gl_debug %i: the driver's messages go to the log (%s)\n", gld_level, name);
}

/*
GLD_Shutdown

Before the context goes (R_Shutdown): unhooks the driver and writes what was counted.
*/
void GLD_Shutdown (void)
{
	if (!gld_level)
		return;
	qglDebugMessageCallback (NULL, NULL);
	if (gld_output)
		qglDisable (GLD_DEBUG_OUTPUT);
	gld_level = 0;
	RLOG (LA_VIDEO, LL_INFO, "gl.debug.summary", "messages=%d logged=%d repeats_not_logged=%d below_threshold=%d different=%d",
		gld_total, gld_logged, gld_suppressed, gld_ignored, gld_nkeys);
}
