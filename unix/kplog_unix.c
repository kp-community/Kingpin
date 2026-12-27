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
 * kplog_unix.c: the Unix side of the logging framework: the lock, the clock, the log file, and the facts about the
 * machine. See qcommon/kplog_os.h.
 */
#define _GNU_SOURCE		// dladdr, dlinfo
#include "../qcommon/qcommon.h"
#include "../qcommon/kplog.h"
#include "../qcommon/kplog_os.h"
#include "unix_local.h"
// the system headers after the engine's: <link.h> defines EV_NONE, as game/q_shared.h does
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <link.h>
#include <pthread.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#if defined __i386__ || defined __x86_64__
#include <cpuid.h>
#endif

static pthread_mutex_t	log_mutex;	// recursive, as Windows' critical section
static struct timespec	log_t0;
static kplog_file_t		log_file;

void KPLog_OsLockInit (void)
{
	pthread_mutexattr_t	attr;

	pthread_mutexattr_init (&attr);
	pthread_mutexattr_settype (&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init (&log_mutex, &attr);
	pthread_mutexattr_destroy (&attr);
}

void KPLog_OsLock (void)		{ pthread_mutex_lock (&log_mutex); }
void KPLog_OsUnlock (void)		{ pthread_mutex_unlock (&log_mutex); }

void KPLog_OsClockStart (void)	{ clock_gettime (CLOCK_MONOTONIC, &log_t0); }

double KPLog_OsClock (void)
{
	struct timespec	t;

	clock_gettime (CLOCK_MONOTONIC, &t);
	return (double)(t.tv_sec - log_t0.tv_sec) + (double)(t.tv_nsec - log_t0.tv_nsec) * 1e-9;
}

int64_t KPLog_OsWallMs (void)
{
	struct timespec	t;

	clock_gettime (CLOCK_REALTIME, &t);
	return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

// the file is locked while it is open; another process that holds the lock keeps this one from opening it
kplog_file_t *KPLog_OsFileCreate (const char *path)
{
	int		f = open (path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);

	if (f < 0)
		return NULL;
	if (flock (f, LOCK_EX | LOCK_NB) || ftruncate (f, 0))
	{
		close (f);
		return NULL;
	}
	log_file.fd = f;
	return &log_file;
}

// 0 when another process holds the file at path locked
int KPLog_OsFileRename (const char *path, const char *to)
{
	int			f = open (path, O_RDONLY | O_CLOEXEC), ok;
	struct stat	locked, now;

	if (f < 0)
		return 1;
	ok = !flock (f, LOCK_EX | LOCK_NB) && !fstat (f, &locked) && !stat (path, &now)
		&& locked.st_dev == now.st_dev && locked.st_ino == now.st_ino;
	if (ok)
		rename (path, to);
	close (f);
	return ok;
}

void KPLog_OsFileWrite (kplog_file_t *file, const char *s, int len)
{
	while (len > 0)
	{
		ssize_t	n = write (file->fd, s, (size_t)len);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return;
		s += n;
		len -= (int)n;
	}
}

void KPLog_OsFileClose (kplog_file_t *file)	{ close (file->fd); }
unsigned KPLog_OsLastError (void)			{ return (unsigned)errno; }

const char *KPLog_OsHome (void)	{ return getenv ("HOME"); }
const char *KPLog_OsUser (void)	{ return getenv ("USER"); }

// a loaded module's file (module: a dlopen handle; NULL: the executable) and the address it is loaded at; 0 when unknown
static int ModuleFile (void *module, char *path, int size, uintptr_t *base)
{
	struct link_map	*lm;
	Dl_info			info;
	ssize_t			n;

	if (module)
	{
		if (dlinfo (module, RTLD_DI_LINKMAP, &lm) || !lm->l_name || !lm->l_name[0])
			return 0;
		Com_sprintf (path, size, "%s", lm->l_name);
		*base = (uintptr_t)lm->l_addr;
		return 1;
	}
	n = readlink ("/proc/self/exe", path, (size_t)size - 1);
	if (n <= 0)
		return 0;
	path[n] = 0;
	*base = dladdr ((void *)ModuleFile, &info) ? (uintptr_t)info.dli_fbase : 0;
	return 1;
}

void KPLog_Module (const char *what, void *module)
{
	char		path[PATH_MAX];
	uintptr_t	base;

	if (ModuleFile (module, path, sizeof(path), &base))
		KPLog_ModuleEvent (what, path, base);
}

// the command line, the arguments joined by spaces
static void CommandLine (char *cmdline, int size)
{
	int		fd, n, i;

	cmdline[0] = 0;
	fd = open ("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	n = (int)read (fd, cmdline, (size_t)size - 1);
	close (fd);
	if (n < 0)
		n = 0;
	while (n > 0 && !cmdline[n - 1])
		n--;
	for (i = 0 ; i < n ; i++)
		if (!cmdline[i])
			cmdline[i] = ' ';
	cmdline[n] = 0;
}

// the processor's brand string, empty when it has none
static void CpuBrand (char *brand, int size)
{
	memset (brand, 0, size);
#if defined __i386__ || defined __x86_64__
	{
		unsigned	r[4], i;

		if (size >= 49 && __get_cpuid (0x80000000, &r[0], &r[1], &r[2], &r[3]) && r[0] >= 0x80000004)
			for (i = 0 ; i < 3 ; i++)
			{
				__get_cpuid (0x80000002 + i, &r[0], &r[1], &r[2], &r[3]);
				memcpy (brand + i * 16, r, 16);
			}
	}
#endif
}

// os= is the kernel release; there is no compat line (Windows' compatibility fixes)
void KPLog_OsFacts (void)
{
	struct utsname	u;
	struct tm		lt;
	time_t			now;
	unsigned		ver[3] = { 0, 0, 0 };
	long			threads, pages, pagesize;
	char			brand[49], cmdline[1000], exe[PATH_MAX], *name;
	uintptr_t		base;

	now = time (NULL);
	if (!localtime_r (&now, &lt))
		memset (&lt, 0, sizeof(lt));
	CommandLine (cmdline, sizeof(cmdline));
	KPLog_Header ("process", "date=%04d-%02d-%02dT%02d:%02d:%02d pid=%u cmdline=%s", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
		lt.tm_hour, lt.tm_min, lt.tm_sec, (unsigned)getpid (), KPLog_Q (cmdline));

	if (!uname (&u))
		sscanf (u.release, "%u.%u.%u", &ver[0], &ver[1], &ver[2]);
	CpuBrand (brand, sizeof(brand));
	threads = sysconf (_SC_NPROCESSORS_ONLN);
	pages = sysconf (_SC_PHYS_PAGES);
	pagesize = sysconf (_SC_PAGESIZE);
	KPLog_Header ("system", "os=%u.%u.%u cpu=%s threads=%u ram_mb=%u", ver[0], ver[1], ver[2], KPLog_Q (brand),
		threads > 0 ? (unsigned)threads : 0, pages > 0 && pagesize > 0 ? (unsigned)(((uint64_t)pages * (uint64_t)pagesize) >> 20) : 0);

	if (!ModuleFile (NULL, exe, sizeof(exe), &base))
		return;
	name = strrchr (exe, '/');
	KPLog_ModuleEvent (name ? name + 1 : exe, exe, base);
}
