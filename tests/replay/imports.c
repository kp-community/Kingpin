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
// the import table the host gives the renderer: each import answers from its recorded line, as the engine did
#include <stdlib.h>
#include "kpreplay.h"
#include "../../qcommon/qfiles.h"
#include "../../qcommon/sha256.h"

#define MAX_SETS		256
#define MAX_CVARS		2048
#define MAX_PAKS		10		// pak0..pak9, as the engine looks for them

jmp_buf			drop_jump;
qboolean		in_call;

static char		scratch[MAX_PATH_TEXT];
static void		(*screenshot_command) (void);	// the renderer's screenshot command, while it is registered

// ---- cvars ----

typedef struct
{
	const char	*name, *value;
} setting_t;

static setting_t	sets[MAX_SETS];
static int			num_sets;
static cvar_t		*cvars[MAX_CVARS];
static int			num_cvars;

void Imp_AddSet (const char *name, const char *value)
{
	if (num_sets == MAX_SETS)
		return;
	sets[num_sets].name = name;
	sets[num_sets++].value = value;
}

void Imp_WriteSets (rr_buf_t *b)
{
	int	i;

	for (i = 0; i < num_sets; i++)
		RR_Printf (b, "set %s %s\n", sets[i].name, sets[i].value);
}

// --gl-driver is a property of the machine, so it is not one of the sets a hash file lists
const char *Imp_Override (const char *name)
{
	int	i;

	if (opt.gl_driver && !_stricmp (name, "gl_driver"))
		return opt.gl_driver;
	for (i = num_sets - 1; i >= 0; i--)
		if (!_stricmp (sets[i].name, name))
			return sets[i].value;
	if (!_stricmp (name, "r_async"))
		return "0";		// a frame must not depend on when the loader thread is done: images load when they are asked for
	// the shot is the renderer's screenshot command's file: kingpin000.tga, not a JPEG or the map's name
	if (!_stricmp (name, "screenshot_format"))
		return "tga";
	if (!_stricmp (name, "screenshot_quality") || !_stricmp (name, "screenshot_name"))
		return "0";
	return NULL;
}

static cvar_t *FindCvar (const char *name)
{
	int	i;

	for (i = 0; i < num_cvars; i++)
		if (!_stricmp (cvars[i]->name, name))
			return cvars[i];
	return NULL;
}

static void SetCvar (cvar_t *c, const char *s, qboolean modified)
{
	const char	*o = Imp_Override (c->name);

	if (o)
		s = o;
	if (c->string && !strcmp (c->string, s) && !modified)
		return;
	c->string = strdup (s);		// old strings are kept: the renderer may hold one
	c->value = (float)atof (s);
	c->modified = modified;
}

static cvar_t *NewCvar (const char *name, int flags)
{
	cvar_t	*c = num_cvars < MAX_CVARS ? calloc (1, sizeof (*c)) : NULL;

	if (!c)
	{
		printf ("too many cvars\n");
		_Exit (REPLAY_FATAL);
	}
	c->name = strdup (name);
	c->flags = flags;
	cvars[num_cvars++] = c;
	return c;
}

static cvar_t *Imp_Cvar_Get (char *name, char *def, int flags)
{
	static rr_line_t	t;
	qboolean			modified = true;
	cvar_t				*c = FindCvar (name);
	const char			*line = Rec_Expect ("Cvar_Get", name);
	const char			*val = line ? Rec_CvarGetValue (line, &t, &modified) : NULL;

	if (c)
	{
		c->flags |= flags;
		if (val)
			SetCvar (c, val, modified);
		return c;
	}

	if (!val)
		val = Rec_FirstCvar (name, &modified);
	if (!val)
	{
		if (!Imp_Override (name))
		{
			counts.new_cvars++;
			Rec_Log ("new cvar %s (default \"%s\")\n", name, def ? def : "");
		}
		val = def ? def : "";
		modified = true;
	}
	c = NewCvar (name, flags);
	SetCvar (c, val, true);
	c->modified = modified;
	return c;
}

