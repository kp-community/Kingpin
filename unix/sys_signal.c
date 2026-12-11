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
 * sys_signal.c: crash reports and signals, the Linux side of win32/sys_crash.c.
 *
 * A fatal Com_Error writes to crash/kingpin-<date>-<time>.log, named after the start of the run: the error, the build,
 * then the whole log ring (every record still in memory, debug included, whatever log_file says). A second report of
 * the same run is added to the file. crash/ is in the home folder (~/.kingpin/crash), or beside the executable when
 * there is no home folder. The open log file, if any, gets the error line too.
 * A write to a pipe or socket whose reader has gone returns an error instead of ending the process (SIGPIPE ignored).
 */
#include <sys/stat.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include "../qcommon/qcommon.h"
#include "kp_build.h"

// set by Sys_InstallCrashHandler
static const char	*crash_home;			// the home folder, "" when there is none
static char			crash_dir[PATH_MAX + 8];
static char			crash_path[PATH_MAX + 48];	// this run's report

static void Crash_Write (int fd, const char *s)
{
	size_t	len = strlen (s);
	ssize_t	n;

	while (len > 0)
	{
		n = write (fd, s, len);
		if (n <= 0)
			return;
		s += n;
		len -= n;
	}
}

// this run's report, made or added to, beginning with line and the build; -1 if it cannot be written
static int Crash_Open (const char *line)
{
	int		fd;

	if (crash_home[0])
		mkdir (crash_home, 0777);
	mkdir (crash_dir, 0777);
	fd = open (crash_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0)
	{
		Crash_Write (fd, line);
		Crash_Write (fd, "\nbuild " KP_RELEASE "+" KP_BUILD_REVISION "\n");
	}
	return fd;
}

// the log ring at the end of the report, which it closes
static void Crash_Close (int fd)
{
	Crash_Write (fd, "--- log ring, oldest first ---\n");
	KPLog_DumpRing (fd);
	close (fd);
}

void Sys_CrashReport (const char *why, void *exception_pointers)
{
	char	line[1024];
	int		fd;

	Com_sprintf (line, sizeof(line), "fatal msg=%s report=%s", KPLog_Q (why), KPLog_Q (crash_path));
	KPLog_CrashLine (line);		// into the ring and the open log file (flushed)
	fd = Crash_Open (line);
	if (fd >= 0)
		Crash_Close (fd);
}

void Sys_InstallCrashHandler (void)
{
	char	exe[PATH_MAX], name[40], *slash;
	ssize_t	n;
	time_t	now = time (NULL);

	crash_home = Sys_HomeDir ();
	if (crash_home[0])
		Com_sprintf (crash_dir, sizeof(crash_dir), "%s/crash", crash_home);
	else
	{
		n = readlink ("/proc/self/exe", exe, sizeof(exe) - 1);
		exe[n > 0 ? n : 0] = 0;
		slash = strrchr (exe, '/');
		if (slash)
			*slash = 0;
		Com_sprintf (crash_dir, sizeof(crash_dir), "%s/crash", slash ? exe : ".");
	}
	strftime (name, sizeof(name), "kingpin-%Y%m%d-%H%M%S.log", localtime (&now));
	Com_sprintf (crash_path, sizeof(crash_path), "%s/%s", crash_dir, name);

	signal (SIGPIPE, SIG_IGN);
}
