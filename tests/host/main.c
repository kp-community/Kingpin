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
// renderer, the null sound device, the packet queue and the stub game (tests/README.md, "The headless test host"). In
// server mode (--server) a dedicated server with scripted clients (tests/README.md, "The server scenarios").
#include "../../server/server.h"
#include "../server/svclient.h"
#include "host.h"

#include <limits.h>
#include <stdint.h>

#define SERVER_ADDRESS	"10.0.0.254:27910"	// where the scripted clients send
#define SERVER_LATE		60000		// milliseconds past its end after which a server scenario fails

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

static char		*home, *demo, *scene_map;
static char		*scene, *scene_cl;		// the scene file's text, and a copy its cl lines' commands point into
static qboolean	casepath_test;
static const char	*loader_cases, *loader_out, *loader_group, *loader_only;	// --loader-cases and its options
static char		**engine_argv;			// the engine's command line, and a NULL (AddArgs)
static int		engine_argc;
static at_t		*at;					// in server mode: the operator's lines, at milliseconds
static int		num_at, next_at;
static int		msec = 10, max_frames = 100000;
static int		stall;					// host_stall: the milliseconds the next frame's clock moves on besides msec
static FILE		*configstrings, *clrec, *svrec;
static qboolean	demo_started, demo_ended;
static qboolean	server, wake_events, trace_off;
static qboolean	sv_lines;				// the server scenario has sv lines (for the stub game)
static char		*game_library;			// in server mode: the game library to play in place of the stub game
static int		server_end;				// when the server scenario ends (its end line)
static int		sockets;				// the most sockets the process held in server mode
static const char	*assets_spec;	// the server scenario's assets line: the host's asset sources (loaders/assets.c)
static char		**sets;					// the server scenario's set lines: name, value
static int		num_sets;