// an engine cvar the renderer may set without asking for it first
static cvar_t *SetByName (const char *name, const char *value)
{
	cvar_t	*c = FindCvar (name);

	if (!c)
		c = NewCvar (name, 0);
	SetCvar (c, value, true);
	return c;
}

static cvar_t *Imp_Cvar_Set (char *name, char *value)
{
	Rec_Expect ("Cvar_Set", name);
	return SetByName (name, value);
}

static void Imp_Cvar_SetValue (char *name, float value)
{
	char	buf[64];

	Rec_Expect ("Cvar_SetValue", name);
	if (value == (int)value)
		snprintf (buf, sizeof (buf), "%i", (int)value);
	else
		snprintf (buf, sizeof (buf), "%f", value);
	SetByName (name, buf);
}

// a cvar line of the recording: the engine changed a cvar the renderer holds
void Imp_CvarEvent (const char *line)
{
	static rr_line_t	t;
	cvar_t				*c;

	RR_Tokenize (line, &t);
	if (!RR_Arg (&t, 1) || !RR_Arg (&t, 2))
		return;
	c = FindCvar (t.tok[1]);
	if (c)
		SetCvar (c, t.tok[2], Rec_Modified (line));
}

// ---- files ----

// a pak of DIR/main: its file and its directory
typedef struct
{
	char		name[16];		// pakN.pak
	FILE		*f;
	int			num_files;
	dpackfile_t	*files;
} pak_t;

static pak_t	paks[MAX_PAKS];
static int		num_paks;

static void AddPak (int number)
{
	char			path[MAX_PATH_TEXT];
	FILE			*f;
	dpackheader_t	h;
	dpackfile_t		*files = NULL;
	pak_t			*pak = &paks[num_paks];
	int				i, n = -1;

	snprintf (pak->name, sizeof (pak->name), "pak%d.pak", number);
	snprintf (path, sizeof (path), "%s/main/%s", opt.game, pak->name);
	f = fopen (path, "rb");
	if (!f)
		return;
	if (fread (&h, 1, sizeof (h), f) == sizeof (h) && h.ident == IDPAKHEADER && h.dirlen >= 0
		&& h.dirlen <= MAX_FILES_IN_PACK * (int)sizeof (dpackfile_t))
	{
		n = h.dirlen / (int)sizeof (dpackfile_t);
		files = malloc (MAX_FILES_IN_PACK * sizeof (*files));
	}
	if (!files || fseek (f, h.dirofs, SEEK_SET) || fread (files, sizeof (*files), n, f) != (size_t)n)
	{
		printf ("%s: not a pak file\n", path);
		free (files);
		fclose (f);
		return;
	}

	for (i = 0; i < n; i++)
		files[i].name[sizeof (files[i].name) - 1] = 0;
	pak->f = f;
	pak->num_files = n;
	pak->files = files;
	num_paks++;
	Rec_Log ("pak %s: %d files\n", path, n);
}

// pak9..pak0: the engine adds each pak at the head of its search path, so the last one is searched first
void Imp_OpenPaks (void)
{
	int	i;

	for (i = MAX_PAKS - 1; i >= 0; i--)
		AddPak (i);
}

static qboolean HashFile (FILE *f, char *hex)
{
	unsigned char	buf[1 << 16];
	sha256_t		c;
	size_t			n;

	SHA256_Init (&c);
	if (fseek (f, 0, SEEK_SET))
		return false;
	while ((n = fread (buf, 1, sizeof (buf), f)) > 0)
		SHA256_Update (&c, buf, n);
	SHA256_Hex (&c, hex);
	return !ferror (f);
}

// a file read from the game folder that is not the recording's data (with a recording that lists its data)
static void OtherData (const char *name, const char *why)
{
	counts.other_data++;
	printf ("data: %s %s\n", name, why);
	Rec_Log ("data: %s %s\n", name, why);
}

static const pak_t *FindPak (const char *name)
{
	int	i;

	for (i = 0; i < num_paks; i++)
		if (!_stricmp (paks[i].name, name))
			return &paks[i];
	return NULL;
}

