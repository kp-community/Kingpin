/*
Copyright (C) 1997-2001 Id Software, Inc.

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
// console.c

#include "client.h"

float	con_notify_color[3] = {1, 1, 1};
float	con_mul;


#define CON_TIME(line)	con.times[(line) % con.totallines]	// modulo (the original indexed past the array)
#define CON_COLOR(line)	con.color[(line) % con.totallines]
#define CON_CONT(line)	con.continued[(line) % con.totallines]

console_t	con;

static unsigned	con_clear_seq;		// records before this one stay cleared when the text is rebuilt
static char		con_status[128];	// the status line (Con_SetStatus)
static void		Con_Rebuild (void);
static void		Con_LogSink (int area, int level, int flags, const char *fragment, unsigned seq);

cvar_t		*con_notifytime;
cvar_t		*con_history;		// keep the typed lines in conhist.txt between sessions (0, the original game: no)
cvar_t		*con_autosize;
cvar_t		*con_scale;
cvar_t		*con_highres;
// as the community patch's options (names and meanings as its menu; defaults: the original game)
cvar_t		*con_brightness;	// console background brightness, 0..1 (1)
cvar_t		*con_alpha;			// console background opacity in a running game, 0..1 (1)
cvar_t		*con_maxwidth;		// console line width in characters, 0 = full width (126, the community patch's)
cvar_t		*con_notifylines;	// notify lines at the top of the screen (4, Quake II's)
cvar_t		*cl_chatlines;		// chat lines shown at once, wrapped lines counted (8, kingpin.exe's)



/*
The text of the console, the notify lines and DrawString / DrawAltString is drawn as in the community patch: with the scoreboard
font on an 8 pixel advance, the high bit dropped (there is no alternate font).  Console and notify lines have a glyph of 16 pixels
on rows of 13; DrawString / DrawAltString a glyph of 13 pixels, with lowercase letters drawn as capitals.  0x0B, the cursor of the
input line, is a grey underscore and 0x1D..0x1F are '='.
*/
#define CON_ADVANCE			8
#define CON_ROW				13					// (CON_ADVANCE * 19) / 11
#define CON_GLYPH_SCALE		(16.0f / 22)		// DrawCharScoreboard's glyph is 22 pixels at scale 1
#define CON_STRING_SCALE	(13.0f / 22)

// The 12 text colours of the community patch.  A console line carries the index of its colour (Con_LineColor).
const float	con_colors[12][3] =
{
	{ 0.775f, 0.70f, 0.625f },	// 0: the default text; DrawString
	{ 0.9f, 0.9f, 0.9f },		// 1: grey; DrawAltString and the cursor
	{ 1.0f, 1.0f, 0.5f },		// 2: yellow
	{ 0.75f, 0.875f, 1.0f },	// 3: light blue
	{ 1.0f, 0.5f, 0.5f },		// 4: red
	{ 0.5f, 1.0f, 0.5f },		// 5: green
	{ 1.0f, 1.0f, 0.5f },		// 6: yellow
	{ 0.5f, 0.5f, 1.0f },		// 7: blue
	{ 1.0f, 0.5f, 1.0f },		// 8: magenta
	{ 0.5f, 1.0f, 1.0f },		// 9: cyan
	{ 0.9f, 0.9f, 0.9f },		// 10: grey
	{ 0.75f, 0.0f, 0.0f }		// 11: dark red
};
static void Con_DrawGlyph (int x, int y, int c, const float *color, float scale, float alpha)
{
	c &= 127;
	if (c == 11)
	{
		c = '_';
		color = CON_COLOR_ALT;
	}
	else if (c >= 0x1D && c <= 0x1F)
		c = '=';
	re.DrawCharScoreboard (x, y, c, color, scale, alpha);
}

// up to len characters of s in the scoreboard font, one every advance pixels
void Con_DrawText (int x, int y, const char *s, int len, int advance, float scale, const float *color, qboolean capitals)
{
	int		i, c;

	for (i = 0 ; i < len && s[i] ; i++, x += advance)
	{
		c = s[i] & 127;
		if (capitals && c >= 'a' && c <= 'z')
			c -= 'a' - 'A';
		Con_DrawGlyph (x, y, c, color, scale, 1.0f);
	}
}

// a console or notify line of con.linewidth characters
static void Con_DrawLine (int y, const char *text, const float *color)
{
	Con_DrawText (CON_ADVANCE, y, text, con.linewidth, CON_ADVANCE, CON_GLYPH_SCALE, color, false);
}

void DrawString (int x, int y, char *s)
{
	Con_DrawText (x, y, s, (int)strlen (s), CON_ADVANCE, CON_STRING_SCALE, CON_COLOR_TEXT, true);
}

void DrawAltString (int x, int y, char *s)
{
	Con_DrawText (x, y, s, (int)strlen (s), CON_ADVANCE, CON_STRING_SCALE, CON_COLOR_ALT, true);
}

void DrawStringScoreboard (int x, int y, char *s, const float *color)
{
	Con_DrawText (x, y, s, (int)strlen (s), 10, 1.0f, color, false);
}


void Key_ClearTyping (void)
{
	key_lines[edit_line][1] = 0;	// clear any typing
	key_linepos = 1;
}

