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
 * kplog.h: the logging framework.
 *
 * Every print becomes a record: time, frame, level, area, flags and text. Records go to three sinks:
 *   - an in-memory ring (log_keep, default debug): the console is drawn from it, and a crash report dumps it;
 *   - the console (con_loglevel, default info);
 *   - a file (log_file, default last-run.log; log_level picks what goes in), one structured logfmt line per record,
 *     with the player's private details taken out (log_private).
 *
 * Calls are cheap when nobody listens: KPLOG tests one byte (kplog_max[area]) before formatting anything.
 *
 * This header is shared by kingpin.exe and ref_gl.dll (ref.h includes it), so it depends on nothing else of the engine
 * but q_platform.h.
 */
#ifndef KPLOG_H
#define KPLOG_H

#include <stdarg.h>

#include "q_platform.h"

// levels: lower is more severe; a sink shows records at or below its level
typedef enum
{
	LL_OFF = 0,
	LL_ERROR,
	LL_WARN,
	LL_INFO,
	LL_DEBUG,
	LL_TRACE,
	LL_NUM
} loglevel_t;

// areas (channels). Names in kplog.c (kplog_area_names); keep the two in step
typedef enum
{
	LA_CORE,		// startup, commands, cvars, configs: the default of a plain Com_Printf
	LA_FS,			// file system, paks, game directories
	LA_NET,			// sockets, netchan, downloads, master servers
	LA_SERVER,		// the server (sv_*) and gamex86.dll's dprintf
	LA_CLIENT,		// the client (cl_*), demos, prediction
	LA_GAME,		// what the server says to this player (svc_print: chat, obituaries, pickups); always on the console
	LA_SOUND,		// sound, music
	LA_INPUT,		// keyboard, mouse, joystick
	LA_VIDEO,		// window, video modes, the GL context
	LA_RENDER,		// ref_gl.dll (a plain ri.Con_Printf)
	LA_MODEL,		// model and image loaders (MD2, MDX, glTF, textures)
	LA_MAP,			// map loading, map overlays, lighting
	LA_PERF,		// timing and counters
	LA_MOVE,		// the movement and prediction watches of both sides: move.*, pred.*
	LA_NUM
} logarea_t;

// record flags
#define LF_CHAT		1		// a chat line from the server (drawn in the chat overlay; top bit set in the console text)
#define LF_ALT		2		// a line of a print that asked for the alternate characters (the print starts with \1 or \2)
#define LF_EVENT	4		// a structured event (KPLOG): the text is "event key=value ..."
#define LF_HEADER	8		// a fact about the run (process, system, modules): always in the log file, debug on the console
#define LF_COLOR_MASK	0xF0	// bits 4..7: the colour of a server print's lines (an index into the console's table), 0: none
#define LF_COLOR_SHIFT	4
#define LF_NOTIFY	0x100	// the line also flashes in the notify area (console sink only: a record keeps the low 8 bits)

// ---- lines printed once (qcommon/kplogonce.c: the engine and the renderer each compile it and keep their own keys) ----

// how long a key is remembered
typedef enum
{
	LO_RUN,				// until the program ends; in the renderer, until R_Shutdown
	LO_SERVER_LEVEL,	// until the server's next level or shutdown (SV_ClearWorld, SV_Shutdown)
	LO_CLIENT_LEVEL,	// until the client's next level or disconnect (CL_ClearState); in the renderer, until its next map
	LO_NUM
} logonce_t;

#define LOG_ONCE_MAX	65536		// the most keys a scope remembers

// 1 the first time it is asked about key and index in scope, then 0 until the scope is cleared: the caller prints on 1.
// key is a name unique in the tree ("sv.hull"); index tells one key's entities, models or reasons apart (0: none).
// A scope that is full or out of memory answers 1, so a line can repeat but is never lost. Main thread only.
int		KPLog_Once (logonce_t scope, const char *key, unsigned index);
void	KPLog_OnceClear (logonce_t scope);		// forgets the scope's keys and frees their memory