// the paks against the recording's data lines: each listed pak present with its hash, no other pak
qboolean Imp_CheckPaks (void)
{
	char		hex[SHA256_HEX], name[sizeof (paks[0].name)];
	const char	*recorded;
	int			i;

	for (i = 0; i < num_paks; i++)
	{
		recorded = Rec_DataHash (paks[i].name);
		if (!recorded)
			OtherData (paks[i].name, "is not in the recording's data");
		else if (!HashFile (paks[i].f, hex) || strncmp (recorded, hex, SHA256_HEX - 1))
			OtherData (paks[i].name, "differs from the recording's");
	}
	for (i = 0; i < MAX_PAKS; i++)
	{
		snprintf (name, sizeof (name), "pak%d.pak", i);
		if (Rec_DataHash (name) && !FindPak (name))
			OtherData (name, "is missing");
	}
	return !counts.other_data;
}

// len bytes at pos of f in a block of their exact size, with a zero byte after them (NULL when they cannot be read)
static char *ReadBlock (FILE *f, long pos, int len)
{
	char	*buf = len >= 0 ? malloc ((size_t)len + 1) : NULL;

	if (buf && (fseek (f, pos, SEEK_SET) || fread (buf, 1, (size_t)len, f) != (size_t)len))
	{
		free (buf);
		buf = NULL;
	}
	if (buf)
		buf[len] = 0;
	return buf;
}

// the length (-1: absent, and *buf NULL as the engine does); with buf, the file's bytes. *packed: it is in a pak
static int ReadGameFile (const char *name, void **buf, qboolean *packed)
{
	char		path[MAX_PATH_TEXT], *data;
	dpackfile_t	*file;
	int			i, k, len;

	if (buf)
		*buf = NULL;
	*packed = false;
	for (i = 0; i < num_paks; i++)
		for (k = 0; k < paks[i].num_files; k++)
		{
			file = &paks[i].files[k];
			if (_stricmp (file->name, name))
				continue;
			*packed = true;
			if (!buf)
				return file->filelen;
			*buf = ReadBlock (paks[i].f, file->filepos, file->filelen);
			return *buf ? file->filelen : -1;
		}

	snprintf (path, sizeof (path), "%s/main/%s", opt.game, name);
	data = Rec_ReadFile (path, &len);
	if (!data)
		return -1;
	if (buf)
		*buf = data;
	else
		free (data);
	return len;
}

// a loose file the renderer read must be one of the recording's data files, with its hash (a file from a pak is
// covered by the pak's)
static void CheckData (const char *name, const void *data, int len)
{
	char		hex[SHA256_HEX];
	const char	*recorded = Rec_DataHash (name);

	if (!recorded)
	{
		OtherData (name, "is not in the recording's data");
		return;
	}
	SHA256_Of (data, (size_t)len, hex);
	if (strncmp (recorded, hex, SHA256_HEX - 1))
		OtherData (name, "differs from the recording's");
}

static int Imp_FS_LoadFile (char *name, void **buf)
{
	static rr_line_t	t;
	char				hex[SHA256_HEX];
	qboolean			packed;
	int					len = ReadGameFile (name, buf, &packed);
	const char			*line = Rec_Expect ("FS_LoadFile", name), *sha;

	if (len < 0)
	{
		counts.missing_files++;
		Rec_Log ("file not found: %s\n", name);
	}
	else if (buf && !packed && Rec_HasData ())
		CheckData (name, *buf, len);
	if (!line)
		return len;

	if (RR_Tokenize (line, &t) >= 5 && RR_Int (&t, 4) != len)
		Rec_Mismatch ("FS_LoadFile \"%s\": %d bytes, recorded %d", name, len, RR_Int (&t, 4));
	else if (len >= 0 && buf && *buf && (sha = Rec_After (line, "sha256=")) != NULL)
	{
		SHA256_Of (*buf, len, hex);
		if (strncmp (sha, hex, SHA256_HEX - 1))
			Rec_Mismatch ("FS_LoadFile \"%s\": the bytes differ from the recording's", name);
	}
	return len;
}