/*
================
Con_ToggleConsole_f
================
*/
void Con_ToggleConsole_f (void)
{
	SCR_EndLoadingPlaque ();	// get rid of loading plaque

	if (cl.attractloop)
	{
		Cbuf_AddText ("killserver\n");
		return;
	}

	if (cls.state == ca_disconnected && cls.key_dest != key_menu)
	{
		M_Menu_Main_f ();
		return;
	}

	Key_ClearTyping ();

	if (cls.key_dest == key_console)
	{
		M_ForceMenuOff ();
		Cvar_Set ("paused", "0");
	}
	else
	{
		M_ForceMenuOff ();
		cls.key_dest = key_console;	

		if (Cvar_VariableValue ("maxclients") == 1 
			&& Com_ServerState ())
			Cvar_Set ("paused", "1");
	}
}

/*
================
Con_ToggleChat_f
================
*/
void Con_ToggleChat_f (void)
{
	Key_ClearTyping ();

	if (cls.key_dest == key_console)
	{
		if (cls.state == ca_active)
		{
			M_ForceMenuOff ();
			cls.key_dest = key_game;
		}
	}
	else
	{
		if (cls.key_dest == key_menu)
			M_ForceMenuOff ();
		cls.key_dest = key_console;
	}
	
	Con_ClearNotify ();
}

/*
================
Con_Clear_f
================
*/
void Con_Clear_f (void)
{
	con_clear_seq = KPLog_Next ();		// a rebuild leaves the cleared records out
	Con_Rebuild ();
}

						
/*
================
Con_Dump_f

Save the console contents out to a file
================
*/
void Con_Dump_f (void)
{
	int		l, x;
	char	*line;
	FILE	*f;
	char	buffer[1024];
	char	name[MAX_OSPATH];

	if (Cmd_Argc() != 2)
	{
		Com_Printf ("usage: condump <filename>\n");
		return;
	}

	if (!FS_NameInGame (Cmd_Argv(1)))
		return;

	Com_sprintf (name, sizeof(name), "%s/%s.txt", FS_Gamedir(), Cmd_Argv(1));

	Com_Printf ("Dumped console text to %s.\n", name);
	FS_CreatePath (name);
	f = FS_fopen (name, "w");
	if (!f)
	{
		Com_Printf ("ERROR: couldn't open.\n");
		return;
	}

	// skip empty lines
	for (l = con.current - con.totallines + 1 ; l <= con.current ; l++)
	{
		line = con.text + (l%con.totallines)*con.linewidth;
		for (x=0 ; x<con.linewidth ; x++)
			if (line[x] != ' ')
				break;
		if (x != con.linewidth)
			break;
	}

	// write the remaining lines
	buffer[con.linewidth] = 0;
	for ( ; l <= con.current ; l++)
	{
		line = con.text + (l%con.totallines)*con.linewidth;
		strncpy (buffer, line, con.linewidth);
		for (x=con.linewidth-1 ; x>=0 ; x--)
		{
			if (buffer[x] == ' ')
				buffer[x] = 0;
			else
				break;
		}
		for (x=0 ; buffer[x] ; x++)
			buffer[x] &= 0x7f;		// chat and coloured text are saved as plain ASCII

		fprintf (f, "%s\n", buffer);
	}

	fclose (f);
}

						
/*
================
Con_HistoryPath

The history is kept in the base directory (the folder the game is started from, unless basedir is set), not in a game
directory, so mods share it.
================
*/
static void Con_HistoryPath (char *path, int size)
{
	Com_sprintf (path, size, "%s/conhist.txt", Cvar_VariableString ("basedir"));
}

/*
================
Con_LoadHistory

Fills the typed-line history from conhist.txt (newest line first), if there is one, and then keeps con_history on
================
*/
static void Con_LoadHistory (void)
{
	char	path[MAX_OSPATH];
	char	*line;
	FILE	*f;
	int		i, c;

	Con_HistoryPath (path, sizeof(path));
	f = FS_fopen (path, "r");
	if (!f)
		return;

	for (i=1 ; i<32 ; i++)		// the line being edited stays empty
	{
		line = key_lines[(edit_line - i) & 31] + 1;		// after the ] prompt
		if (!fgets (line, MAXCMDLINE-1, f))
			break;
		if (!strchr (line, '\n'))		// longer than a typed line: the rest is dropped
			while ((c = fgetc (f)) != EOF && c != '\n')
				;
		line[strcspn (line, "\r\n")] = 0;
	}
	fclose (f);

	Cvar_Set ("con_history", "1");
}

/*
================
Con_SaveHistory

Writes the typed lines to conhist.txt, newest first, when con_history is set; removes the file when it is not
================
*/
void Con_SaveHistory (void)
{
	char	path[MAX_OSPATH];
	char	*line;
	FILE	*f;
	int		i;

	Con_HistoryPath (path, sizeof(path));
	if (!con_history->value)
	{
		FS_remove (path);
		return;
	}

	f = FS_fopen (path, "w");
	if (!f)
		return;
	for (i=1 ; i<32 ; i++)
	{
		line = key_lines[(edit_line - i) & 31] + 1;
		if (*line)
			fprintf (f, "%s\n", line);
	}
	fclose (f);
}

/*
================
Con_ClearNotify
================
*/
void Con_ClearNotify (void)
{
	int		i;
	
	for (i=0 ; i<NUM_CON_TIMES ; i++)
		con.times[i] = 0;
}

