/*
Copyright (C) 1997-2001 Id Software, Inc.
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
/*
 * sys_unix.c: the Linux side of win32/sys_win.c: main and the frame loop, the dedicated server's console on stdin, the
 * console's text on stdout, the game library, errors and quitting, the clocks, and the Windows-only services (the CD
 * check, the parental lock) in the form they take without Windows.
 */
#include <dlfcn.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>
#include "../qcommon/qcommon.h"
#include "../game/game.h"
#include "unix_local.h"
#include "../client/cl_sys.h"
#include "../client/vid.h"

#if defined __x86_64__
#define GAME_LIBRARY	"gamex86_64.so"		// as kp-mod names its 64-bit Linux library
#else
#error "no game library name for this processor"
#endif

unsigned	sys_frame_time;
qboolean	ActiveApp;		// the game window has the focus and is not minimised (set by the window code)
qboolean	Minimized;		// the window is minimised: the frame loop then sleeps (set by the window code)

/*
===============================================================================

SYSTEM IO

===============================================================================
*/

void Sys_Error (char *error, ...)
{
	static qboolean	inside;
	va_list			argptr;
	char			text[1024];

	va_start (argptr, error);
	vsnprintf (text, sizeof(text), error, argptr);
	va_end (argptr);
	fprintf (stderr, "Error: %s\n", text);

	if (!inside)	// an error while shutting down goes straight out
	{
		inside = true;
		CL_Shutdown ();
		Qcommon_Shutdown ();
		KPLOG (LA_CORE, LL_ERROR, "sys.error", "msg=%s", KPLog_Q (text));
		KPLog_Shutdown ();
	}
	exit (1);
}

void Sys_Quit (void)
{
	Qcommon_Shutdown ();
	exit (0);
}

/*
The dedicated server's console: lines typed on stdin, a terminal or a pipe, are read without blocking (poll, then read
what is there). A terminal echoes and edits the line itself. stdin at its end, a server in the background of its
terminal (reading would stop it) or a client has no console input. The console's text, a client's too, goes to stdout
unless nostdout is 1.
*/
static char		console_buf[1024];	// bytes read and not yet handed out as lines
static int		console_len;
static qboolean	console_closed = true;	// stdin ended or failed, or there is no dedicated console (Sys_Init decides)
static qboolean	console_tty;		// stdin is a terminal
static cvar_t	*nostdout;

cvar_t		*win_allowalttab;	// the options menu's Alt+Tab setting (client/menu.c)

/*
================
Sys_Init

Registers win_allowalttab, which win32/win_focus.c registers on Windows: the options menu shows it on every platform,
and only Windows acts on it, and nostdout. A dedicated server reads its console from stdin.
================
*/
void Sys_Init (void)
{
	win_allowalttab = Cvar_Get ("win_allowalttab", "1", CVAR_ARCHIVE);
	nostdout = Cvar_Get ("nostdout", "0", 0);
	console_closed = !dedicated->value;
	console_tty = isatty (STDIN_FILENO);
}

int Sys_ConsoleInputFd (void)
{
	if (console_closed || (console_tty && tcgetpgrp (STDIN_FILENO) != getpgrp ()))
		return -1;
	return STDIN_FILENO;
}

// the first line of console_buf, without its end, into line; false when no whole line is there
static qboolean Sys_ConsoleLine (char *line, int size)
{
	char	*end = memchr (console_buf, '\n', console_len);
	int		len, used;

	if (!end && console_len < (int)sizeof(console_buf) && !(console_closed && console_len))
		return false;		// wait for the rest of the line (a full buffer or the last line at the end are lines)
	len = end ? (int)(end - console_buf) : console_len;
	used = end ? len + 1 : len;
	if (len > size - 1)
		len = size - 1;
	memcpy (line, console_buf, len);
	line[len] = 0;
	if (len && line[len - 1] == '\r')
		line[len - 1] = 0;
	console_len -= used;
	memmove (console_buf, console_buf + used, console_len);
	return true;
}

