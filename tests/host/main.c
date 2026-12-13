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
// kphost, the headless test host: the engine's client and server in one process on a virtual clock, with the null
// renderer, the null sound device, the packet queue and the stub game (tests/README.md, "The headless test host")
#include "../../server/server.h"
#include "host.h"

#define MAX_ENGINE_ARGS	64
#define MAX_AT			32

// the frame loop's values the client reads (cl_main.c)
int		Sys_FramePaced = 1;
double	sys_frame_exact_ms;
double	cl_lag_msg_ms, cl_lag_late_ms, cl_lag_loop_us[4];
int		cl_lag_waited;

typedef struct
{
	int		frame;
	char	*command;
} at_t;

static char		*home, *demo;
static char		*engine_argv[MAX_ENGINE_ARGS];
static int		engine_argc;
static at_t		at[MAX_AT];
static int		num_at;
static int		msec = 10, max_frames = 100000;
static FILE		*digest, *trace, *configstrings, *clrec;
static qboolean	demo_started, demo_ended;

static void Usage (void)
{
	fprintf (stderr, "usage, from the game folder:\n"
		"  kphost --home DIR [--msec N] [--frames N] [--digest FILE] [--trace FILE] [--configstrings FILE]\n"
		"         [--clrec FILE] [--demo NAME] [--at FRAME COMMAND]... [+engine command line]\n");
	exit (2);
}

static FILE *OpenOut (const char *path)
{
	FILE	*f = fopen (path, "w");

	if (!f)
	{
		fprintf (stderr, "kphost: cannot write %s\n", path);
		exit (2);
	}
	return f;
}

// appends arguments, up to a NULL, to the engine's command line
static void AddArgs (char *arg, ...)
{
	va_list	ap;

	va_start (ap, arg);
	for (; arg; arg = va_arg (ap, char *))
	{
		if (engine_argc == MAX_ENGINE_ARGS - 1)
			Usage ();
		engine_argv[engine_argc++] = arg;
	}
	va_end (ap);
}

static void Options (int argc, char **argv)
{
	int		i;

	for (i = 1; i < argc && argv[i][0] != '+'; i++)
	{
		if (!strcmp (argv[i], "--home") && i + 1 < argc)
			home = argv[++i];
		else if (!strcmp (argv[i], "--msec") && i + 1 < argc)
			msec = atoi (argv[++i]);
		else if (!strcmp (argv[i], "--frames") && i + 1 < argc)
			max_frames = atoi (argv[++i]);
		else if (!strcmp (argv[i], "--digest") && i + 1 < argc)
			digest = OpenOut (argv[++i]);
		else if (!strcmp (argv[i], "--trace") && i + 1 < argc)
			trace = OpenOut (argv[++i]);
		else if (!strcmp (argv[i], "--configstrings") && i + 1 < argc)
			configstrings = OpenOut (argv[++i]);
		else if (!strcmp (argv[i], "--clrec") && i + 1 < argc)
			clrec = OpenOut (argv[++i]);
		else if (!strcmp (argv[i], "--demo") && i + 1 < argc)
			demo = argv[++i];
		else if (!strcmp (argv[i], "--at") && i + 2 < argc && num_at < MAX_AT)
		{
			at[num_at].frame = atoi (argv[++i]);
			at[num_at++].command = argv[++i];
		}
		else
			Usage ();
	}
	if (!home || msec < 1 || max_frames < 1)
		Usage ();

	// the engine's command line: no sockets; the log's records carry real time, so they stay off the console, which the
	// null renderer draws; a demo ends at its end instead of holding its last frame
	AddArgs (argv[0], "+set", "noudp", "1", "+set", "con_loglevel", "warn", "+set", "cl_demowait", "0", NULL);
	for (; i < argc; i++)
		AddArgs (argv[i], NULL);
	if (demo)
		AddArgs ("+demomap", demo, NULL);
	engine_argv[engine_argc] = NULL;
}

// after each frame: false when the run failed
static qboolean CheckFrame (int frame)
{
	if (configstrings && Host_ClientActive ())
	{
		Host_WriteConfigstrings (configstrings);
		fclose (configstrings);
		configstrings = NULL;
	}

	// the demo server opens the file when the client asks for the game, and closes it at the file's end
	if (!demo || demo_ended)
		return true;
	if (sv.state == ss_demo && sv.demofile)
		demo_started = true;
	else if (sv.state == ss_demo && demo_started)
	{
		// leave as a player would
		demo_ended = true;
		Cbuf_AddText ("quit\n");
	}
	else if (demo_started)
	{
		fprintf (stderr, "kphost: the demo stopped before its end (frame %d)\n", frame);
		return false;
	}
	return true;
}

// the frames, until Sys_Quit; false when the run failed first
static qboolean Run (void)
{
	int		frame, i;

	Qcommon_Init (engine_argc, engine_argv);

	for (frame = 1; frame <= max_frames; frame++)
	{
		for (i = 0; i < num_at; i++)
			if (at[i].frame == frame)
			{
				Cbuf_AddText (at[i].command);
				Cbuf_AddText ("\n");
			}

		host_time += msec;
		sys_frame_exact_ms = msec;
		Qcommon_Frame (msec);
		Clrec_Tick ();
		if (!CheckFrame (frame))
			return false;
	}

	fprintf (stderr, "kphost: no end after %d frames\n", max_frames);
	return false;
}

int main (int argc, char **argv)
{
	Options (argc, argv);
	Host_SetHome (home);
	Null_SetOutput (digest, trace);
	if (clrec)
		Clrec_Open (clrec);

	if (!setjmp (host_quit))
		return Run () ? 0 : 1;

	if (digest)
		fclose (digest);
	if (trace)
		fclose (trace);
	if (configstrings)
		fclose (configstrings);
	if (clrec)
	{
		Clrec_Close ();
		fclose (clrec);
	}
	if (demo && !demo_ended)
	{
		fprintf (stderr, "kphost: quit before the demo's end\n");
		return 1;
	}
	return 0;
}