/*
================
Con_ClearNotifyKeepChat

Clears the notify times of the ordinary lines only.  Chat lines (the high bit of the first character is set) keep theirs and
fade out as usual, so loading a map or opening the console does not wipe the chat.
================
*/
void Con_ClearNotifyKeepChat (void)
{
	int		i;

	for (i=0 ; i<con.totallines ; i++)
		if ((unsigned char)con.text[i*con.linewidth] < 0x80)
			con.times[i] = 0;
}

						
/*
================
Con_MessageMode_f
================
*/
void Con_MessageMode_f (void)
{
	chat_team = false;
	if (cls.key_dest == key_menu)
		M_ForceMenuOff ();
	cls.key_dest = key_message;
}

/*
================
Con_MessageMode2_f
================
*/
void Con_MessageMode2_f (void)
{
	chat_team = true;
	if (cls.key_dest == key_menu)
		M_ForceMenuOff ();
	cls.key_dest = key_message;
}

/*
Console scale (con_scale: 0 = automatic from the screen height, 1 = original, larger = that factor; see SCR_ConAdvance).
The text is laid out and drawn in a virtual screen of width/s x height/s (re.Set2DScale, as the HUD); the background
picture is drawn first on the real screen so it still fills it.
*/
static float con_s = 1;		// scale in effect for this frame's console drawing
static int ConVW (void)
{
	return (int)(viddef.width / SCR_ConScale ());
}

static int ConVH (void)
{
	return (int)(viddef.height / SCR_ConScale ());
}

/*
================
Con_ClampLines

When a line-count cvar has been changed, brings it to 4..32 (as the community patch): the value itself is set, not only used.
================
*/
static void Con_ClampLines (cvar_t *c)
{
	if (!c->modified)
		return;
	if (c->value < 4)
		Cvar_SetValue (c->name, 4);
	else if (c->value > 32)
		Cvar_SetValue (c->name, 32);
	c->modified = false;
}

/*
================
Con_CheckResize

If the line width has changed, reformat the buffer.
the text is laid out again from the log ring at the new width (the original copied the old grid and cut lines).
================
*/
void Con_CheckResize (void)
{
	int		width;

	con_mul = 1.0f;

	width = (viddef.width - 16) / SCR_ConAdvance ();		// as many characters as fit with a margin of 16 pixels
	if (con_maxwidth && con_maxwidth->value >= CON_MINWIDTH && width > (int)con_maxwidth->value)
		width = (int)con_maxwidth->value;		// con_maxwidth (as the community patch's "console line width"): 0 = the full width

	if (width == con.linewidth)
		return;

	if (width < CON_MINWIDTH)			// video hasn't been initialized yet (or a tiny window)
		width = CON_MINWIDTH;
	if (width == con.linewidth)
		return;

	con.linewidth = width;
	con.totallines = CON_TEXTSIZE / con.linewidth;
	Con_Rebuild ();
}


/*
================
Con_Init
================
*/
void Con_Init (void)
{
	con.linewidth = -1;

	con.initialized = true;
	Con_CheckResize ();						// lays out what was printed before the console existed
	KPLog_SetConsoleSink (Con_LogSink);		// the console is a sink of the log (kplog.h)

	Com_DPrintf ("Console initialized.\n");

//
// register our commands
//
	con_notifytime = Cvar_Get ("con_notifytime", "8", 0);
	con_scale = Cvar_Get ("con_scale", "0", CVAR_ARCHIVE);
	con_highres = Cvar_Get ("con_highres", "0", 0);
	con_brightness = Cvar_Get ("con_brightness", "1", CVAR_ARCHIVE);
	con_alpha = Cvar_Get ("con_alpha", "1", CVAR_ARCHIVE);
	con_maxwidth = Cvar_Get ("con_maxwidth", "126", CVAR_ARCHIVE);
	Cvar_Get ("con_start", "0", CVAR_ARCHIVE);
	con_notifylines = Cvar_Get ("con_notifylines", "4", CVAR_ARCHIVE);
	cl_chatlines = Cvar_Get ("cl_chatlines", "8", CVAR_ARCHIVE);
	con_autosize = Cvar_Get ("con_autosize", "1", 0);
	con_history = Cvar_Get ("con_history", "0", 0);

	Cmd_AddCommand ("toggleconsole", Con_ToggleConsole_f);
	Cmd_AddCommand ("togglechat", Con_ToggleChat_f);
	Cmd_AddCommand ("messagemode", Con_MessageMode_f);
	Cmd_AddCommand ("messagemode2", Con_MessageMode2_f);
	Cmd_AddCommand ("clear", Con_Clear_f);
	Cmd_AddCommand ("condump", Con_Dump_f);
	Con_LoadHistory ();
	con.initialized = true;
}


/*
===============
Con_Linefeed
===============
*/
void Con_Linefeed (void)
{
	con.x = 0;
	if (con.display == con.current)
		con.display++;
	con.current++;
	memset (&con.text[(con.current%con.totallines)*con.linewidth]
	, ' ', con.linewidth);
}