/*
================
Sys_ConsoleInput

The next line typed on the dedicated server's console, NULL when there is none (empty lines are skipped)
================
*/
char *Sys_ConsoleInput (void)
{
	static char		line[256];
	struct pollfd	pfd;
	int				fd = Sys_ConsoleInputFd ();
	ssize_t			n;

	if (fd < 0 && !console_len)
		return NULL;
	if (fd >= 0 && !memchr (console_buf, '\n', console_len) && console_len < (int)sizeof(console_buf))
	{
		pfd.fd = fd;
		pfd.events = POLLIN;
		if (poll (&pfd, 1, 0) > 0)
		{
			n = read (fd, console_buf + console_len, sizeof(console_buf) - console_len);
			if (n > 0)
				console_len += (int)n;
			else if (n == 0 || (errno != EINTR && errno != EAGAIN))
				console_closed = true;
		}
	}
	while (Sys_ConsoleLine (line, sizeof(line)))
		if (line[0])
			return line;
	return NULL;
}

/*
================
Sys_ConsoleOutput

The console's text on stdout, as plain ASCII: the high bit of the console's coloured characters is cleared and
control characters other than newline and tab are left out
================
*/
void Sys_ConsoleOutput (char *string)
{
	char	text[1024];
	size_t	len, done;
	ssize_t	n;

	if (nostdout && nostdout->value)
		return;

	while (*string)
	{
		for (len = 0 ; *string && len < sizeof(text) ; string++)
		{
			text[len] = *string & 127;
			if (text[len] >= ' ' || text[len] == '\n' || text[len] == '\t')
				len++;
		}
		for (done = 0 ; done < len ; done += n)
		{
			n = write (STDOUT_FILENO, text + done, len - done);
			if (n < 0 && errno == EINTR)
				n = 0;
			else if (n <= 0)
				return;
		}
	}
}

/*
========================================================================

GAME LIBRARY

========================================================================
*/

static void	*game_library;

/*
=================
Sys_UnloadGame
=================
*/
void Sys_UnloadGame (void)
{
	if (game_library && dlclose (game_library))
		Com_Error (ERR_FATAL, "dlclose failed for the game library: %s", dlerror ());
	game_library = NULL;
}

/*
=================
Sys_GetGameExtensionBase

The extension entry point of the game library Sys_GetGameAPI loaded
=================
*/
kp_get_game_extension_base_t Sys_GetGameExtensionBase (void)
{
	kp_get_game_extension_base_t	get;

	if (!game_library)
		return NULL;
	*(void **)&get = dlsym (game_library, KP_GET_GAME_EXTENSION_BASE_NAME);
	return get;
}

/*
=================
Sys_GetGameAPI

Loads the game library from the game directories of the install (the current game's, then main), not from the home
folder: files are downloaded there, and a library from a server must not be run. There is no development lookup in
the current folder either.
=================
*/
game_export_t *Sys_GetGameAPI (game_import_t *parms)
{
	game_export_t	*(*GetGameAPI) (game_import_t *);
	char		name[MAX_OSPATH];
	char		*path = NULL;
	const char	*home = Sys_HomeDir ();
	size_t		homelen = strlen (home);

	if (game_library)
		Com_Error (ERR_FATAL, "Sys_GetGameAPI without Sys_UnloadingGame");

	while (!game_library)
	{
		path = FS_NextPath (path);
		if (!path)
			return NULL;		// couldn't find one anywhere
		if (homelen && !strncmp (path, home, homelen) && path[homelen] == '/')
			continue;
		if (strlen (path) + strlen (GAME_LIBRARY) + 2 >= sizeof(name))
			Sys_Error ("game directory path is too long to load %s from: \"%s\" (the limit is %i characters)",
				GAME_LIBRARY, path, (int)sizeof(name) - (int)strlen (GAME_LIBRARY) - 2);
		Com_sprintf (name, sizeof(name), "%s/%s", path, GAME_LIBRARY);
		if (!FS_CasePath (name))
			continue;
		game_library = dlopen (name, RTLD_NOW | RTLD_LOCAL);
		if (game_library)
			Com_DPrintf ("dlopen (%s)\n", name);
		else
			Com_Printf ("dlopen (%s) failed: %s\n", name, dlerror ());
	}

	*(void **)&GetGameAPI = dlsym (game_library, "GetGameAPI");
	if (!GetGameAPI)
	{
		Sys_UnloadGame ();
		return NULL;
	}

	return GetGameAPI (parms);
}

