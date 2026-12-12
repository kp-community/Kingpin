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
 * main.c: kpreplay, the replay host. It plays a renderer recording (refrec.h) into a renderer library and writes the
 * hash lines of the frames it is asked for to <out>/shots.txt, after a header that says what they are valid for.
 *
 *   kpreplay --renderer LIB --recording FILE --game DIR --out DIR [--frames N,N...] [--count-all] [--pictures]
 *            [--set NAME VALUE]... [--gl-driver LIB] [--show-window] [--guard] [--data any]
 *
 * Shots are world frame numbers, counted from 1 after each BeginRegistration (--count-all: every EndFrame from the
 * start). Files come from DIR/main: its paks, then its loose files. A recording with data lines plays only on that data
 * (the paks it lists with their hashes and no other, and only the loose files it lists, with their hashes); otherwise
 * the play is skipped (exit 7) and the files that differ are listed, unless --data any. Cvars answer as the engine did,
 * --set last wins; --gl-driver is the OpenGL library the renderer loads and the shots are read from. --guard: refdef_t
 * and the entities end at a no-access page, and the entities' anim bytes are poisoned unless the session declares them.
 * The renderer's window stays hidden and takes no focus (--show-window shows it). <out> also gets replay.log (what the
 * renderer printed, the mismatches) and gamedir/ (the renderer's FS_Gamedir).
 *
 * Exit: 0 played as recorded, 1 return values or files differ from the recording's, 2 usage, 3 fatal Sys_Error,
 * 4 an ERR_DROP the recording does not have, 5 Init failed, 6 a fault, 7 skipped (the game folder holds other data).
 */
#include <stdlib.h>
#include "kpreplay.h"
#include "../../qcommon/sha256.h"

options_t	opt;
counts_t	counts;

static void Usage (void)
{
	fprintf (stderr, "usage: kpreplay --renderer LIB --recording FILE --game DIR --out DIR [--frames N,N...] [--count-all]\n"
		"         [--pictures] [--set NAME VALUE]... [--gl-driver LIB] [--show-window] [--guard] [--data any]\n");
	exit (REPLAY_USAGE);
}

static void ReadFrames (const char *list)
{
	char	buf[4096], *p;

	snprintf (buf, sizeof (buf), "%s", list);
	for (p = strtok (buf, ", "); p && opt.num_frames < MAX_SHOTS; p = strtok (NULL, ", "))
		opt.frames[opt.num_frames++] = atoi (p);
}

static void ParseArgs (int argc, char **argv)
{
	int	i;

	for (i = 1; i < argc; i++)
	{
		if (!strcmp (argv[i], "--renderer") && i + 1 < argc)
			opt.renderer = argv[++i];
		else if (!strcmp (argv[i], "--recording") && i + 1 < argc)
			opt.recording = argv[++i];
		else if (!strcmp (argv[i], "--game") && i + 1 < argc)
			opt.game = argv[++i];
		else if (!strcmp (argv[i], "--out") && i + 1 < argc)
			opt.out = argv[++i];
		else if (!strcmp (argv[i], "--frames") && i + 1 < argc)
			ReadFrames (argv[++i]);
		else if (!strcmp (argv[i], "--set") && i + 2 < argc)
		{
			Imp_AddSet (argv[i + 1], argv[i + 2]);
			i += 2;
		}
		else if (!strcmp (argv[i], "--gl-driver") && i + 1 < argc)
			opt.gl_driver = argv[++i];
		else if (!strcmp (argv[i], "--count-all"))
			opt.count_all = true;
		else if (!strcmp (argv[i], "--pictures"))
			opt.pictures = true;
		else if (!strcmp (argv[i], "--show-window"))
			opt.show_window = true;
		else if (!strcmp (argv[i], "--guard"))
			opt.guard = true;
		else if (!strcmp (argv[i], "--data") && i + 1 < argc && !strcmp (argv[i + 1], "any"))
		{
			opt.data_any = true;
			i++;
		}
		else
			Usage ();
	}
	if (!opt.renderer || !opt.recording || !opt.game || !opt.out)
		Usage ();
}

// creates the folder and the ones above it
static void MakeDirs (const char *path)
{
	char	buf[MAX_PATH_TEXT], *s, c;

	snprintf (buf, sizeof (buf), "%s", path);
	if (!buf[0])
		return;
	for (s = buf + 1; ; s++)
	{
		if (*s && *s != '/' && *s != '\\')
			continue;
		c = *s;
		*s = 0;
		if (!(s - buf == 2 && buf[1] == ':'))		// not a drive letter alone
			Host_Mkdir (buf);
		if (!c)
			break;
		*s = c;
	}
}

// what the hash lines are valid for: the recording, the environment, the sets
static void WriteHeader (rr_buf_t *b)
{
	const char	*gl_renderer, *gl_version;
	const char	*threads = getenv ("LP_NUM_THREADS"), *width = getenv ("LP_NATIVE_VECTOR_WIDTH");
	const char	*caps = getenv ("GALLIUM_OVERRIDE_CPU_CAPS");
	char		hex[SHA256_HEX] = "?", *recording;
	int			size;

	recording = Rec_ReadFile (opt.recording, &size);
	if (recording)
		SHA256_Of (recording, (size_t)size, hex);
	free (recording);
	RR_Printf (b, "recording sha256=%s\n", hex);
	Host_GLStrings (&gl_renderer, &gl_version);
	RR_Printf (b, "env os=%s gl_renderer=", host_os);
	RR_PutString (b, gl_renderer);
	RR_Printf (b, " gl_version=");
	RR_PutString (b, gl_version);
	RR_Printf (b, " lp_threads=%s vector_width=%s cpu_caps=%s\n", threads ? threads : "-", width ? width : "-",
		caps ? caps : "-");
	Imp_WriteSets (b);
}

static void WriteShots (void)
{
	rr_buf_t	head = { 0 };
	char		path[MAX_PATH_TEXT];
	FILE		*f;

	WriteHeader (&head);
	snprintf (path, sizeof (path), "%s/shots.txt", opt.out);
	f = fopen (path, "wb");
	if (!f)
	{
		printf ("cannot write %s\n", path);
		counts.mismatches++;
		return;
	}
	fwrite (head.p, 1, head.len, f);
	if (shot_hashes.len)
		fwrite (shot_hashes.p, 1, shot_hashes.len, f);
	fclose (f);
	free (head.p);
}

// the OpenGL library the renderer loads (its gl_driver), where the shots are read from
static const char *GLDriver (void)
{
	const char	*name = Imp_Override ("gl_driver");
	qboolean	modified;

	if (!name)
		name = Rec_FirstCvar ("gl_driver", &modified);		// in a buffer the next search reuses
	return strdup (name ? name : "opengl32");
}

static int Skipped (void)
{
	printf ("skipped: the game folder is not the data this recording was made on (--data any plays it anyway)\n");
	Rec_CloseLog ();
	fflush (NULL);
	return REPLAY_SKIPPED;
}

int main (int argc, char **argv)
{
	char	path[MAX_PATH_TEXT];

	ParseArgs (argc, argv);
	Host_CatchFaults ();
	MakeDirs (opt.out);
	snprintf (path, sizeof (path), "%s/replay.log", opt.out);
	Rec_OpenLog (path);
	if (!Rec_Load (opt.recording))
	{
		fprintf (stderr, "kpreplay: %s is not a recording (%s)\n", opt.recording, REFREC_HEADER);
		return REPLAY_USAGE;
	}

	Imp_OpenPaks ();
	if (Rec_HasData () && !Imp_CheckPaks () && !opt.data_any)
		return Skipped ();

	snprintf (path, sizeof (path), "%s/gamedir", opt.out);
	MakeDirs (path);
	if (!Play_Connect (path))
		return REPLAY_USAGE;
	Host_UseGL (GLDriver ());
	Play_Recording ();
	printf ("replayed %d calls, %d lines; return mismatches %d; recorded imports not made %d; new cvars %d; files not "
		"found %d; unknown fields %d; drops %d\n", counts.calls, rec_num_lines, counts.mismatches, counts.unused_imports, counts.new_cvars, counts.missing_files,
		counts.unknown_fields, counts.drops);
	WriteShots ();
	if (counts.other_data && !opt.data_any)
		_Exit (Skipped ());

	// no Shutdown unless recorded (a recording can end without one), so the process ends here
	Rec_Log ("done\n");
	Rec_CloseLog ();
	fflush (NULL);
	_Exit (counts.mismatches ? REPLAY_MISMATCH : REPLAY_PASS);
}
