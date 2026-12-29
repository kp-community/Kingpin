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
 * A crash (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT), in the engine or in the game library, or a fatal Com_Error writes
 * to crash/kingpin-<date>-<time>.log, named after the start of the run: what happened, the build, for a crash the
 * registers and the call stack, then the whole log ring (every record still in memory, debug included, whatever
 * log_file says; private details taken out as in the log file). A second report of the same run is added to the file.
 * A line of the call stack is module(+offset) [address]: addr2line -f -e <module> <offset> names the function and the
 * line. crash/ is beside the log file, in Sys_LogDir: the home folder (~/.kingpin/crash), or beside the executable when
 * there is no home folder. The open log file, if any, gets the crash line too. After a crash the signal is raised again
 * with the system's own action, so the exit status (and a core file, where enabled) is the signal's.
 * The crash handler runs on its own stack and calls only functions that are safe in a signal handler, apart from the
 * log ring's, which take its lock only if it is free (qcommon/kplog.c).
 *
 * SIGTERM, SIGINT and SIGHUP ask the frame loop to quit as the quit command does (Sys_QuitSignal); a second one ends the
 * process at once. A write to a pipe or socket whose reader has gone returns an error instead of ending the process
 * (SIGPIPE ignored). In AddressSanitizer, MemorySanitizer and ThreadSanitizer builds the sanitizer keeps the crash
 * signals: it reports them itself.
 */
#define _GNU_SOURCE		// REG_RIP and friends (ucontext.h)
#include <sys/stat.h>
#include <execinfo.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include "../qcommon/qcommon.h"
#include "kp_build.h"
#include "../qcommon/kpidentity.h"
#include "unix_local.h"

// GCC defines a macro for each sanitizer, Clang answers __has_feature
#if defined __SANITIZE_ADDRESS__ || defined __SANITIZE_THREAD__
#define CRASH_SANITIZER		1
#elif defined __has_feature
#if __has_feature (address_sanitizer) || __has_feature (memory_sanitizer) || __has_feature (thread_sanitizer)
#define CRASH_SANITIZER		1
#endif
#endif

// set by Sys_InstallCrashHandler
static const char	*crash_logdir;			// Sys_LogDir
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

	mkdir (crash_logdir, 0777);
	mkdir (crash_dir, 0777);
	fd = open (crash_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0)
	{
		Crash_Write (fd, line);
		Crash_Write (fd, "\nbuild " KP_ID_NAME_PREFIX KP_RELEASE "+" KP_BUILD_REVISION "\n");
	}
	return fd;
}