static void Imp_FS_FreeFile (void *buf)
{
	free (buf);
}

static char *Imp_FS_Gamedir (void)
{
	Rec_Expect ("FS_Gamedir", NULL);
	return scratch;
}

// the folder the renderer writes its files to
const char *Imp_Gamedir (void)
{
	return scratch;
}

// runs the renderer's screenshot command; false when it has registered none
qboolean Imp_Screenshot (void)
{
	if (!screenshot_command)
		return false;
	screenshot_command ();
	return true;
}

static int Imp_FS_FileGamedir (char *name)
{
	const char	*r = Rec_After (Rec_Expect ("FS_FileGamedir", name), "-> ");
	qboolean	packed;

	if (r)
		return atoi (r);
	return ReadGameFile (name, NULL, &packed) >= 0 ? 1 : -1;
}

// ---- errors and text ----

static void Imp_Sys_Error (int level, char *fmt, ...)
{
	char		buf[4096];
	va_list		ap;
	const char	*expected = Rec_Expect ("Sys_Error", NULL);

	va_start (ap, fmt);
	vsnprintf (buf, sizeof (buf), fmt, ap);
	va_end (ap);
	printf ("Sys_Error (%s) at line %d: %s%s\n", level == ERR_FATAL ? "fatal" : "drop", rec_line + 1, buf,
		expected ? " (as recorded)" : "");
	Rec_Log ("Sys_Error (%d): %s\n", level, buf);
	if (level != ERR_FATAL && in_call)
	{
		counts.drops++;
		if (!expected)
		{
			printf ("an ERR_DROP the recording does not have: the replay ends\n");
			Rec_CloseLog ();
			fflush (stdout);
			_Exit (REPLAY_DROP);
		}
		longjmp (drop_jump, 1);		// as the engine: leave the renderer call and go on
	}
	Rec_CloseLog ();
	fflush (stdout);
	_Exit (REPLAY_FATAL);
}

static void Imp_Con_Printf (int level, char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	Rec_LogV (fmt, ap);
	va_end (ap);
}

static void Imp_Con_PrintfArea (int area, int level, char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	Rec_LogV (fmt, ap);
	va_end (ap);
}

static void Imp_Log_Event (int area, int level, const char *event, const char *fmt, ...)
{
}

static void Imp_Log_Printf (int area, int level, const char *fmt, ...)
{
	va_list		ap;

	va_start (ap, fmt);
	Rec_LogV (fmt, ap);
	va_end (ap);
}

static unsigned char	log_max[LA_NUM];	// all zero: the renderer formats no log records

// ---- commands, video, server ----

static void Imp_Cmd_AddCommand (char *name, void (*cmd) (void))
{
	if (!strcmp (name, "screenshot"))
		screenshot_command = cmd;
	if (!Rec_Expect ("Cmd_AddCommand", name))
		Rec_Log ("command not in the recording: %s\n", name);
}

static void Imp_Cmd_RemoveCommand (char *name)
{
	if (!strcmp (name, "screenshot"))
		screenshot_command = NULL;
	Rec_Expect ("Cmd_RemoveCommand", name);
}

static int Imp_Cmd_Argc (void)
{
	return 0;
}

static char *Imp_Cmd_Argv (int i)
{
	return "";
}

static void Imp_Cmd_ExecuteText (int when, char *text)
{
	Rec_Expect ("Cmd_ExecuteText", NULL);
	Rec_Log ("Cmd_ExecuteText %d \"%s\" (not run)\n", when, text);
}

// the recorded answer: i Vid_GetModeInfo <mode> -> <found> <width> <height>
static qboolean Imp_Vid_GetModeInfo (int *width, int *height, int mode)
{
	static rr_line_t	t;
	char				arg[16];
	const char			*line;

	snprintf (arg, sizeof (arg), "%d", mode);
	line = Rec_Expect ("Vid_GetModeInfo", arg);
	if (line && RR_Tokenize (line, &t) >= 7)
	{
		*width = RR_Int (&t, 5);
		*height = RR_Int (&t, 6);
		return RR_Int (&t, 4);
	}
	Rec_Log ("Vid_GetModeInfo %d: not in the recording\n", mode);
	return false;
}