/*
================
Con_Print

Handles cursor positioning, line wrapping, etc
All console printing must go through this in order to be logged to disk
If no console is visible, the text will appear at the top of the game window
================
*/
/*
The record flags of a print from the server: chat, and the colour of all its lines (an index into con_colors), picked once
for the whole print as the community patch does: the colour code sent with it (1..7: colours 4..10); chat by its first
character (">" yellow, ":name: text" grey, anything else light blue).
*/
int Con_ServerPrintFlags (qboolean chat, int code, const char *text)
{
	int		color = 0;

	if (code >= 1 && code <= 7)
		color = code + 3;
	else if (chat && text[0] == '>')
		color = 2;
	else if (chat && text[0] == ':' && strstr (text + 1, ": "))
		color = 1;
	else if (chat)
		color = 3;
	return (chat ? LF_CHAT : 0) | (color << LF_COLOR_SHIFT);
}

/*
The colour of the line a print starts, an index into con_colors: the colour of a server print (Con_ServerPrintFlags); grey
for every line of a print that starts with \1 or \2 (the alternate characters), as in the community patch. Any other
line has the colour of its log level (the patch's default colour, but errors and warnings stay visible).
*/
static int Con_LineColor (int flags, int level)
{
	if (flags & LF_COLOR_MASK)
		return (flags & LF_COLOR_MASK) >> LF_COLOR_SHIFT;
	if (flags & LF_ALT)
		return 1;
	switch (level)
	{
	case LL_ERROR:	return 4;
	case LL_WARN:	return 2;
	case LL_DEBUG:
	case LL_TRACE:	return 10;
	}
	return 0;
}

/* Quake II's Con_Print, given the record flags, the log level of the line and whether a new line
   shows in the notify area. The log's console sink (Con_LogSink) and Con_Rebuild call it. */
static int	con_cr;
static int	con_wrapped;		// the text wrapped at the line width: the next line carries on this one

static void Con_PrintRaw (const char *txt, int flags, int level, qboolean notify)
{
	int		y;
	int		c, l;
	int		mask, color;

	if (!con.initialized)
		return;

	mask = (flags & (LF_CHAT | LF_ALT)) ? 128 : 0;
	color = Con_LineColor (flags, level);

	while ( (c = (unsigned char)*txt) )
	{
	// count word length
		for (l=0 ; l< con.linewidth ; l++)
			if ( (unsigned char)txt[l] <= ' ')
				break;

	// word wrap
		if (l != con.linewidth && (con.x + l > con.linewidth) )
		{
			con.x = 0;
			con_wrapped = true;
		}

		txt++;

		if (con_cr)
		{
			con.current--;
			con_cr = false;
		}


		if (!con.x)
		{
			Con_Linefeed ();
		// mark time for transparent overlay
			if (con.current >= 0)
			{
				CON_TIME(con.current) = notify ? cls.realtime : 0;
				CON_COLOR(con.current) = (unsigned char)color;
				CON_CONT(con.current) = con_wrapped && c != '\n';
			}
		}

		switch (c)
		{
		case '\n':
			con.x = 0;
			con_wrapped = false;
			break;

		case '\r':
			con.x = 0;
			con_cr = 1;
			con_wrapped = false;
			break;

		default:	// display character and advance
			y = con.current % con.totallines;
			con.text[y*con.linewidth+con.x] = c | mask;
			con.x++;
			if (con.x >= con.linewidth)
			{
				con.x = 0;
				con_wrapped = true;
			}
			break;
		}

	}
}

// which new lines flash in the notify area: problems, what the game says (chat has its own overlay there), and lines
// printed for it (LF_NOTIFY: cl_stats)
static qboolean Con_Notifies (int area, int level, int flags)
{
	return level <= LL_WARN || area == LA_GAME || (flags & (LF_CHAT | LF_NOTIFY));
}

// the start of a structured event's line: "[area] " (the event text follows)
static void Con_EventPrefix (int area, int level, qboolean notify)
{
	char	pre[24];

	Com_sprintf (pre, sizeof(pre), "[%s] ", kplog_area_names[area]);
	Con_PrintRaw (pre, 0, level, notify);
}

static void Con_LogSink (int area, int level, int flags, const char *fragment, unsigned seq)
{
	qboolean	notify;

	if (!KPLog_ConsoleWants (area, level, flags))
		return;
	notify = Con_Notifies (area, level, flags);
	if ((flags & LF_EVENT) && con.x == 0)
		Con_EventPrefix (area, level, notify);
	Con_PrintRaw (fragment, flags, level, notify);
}

/*
================
Con_Rebuild

Lays the console text out again from the log ring: after a width change, a con_loglevel change or "clear".
Lines laid out again do not flash in the notify area.
================
*/
static void Con_Rebuild (void)
{
	static char	text[4096 + 2];
	logrecord_t	r;
	unsigned	seq, first, next;

	if (!con.initialized || con.linewidth < 1)
		return;
	memset (con.text, ' ', CON_TEXTSIZE);
	memset (con.times, 0, sizeof(con.times));
	memset (con.color, 0, sizeof(con.color));
	memset (con.continued, 0, sizeof(con.continued));
	con.current = con.totallines - 1;
	con.display = con.current;
	con.x = 0;
	con_cr = 0;
	con_wrapped = false;

	first = KPLog_First ();
	if (first < con_clear_seq)
		first = con_clear_seq;
	next = KPLog_Next ();
	for (seq = first ; seq != next ; seq++)
	{
		if (!KPLog_Record (seq, &r, text, sizeof(text) - 2))
			continue;
		if (!KPLog_ConsoleWants (r.area, r.level, r.flags))
			continue;
		r.text[r.len] = '\n';
		r.text[r.len + 1] = 0;
		if ((r.flags & LF_EVENT) && con.x == 0)
			Con_EventPrefix (r.area, r.level, false);
		Con_PrintRaw (r.text, r.flags, r.level, false);
	}
}