#ifndef KPLOG_REF
// ---- kingpin.exe side ----

extern unsigned char	kplog_max[LA_NUM];		// the most verbose level any sink wants per area (the cheap test)
extern const char		*kplog_area_names[LA_NUM];
extern const char		*kplog_level_names[LL_NUM];

#define KPLOG_ON(area, level)	((level) <= kplog_max[area])

// a structured event: KPLOG (LA_MAP, LL_INFO, "map.load", "map=%s ms=%d", name, ms). fields are logfmt key=value pairs;
// pass string values that may hold spaces or quotes through KPLog_Q
#define KPLOG(area, level, event, ...)	do { if (KPLOG_ON (area, level)) KPLog_Event (area, level, event, __VA_ARGS__); } while (0)

void		KPLog_Init (void);						// first thing in Qcommon_Init: the ring and the clock
void		KPLog_Frame (void);						// end of every host frame: the frame count, file flush
void		KPLog_Shutdown (void);					// flush and close the file
void		KPLog_Flush (void);

// the settings, which the host (common.c) keeps in cvars
#define LOG_LEVEL_DEFAULT		"info"				// log_level: what goes in the file
#define LOG_KEEP_DEFAULT		"debug"				// log_keep: what the ring keeps
#define CON_LOGLEVEL_DEFAULT	"info,perf=warn,move=warn"	// con_loglevel: perf and move only in the file and the ring
#define LOG_MAX_MB_DEFAULT		1					// log_max_mb: the file's cap in MiB for records below a warning
#define LOG_MAX_MB_MAX			1024				// log_max_mb: the largest value accepted
#define KPLOG_RUN_MAX			64					// run_id: the longest identifier, in characters
#define KPLOG_LINE_MAX			4096				// the longest text of a record, in bytes
#define KPLOG_SECRETS			8					// the most secrets a configuration names
#define KPLOG_MAX_PATH			1024				// the longest log file path, with its folder: a longer one is refused

typedef enum
{
	LS_KEEP,		// the ring (log_keep)
	LS_CONSOLE,		// the console (con_loglevel)
	LS_FILE,		// the file (log_level)
	LS_NUM
} logsink_t;

typedef struct
{
	const char	*dir;						// the log file's folder, which the host makes
	const char	*file;						// the log file's name, ending in .log, without a folder ("": no file)
	const char	*levels[LS_NUM];			// each sink's levels: "info,render=debug,net=off"
	loglevel_t	console_least;				// every area shows at least this on the console
	int			flush;						// nonzero: every record goes to disk at once
	const char	*privacy;					// log_private as set: a nonzero number (NULL: "1") leaves out private
											// details in the file and crash reports; log.start writes it as given
	const char	*secrets[KPLOG_SECRETS];	// texts written as *** there (the values of the password settings)
	int			numsecrets;
	const char	*run;						// the run's identifier ("": none)
	int			max_mb;						// the file's cap in MiB (1 to LOG_MAX_MB_MAX)
} kplog_config_t;

// the log takes a copy of cfg and keeps no pointer into it. A bad or over-long levels spec is warned about once and that
// sink's default used; the file is opened again only when its folder or name changed; the levels take effect at once, and
// when the console's changed, its sink is told at the end of the frame (KPLog_Frame)
void		KPLog_Configure (const kplog_config_t *cfg);

// text in Com_Printf style (fragments are joined into lines; a line takes the area and level of its first fragment)
void		KPLog_Print (int area, int level, int flags, const char *text);
void		KPLog_Printf (int area, int level, const char *fmt, ...) KP_PRINTF (3, 4);
void		KPLog_Event (int area, int level, const char *event, const char *fmt, ...) KP_PRINTF (4, 5);
void		KPLog_EventV (int area, int level, const char *event, const char *fmt, va_list args);
const char	*KPLog_Q (const char *s);				// s quoted for logfmt (8 rotating buffers)