static void Imp_Vid_MenuInit (void)
{
	Rec_Expect ("Vid_MenuInit", NULL);
}

static void Imp_Vid_NewWindow (int width, int height)
{
	Rec_Expect ("Vid_NewWindow", NULL);
	Rec_Log ("Vid_NewWindow %d %d\n", width, height);
}

static int Imp_Com_ServerState (void)
{
	static int	state;
	const char	*r = Rec_After (Rec_Expect ("Com_ServerState", NULL), "-> ");

	if (r)
		state = atoi (r);
	return state;
}

// ---- the recorded clock (the platform layer feeds it to the renderer's own clock calls) ----

static unsigned		last_time;
static long long	last_counter, frequency;

unsigned Imp_ClockTime (void)
{
	const char	*r = Rec_After (Rec_Expect ("timeGetTime", NULL), "-> ");

	if (r)
		last_time = (unsigned)strtoul (r, NULL, 10);
	return last_time;
}

// 0: the recording has no counter reads (the real counter is used)
long long Imp_ClockCounter (void)
{
	const char	*r = Rec_After (Rec_Expect ("QueryPerformanceCounter", NULL), "-> ");

	if (r)
		last_counter = strtoll (r, NULL, 10);
	return last_counter;
}

long long Imp_ClockFrequency (void)
{
	const char	*r = Rec_After (Rec_Expect ("QueryPerformanceFrequency", NULL), "-> ");

	if (r)
		frequency = strtoll (r, NULL, 10);
	return frequency;
}

// a recorded clock read the renderer did not make still moves the clock on
void Imp_ClockAdvance (const char *line)
{
	const char	*r = Rec_After (line, "-> ");

	if (!r)
		return;
	if (RR_StartsWith (line, "i timeGetTime "))
		last_time = (unsigned)strtoul (r, NULL, 10);
	else if (RR_StartsWith (line, "i QueryPerformanceCounter "))
		last_counter = strtoll (r, NULL, 10);
}

// ---- the table ----

// the retail slots and the extended ones; FS_Gamedir answers a scratch folder (<out>/gamedir)
void Imp_Init (refimport_t *ri, const char *scratch_dir)
{
	snprintf (scratch, sizeof (scratch), "%s", scratch_dir);
	memset (ri, 0, sizeof (*ri));
	ri->Sys_Error = Imp_Sys_Error;
	ri->Cmd_AddCommand = Imp_Cmd_AddCommand;
	ri->Cmd_RemoveCommand = Imp_Cmd_RemoveCommand;
	ri->Cmd_Argc = Imp_Cmd_Argc;
	ri->Cmd_Argv = Imp_Cmd_Argv;
	ri->Cmd_ExecuteText = Imp_Cmd_ExecuteText;
	ri->Con_Printf = Imp_Con_Printf;
	ri->FS_LoadFile = Imp_FS_LoadFile;
	ri->FS_FreeFile = Imp_FS_FreeFile;
	ri->FS_Gamedir = Imp_FS_Gamedir;
	ri->Cvar_Get = Imp_Cvar_Get;
	ri->Cvar_Set = Imp_Cvar_Set;
	ri->Cvar_SetValue = Imp_Cvar_SetValue;
	ri->Vid_GetModeInfo = Imp_Vid_GetModeInfo;
	ri->Vid_MenuInit = Imp_Vid_MenuInit;
	ri->Vid_NewWindow = Imp_Vid_NewWindow;
	ri->Com_ServerState = Imp_Com_ServerState;
	ri->abi = REFEX_ABI;
	ri->FS_FileGamedir = Imp_FS_FileGamedir;
	ri->Log_Event = Imp_Log_Event;
	ri->Log_Printf = Imp_Log_Printf;
	ri->log_max = log_max;
	ri->Con_PrintfArea = Imp_Con_PrintfArea;
}