void Con_LogLevelsChanged (void)
{
	Con_Rebuild ();
}

void Con_SetStatus (const char *text)
{
	Com_sprintf (con_status, sizeof(con_status), "%s", text ? (char *)text : "");
}

/*
================
Con_Print

Handles cursor positioning, line wrapping, etc
prints go through the log (Com_Printf); this is kept for callers that print straight to the console.
================
*/
void Con_Print (char *txt)
{
	Con_PrintRaw (txt, 0, LL_INFO, true);
}

/*
==============================================================================

DRAWING

==============================================================================
*/


/*
================
Con_CursorShown

The text cursor shows for a moment after an edit, then blinks
================
*/
static qboolean Con_CursorShown (void)
{
	return (key_edittime && cls.realtime - key_edittime < 50) || ((cls.realtime>>8)&1);
}


/*
================
Con_InputScroll

The first character drawn of an input line that is cols wide: the view moves only as far as the cursor (pos) needs, and
shows the start of the line again when the cursor goes back to minpos
================
*/
static int Con_InputScroll (int scroll, int pos, int minpos, int len, int cols)
{
	if (len < cols)
		return 0;
	if (pos - cols >= scroll)
		return pos - cols + 1;
	if (scroll > pos)
		return pos <= minpos ? 0 : pos;
	return scroll;
}


/*
================
Con_ScrollToTop

Scrolls back to the oldest line that has text, drawn 14 rows above the bottom of the console
================
*/
void Con_ScrollToTop (void)
{
	int		row;

	row = con.current - con.totallines + 1;
	if (row < 0)
		row = 0;
	while (row < con.current && con.text[(row % con.totallines)*con.linewidth] == ' ')
		row++;

	con.display = row + 14;
	if (con.display > con.current)
		con.display = con.current;
}


/*
================
Con_DrawInput

The input line scrolls horizontally to keep the cursor in view.  The cursor is a block over the character it is on,
shown for a moment after an edit and then blinking.
================
*/
void Con_DrawInput (void)
{
	static int	scroll;		// the first character of the line that is drawn
	int		i, c, len;
	char	*text;
	qboolean	shown;

	if (cls.key_dest == key_menu)
		return;
	if (cls.key_dest != key_console && cls.state == ca_active)
		return;		// don't draw anything (always draw if not active)

	text = key_lines[edit_line];
	len = strlen (text);
	scroll = Con_InputScroll (scroll, key_linepos, 1, len, con.linewidth);
	shown = Con_CursorShown ();

	for (i=0 ; i<con.linewidth ; i++)
	{
		c = (scroll+i < len) ? text[scroll+i] : ' ';
		if (scroll+i == key_linepos && shown)
			c = 11;
		Con_DrawGlyph ( (i+1)*CON_ADVANCE, con.vislines - CON_ROW - 12, c, CON_COLOR_TEXT, CON_GLYPH_SCALE, 1.0f);
	}
}


/*
================
Con_DrawChat

Chat lines as the community patch draws them, in a virtual screen 960 units high (825 wide when the screen is too narrow
for 30 columns): bottom left, newest at the bottom, 11 units to the character and 18 to the row. A message (its wrapped
rows joined) is word-wrapped at a number of columns that follows the screen's shape (62 at 16:9, 46 at 4:3), the rows
after the first indented by a character. At most cl_chatlines rows are drawn; the message that crosses the limit is
drawn whole. The colour is the one the message's first line was printed with (Con_LineColor) at 0.75
opacity, fading out between con_notifytime and 2 * con_notifytime.
================
*/
#define CHAT_ADVANCE	11
#define CHAT_ROW		18
#define CHAT_MAXTEXT	300		// characters of a message that are drawn
#define CHAT_MAXROWS	32

typedef struct
{
	int		start, len;
} chatrow_t;

// the text of the message that starts on row (high bits dropped, wrapped rows joined); the length
static int Con_JoinChat (int row, char *text)
{
	int		len = 0, n, i;
	qboolean	full = false;
	const char	*p;
	int		first = row;

	for ( ; row <= con.current && (row == first || CON_CONT (row)) ; row++)
	{
		p = con.text + (row % con.totallines)*con.linewidth;
		for (n = con.linewidth ; n > 0 && (p[n-1] & 127) == ' ' ; n--)
			;
		if (row != first && !full && len < CHAT_MAXTEXT)
			text[len++] = ' ';			// a row that ended at a space carried on in the next one
		full = n == con.linewidth;
		for (i = 0 ; i < n && len < CHAT_MAXTEXT ; i++)
			text[len++] = p[i] & 127;
	}
	text[len] = 0;
	return len;
}

