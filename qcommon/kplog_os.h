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
 * kplog_os.h: the operating system under kplog.c. win32/kplog_win.c and unix/kplog_unix.c implement the functions
 * below; kplog.c and those two files are the only ones that include this header (the rest of the engine uses kplog.h).
 *
 * The crash path (KPLog_CrashLine, KPLog_DumpRing in kplog.c) uses KPLog_OsClock and KPLog_OsFileWrite, and on Unix runs
 * in a signal handler. Neither allocates, waits or takes a lock: the clock reads a counter of the system and a file write
 * is a system call.
 */
#ifndef KPLOG_OS_H
#define KPLOG_OS_H

#include <stdint.h>
#include "kplog.h"

// the lock around the ring and the file: a thread that holds it can take it again
void		KPLog_OsLockInit (void);
void		KPLog_OsLock (void);
void		KPLog_OsUnlock (void);

// the clock KPLog_Time reads
void		KPLog_OsClockStart (void);
double		KPLog_OsClock (void);			// seconds since KPLog_OsClockStart
int64_t		KPLog_OsWallMs (void);			// the system's time of day: UTC milliseconds since 1970 (KPLog_WallMs)

// the log file. It is held while it is open, so that a second run does not write the same file
kplog_file_t	*KPLog_OsFileCreate (const char *path);		// an empty file at path; NULL when another process has it open
int			KPLog_OsFileRename (const char *path, const char *to);	// replaces to; 0 when another process has the file at path open
void		KPLog_OsFileWrite (kplog_file_t *file, const char *s, int len);
void		KPLog_OsFileClose (kplog_file_t *file);
unsigned	KPLog_OsLastError (void);		// the system's error code of the last failed file call

// the environment variables of the player's home folder and user name (NULL when not set), whose text the privacy filter hides
const char	*KPLog_OsHome (void);
const char	*KPLog_OsUser (void);

// the process, system and executable facts that go into the ring at startup (KPLog_Header events: process, system,
// module, and compat on Windows)
void		KPLog_OsFacts (void);

// kplog.c, for the above: a loaded module's line in the log (what: its name, path, the address it is loaded at)
void		KPLog_ModuleEvent (const char *what, const char *path, uintptr_t base);

#endif	// KPLOG_OS_H