/*
========================================================================

SERVICES OF THE WINDOWS VERSION

========================================================================
*/

// nothing blocks switching away from the game
void Sys_AllowTaskSwitch (void)
{
}

/*
================
Sys_MicroSeconds

The monotonic clock in microseconds.
================
*/
double Sys_MicroSeconds (void)
{
	struct timespec	ts;

	clock_gettime (CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000000.0 + (double)ts.tv_nsec * 0.001;
}

/*
================
Sys_PhysicalMemory
================
*/
uint64_t Sys_PhysicalMemory (void)
{
	long		pages = sysconf (_SC_PHYS_PAGES);
	long		pagesize = sysconf (_SC_PAGESIZE);

	if (pages <= 0 || pagesize <= 0)
		return 0;
	return (uint64_t)pages * (uint64_t)pagesize;
}

/*
================
Sys_RandomBytes

From the kernel's random source (getrandom)
================
*/
void Sys_RandomBytes (void *buffer, size_t size)
{
	unsigned char	*p = buffer;
	ssize_t			n;

	while (size)
	{
		n = getrandom (p, size, 0);
		if (n < 0)
		{
			if (errno == EINTR)
				continue;
			Sys_Error ("getrandom: %s", strerror (errno));
		}
		p += n;
		size -= (size_t)n;
	}
}

/*
================
Sys_Setenv
================
*/
void Sys_Setenv (const char *name, const char *value)
{
	setenv (name, value, 1);
}

// the parental lock is a setting of the original Windows installer: off
int Sys_ParentalLock (char *password, int size)
{
	return 0;
}

/*
========================================================================

MAIN AND THE FRAME LOOP

========================================================================
*/

#ifdef KP_TIMEDEMO_UNCAPPED
static cvar_t	*timedemo_var;		// 1: the frame loop does not wait for the clock
#endif
static cvar_t	*sys_precise;		// 1: pace the frame loop with the monotonic clock (see the frame loop)
static cvar_t	*cpusleep;			// 1: the frame loop waits asleep, never spinning (lower CPU use; frames may start ~1 ms late)
double			cl_lag_msg_ms, cl_lag_late_ms;	// the frame trace's inputs (cl_sys.h)
int				cl_lag_waited;
double			cl_lag_loop_us[4];
int				Sys_FramePaced;		// set by the frame loop while it paces frames itself (cl_sys.h)
double			sys_frame_exact_ms;	// the time of this pass of the frame loop from the microsecond clock (the engine's own time is whole milliseconds)

/*
==================
main

The frame loop is Windows' (win32/sys_win.c), with the same waits: a minimised window sleeps 1 ms per pass; a
dedicated server does not wait here, it runs the frame with the time that passed (0 ms included) and waits in NET_Sleep
(SV_Frame) for a datagram, a console line or its next frame; a download is not paced; sys_precisetiming paces to the
frame rate limit, sleeping for the long part and spinning for the last 2 ms (cpusleep 1: sleeping to the end);
otherwise the loop waits for the millisecond clock to move.
==================
*/
int main (int argc, char **argv)
{
	int		time, oldtime, newtime;

	Sys_InstallCrashHandler ();		// crash reports, signals (sys_signal.c)

	Qcommon_Init (argc, argv);
#ifdef KP_TIMEDEMO_UNCAPPED
	timedemo_var = Cvar_Get ("timedemo", "0", 0);
#endif
	sys_precise = Cvar_Get ("sys_precisetiming", "1", CVAR_ARCHIVE);
	cpusleep = Cvar_Get ("cpusleep", "0", CVAR_ARCHIVE);		// as the community patch's "lower cpu usage"
	oldtime = Sys_Milliseconds ();

	while (1)
	{
		double	loop_top = Sys_MicroSeconds ();
		double	lag_t0 = loop_top;

		if (Sys_QuitSignal ())
		{
			Com_Printf ("Signal %d: quitting\n", Sys_QuitSignal ());
			Com_Quit ();
		}

		// if at a full screen console, don't update unless needed
		if (Minimized)
		{
			Sys_SleepMs (1);
			lag_t0 = Sys_MicroSeconds ();
		}

		VID_PumpEvents ();
		cl_lag_loop_us[0] = loop_top;
		cl_lag_loop_us[1] = lag_t0;
		cl_lag_loop_us[2] = Sys_MicroSeconds ();
		perf_pump_us += cl_lag_loop_us[2] - lag_t0;
		cl_lag_msg_ms = (cl_lag_loop_us[2] - lag_t0) * 0.001;		// event pump time (read by the frame trace)

		if (dedicated && dedicated->value)
		{
			// a dedicated server waits in NET_Sleep (SV_Frame) for a datagram, a console line or its next frame
			Sys_FramePaced = 0;
			newtime = Sys_Milliseconds ();
			time = newtime - oldtime;
		}
		else
#ifdef KP_TIMEDEMO_UNCAPPED
		// during a timedemo, do not wait for the millisecond clock to tick (that caps the frame rate at 1000 fps and
		// makes the benchmark measure the wait); the engine still gets at least 1 ms per frame
		if (timedemo_var && timedemo_var->value)
		{
			newtime = Sys_Milliseconds ();
			time = newtime - oldtime;
			if (time < 1)
				time = 1;
		}
		else
#endif
		if (!(dedicated && dedicated->value) && CL_DownloadActive ())
		{
			// while a download runs the loop is not paced to the frame rate (not limited by cl_maxfps or vsync)
			Sys_FramePaced = 0;
			Sys_SleepMs (1);
			newtime = Sys_Milliseconds ();
			time = newtime - oldtime;
			if (time < 1)
				time = 1;
		}
		else
		if (sys_precise && sys_precise->value && !(dedicated && dedicated->value) && !Minimized)
		{
			// precise pacing: wait on the microsecond clock until the next frame is due (cl_maxfps, 0 = no limit),
			// sleeping for the long part and spinning only for the last ~2 ms. The engine's own time stays whole
			// milliseconds, so a frame may see 0 ms pass at more than 1000 fps; on average it is exact.
			static double	next_due;
			double			now, interval = 0;
			float			fps = CL_FrameRateLimit ();		// cl_maxfps, or r_maxfps with cl_async

			if (fps > 0)
				interval = 1000000.0 / fps;
			now = Sys_MicroSeconds ();
			if (interval > 0)
			{
				cl_lag_waited = now < next_due;
				while (now < next_due)
				{
					if (next_due - now > 2000 || cpusleep->value)
						Sys_SleepMs (1);
					now = Sys_MicroSeconds ();
				}
				cl_lag_late_ms = cl_lag_waited ? (now - next_due) * 0.001 : 0;		// how late the pacing wait woke up
				next_due += interval;
				if (now > next_due)			// fell behind (a hitch, a load): do not try to catch up
					next_due = now + interval;
			}
			Sys_FramePaced = 1;
			newtime = Sys_Milliseconds ();
			time = newtime - oldtime;
		}
		else
		{
			Sys_FramePaced = 0;
			do
			{
				newtime = Sys_Milliseconds ();
				time = newtime - oldtime;
				if (time < 1 && cpusleep && cpusleep->value)
					Sys_SleepMs (1);		// cpusleep 1: wait for the next millisecond asleep, not spinning
			} while (time < 1);
		}

		{
			static double	old_us;
			double			us = Sys_MicroSeconds ();

			sys_frame_exact_ms = old_us ? (us - old_us) * 0.001 : time;
			old_us = us;
			cl_lag_loop_us[3] = us;		// the wait for the frame's time is over
		}

		Qcommon_Frame (time);

		oldtime = newtime;
	}

	// never gets here
	return 0;
}