// splits text into rows of at most cols characters (cols - 1 on the rows after the first): after a space or a hyphen,
// or inside a word longer than a row; returns the number of rows
static int Con_WrapChat (const char *text, int len, int cols, chatrow_t *rows)
{
	int		n = 0, start = 0, i = 0, e, end, room;

	while (i < len && n < CHAT_MAXROWS - 1)
	{
		if (text[i] == ' ')
		{
			if (i == start)
				start++;		// no row starts with a space
			i++;
			continue;
		}
		for (e = i ; e < len && text[e] != ' ' && text[e] != '-' ; e++)
			;
		room = n ? cols - 1 : cols;
		if (e - start <= room)
		{
			i = e + 1;
			continue;
		}
		end = i > start ? i : start + room;		// before this word, or in the middle of a word that is longer than a row
		rows[n].start = start;
		for (rows[n].len = end - start ; rows[n].len > 0 && text[start + rows[n].len - 1] == ' ' ; rows[n].len--)
			;
		n++;
		start = end;
		i = end;
	}
	rows[n].start = start;
	rows[n].len = len - start;
	return n + 1;
}

// lays the chat lines out and draws them when draw is set; returns the y in pixels of the top of the lowest rows
// (where a new line would start while there are none)
static int Con_LayoutChat (qboolean draw)
{
	char	text[CHAT_MAXTEXT + 1];
	chatrow_t	rows[CHAT_MAXROWS];
	const float	*color;
	float	k, vh, age, alpha, notifytime;
	int		j, i, r, x0, len, skip, nrows, cols, left, base;

	notifytime = con_notifytime->value * 1000;
	left = (int)cl_chatlines->value;

	k = viddef.height * (1.0f/960);			// pixels to a unit of the virtual screen
	vh = 960;
	cols = (int)(viddef.width / k * (1.0f/27.5f));
	if (cols < 30)
	{
		cols = 30;
		k = viddef.width * (1.0f/825);
		vh = viddef.height / k;
	}
	base = (int)(vh * 31 / 40);				// the bottom of the lowest row, 0.775 of the way down

	for (j = con.current ; notifytime > 0 && j >= 0 && j > con.current - con.totallines && left > 0 ; j--)	// newest first
	{
		if (CON_TIME (j) == 0)
			continue;
		age = cls.realtime - CON_TIME (j);
		if (age > 2 * notifytime)
			break;
		if (CON_CONT (j) || (unsigned char)con.text[(j % con.totallines)*con.linewidth] < 0x80)
			continue;				// the rest of a message, or not chat

		len = Con_JoinChat (j, text);
		color = con_colors[CON_COLOR (j)];
		skip = text[0] == ':';		// the marker of a player's message is not drawn
		nrows = Con_WrapChat (text + skip, len - skip, cols, rows);
		alpha = 2 - age / notifytime;
		alpha = (alpha > 1 ? 1 : alpha) * 0.75f;

		base -= CHAT_ROW * nrows;
		for (r = 0 ; draw && r < nrows ; r++)
		{
			x0 = r ? 2 * CHAT_ADVANCE : CHAT_ADVANCE;
			for (i = 0 ; i < rows[r].len ; i++)
				Con_DrawGlyph ((int)(k * (x0 + CHAT_ADVANCE * i)), (int)(k * (base + CHAT_ROW * r)),
					text[skip + rows[r].start + i], color, k, alpha);
		}
		left -= nrows;
	}
	return (int)(k * base);
}

static void Con_DrawChat (void)
{
	Con_LayoutChat (true);
}

// the number of wrapped rows of the chat lines that are still visible, and the line of the oldest of them
static int Con_ClassicChatRows (int *first)
{
	char	*text;
	int		x, j;
	int		time;
	float	scale = viddef.width * (1.0f/640);		// as kingpin.exe
	int		lim1 = (int)(scale * 24.0), lim2 = (int)(scale * 30.0);
	int		lines = 0, cnt;
	int		maxlines = (int)cl_chatlines->value;

	*first = 0;
	for (j = con.current ; j >= 0 && j > con.current - con.totallines && lines < maxlines ; j--)	// stops at the scrollback (the original walked to line 0)
	{
		if (j < 0)
			continue;
		time = (int)CON_TIME(j);
		if (time == 0)
			continue;
		text = con.text + (j % con.totallines)*con.linewidth;
		if (cls.realtime - time > 1000 * (((unsigned char)text[0] < 0x80 ? 1 : 2) * con_notifytime->value))
			continue;
		if ((unsigned char)text[0] < 0x80)
			continue;
		*first = j;
		lines++;
		cnt = 0;
		for (x = 0 ; x < con.linewidth ; x++)
		{
			cnt++;
			if (x < con.linewidth-1)
			{
				if (((text[x+1] & 0x7f) != ' ' && cnt > lim2)
					|| (cnt > lim1 && (text[x] & 0x7f) == ' ' && (text[x+1] & 0x7f) != ' '))
				{
					lines++;
					cnt = 1;
				}
			}
		}
	}
	return lines;
}

// the y of the top of the classic chat's lowest rows in pixels, and their number and the first line
static int Con_ClassicChatTop (int *rows, int *first)
{
	float	scale = viddef.width * (1.0f/640);

	*rows = Con_ClassicChatRows (first);
	return (int)(scale * 360.0f) - (int)(scale * 9.0) * *rows;
}