// logs a loaded module's path and the SHA-256 of its file ("unknown" when the file cannot be read) (module: an HMODULE
// on Windows, a dlopen handle elsewhere; NULL: the executable)
void		KPLog_Module (const char *what, void *module);
void		KPLog_Header (const char *event, const char *fmt, ...) KP_PRINTF (2, 3);	// always in the log file, debug on the console
int			KPLog_FrameCount (void);
unsigned	KPLog_Count (int level);				// records of that level made so far (an event's warnings=N: the difference)
double		KPLog_Time (void);						// seconds since KPLog_Init
int64_t		KPLog_WallMs (void);					// UTC milliseconds since 1970

// a rate limit for one kind of event, on a clock the caller gives in milliseconds (it may wrap)
typedef struct
{
	unsigned	next;		// the clock from which the next event is logged; 0: log the next one
	int			skipped;	// events skipped since the last one logged
} kplimit_t;

// whether clock is before then, on a clock that wraps
static inline int KPLog_Before (unsigned clock, unsigned then)
{
	return clock - then >= 0x80000000u;
}

// nonzero if this event should be logged (at most one per msec); *skipped is then the number skipped since the last
// one logged. A zeroed kplimit_t logs the first event
static inline int KPLog_Limit (kplimit_t *l, unsigned clock, unsigned msec, int *skipped)
{
	unsigned	next = clock + msec;

	if (l->next && KPLog_Before (clock, l->next))
	{
		l->skipped++;
		return 0;
	}
	*skipped = l->skipped;
	l->skipped = 0;
	l->next = next ? next : 1;
	return 1;
}

// the ring, read by the console (records are numbered from 0; older ones fall out of the ring)
typedef struct
{
	unsigned	seq;
	double		t;
	int			frame;
	int			level, area, flags;
	int			len;
	char		*text;			// a copy (KPLog_Record fills the caller's buffer); no trailing newline
} logrecord_t;

unsigned	KPLog_First (void);						// oldest record still in the ring
unsigned	KPLog_Next (void);						// the number the next record will get
int			KPLog_Record (unsigned seq, logrecord_t *r, char *buf, int bufsize);	// 0 if it fell out of the ring

// the console sink (console.c): sees every fragment that will be part of a record, as it arrives; levels_changed is
// called by KPLog_Frame when a KPLog_Configure in that frame changed the console's levels
typedef void (*kplog_consink_t) (int area, int level, int flags, const char *fragment, unsigned seq);
void		KPLog_SetConsoleSink (kplog_consink_t sink, void (*levels_changed) (void));
int			KPLog_ConsoleWants (int area, int level, int flags);
int			KPLog_ParseSpec (const char *spec, unsigned char *levels);	// "info,render=debug,net=off": 0 on a parse error

// the text sink (common.c: Quake II's qconsole.log): sees the text of every KPLog_Print whole, as given, after it went to
// the ring and the console, and whatever their levels. That is every print of Com_PrintText that is not redirected, and
// every KPLog_Printf; events (KPLog_Event, KPLOG, KPLog_Header) and crash lines do not reach it
typedef void (*kplog_textsink_t) (int level, const char *text);
void		KPLog_SetTextSink (kplog_textsink_t sink);

// while set, Com_PrintText drops prints less severe than a warning before they reach anything (a demo being wound back,
// sv_demo.c)
void		KPLog_SetQuiet (int quiet);
int			KPLog_Quiet (void);

// the crash report (sys_crash.c). Neither allocates or waits for the lock.
// KPLog_DumpRing writes the whole ring to file (kplog_file_t: defined by each platform, in win32/winquake.h and
// unix/unix_local.h), oldest first, in the file format and through its privacy filter. KPLog_CrashLine writes an error
// record (text shorter than 4096 characters) and flushes the log file at once.
typedef struct kplog_file_s	kplog_file_t;
void		KPLog_DumpRing (kplog_file_t *file);
void		KPLog_CrashLine (const char *text);
const char	*KPLog_FileName (void);					// the open log file's path, "" when there is none

#endif	// KPLOG_REF

#endif	// KPLOG_H
