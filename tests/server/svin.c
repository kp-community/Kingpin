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
 * svin.c: a scripted client's input file (tests/README.md, "The server scenarios"), text in rrtext.h's form:
 *   svin 1                                 the header
 *   info "<userinfo>"                      the first: the userinfo it connects with; later: a userinfo change
 *   u <msec> [field=value...]              a move command lasting msec milliseconds (rrfields.h's usercmd_t names);
 *                                          the fields it does not name keep the last move's values
 *   cmd "<command>"                        a string command a player's client sends (say, players, kill, use, ...)
 *   gamecmd "<word> [args]"                a string command whose word is the game library's own, one the list of
 *                                          cmd does not hold (a name of lower case letters, digits and _): sent as a
 *                                          client's forwarded command, a typo in a cmd word stays refused
 *   wait <msec>                            nothing is sent for msec milliseconds
 *   oob "<text>"                           a connectionless datagram (status, info, ping, ack, rcon)
 * A file whose first line is oob is a query client's: it holds oob and wait lines only and never connects; any other
 * file is a player's and holds no oob line. Lines starting with # are comments. Anything else, a string with a
 * semicolon or a control character (and, except in a cmd, a quote; a cmd may hold quotes in pairs), or a command
 * outside the list is refused: a scripted client sends only what the engine's client writes.
 */
#include "../../qcommon/qcommon.h"
#include "../replay/rrtext.h"
#include "../replay/rrfields.h"
#include "svin.h"

#define SVIN_LINE	1024
#define SVIN_TEXT	200		// the longest string command
#define SVIN_LONGEST	600000	// the longest silence

static const char	*commands[] = { "say", "say_team", "players", "score", "info", "download", "nextdl", "download5",
	"nextdl2", "kill", "use", "drop", "give", "inven", "invnext", "invprev", "invuse", "invdrop", "weapnext", "weapprev",
	"mark", NULL };
// the words the server itself answers while a client signs on: a game command is none of them
static const char	*signon[] = { "new", "configstrings", "baselines", "begin", "spawnack", "download2", "download3",
	"download4", NULL };
static const char	*queries[] = { "status", "info", "ping", "ack", "rcon", NULL };

// a string a client may send: no semicolon or control character, shorter than size, and no quote unless pairs allows
// them in an even number
static qboolean SafeText (const char *s, size_t size, qboolean pairs)
{
	const unsigned char	*p;
	int					quotes = 0;

	if (!s || strlen (s) >= size)
		return false;
	for (p = (const unsigned char *)s; *p; p++)
	{
		if (*p < 0x20 || *p > 0x7e || *p == ';' || (*p == '"' && !pairs))
			return false;
		quotes += *p == '"';
	}
	return !(quotes & 1);
}

// whether the string's first word is in the list
static qboolean Listed (const char *s, const char **list)
{
	int		i;
	size_t	n = strcspn (s, " ");

	for (i = 0; list[i]; i++)
		if (strlen (list[i]) == n && !strncmp (s, list[i], n))
			return true;
	return false;
}

static char *Copy (const char *s)
{
	size_t	n = strlen (s) + 1;
	char	*p = malloc (n);

	if (p)
		memcpy (p, s, n);
	return p;
}

static svin_item_t *NewItem (svin_t *in, svin_kind_t kind)
{
	svin_item_t	*items = realloc (in->items, (in->count + 1) * sizeof(*items));

	if (!items)
		return NULL;
	in->items = items;
	memset (&items[in->count], 0, sizeof(items[0]));
	items[in->count].kind = kind;
	return &items[in->count++];
}

// whether the string's first word is a game library's own: lower case letters, digits and _, no longer than 31, and
// none of the words a cmd line has or the server answers at sign-on
static qboolean GameWord (const char *s)
{
	size_t	n = strcspn (s, " ");

	return n && n < 32 && strspn (s, "abcdefghijklmnopqrstuvwxyz0123456789_") == n
		&& !Listed (s, commands) && !Listed (s, signon);
}

// an info, cmd or gamecmd line's string; NULL when it is good, otherwise why not
static const char *Text (svin_t *in, const rr_line_t *t)
{
	const char	*verb = RR_Arg (t, 0), *arg = RR_Arg (t, 1);
	qboolean	info = !strcmp (verb, "info"), game = !strcmp (verb, "gamecmd");
	svin_item_t	*item;

	if (t->n != 2 || !SafeText (arg, info ? MAX_INFO_STRING : SVIN_TEXT, !info))
		return "not one quoted string a client sends";
	if (!info && !game && !Listed (arg, commands))
		return "not a command a scripted client sends (a game library's own word: gamecmd)";
	if (game && !GameWord (arg))
		return "not a game library's own command word (lower case letters, digits and _; not one of cmd's)";
	if (!in->info[0])
	{
		snprintf (in->info, sizeof(in->info), "%s", arg);
		return NULL;
	}
	item = NewItem (in, info ? SVIN_INFO : SVIN_CMD);
	if (!item || !(item->text = Copy (arg)))
		return "out of memory";
	return NULL;
}

// an oob line; NULL when it is good, otherwise why not
static const char *Query (svin_t *in, const rr_line_t *t)
{
	const char	*arg = RR_Arg (t, 1);
	svin_item_t	*item;

	if (t->n != 2 || !SafeText (arg, SVIN_TEXT, false) || !Listed (arg, queries))
		return "not one quoted query a scripted client sends";
	item = NewItem (in, SVIN_OOB);
	if (!item || !(item->text = Copy (arg)))
		return "out of memory";
	return NULL;
}

// a u or wait line; NULL when it is good, otherwise why not
static const char *Timed (svin_t *in, const rr_line_t *t, usercmd_t *last)
{
	const char	*verb = RR_Arg (t, 0), *arg = RR_Arg (t, 1);
	svin_item_t	*item;
	char		*end, *field;
	long		v = arg ? strtol (arg, &end, 10) : 0;
	int			k;

	if (!arg || *end || v < 1 || v > (!strcmp (verb, "u") ? 255 : SVIN_LONGEST))
		return "not a time in milliseconds it takes";
	item = NewItem (in, !strcmp (verb, "u") ? SVIN_MOVE : SVIN_WAIT);
	if (!item)
		return "out of memory";
	if (item->kind == SVIN_WAIT)
	{
		item->wait = (int)v;
		return t->n == 2 ? NULL : "wait takes a time only";
	}
	item->cmd = *last;
	for (k = 2; k < t->n; k++)
	{
		field = RR_Arg (t, k);
		if (!field || !strchr (field, '=') || RR_StartsWith (field, "msec=")
			|| RR_GetStruct (field, rr_usercmd_fields, &item->cmd, NULL, NULL))
			return "not a field=value of a move command";
	}
	item->cmd.msec = (byte)v;
	*last = item->cmd;
	return NULL;
}

// one line after the header; NULL when it is good, otherwise why not
static const char *Line (svin_t *in, const char *line, usercmd_t *last)
{
	static rr_line_t	t;
	const char			*verb;

	if (!RR_Tokenize (line, &t) || !(verb = RR_Arg (&t, 0)) || verb[0] == '#')
		return NULL;
	if (!in->info[0] && !in->query)
	{
		if (!strcmp (verb, "oob"))
			in->query = true;
		else if (strcmp (verb, "info"))
			return "the first line after the header is the userinfo (info), or oob in a query client's file";
	}
	if (!strcmp (verb, "oob"))
		return in->query ? Query (in, &t) : "a player's input file has no oob line";
	if (in->query && strcmp (verb, "wait"))
		return "a query client sends oob and wait lines only";
	if (!strcmp (verb, "info") || !strcmp (verb, "cmd") || !strcmp (verb, "gamecmd"))
		return Text (in, &t);
	if (!strcmp (verb, "u") || !strcmp (verb, "wait"))
		return Timed (in, &t, last);
	return "not a line of an input file";
}

qboolean SVIN_Read (const char *path, svin_t *in, char *error, int size)
{
	FILE		*f = fopen (path, "r");
	char		line[SVIN_LINE];
	const char	*why = NULL;
	usercmd_t	last;
	int			n, i;

	memset (in, 0, sizeof(*in));
	memset (&last, 0, sizeof(last));
	if (!f)
	{
		snprintf (error, size, "%s: cannot read it", path);
		return false;
	}
	for (n = 1; !why && fgets (line, sizeof(line), f); n++)
	{
		if (!strchr (line, '\n') && !feof (f))
			why = "a line longer than an input file takes";
		else if (n == 1)
			why = strcmp (line, "svin 1\n") ? "not an input file (svin 1)" : NULL;
		else
			why = Line (in, line, &last);
	}
	fclose (f);
	for (i = 0; i < in->count && in->items[i].kind != (in->query ? SVIN_OOB : SVIN_MOVE); i++)
		;
	if (why)
		snprintf (error, size, "%s line %d: %s", path, n - 1, why);
	else if (in->query ? i == in->count : (!in->info[0] || i == in->count))
		snprintf (error, size, in->query ? "%s: no query (oob)" : "%s: no userinfo (info), or no move command (u)",
			path);
	else
		return true;
	SVIN_Free (in);
	return false;
}

void SVIN_Free (svin_t *in)
{
	int		i;

	for (i = 0; i < in->count; i++)
		free (in->items[i].text);
	free (in->items);
	memset (in, 0, sizeof(*in));
}