/*
================
Con_DrawClassicChat

The chat lines of the original game (hudsize -1): scaled by width / 640, word-wrapped at fixed columns, bottom anchored.
================
*/
static void Con_DrawClassicChat (void)
{
	char	*text;
	int		x, i;
	int		time;
	float	scale = viddef.width * (1.0f/640);		// as kingpin.exe
	float	age, alpha1;
	int		lim1 = (int)(scale * 24.0), lim2 = (int)(scale * 30.0);
	int		lines, first, cnt, y;

	y = Con_ClassicChatTop (&lines, &first);
	if (lines > 0)
	{
		for (i = first ; i <= con.current ; i++)
		{
			if (i < 0)
				continue;
			time = (int)CON_TIME(i);
			if (time == 0)
				continue;
			time = cls.realtime - time;
			age = time;
			text = con.text + (i % con.totallines)*con.linewidth;
			if (age > con_notifytime->value * 2000)
				continue;
			if ((unsigned char)text[0] < 0x80)
				continue;

			con_notify_color[0] = 1;
			con_notify_color[1] = 1;
			con_notify_color[2] = 1;
			cnt = 0;
			alpha1 = 0.5f;
			if ((text[0] & 0x7f) == '>')
			{
				con_notify_color[0] = 1;
				con_notify_color[1] = 1;
				con_notify_color[2] = 0.5f;
				alpha1 = 1.0f;
			}

			for (x = 0 ; x < con.linewidth ; x++)
			{
				cnt++;
				if (x < con.linewidth-1)
				{
					if (((text[x+1] & 0x7f) != ' ' && cnt > lim2)
						|| (cnt > lim1 && (text[x] & 0x7f) == ' ' && (text[x+1] & 0x7f) != ' '))
					{
						y += (int)(scale * 9.0);
						cnt = 1;
					}
				}
				if ((text[x] & 0x7f) == ':' && x == 0)
				{
					cnt--;
					continue;
				}
				re.DrawCharScoreboard ((int)(scale * 6.0) * cnt, y, (unsigned char)text[x], con_notify_color, scale * 0.5,
					(con_notifytime->value * 1000 > age) ? alpha1 : (1.0 - (time / (con_notifytime->value * 2000.0) - 0.5) * 2) * alpha1);
			}
			y += (int)(scale * 9.0);
		}
	}
}

/*
================
Con_DrawNotify

Draws the last few lines of output transparently over the game top
================
*/
/* Kingpin: unless cl_oldchat is set, chat lines (first character has the high bit set, marked by the server) are drawn
   separately in the scoreboard font: word-wrapped, bottom anchored, fading out over 2 * con_notifytime (Con_DrawChat; with
   hudsize -1, as kingpin.exe 1.21 did: scaled by width/640, grey).  The say: prompt is also drawn in that font, on a
   step that follows the console's. */
void Con_DrawNotify (void)
{
	int		x, v;
	char	*text;
	int		i;
	int		time;
	int		skip;
	int		first, y;
	static int	chat_scroll;	// the first character of the chat line that is drawn
	int		cols, len, c;
	qboolean	shown;

	Con_ClampLines (con_notifylines);
	Con_ClampLines (cl_chatlines);

	v = 0;
	con_s = SCR_ConScale ();
	if (con_s > 1.0f)
		re.Set2DScale (con_s);
	{
		int		n = (int)con_notifylines->value;
		first = con.current - n + 1;
		if (first <= con.current - con.totallines)
			first = con.current - con.totallines + 1;		// not past the scrollback
	}
	for (i= first ; i<=con.current ; i++)
	{
		if (i < 0)
			continue;
		time = (int)CON_TIME(i);
		if (time == 0)
			continue;
		text = con.text + (i % con.totallines)*con.linewidth;
		time = cls.realtime - time;
		if (time > con_notifytime->value*1000)
			continue;
		if (cl_oldchat->value == 0 && (unsigned char)text[0] >= 0x80)
			continue;
		
		Con_DrawLine (v, text, con_colors[CON_COLOR(i)]);
		v += CON_ROW;
	}
	if (con_s > 1.0f)
		re.Set2DScale (1);


	if (cl_oldchat->value == 0)
	{
		if (SCR_HudClassic ())
			Con_DrawClassicChat ();
		else
			Con_DrawChat ();
	}


	y = (int)(v * con_s);		// the bottom of the notify lines on the real screen
	if (cls.key_dest == key_message)
	{
		// the say: prompt as the community patch draws it, on the real screen: the console's advance + 2 (at least 11)
		// for the text and one less for the prompt, 2 pixels below the notify lines
		const char	*prompt = chat_team ? "say_team:" : "say:";
		int		adv, x0;
		float	glyph;

		adv = SCR_ConAdvance () + 2;
		if (adv < 11)
			adv = 11;
		glyph = adv * (CON_GLYPH_SCALE / CON_ADVANCE);
		if (y)
			y += 2;
		con_notify_color[0] = 1;
		con_notify_color[1] = 1;
		con_notify_color[2] = 1;
		skip = (int)strlen (prompt) + 1;
		Con_DrawText (7, y, prompt, skip, adv - 1, glyph, con_notify_color, false);
		x0 = 7 + skip * (adv - 1);

		// the line scrolls sideways to keep the cursor in view; the cursor is an underscore over the character it is on
		len = strlen (chat_buffer);
		cols = (viddef.width - x0 - 8) / adv;
		chat_scroll = Con_InputScroll (chat_scroll, chat_bufferpos, 0, len, cols);
		shown = Con_CursorShown ();
		for (x=0 ; x<cols && chat_scroll+x <= len ; x++)
		{
			c = (unsigned char)chat_buffer[chat_scroll+x];
			if (chat_scroll+x == chat_bufferpos && shown)
				c = '_';
			if (c)
				re.DrawCharScoreboard (x0 + x*adv, y, c, con_notify_color, glyph, 1.0f);
		}
		y += 2 * adv;		// the glyph's height
	}

	if (y)
	{
		SCR_AddDirtyPoint (0,0);
		SCR_AddDirtyPoint (viddef.width-1, y);
	}
}