static void Usage (void)
{
	fprintf (stderr, "usage, from the game folder:\n"
		"  kphost --home DIR [--msec N] [--frames N] [--configstrings FILE]\n"
		"         [--clrec FILE] [--casepath-test] [--demo NAME | --scene FILE] [--at FRAME COMMAND]...\n"
		"         [+engine command line]\n"
		"  kphost --home DIR --server FILE [--svrec FILE] [--wake every|events]\n"
		"         [--trace on|off] [--game-library FILE] [+engine command line]\n"
		"  kphost --home DIR --loader-cases FILE --loader-out FILE [--loader-group NAME] [--loader-only CASE]\n");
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

// array resized for count elements of size bytes; the host exits when there is no memory for them
void *Host_Realloc (void *array, size_t count, size_t size)
{
	void	*resized = count <= SIZE_MAX / size ? realloc (array, count * size) : NULL;

	if (!resized)
	{
		fprintf (stderr, "kphost: no memory for %zu elements of %zu bytes\n", count, size);
		exit (2);
	}
	return resized;
}

static void AddAt (int frame, char *command)
{
	at = Host_Realloc (at, (size_t)num_at + 1, sizeof(*at));
	at[num_at].frame = frame;
	at[num_at++].command = command;
}

// reads a scene or a server scenario into scene, and into scene_cl, the copy its lines are cut in
static void ReadText (const char *path)
{
	FILE	*f = fopen (path, "rb");
	long	len;

	if (f && !fseek (f, 0, SEEK_END) && (len = ftell (f)) >= 0 && !fseek (f, 0, SEEK_SET))
	{
		scene = Host_Realloc (NULL, (size_t)len + 1, 1);
		scene_cl = Host_Realloc (NULL, (size_t)len + 1, 1);
		if (fread (scene, 1, (size_t)len, f) != (size_t)len)
			len = -1;
	}
	else
		len = -1;
	if (f)
		fclose (f);
	if (len < 0)
	{
		fprintf (stderr, "kphost: cannot read %s\n", path);
		exit (2);
	}
	scene[len] = 0;
	memcpy (scene_cl, scene, len + 1);
}

// the next line of scene_cl at *s, cut out and without its leading blanks; NULL at the end
static char *NextLine (char **s)
{
	char	*line = *s, *next;

	if (!*line)
		return NULL;
	for (next = line; *next && *next != '\r' && *next != '\n'; next++)
		;
	if (*next == '\r')
		*next++ = 0;
	if (*next == '\n')
		*next++ = 0;
	*s = next;
	while (*line == ' ' || *line == '\t')
		line++;
	return line;
}

// a scene file (tests/README.md, "The client scenes"): its map, its frames and its cl lines, the commands the client
// runs before a frame; the stub game reads its sv lines (Host_Scene)
static void ReadScene (const char *path)
{
	char	*s, *line, *word, *end;
	int		n;
	long	frame;

	ReadText (path);
	for (s = scene_cl, n = 1; (line = NextLine (&s)); n++)
	{
		if (!*line || *line == '#' || !strncmp (line, "sv ", 3))
			continue;
		for (word = line; *word && *word != ' ' && *word != '\t'; word++)
			;
		frame = strtol (word, &end, 10);
		if (!strncmp (line, "cl ", 3) && frame > 0 && frame < INT_MAX && (*end == ' ' || *end == '\t'))
		{
			while (*end == ' ' || *end == '\t')
				end++;
			AddAt ((int)frame, end);
		}
		else if (!strncmp (line, "frames ", 7) && frame > 0 && frame < INT_MAX && !*end)
			AddAt ((int)frame + 1, "quit");
		else if (!strncmp (line, "map ", 4) && line[4])
			scene_map = line + 4;
		else
		{
			fprintf (stderr, "kphost: %s line %d: not a scene line: %s\n", path, n, line);
			exit (2);
		}
	}
	if (!scene_map)
	{
		fprintf (stderr, "kphost: %s names no map\n", path);
		exit (2);
	}
}

// the next word at *s, cut out; *s is left at the word after it ("" at the line's end)
static char *Word (char **s)
{
	char	*word = *s;

	while (**s && **s != ' ' && **s != '\t')
		(*s)++;
	if (**s)
		*(*s)++ = 0;
	while (**s == ' ' || **s == '\t')
		(*s)++;
	return word;
}

// a word that is a number from 0 to INT_MAX
static qboolean Number (const char *word, int *v)
{
	char	*end;
	long	n = strtol (word, &end, 10);

	*v = (int)n;
	return word[0] >= '0' && word[0] <= '9' && !*end && n <= INT_MAX;
}

// a scripted client: "client N ADDRESS QPORT JOIN LEAVE INPUT [OPTION...]", the input file in the scenario's folder;
// the options are those of Svclient_Option (svclient.c)
static qboolean AddClient (const char *path, char *line)
{
	char		*address, *input, file[1024], error[sizeof(file) + 128];
	const char	*slash = strrchr (path, '/');
	int			number, qport, join, leave;

	if (!Number (Word (&line), &number))
		return false;
	address = Word (&line);
	if (!Number (Word (&line), &qport) || !Number (Word (&line), &join) || !Number (Word (&line), &leave))
		return false;
	input = Word (&line);
	if (!input[0])
		return false;
	if (snprintf (file, sizeof(file), "%.*s%s", slash ? (int)(slash - path + 1) : 0, path, input) >= (int)sizeof(file))
	{
		fprintf (stderr, "kphost: %s: the path of %s is too long\n", path, input);
		exit (2);
	}
	if (!Svclient_Add (number, address, qport, file, join, leave, error, sizeof(error)))
	{
		fprintf (stderr, "kphost: %s: %s\n", path, error);
		exit (2);
	}
	while (*line)
		if (!Svclient_Option (number, Word (&line)))
			return false;
	return true;
}

// the lines of a server scenario, each read by its verb's function: *line is what follows the verb, and is what is left of it
// after the function (what a line has beyond its words is an error); false: not a line of that verb

static qboolean ReadMap (const char *path, char **line)
{
	if (!(*line)[0])
		return false;
	scene_map = Word (line);
	return true;
}

static qboolean ReadSet (const char *path, char **line)
{
	char	*name, *value;

	if (!(name = Word (line))[0] || !(value = Word (line))[0])
		return false;
	sets = Host_Realloc (sets, ((size_t)num_sets + 1) * 2, sizeof(*sets));
	sets[num_sets * 2] = name;
	sets[num_sets++ * 2 + 1] = value;
	return true;
}

static qboolean ReadAssets (const char *path, char **line)
{
	if (!(*line)[0])
		return false;
	assets_spec = Word (line);
	return true;
}

static qboolean ReadOp (const char *path, char **line)
{
	int		time;

	if (!Number (Word (line), &time) || !(*line)[0] || (num_at && time < at[num_at - 1].frame))
		return false;
	AddAt (time, *line);
	*line = "";
	return true;
}

static qboolean ReadEnd (const char *path, char **line)
{
	int		time;

	if (!Number (Word (line), &time) || time <= 0)
		return false;
	server_end = time;
	return true;
}

static qboolean ReadClient (const char *path, char **line)
{
	if (!AddClient (path, *line))
		return false;
	*line = "";
	return true;
}

static qboolean ReadNet (const char *path, char **line)
{
	if (!Host_Impair (*line))
		return false;
	*line = "";
	return true;
}

static const struct
{
	const char	*verb;
	qboolean	(*Read) (const char *path, char **line);
} server_verbs[] = {
	{"map", ReadMap}, {"set", ReadSet}, {"assets", ReadAssets}, {"op", ReadOp}, {"end", ReadEnd}, {"client", ReadClient},
	{"net", ReadNet}
};

// a server scenario (tests/README.md, "The server scenarios"): its map, its settings, its scripted clients, the
// operator's lines and its end; the stub game reads its sv lines (Host_Scene), svplay.py its expect and file lines
static void ReadServer (const char *path)
{
	char		*s, *line, *verb;
	int			i, n;
	netadr_t	adr;

	ReadText (path);
	for (s = scene_cl, n = 1; (line = NextLine (&s)); n++)
	{
		if (!strncmp (line, "sv ", 3))
			sv_lines = true;
		if (!*line || *line == '#' || !strncmp (line, "sv ", 3) || !strncmp (line, "expect ", 7)
			|| !strncmp (line, "file ", 5))
			continue;
		verb = Word (&line);
		for (i = 0; i < (int)(sizeof(server_verbs) / sizeof(server_verbs[0])); i++)
			if (!strcmp (verb, server_verbs[i].verb))
				break;
		if (i == (int)(sizeof(server_verbs) / sizeof(server_verbs[0])) || !server_verbs[i].Read (path, &line))
			line = verb;
		if (*line)
		{
			fprintf (stderr, "kphost: %s line %d: not a server scenario line: %s\n", path, n, line);
			exit (2);
		}
	}
	if (!scene_map || !server_end || (num_at && at[num_at - 1].frame >= server_end))
	{
		fprintf (stderr, "kphost: %s names no map or no end, or an operator's line after its end\n", path);
		exit (2);
	}
	AddAt (server_end, "quit");
	NET_StringToAdr (SERVER_ADDRESS, &adr);
	Svclient_SetServer (adr);
}

const char *Host_Scene (void)
{
	return scene;
}

char *Host_ConsoleInput (void)
{
	if (server && next_at < num_at && at[next_at].frame <= host_time)
		return at[next_at++].command;
	return NULL;
}

int Host_Traced (void)
{
	return server && !trace_off;
}

const char *Host_GameLibrary (void)
{
	return game_library;
}

// appends arguments, up to a NULL, to the engine's command line, which grows with them and ends with a NULL
static void AddArgs (char *arg, ...)
{
	va_list	ap;

	va_start (ap, arg);
	for (; arg; arg = va_arg (ap, char *))
	{
		engine_argv = Host_Realloc (engine_argv, (size_t)engine_argc + 2, sizeof(*engine_argv));
		engine_argv[engine_argc++] = arg;
		engine_argv[engine_argc] = NULL;
	}
	va_end (ap);
}

static void Options (int argc, char **argv)
{
	int		i, n;

	for (i = 1; i < argc && argv[i][0] != '+'; i++)
	{
		if (!strcmp (argv[i], "--home") && i + 1 < argc)
			home = argv[++i];
		else if (!strcmp (argv[i], "--msec") && i + 1 < argc)
			msec = atoi (argv[++i]);
		else if (!strcmp (argv[i], "--frames") && i + 1 < argc)
			max_frames = atoi (argv[++i]);
		else if (!strcmp (argv[i], "--configstrings") && i + 1 < argc)
			configstrings = OpenOut (argv[++i]);
		else if (!strcmp (argv[i], "--clrec") && i + 1 < argc)
			clrec = OpenOut (argv[++i]);
		else if (!strcmp (argv[i], "--casepath-test"))
			casepath_test = true;
		else if (!strcmp (argv[i], "--loader-cases") && i + 1 < argc)
			loader_cases = argv[++i];
		else if (!strcmp (argv[i], "--loader-out") && i + 1 < argc)
			loader_out = argv[++i];
		else if (!strcmp (argv[i], "--loader-group") && i + 1 < argc)
			loader_group = argv[++i];
		else if (!strcmp (argv[i], "--loader-only") && i + 1 < argc)
			loader_only = argv[++i];
		else if (!strcmp (argv[i], "--demo") && i + 1 < argc)
			demo = argv[++i];
		else if (!strcmp (argv[i], "--scene") && i + 1 < argc && !scene)
			ReadScene (argv[++i]);
		else if (!strcmp (argv[i], "--server") && i + 1 < argc && !scene && !num_at)
		{
			server = true;
			ReadServer (argv[++i]);
		}
		else if (!strcmp (argv[i], "--svrec") && i + 1 < argc)
			svrec = OpenOut (argv[++i]);
		else if (!strcmp (argv[i], "--wake") && i + 1 < argc && (!strcmp (argv[i + 1], "every")
			|| !strcmp (argv[i + 1], "events")))
			wake_events = !strcmp (argv[++i], "events");
		else if (!strcmp (argv[i], "--trace") && i + 1 < argc && server && (!strcmp (argv[i + 1], "on")
			|| !strcmp (argv[i + 1], "off")))
			trace_off = !strcmp (argv[++i], "off");
		else if (!strcmp (argv[i], "--game-library") && i + 1 < argc && server)
			game_library = argv[++i];
		else if (!strcmp (argv[i], "--at") && i + 2 < argc && !server)
		{
			AddAt (atoi (argv[i + 1]), argv[i + 2]);
			i += 2;
		}
		else
			Usage ();
	}
	if (!home || msec < 1 || max_frames < 1 || (demo && scene) || (server && (clrec || configstrings))
		|| (svrec && !server) || (loader_cases && (!loader_out || demo || scene || server)) || (loader_out && !loader_cases))
		Usage ();
	if (game_library && sv_lines)
	{
		fprintf (stderr, "kphost: the scenario's sv lines drive the stub game, not %s\n", game_library);
		exit (2);
	}

	// the engine's command line: no sockets; the log's records carry real time, so they stay off the console, which the
	// null renderer draws; a demo ends at its end instead of holding its last frame; the server's random numbers repeat;
	// the join-server menu neither asks the master server nor reads the base folder's server list, which name hosts
	// outside the machine
	AddArgs (argv[0], "+set", "noudp", "1", "+set", "con_loglevel", "warn", "+set", "cl_demowait", "0", "+set", "sv_seed", "1",
		"+set", "cl_master", "\"\"", "+set", "cl_serverlist", "\"\"", NULL);
	// server mode: a dedicated server that is not public, so it opens no socket of its own (GameSpy's)
	if (server)
		AddArgs ("+set", "dedicated", "1", "+set", "public", "0", NULL);
	for (n = 0; n < num_sets; n++)
		AddArgs ("+set", sets[n * 2], sets[n * 2 + 1], NULL);
	for (; i < argc; i++)
		AddArgs (argv[i], NULL);
	if (demo)
		AddArgs ("+demomap", demo, NULL);
	if (scene)
		AddArgs ("+map", scene_map, NULL);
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

// moves the virtual clock to ms and sets curtime, the netchan's clock, from it, as the engine's main loop does before
// each frame
static void SetClock (int ms)
{
	host_time = ms;
	Sys_Milliseconds ();
}

// starts the engine; a scenario with an assets line has the host's asset sources registered first, so that the start-up's
// assemblies lay them down
static void StartEngine (void)
{
	if (assets_spec)
	{
		Assets_SetSpec (assets_spec);
		Assets_Register ();
	}
	Qcommon_Init (engine_argc, engine_argv);
	if (assets_spec)
		Assets_AddCommands ();		// the client's renderer adds them in a scene; a server has none (host_assets, host_reassemble, host_look)
}

// host_stall MS: the next frame's clock is MS milliseconds later than msec would make it, as a process blocked that long
// (in a map load, in a debugger) finds when it runs again; the frame itself still runs msec of game time
static void Host_Stall_f (void)
{
	int		ms;

	if (Cmd_Argc () != 2 || !Number (Cmd_Argv (1), &ms) || ms < 1 || ms > 600000)
	{
		Com_Printf ("usage: host_stall MS (1 to 600000)\n");
		return;
	}
	stall = ms;
	Com_Printf ("host_stall %d\n", ms);
}

// the frames, until Sys_Quit; false when the run failed first
static qboolean Run (void)
{
	int		frame, i;

	StartEngine ();
	Cmd_AddCommand ("host_stall", Host_Stall_f);

	for (frame = 1; frame <= max_frames; frame++)
	{
		for (i = 0; i < num_at; i++)
			if (at[i].frame == frame)
			{
				Cbuf_AddText (at[i].command);
				Cbuf_AddText ("\n");
			}

		SetClock (host_time + msec + stall);
		stall = 0;
		sys_frame_exact_ms = msec;
		Qcommon_Frame (msec);
		Clrec_Tick ();
		if (!CheckFrame (frame))
			return false;
	}

	fprintf (stderr, "kphost: no end after %d frames\n", max_frames);
	return false;
}

/*
Server mode: the wakes until Sys_Quit (the scenario's end); false when the run failed first. Before each wake the
scripted clients send what is due, and the server reads it in the wake. With --wake every the server wakes every
millisecond, the nearest picture of the dedicated server's own loop; with --wake events only when a client sends, an
operator's line, the next held datagram (Host_NextHeld), the next server frame (SV_Frame's sv.time) or a KPNP connection's
next datagram (SV_KpnpSleep, as the dedicated server's sleep) is due, or a command waits in the command buffer (a line a
map change deferred, which a client's begin releases), so that it runs when --wake every runs it.
*/
// at an exit inside a server frame (Sys_Error): the server log gets what the frame sent and printed
static void EndHeldFrame (void)
{
	Host_HoldFrame (false);
}

static qboolean RunServer (void)
{
	int		now = 0, next, due, held, check = 0;

	atexit (EndHeldFrame);
	StartEngine ();
	for (;;)
	{
		next = now + 1;
		if (wake_events && svs.initialized)
		{
			due = (int)sv.time - svs.realtime;
			next = now + SV_KpnpSleep (due < 1 ? 1 : due > 100 ? 100 : due);	// sooner when a KPNP connection is due
			if (Svclient_NextDue () < next)
				next = Svclient_NextDue ();
			if (Host_NextHeld () < next)
				next = Host_NextHeld ();
			if (next_at < num_at && at[next_at].frame < next)
				next = at[next_at].frame;
			if (Cbuf_Pending ())
				next = now + 1;
			if (next <= now)
				next = now + 1;
		}
		if (next > server_end + SERVER_LATE)
		{
			fprintf (stderr, "kphost: no end %d milliseconds after the scenario's\n", SERVER_LATE);
			return false;
		}

		SetClock (next);
		Svrec_Wake (next, next - now);
		Host_Release (next);
		Svclient_Frame (next);
		Host_HoldFrame (true);
		Qcommon_Frame (next - now);
		Host_HoldFrame (false);
		Svrec_State ();
		now = next;
		if (now >= check)
		{
			// a server opens its sockets at a map and closes them when it quits, so they are looked for each second
			held = Host_OpenSockets ();
			sockets = held > sockets ? held : sockets;
			check = now + 1000;
		}
	}
}

// after a server scenario: false when it opened a socket
static qboolean EndServer (void)
{
	int		held;

	Host_HoldFrame (false);		// the frame that quit
	held = Host_OpenSockets ();

	sockets = held > sockets ? held : sockets;
	Svclient_Shutdown ();
	if (svrec)
	{
		Svrec_Close ();
		fclose (svrec);
	}
	if (sockets)
		fprintf (stderr, "kphost: server mode opened %d sockets\n", sockets);
	return !sockets;
}

static const host_test_extension_t	test_extension = { HOST_TEST_MAGIC };

int main (int argc, char **argv)
{
	Options (argc, argv);
	SV_RegisterExtension (HOST_TEST_EXTENSION, &test_extension);
	Host_SetHome (home);
	if (casepath_test)
		return Host_CasePathThreads (home) ? 1 : 0;
	if (loader_cases)
	{
		Qcommon_Init (engine_argc, engine_argv);
		return Loader_RunCases (loader_cases, loader_out, loader_group, loader_only);
	}
	if (clrec)
		Clrec_Open (clrec);
	if (svrec)
		Svrec_Open (svrec, wake_events ? "events" : "every");

	if (!setjmp (host_quit))
		return (server ? RunServer () : Run ()) ? 0 : 1;

	if (server)
		return EndServer () ? 0 : 1;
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