// the log ring at the end of the report, which it closes
static void Crash_Close (int fd)
{
	kplog_file_t	report = { fd };

	Crash_Write (fd, "--- log ring, oldest first ---\n");
	KPLog_DumpRing (&report);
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

#ifndef CRASH_SANITIZER

static const struct
{
	int			sig;
	const char	*name;
} crash_signals[] = {
	{ SIGSEGV, "SIGSEGV" }, { SIGBUS, "SIGBUS" }, { SIGILL, "SIGILL" }, { SIGFPE, "SIGFPE" }, { SIGABRT, "SIGABRT" }
};
#define NUM_CRASH_SIGNALS	((int)(sizeof(crash_signals) / sizeof(crash_signals[0])))

// a string that grows by pieces without overflowing (safe in a signal handler: no formatting functions)
typedef struct
{
	char	*s;
	int		size, len;
} crashstr_t;

static void Crash_Add (crashstr_t *b, const char *s)
{
	while (*s && b->len < b->size - 1)
		b->s[b->len++] = *s++;
	b->s[b->len] = 0;
}

static void Crash_Num (crashstr_t *b, uint64_t v, int base)
{
	char	digits[24], *s = digits + sizeof(digits) - 1;

	*s = 0;
	do
	{
		*--s = "0123456789abcdef"[v % base];
		v /= base;
	} while (v);
	Crash_Add (b, s);
}

static void Crash_Int (crashstr_t *b, const char *label, int v)
{
	Crash_Add (b, label);
	if (v < 0)
		Crash_Add (b, "-");
	Crash_Num (b, v < 0 ? -(int64_t)v : v, 10);
}

static void Crash_Hex (crashstr_t *b, const char *label, uint64_t v)
{
	Crash_Add (b, label);
	Crash_Add (b, "0x");
	Crash_Num (b, v, 16);
}

static void Crash_Signal (int sig, siginfo_t *si, void *context)
{
	static volatile sig_atomic_t	inside;
	const greg_t	*regs = ((ucontext_t *)context)->uc_mcontext.gregs;
	char		line[1024];
	crashstr_t	l = { line, sizeof(line), 0 };
	void		*frames[64];
	int			fd, i;

	if (!inside)
	{
		inside = 1;
		Crash_Int (&l, "crash signal=", sig);
		Crash_Add (&l, " kind=");
		for (i = 0 ; i < NUM_CRASH_SIGNALS ; i++)
			if (crash_signals[i].sig == sig)
				Crash_Add (&l, crash_signals[i].name);
		Crash_Int (&l, " code=", si->si_code);
		Crash_Hex (&l, " target=", (uintptr_t)si->si_addr);
		Crash_Hex (&l, " at=", regs[REG_RIP]);
		Crash_Add (&l, " report=\"");
		Crash_Add (&l, crash_path);
		Crash_Add (&l, "\"");
		KPLog_CrashLine (line);

		Crash_Write (STDERR_FILENO, "kingpin: ");
		Crash_Write (STDERR_FILENO, line);
		Crash_Write (STDERR_FILENO, "\n");

		fd = Crash_Open (line);
		if (fd >= 0)
		{
			l.len = 0;
			Crash_Hex (&l, "registers rip=", regs[REG_RIP]);
			Crash_Hex (&l, " rsp=", regs[REG_RSP]);
			Crash_Hex (&l, " rbp=", regs[REG_RBP]);
			Crash_Add (&l, "\n--- call stack, newest first ---\n");
			Crash_Write (fd, line);
			backtrace_symbols_fd (frames, backtrace (frames, sizeof(frames) / sizeof(frames[0])), fd);
			Crash_Close (fd);
		}
	}

	// the system's own action (the handler was reset when it was entered): at once for a signal that was sent, when
	// the faulting instruction runs again for one it raised
	raise (sig);
}

static void Crash_InstallFaultHandlers (void)
{
	static char			altstack[128 * 1024];
	stack_t				ss;
	struct sigaction	sa;
	void				*frame;
	int					i;

	backtrace (&frame, 1);		// the first call loads the unwinder, which the handler must not do

	ss.ss_sp = altstack;
	ss.ss_size = sizeof(altstack);
	ss.ss_flags = 0;
	sigaltstack (&ss, NULL);

	memset (&sa, 0, sizeof(sa));
	sa.sa_sigaction = Crash_Signal;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
	sigemptyset (&sa.sa_mask);
	for (i = 0 ; i < NUM_CRASH_SIGNALS ; i++)
		sigaction (crash_signals[i].sig, &sa, NULL);
}

#endif	// !CRASH_SANITIZER

static volatile sig_atomic_t	quit_signal;

// the first SIGTERM, SIGINT or SIGHUP asks the frame loop to quit; a second ends the process with the system's action
static void Sys_QuitHandler (int sig)
{
	if (quit_signal)
	{
		signal (sig, SIG_DFL);
		raise (sig);
		return;
	}
	quit_signal = sig;
}

int Sys_QuitSignal (void)
{
	return quit_signal;
}

void Sys_InstallCrashHandler (void)
{
	char				name[40];
	time_t				now = time (NULL);
	struct sigaction	sa, old;
	static const int	quit_ignorable[2] = { SIGINT, SIGHUP };
	int					i;

	crash_logdir = Sys_LogDir ();
	Com_sprintf (crash_dir, sizeof(crash_dir), "%s/crash", crash_logdir);
	strftime (name, sizeof(name), "kingpin-%Y%m%d-%H%M%S.log", localtime (&now));
	Com_sprintf (crash_path, sizeof(crash_path), "%s/%s", crash_dir, name);

#ifndef CRASH_SANITIZER
	Crash_InstallFaultHandlers ();
#endif
	// SIGINT and SIGHUP stay ignored when the process was started with them ignored (nohup, a background job)
	memset (&sa, 0, sizeof(sa));
	sa.sa_handler = Sys_QuitHandler;
	sa.sa_flags = SA_RESTART;
	sigemptyset (&sa.sa_mask);
	sigaction (SIGTERM, &sa, NULL);
	for (i = 0 ; i < 2 ; i++)
		if (sigaction (quit_ignorable[i], NULL, &old) == 0 && old.sa_handler != SIG_IGN)
			sigaction (quit_ignorable[i], &sa, NULL);
	signal (SIGPIPE, SIG_IGN);
}