/*
================
Con_ChatTopY

The y, in pixels of the real screen, of the top of the chat lines: the top of the lowest rows of the chat as
drawn now (the original game's layout with SCR_HudClassic), or where a new line would start when there are none.
Returns 0, and leaves *y alone, when the chat is not drawn apart from the notify lines (cl_oldchat); else 1.
================
*/
int Con_ChatTopY (int *y)
{
	int		rows, first;

	if (cl_oldchat->value != 0)
		return 0;
	*y = SCR_HudClassic () ? Con_ClassicChatTop (&rows, &first) : Con_LayoutChat (false);
	return 1;
}

/*
================
Con_DrawConsole

Draws the console with the solid background
================
*/
void Con_DrawConsole (float frac)
{
	int				lines;
	int				x, y;
	int				row;
	char			version[64];
	char			dltext[sizeof(cls.downloadname) + 64];

	lines = viddef.height * frac;
	if (lines <= 0)
		return;

	if (lines > viddef.height)
		lines = viddef.height;

// draw the background (real screen)
	{
		// con_brightness and con_alpha (as the community patch): the picture is drawn at opacity a * b over black of an opacity chosen
		// so the game behind shows through by 1 - a, i.e. picture * a * b + game * (1 - a). The opacity applies in a running game only
		// (elsewhere nothing is behind the console).
		float	b = con_brightness ? con_brightness->value : 1;
		float	a = (con_alpha && cls.state == ca_active) ? con_alpha->value : 1;

		if (b < 0) b = 0;
		if (b > 1) b = 1;
		if (a < 0) a = 0;
		if (a > 1) a = 1;
		if (a * b >= 1)
			re.DrawStretchPic (0, -viddef.height+lines, viddef.width, viddef.height, "/pics/conback.tga");
		else
		{
			float	under = 1 - (1 - a) / (1 - a * b);	// the black under the picture

			if (under > 0)
				re.DrawFillRGBAlpha (0, 0, viddef.width, lines, 0, 0, 0, under);
			if (a * b > 0)
				re.DrawStretchPicAlpha (0, -viddef.height+lines, viddef.width, viddef.height, "/pics/conback.tga", a * b);
		}
	}
	SCR_AddDirtyPoint (0,0);
	SCR_AddDirtyPoint (viddef.width-1,lines-1);

// the text is drawn in the virtual screen (con_scale); lines and the width are in its units from here on
	con_s = SCR_ConScale ();
	if (con_s > 1.0f)
	{
		re.Set2DScale (con_s);
		lines = (int)(ConVH () * frac);
		if (lines > ConVH ())
			lines = ConVH ();
	}

	// the release (Com_ReleaseText), right-aligned where the original's five-character "v1.21" ended
	Com_sprintf (version, sizeof(version), "v%s", Com_ReleaseText ());
	for (x=0 ; x<strlen(version) ; x++)
		Con_DrawGlyph ((int)(ConVW()*(1.0/con_mul) - con_mul*20 + 8 - 8*(int)strlen(version) +x*8), (int)(lines*(1.0/con_mul) - con_mul*4 - 8), version[x], CON_COLOR_ALT, CON_GLYPH_SCALE, 1.0f);

// draw the text from the bottom up, above the input line
	con.vislines = (int)((1.0/con_mul)*lines);
	y = con.vislines - CON_ROW - 12;

	if (cls.download)
	{
		int		have, total;

		CL_DownloadProgressKB (&have, &total);		// fast-downloads: a kpded2 transfer counts its own way
		Com_sprintf (dltext, sizeof(dltext), "%s: %dk / %dk (%d%%)", cls.downloadname, have, total, cls.downloadpercent);
		y -= CON_ROW;
		Con_DrawLine (y, dltext, CON_COLOR_ALT);
	}

	if (con.display != con.current)
	{
	// draw arrows to show the buffer is backscrolled
		y -= CON_ROW;
		for (x=0 ; x<ConVW() ; x+=CON_ADVANCE)
			Con_DrawGlyph (x, y+1, '^', CON_COLOR_YELLOW, CON_GLYPH_SCALE, 0.5f);
	}
	else if (con_status[0] && !cl.refresh_prepped)		// (a load that failed leaves it set; the next load replaces it)
	{
	// the status line (loading progress) sits under the newest text
		y -= CON_ROW;
		Con_DrawLine (y, con_status, CON_COLOR_TEXT);
	}

	for (row = con.display ; y > 0 && row >= 0 && con.current - row < con.totallines ; row--)
	{
		y -= CON_ROW;
		Con_DrawLine (y, con.text + (row % con.totallines)*con.linewidth, con_colors[CON_COLOR(row)]);
	}

// draw the input prompt, user text, and cursor if desired
	Con_DrawInput ();

	if (con_s > 1.0f)
		re.Set2DScale (1);
}


