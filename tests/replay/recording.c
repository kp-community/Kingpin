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
// the recording's lines, the queue of import lines for the next export call, the log and the mismatches
#include <limits.h>
#include <stdlib.h>
#include "kpreplay.h"

#define MAX_QUEUE		8192
#define MAX_REPORTED	30		// mismatches printed; the log has them all

char			**rec_lines;
int				rec_num_lines, rec_line;

static int		queue[MAX_QUEUE], num_queue;
static qboolean	queue_used[MAX_QUEUE];
static FILE		*replay_log;

// ---- files and lines ----

// the whole file with a zero byte after it, *size its length; NULL when it is absent or cannot be read
char *Rec_ReadFile (const char *path, int *size)
{
	FILE	*f = fopen (path, "rb");
	long	n = -1;
	char	*buf = NULL;

	if (!f)
		return NULL;
	if (!fseek (f, 0, SEEK_END))
		n = ftell (f);
	if (n >= 0 && n < INT_MAX && !fseek (f, 0, SEEK_SET))
		buf = malloc ((size_t)n + 1);
	if (buf && fread (buf, 1, (size_t)n, f) != (size_t)n)
	{
		free (buf);
		buf = NULL;
	}
	fclose (f);
	if (!buf)
	{
		printf ("cannot read %s\n", path);
		return NULL;
	}
	buf[n] = 0;
	*size = (int)n;
	return buf;
}

// the lines, in place; a last line without its newline is dropped (the recording was cut off while it was written)
qboolean Rec_Load (const char *path)
{
	int		size, cap = 0;
	char	*buf = Rec_ReadFile (path, &size), *p, **grown;

	if (!buf)
		return false;
	for (p = buf; *p; )
	{
		if (rec_num_lines == cap)
		{
			cap = cap ? cap * 2 : 1 << 16;
			grown = realloc (rec_lines, cap * sizeof (*rec_lines));
			if (!grown)
			{
				free (buf);
				return false;
			}
			rec_lines = grown;
		}
		rec_lines[rec_num_lines++] = p;
		p = strchr (p, '\n');
		if (!p)
		{
			rec_num_lines--;
			break;
		}
		*p++ = 0;
		if (p - 2 >= buf && p[-2] == '\r')
			p[-2] = 0;
	}
	return rec_num_lines >= 2 && !strcmp (rec_lines[0], REFREC_HEADER) && RR_StartsWith (rec_lines[1], "host ");
}

const char *Rec_After (const char *line, const char *key)
{
	const char	*p = line ? strstr (line, key) : NULL;

	return p ? p + strlen (key) : NULL;
}

int Rec_Flag (const char *line, const char *key)
{
	const char	*p = Rec_After (line, key);

	return p ? atoi (p) : 0;
}

qboolean Rec_Modified (const char *line)
{
	return strstr (line, " mod=1") != NULL;
}

// the value an "i Cvar_Get" line returned (NULL: none), and whether the cvar was modified
const char *Rec_CvarGetValue (const char *line, rr_line_t *t, qboolean *modified)
{
	if (RR_Tokenize (line, t) < 7 || !t->tok[6])
		return NULL;
	*modified = Rec_Modified (line);
	return t->tok[6];
}

// the value the engine gave the first time the renderer asked for the cvar in this load of the library: the lines
// between the "load" lines around the current line (NULL: not asked there)
const char *Rec_FirstCvar (const char *name, qboolean *modified)
{
	static rr_line_t	t;
	const char			*value;
	int					i = rec_line;

	while (i > 0 && strcmp (rec_lines[i], "load"))
		i--;
	for (i++; i < rec_num_lines && strcmp (rec_lines[i], "load"); i++)
	{
		if (!RR_StartsWith (rec_lines[i], "i Cvar_Get "))
			continue;
		value = Rec_CvarGetValue (rec_lines[i], &t, modified);
		if (value && t.tok[2] && !_stricmp (t.tok[2], name))
			return value;
	}
	return NULL;
}

// ---- the game data (data lines) ----

qboolean Rec_HasData (void)
{
	return rec_num_lines > 2 && RR_StartsWith (rec_lines[2], "data ");
}

// the recorded SHA-256 of the data file (NULL when the recording does not list it)
const char *Rec_DataHash (const char *name)
{
	static rr_line_t	t;
	int					i;

	for (i = 2; i < rec_num_lines && RR_StartsWith (rec_lines[i], "data "); i++)
		if (RR_Tokenize (rec_lines[i], &t) >= 3 && t.tok[1] && !_stricmp (t.tok[1], name))
			return Rec_After (rec_lines[i], " sha256=");
	return NULL;
}

// ---- the import lines of the next call ----

void Rec_QueueImport (int line)
{
	if (num_queue == MAX_QUEUE)
	{
		Rec_Mismatch ("more than %d import lines before one call: this one is left out", MAX_QUEUE);
		return;
	}
	queue_used[num_queue] = false;
	queue[num_queue++] = line;
}

static qboolean IsClockRead (const char *line)
{
	return RR_StartsWith (line, "i timeGetTime ") || RR_StartsWith (line, "i QueryPerformance");
}

// the first unused queued import line for name (and, when arg is not NULL, whose first argument is arg)
const char *Rec_Expect (const char *name, const char *arg)
{
	static rr_line_t	t;
	int					i;

	for (i = 0; i < num_queue; i++)
	{
		if (queue_used[i])
			continue;
		RR_Tokenize (rec_lines[queue[i]], &t);
		if (!RR_Arg (&t, 1) || strcmp (t.tok[1], name))
			continue;
		if (arg && (!RR_Arg (&t, 2) || _stricmp (t.tok[2], arg)))
			continue;
		queue_used[i] = true;
		return rec_lines[queue[i]];
	}
	return NULL;
}

// after an export call: the recorded imports it did not make are counted (a clock read still moves the clock on)
void Rec_EndCall (void)
{
	int	i;

	for (i = 0; i < num_queue; i++)
	{
		if (queue_used[i])
			continue;
		if (IsClockRead (rec_lines[queue[i]]))
		{
			Imp_ClockAdvance (rec_lines[queue[i]]);
			continue;
		}
		counts.unused_imports++;
		Rec_Log ("not made in the replay (line %d): %s\n", queue[i] + 1, rec_lines[queue[i]]);
	}
	num_queue = 0;
}

// ---- the log ----

void Rec_OpenLog (const char *path)
{
	replay_log = fopen (path, "w");
}

void Rec_CloseLog (void)
{
	if (replay_log)
		fclose (replay_log);
	replay_log = NULL;
}

void Rec_LogV (const char *fmt, va_list ap)
{
	if (replay_log)
		vfprintf (replay_log, fmt, ap);
}

void Rec_Log (const char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	Rec_LogV (fmt, ap);
	va_end (ap);
}

// a value of the replay differs from the recording's, at the current line
void Rec_Mismatch (const char *fmt, ...)
{
	va_list	ap;
	char	buf[1024];

	va_start (ap, fmt);
	vsnprintf (buf, sizeof (buf), fmt, ap);
	va_end (ap);
	counts.mismatches++;
	if (counts.mismatches <= MAX_REPORTED)
		printf ("mismatch (line %d): %s\n", rec_line + 1, buf);
	Rec_Log ("mismatch (line %d): %s\n", rec_line + 1, buf);
}
