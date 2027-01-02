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
#include <ctype.h>
#include "client.h"
#include "cl_sys.h"

/*

key up events are sent even if in console mode

*/


char	key_lines[32][MAXCMDLINE];
int		key_linepos;
int		key_edittime;		// cls.realtime of the last edit: the cursor shows for a moment after it
int		shift_down=false;
int	anykeydown;

int		edit_line=0;
int		history_line=0;

char	*keybindings[256];
static qboolean	key_server[256];	// the binding came from text the server sent: it runs as server text and is not saved
static char		*key_player[256];	// where key_server is set, the player's own binding, kept until the server is left
qboolean	consolekeys[256];	// if true, can't be rebound while in console
qboolean	menubound[256];	// if true, can't be rebound while in menu
int		keyshift[256];		// key to map to if shift held down in console
int		key_repeats[256];	// if > 1, it is autorepeating
qboolean	keydown[256];
static qboolean	key_layer[256];	// a module's screen layer took the press: BUTTON_ANY does not count it
static qboolean	key_drop_text;		// the last key pressed toggled the console or ran a command: Key_Char drops its text
static qboolean	key_waiting;		// a pressed key queued a command (Key_Waiting)
static unsigned	key_wait_run;		// Cbuf_Runs when it was queued
cvar_t	*cl_sendarrows;	// 1: the arrow keys always send their commands to the game (0: only with a local server)

typedef struct
{
	char	*name;
	int		keynum;
} keyname_t;

keyname_t keynames[] =
{
	{"TAB", K_TAB},
	{"ENTER", K_ENTER},
	{"ESC", K_ESCAPE},
	{"SPACE", K_SPACE},
	{"B_SPACE", K_BACKSPACE},
	{"U_ARROW", K_UPARROW},
	{"D_ARROW", K_DOWNARROW},
	{"L_ARROW", K_LEFTARROW},
	{"R_ARROW", K_RIGHTARROW},

	{"ALT", K_ALT},
	{"CTRL", K_CTRL},
	{"SHIFT", K_SHIFT},
	
	{"F1", K_F1},
	{"F2", K_F2},
	{"F3", K_F3},
	{"F4", K_F4},
	{"F5", K_F5},
	{"F6", K_F6},
	{"F7", K_F7},
	{"F8", K_F8},
	{"F9", K_F9},
	{"F10", K_F10},
	{"F11", K_F11},
	{"F12", K_F12},

	{"INS", K_INS},
	{"DEL", K_DEL},
	{"PGDN", K_PGDN},
	{"PGUP", K_PGUP},
	{"HOME", K_HOME},
	{"END", K_END},

	{"MOUSE1", K_MOUSE1},
	{"MOUSE2", K_MOUSE2},
	{"MOUSE3", K_MOUSE3},
	{"MOUSE4", K_MOUSE4},
	{"MOUSE5", K_MOUSE5},

	{"JOY1", K_JOY1},
	{"JOY2", K_JOY2},
	{"JOY3", K_JOY3},
	{"JOY4", K_JOY4},

	{"AUX1", K_AUX1},
	{"AUX2", K_AUX2},
	{"AUX3", K_AUX3},
	{"AUX4", K_AUX4},
	{"AUX5", K_AUX5},
	{"AUX6", K_AUX6},
	{"AUX7", K_AUX7},
	{"AUX8", K_AUX8},
	{"AUX9", K_AUX9},
	{"AUX10", K_AUX10},
	{"AUX11", K_AUX11},
	{"AUX12", K_AUX12},
	{"AUX13", K_AUX13},
	{"AUX14", K_AUX14},
	{"AUX15", K_AUX15},
	{"AUX16", K_AUX16},
	{"AUX17", K_AUX17},
	{"AUX18", K_AUX18},
	{"AUX19", K_AUX19},
	{"AUX20", K_AUX20},
	{"AUX21", K_AUX21},
	{"AUX22", K_AUX22},
	{"AUX23", K_AUX23},
	{"AUX24", K_AUX24},
	{"AUX25", K_AUX25},
	{"AUX26", K_AUX26},
	{"AUX27", K_AUX27},
	{"AUX28", K_AUX28},
	{"AUX29", K_AUX29},
	{"AUX30", K_AUX30},
	{"AUX31", K_AUX31},
	{"AUX32", K_AUX32},

	{"KP_HOME",			K_KP_HOME },
	{"KP_UPARROW",		K_KP_UPARROW },
	{"KP_PGUP",			K_KP_PGUP },
	{"KP_LEFTARROW",	K_KP_LEFTARROW },
	{"KP_5",			K_KP_5 },
	{"KP_RIGHTARROW",	K_KP_RIGHTARROW },
	{"KP_END",			K_KP_END },
	{"KP_DOWNARROW",	K_KP_DOWNARROW },
	{"KP_PGDN",			K_KP_PGDN },
	{"KP_ENTER",		K_KP_ENTER },
	{"KP_INS",			K_KP_INS },
	{"KP_DEL",			K_KP_DEL },
	{"KP_SLASH",		K_KP_SLASH },
	{"KP_MINUS",		K_KP_MINUS },
	{"KP_PLUS",			K_KP_PLUS },

	{"MWHEEL_U", K_MWHEELUP },
	{"MWHEEL_D", K_MWHEELDOWN },
	{"MWHEEL_L", K_MWHEELLEFT },
	{"MWHEEL_R", K_MWHEELRIGHT },

	{"PAUSE", K_PAUSE},

	{"SEMICOLON", ';'},	// because a raw semicolon seperates commands

	{NULL,0}
};

/*
==============================================================================

			LINE TYPING INTO THE CONSOLE

==============================================================================
*/

void CompleteCommand (void)
{
	char	*cmd, *s;

	s = key_lines[edit_line]+1;
	if (*s == '\\' || *s == '/')
		s++;

	cmd = Cmd_CompleteCommand (s);
	if (!cmd)
		cmd = Cvar_CompleteVariable (s);
	if (cmd)
	{
		key_lines[edit_line][1] = '/';
		strcpy (key_lines[edit_line]+2, cmd);
		key_linepos = strlen(cmd)+2;
		key_lines[edit_line][key_linepos] = ' ';
		key_linepos++;
		key_lines[edit_line][key_linepos] = 0;
		return;
	}
}

/*
====================
Key_InsertChar

Types a printable character at the cursor, if the line has room
====================
*/
static void Key_InsertChar (char *line, int *pos, int limit, int key)
{
	int		len;

	if (key < 32 || key > 126)
		return;
	len = strlen (line);
	if (len >= limit)
		return;
	memmove (line + *pos + 1, line + *pos, len - *pos + 1);
	line[*pos] = key;
	(*pos)++;
}

/*
====================
Key_CtrlDown

True when Ctrl is held for a shortcut.  Ctrl with Alt is how Windows reports AltGr (and how a layout types its AltGr
characters), so it is left to the layout.
====================
*/
qboolean Key_CtrlDown (void)
{
	return keydown[K_CTRL] && !keydown[K_ALT];
}

/*
====================
Key_PasteText

Inserts the printable characters of the first line of the clipboard at the cursor
====================
*/
static void Key_PasteText (char *line, int *pos, int limit)
{
	char	*cbd, *c;

	cbd = Sys_GetClipboardData ();
	if (!cbd)
		return;

	strtok (cbd, "\n\r\b");
	for (c = cbd ; *c ; c++)
		Key_InsertChar (line, pos, limit, *c);
	free (cbd);
}

/*
====================
Key_KeypadKey

The keypad's number keys are the cursor keys with NumLock off.  With NumLock on they type their digit (it comes in
through Key_Char) and 0 is returned for them.  Other keys are returned as they are.
====================
*/
static int Key_KeypadKey (int key)
{
	int		cursorkey;

	switch (key)
	{
	case K_KP_HOME:			cursorkey = K_HOME; break;
	case K_KP_UPARROW:		cursorkey = K_UPARROW; break;
	case K_KP_PGUP:			cursorkey = K_PGUP; break;
	case K_KP_LEFTARROW:	cursorkey = K_LEFTARROW; break;
	case K_KP_5:			cursorkey = 0; break;
	case K_KP_RIGHTARROW:	cursorkey = K_RIGHTARROW; break;
	case K_KP_END:			cursorkey = K_END; break;
	case K_KP_DOWNARROW:	cursorkey = K_DOWNARROW; break;
	case K_KP_PGDN:			cursorkey = K_PGDN; break;
	case K_KP_INS:			cursorkey = K_INS; break;
	case K_KP_DEL:			cursorkey = K_DEL; break;
	default:
		return key;
	}

	return Sys_NumLockOn () ? 0 : cursorkey;
}

/*
====================
Key_EditLine

The line editor of the console and of chat input.  line is the text and *pos the cursor in it; the cursor cannot go
before minpos (the console's line starts with a prompt character) and the line is at most limit characters long.
Left and Right move the cursor (by words with Ctrl), Home and End move it to the ends, Backspace (or Ctrl+H) and
Delete remove the character before and at the cursor, Ctrl+V and Shift+Insert paste.  Typed characters do not come
through here: Key_Char inserts them.
====================
*/
static void Key_EditLine (char *line, int *pos, int minpos, int limit, int key)
{
	if ((toupper (key) == 'V' && Key_CtrlDown ()) ||
		(key == K_INS && keydown[K_SHIFT]))
		Key_PasteText (line, pos, limit);
	else if (key == K_LEFTARROW)
	{
		if (Key_CtrlDown ())
		{	// to the start of the word before the cursor
			while (*pos > minpos && line[*pos - 1] == ' ')
				(*pos)--;
			while (*pos > minpos && line[*pos - 1] != ' ')
				(*pos)--;
		}
		else if (*pos > minpos)
			(*pos)--;
	}
	else if (key == K_RIGHTARROW)
	{
		if (Key_CtrlDown ())
		{	// to the start of the next word
			while (line[*pos] && line[*pos] != ' ')
				(*pos)++;
			while (line[*pos] == ' ')
				(*pos)++;
		}
		else if (line[*pos])
			(*pos)++;
	}
	else if (key == K_BACKSPACE || (key == 'h' && Key_CtrlDown ()))
	{
		if (*pos > minpos)
		{
			(*pos)--;
			memmove (line + *pos, line + *pos + 1, strlen (line + *pos + 1) + 1);
		}
	}
	else if (key == K_DEL)
	{
		if (line[*pos])
			memmove (line + *pos, line + *pos + 1, strlen (line + *pos + 1) + 1);
	}
	else if (key == K_HOME)
		*pos = minpos;
	else if (key == K_END)
		*pos = strlen (line);

	key_edittime = cls.realtime;
}

/*
====================
Key_DropRepeatedLine

The line just entered replaces an earlier identical line in the history: the lines between that one and the oldest move
up a place, so every line is kept once, at its latest use.
====================
*/
static void Key_DropRepeatedLine (void)
{
	int		n, c;

	for (n = 1 ; n < 31 ; n++)
	{
		c = (edit_line - n) & 31;
		if (strcmp (key_lines[c], key_lines[edit_line]))
			continue;
		for ( ; c != ((edit_line + 1) & 31) ; c = (c - 1) & 31)
			memcpy (key_lines[c], key_lines[(c - 1) & 31], strlen (key_lines[(c - 1) & 31]) + 1);	// (two different lines)
		return;
	}
}

#define KEY_HELD_LINES	4	// how many lines typed while a level loads can wait for the game

static char	key_held[KEY_HELD_LINES][MAXCMDLINE];
static int	key_held_count;

/*
====================
Key_LineWaits

True when a typed line must wait for the game: the level is loading and the client does not know the line's first word.
An empty line, a comment, a + or - word, and a word with $ or " or longer than a token run at once.
====================
*/
static qboolean Key_LineWaits (const char *text)
{
	char	word[MAX_TOKEN_CHARS];
	int		length = 0;

	if (cls.state != ca_connected)
		return false;

	while (*text && (unsigned char)*text <= ' ')
		text++;
	for ( ; (unsigned char)*text > ' ' && *text != ';' ; text++)
	{
		if (length == MAX_TOKEN_CHARS - 1 || *text == '$' || *text == '"')
			return false;
		word[length++] = *text;
	}
	word[length] = 0;

	if (!length || word[0] == '+' || word[0] == '-' || (word[0] == '/' && word[1] == '/'))
		return false;
	return !Cmd_Known (word);
}

/*
====================
Key_QueueLine

Queues a line typed in the console, skipping one leading / or \. A line that Key_LineWaits says must wait is kept for
the game, or dropped with a print when the hold is full.
====================
*/
static void Key_QueueLine (char *text)
{
	if (text[0] == '\\' || text[0] == '/')
		text++;

	if (Key_LineWaits (text))
	{
		if (key_held_count < KEY_HELD_LINES)
			Com_sprintf (key_held[key_held_count++], sizeof(key_held[0]), "%s", text);
		else
			Com_Printf ("Still loading: \"%s\" not sent\n", text);
		return;
	}

	Cbuf_AddText (text);
	Cbuf_AddText ("\n");
}

/*
====================
Key_ClearHeldLines

Drops any console lines held while a level loaded.
====================
*/
void Key_ClearHeldLines (void)
{
	key_held_count = 0;
}

/*
====================
Key_QueueHeldLine

Once in the game, queues the oldest held line; one per call, so the lines cannot overflow the reliable message. Drops
them all when the client is no longer connected.
====================
*/
void Key_QueueHeldLine (void)
{
	if (cls.state < ca_connected)
		key_held_count = 0;
	if (cls.state != ca_active || cl.cinematictime > 0 || !key_held_count)
		return;

	Cbuf_AddText (key_held[0]);
	Cbuf_AddText ("\n");
	key_held_count--;
	memmove (key_held[0], key_held[1], key_held_count * sizeof(key_held[0]));
}

/*
====================
Key_Console

Interactive line editing and console scrollback
====================
*/
void Key_Console (int key)
{
	key = Key_KeypadKey (key);

	if ( key == 'l' ) 
	{
		if ( Key_CtrlDown () )
		{
			Cbuf_AddText ("clear\n");
			return;
		}
	}

	if ( key == K_ENTER || key == K_KP_ENTER )
	{
		Com_Printf ("%s\n",key_lines[edit_line]);
		Key_QueueLine (key_lines[edit_line]+1);	// skip the ]
		Key_DropRepeatedLine ();
		edit_line = (edit_line + 1) & 31;
		history_line = edit_line;
		key_lines[edit_line][0] = ']';
		key_lines[edit_line][1] = 0;
		key_linepos = 1;
		if (cls.state == ca_disconnected)
			SCR_UpdateScreen ();	// force an update, because the command
									// may take some time
		return;
	}

	if (key == K_TAB)
	{	// command completion
		CompleteCommand ();
		return;
	}
	
	if ( ( key == K_UPARROW ) ||
		 ( ( key == 'p' ) && Key_CtrlDown () ) )
	{
		do
		{
			history_line = (history_line - 1) & 31;
		} while (history_line != edit_line
				&& !key_lines[history_line][1]);
		if (history_line == edit_line)
			history_line = (edit_line+1)&31;
		memmove(key_lines[edit_line], key_lines[history_line], strlen(key_lines[history_line]) + 1);	// (two different lines)
		key_linepos = strlen(key_lines[edit_line]);
		return;
	}

	if ( ( key == K_DOWNARROW ) ||
		 ( ( key == 'n' ) && Key_CtrlDown () ) )
	{
		if (history_line == edit_line) return;
		do
		{
			history_line = (history_line + 1) & 31;
		}
		while (history_line != edit_line
			&& !key_lines[history_line][1]);
		if (history_line == edit_line)
		{
			key_lines[edit_line][0] = ']';
			key_lines[edit_line][1] = 0;
			key_linepos = 1;
		}
		else
		{
			memmove(key_lines[edit_line], key_lines[history_line], strlen(key_lines[history_line]) + 1);	// (two different lines)
			key_linepos = strlen(key_lines[edit_line]);
		}
		return;
	}

	if (key == K_PGUP)
	{
		con.display -= 3;
		return;
	}

	if (key == K_PGDN)
	{
		con.display += 3;
		if (con.display > con.current)
			con.display = con.current;
		return;
	}

	// Home and End scroll the console when Ctrl is held or the line is empty, else they move the cursor
	if ((key == K_HOME || key == K_END) && (Key_CtrlDown () || !key_lines[edit_line][1]))
	{
		if (key == K_HOME)
			Con_ScrollToTop ();
		else
			con.display = con.current;
		return;
	}

	Key_EditLine (key_lines[edit_line], &key_linepos, 1, MAXCMDLINE-1, key);
}

//============================================================================

qboolean	chat_team;
char		chat_buffer[MAXCMDLINE];
int			chat_bufferpos = 0;		// the cursor

#define	CHAT_MAXLEN	130		// the longest chat line (as the community patch)

/*
====================
Key_ChatQuotes

Turns every " in the chat line into ~. The line is sent as say "<line>", and a " in it would end that text early.
====================
*/
static void Key_ChatQuotes (void)
{
	char	*c;

	for (c = chat_buffer; *c; c++)
		if (*c == '"')
			*c = '~';
}

void Key_Message (int key)
{
	key = Key_KeypadKey (key);

	if ( key == K_ENTER || key == K_KP_ENTER )
	{
		if (chat_team)
			Cbuf_AddText ("say_team \"");
		else
			Cbuf_AddText ("say \"");
		Cbuf_AddText(chat_buffer);
		Cbuf_AddText("\"\n");

		cls.key_dest = key_game;
		chat_bufferpos = 0;
		chat_buffer[0] = 0;
		return;
	}

	if (key == K_ESCAPE)
	{
		cls.key_dest = key_game;
		chat_bufferpos = 0;
		chat_buffer[0] = 0;
		return;
	}

	Key_EditLine (chat_buffer, &chat_bufferpos, 0, CHAT_MAXLEN, key);
	Key_ChatQuotes ();
}

/*
====================
Key_Char

A character typed on the keyboard, as the layout makes it; the system layer calls this after the key's Key_Event.
Printable ASCII goes into the console's line, the chat line or the menu's layer. The text of the console key, and of a
key that ran a command, is dropped.
====================
*/
void Key_Char (int key)
{
	if (key_drop_text || key < 32 || key > 126 || key == '`' || key == '~')
		return;

	if (cls.key_dest == key_message)
	{
		Key_InsertChar (chat_buffer, &chat_bufferpos, CHAT_MAXLEN, key);
		Key_ChatQuotes ();
	}
	else if (cls.key_dest == key_console || (cls.key_dest == key_game && cls.state != ca_active))
		Key_InsertChar (key_lines[edit_line], &key_linepos, MAXCMDLINE-1, key);
	else
	{
		if (cls.key_dest == key_menu)
			KP_ScreenLayersCharacter (key);
		return;
	}

	key_edittime = cls.realtime;
}

/*
===================
Key_Shifted

A key as shift makes it while shift is held ('a' gives 'A', '1' gives '!'); the key itself otherwise
===================
*/
int Key_Shifted (int key)
{
	return shift_down && key >= 0 && key < 256 ? keyshift[key] : key;
}

//============================================================================


/*
===================
Key_StringToKeynum

Returns a key number to be used to index keybindings[] by looking at
the given string.  Single ascii characters return themselves, while
the K_* names are matched up.
===================
*/
int Key_StringToKeynum (char *str)
{
	keyname_t	*kn;
	
	if (!str || !str[0])
		return -1;
	if (!str[1])
		return str[0];

	for (kn=keynames ; kn->name ; kn++)
	{
		if (!Q_strcasecmp(str,kn->name))
			return kn->keynum;
	}
	return -1;
}

/*
===================
Key_KeynumToString

Returns a string (either a single ascii char, or a K_* name) for the
given keynum.
FIXME: handle quote special (general escape sequence?)
===================
*/
char *Key_KeynumToString (int keynum)
{
	keyname_t	*kn;	
	static	char	tinystr[2];
	
	if (keynum == -1)
		return "<KEY NOT FOUND>";
	if (keynum > 32 && keynum < 127)
	{	// printable ascii
		tinystr[0] = keynum;
		tinystr[1] = 0;
		return tinystr;
	}
	
	for (kn=keynames ; kn->name ; kn++)
		if (keynum == kn->keynum)
			return kn->name;

	return "<UNKNOWN KEYNUM>";
}


/*
===================
Key_StoreBinding
===================
*/
static void Key_StoreBinding (int keynum, char *binding)
{
	char	*new;
	int		l;

// free old bindings
	if (keybindings[keynum])
	{
		Z_Free (keybindings[keynum]);
		keybindings[keynum] = NULL;
	}
			
// allocate memory for new binding
	l = strlen (binding);	
	new = Z_Malloc (l+1);
	strcpy (new, binding);
	new[l] = 0;
	keybindings[keynum] = new;	
}

/*
===================
Key_SetBinding

The player's binding of a key (a bind, an unbind or a config). It replaces what a server bound to the key, and the player's
own binding the server's was keeping aside.
===================
*/
void Key_SetBinding (int keynum, char *binding)
{
	if (keynum == -1)
		return;

	if (key_server[keynum])
	{
		if (key_player[keynum])
			Z_Free (key_player[keynum]);
		key_player[keynum] = NULL;
		key_server[keynum] = false;
	}
	Key_StoreBinding (keynum, binding);
}

/*
===================
Key_SetServerBinding

A binding from text the server sent: it keeps the player's own binding aside, for Key_RestoreServerBindings, and is not
saved in the config file.
===================
*/
static void Key_SetServerBinding (int keynum, char *binding)
{
	if (!key_server[keynum])
	{
		key_player[keynum] = keybindings[keynum];
		keybindings[keynum] = NULL;
		key_server[keynum] = true;
	}
	Key_StoreBinding (keynum, binding);
}

/*
===================
Key_RestoreServerBindings

Gives every key a server bound its player's own binding back (none if it had none): the player has left the server.
===================
*/
void Key_RestoreServerBindings (void)
{
	int		i;

	for (i=0 ; i<256 ; i++)
	{
		if (!key_server[i])
			continue;
		if (keybindings[i])
			Z_Free (keybindings[i]);
		keybindings[i] = key_player[i];
		key_player[i] = NULL;
		key_server[i] = false;
	}
}

/*
===================
Key_AddBindingText

Adds text of the binding of key to the command buffer, as server text when a server made the binding
===================
*/
static void Key_AddBindingText (int key, char *text)
{
	if (key_server[key])
		Cbuf_AddServerText (text);
	else
		Cbuf_AddText (text);
}

/*
===================
Key_Unbind_f
===================
*/
void Key_Unbind_f (void)
{
	int		b;

	if (Cmd_Argc() != 2)
	{
		Com_Printf ("unbind <key> : remove commands from a key\n");
		return;
	}
	
	b = Key_StringToKeynum (Cmd_Argv(1));
	if (b==-1)
	{
		Com_Printf ("\"%s\" isn't a valid key\n", Cmd_Argv(1));
		return;
	}

	Key_SetBinding (b, "");
}

void Key_Unbindall_f (void)
{
	int		i;
	
	for (i=0 ; i<256 ; i++)
		if (keybindings[i])
			Key_SetBinding (i, "");
}


/*
===================
Key_Bind_f
===================
*/
void Key_Bind_f (void)
{
	int			i, c, b;
	char		cmd[1024];
	
	c = Cmd_Argc();

	if (c < 2)
	{
		Com_Printf ("bind <key> [command] : attach a command to a key\n");
		return;
	}
	b = Key_StringToKeynum (Cmd_Argv(1));
	if (b==-1)
	{
		Com_Printf ("\"%s\" isn't a valid key\n", Cmd_Argv(1));
		return;
	}

	if (c == 2)
	{
		if (keybindings[b])
			Com_Printf ("\"%s\" = \"%s\"\n", Cmd_Argv(1), keybindings[b] );
		else
			Com_Printf ("\"%s\" is not bound\n", Cmd_Argv(1) );
		return;
	}
	
// copy the rest of the command line
	cmd[0] = 0;		// start out with a null string
	for (i=2 ; i< c ; i++)
	{
		strcat (cmd, Cmd_Argv(i));
		if (i != (c-1))
			strcat (cmd, " ");
	}

	if (Cmd_FromServer ())
	{
		char	shown[256];

		if (!cmd[0] || cls.state < ca_connected)
			return;
		Key_SetServerBinding (b, cmd);
		Cmd_PrintableText (shown, sizeof(shown), cmd);
		Com_Printf ("Server bound %s to \"%s\"\n", Key_KeynumToString (b), shown);
		KPLOG (LA_CLIENT, LL_INFO, "bind.server", "key=%s cmd=%s", KPLog_Q (Key_KeynumToString (b)), KPLog_Q (shown));
		return;
	}
	Key_SetBinding (b, cmd);
}

/*
============
Key_WriteBindings

Writes lines containing "bind key value" for the player's own bindings, never a server's
============
*/
void Key_WriteBindings (FILE *f)
{
	int		i;
	char	*binding;

	for (i=0 ; i<256 ; i++)
	{
		binding = key_server[i] ? key_player[i] : keybindings[i];
		if (binding && binding[0])
			fprintf (f, "bind %s \"%s\"\n", Key_KeynumToString(i), binding);
	}
}


/*
============
Key_QueueBindings

Adds unbindall and the bind lines of the config file at path to the end of the command buffer; false when the file
cannot be read
============
*/
qboolean Key_QueueBindings (const char *path)
{
	FILE	*f;
	char	*text, *line, *end;
	int		len;

	f = FS_fopen (path, "rb");
	if (!f)
		return false;
	len = FS_filelength (f);
	if (len < 0)
	{
		fclose (f);
		return false;
	}
	text = Z_Malloc (len + 1);
	len = (int)fread (text, 1, len, f);
	fclose (f);
	text[len] = 0;

	Cbuf_AddLocalText ("unbindall\n");
	for (line = text; line; line = end ? end + 1 : NULL)
	{
		end = strchr (line, '\n');
		if (end)
			*end = 0;
		if (!strncmp (line, "bind ", 5))
		{
			Cbuf_AddLocalText (line);
			Cbuf_AddLocalText ("\n");
		}
	}
	Z_Free (text);
	return true;
}

/*
============
Key_Bindlist_f

============
*/
void Key_Bindlist_f (void)
{
	int		i;

	for (i=0 ; i<256 ; i++)
		if (keybindings[i] && keybindings[i][0])
			Com_Printf ("%s \"%s\"%s\n", Key_KeynumToString(i), keybindings[i], key_server[i] ? " (server)" : "");
}


/*
===================
Key_Init
===================
*/
void Key_Init (void)
{
	int		i;

	for (i=0 ; i<32 ; i++)
	{
		key_lines[i][0] = ']';
		key_lines[i][1] = 0;
	}
	key_linepos = 1;
	
//
// init ascii characters in console mode
//
	for (i=32 ; i<128 ; i++)
		consolekeys[i] = true;
	consolekeys[K_ENTER] = true;
	consolekeys[K_KP_ENTER] = true;
	consolekeys[K_TAB] = true;
	consolekeys[K_LEFTARROW] = true;
	consolekeys[K_KP_LEFTARROW] = true;
	consolekeys[K_RIGHTARROW] = true;
	consolekeys[K_KP_RIGHTARROW] = true;
	consolekeys[K_UPARROW] = true;
	consolekeys[K_KP_UPARROW] = true;
	consolekeys[K_DOWNARROW] = true;
	consolekeys[K_KP_DOWNARROW] = true;
	consolekeys[K_BACKSPACE] = true;
	consolekeys[K_HOME] = true;
	consolekeys[K_KP_HOME] = true;
	consolekeys[K_END] = true;
	consolekeys[K_KP_END] = true;
	consolekeys[K_PGUP] = true;
	consolekeys[K_KP_PGUP] = true;
	consolekeys[K_PGDN] = true;
	consolekeys[K_KP_PGDN] = true;
	consolekeys[K_SHIFT] = true;
	consolekeys[K_INS] = true;
	consolekeys[K_DEL] = true;
	consolekeys[K_KP_INS] = true;
	consolekeys[K_KP_DEL] = true;
	consolekeys[K_KP_SLASH] = true;
	consolekeys[K_KP_PLUS] = true;
	consolekeys[K_KP_MINUS] = true;
	consolekeys[K_KP_5] = true;

	consolekeys['`'] = false;
	consolekeys['~'] = false;

	for (i=0 ; i<256 ; i++)
		keyshift[i] = i;
	for (i='a' ; i<='z' ; i++)
		keyshift[i] = i - 'a' + 'A';
	keyshift['1'] = '!';
	keyshift['2'] = '@';
	keyshift['3'] = '#';
	keyshift['4'] = '$';
	keyshift['5'] = '%';
	keyshift['6'] = '^';
	keyshift['7'] = '&';
	keyshift['8'] = '*';
	keyshift['9'] = '(';
	keyshift['0'] = ')';
	keyshift['-'] = '_';
	keyshift['='] = '+';
	keyshift[','] = '<';
	keyshift['.'] = '>';
	keyshift['/'] = '?';
	keyshift[';'] = ':';
	keyshift['\''] = '"';
	keyshift['['] = '{';
	keyshift[']'] = '}';
	keyshift['`'] = '~';
	keyshift['\\'] = '|';

	menubound[K_ESCAPE] = true;
	for (i=0 ; i<12 ; i++)
		menubound[K_F1+i] = true;

//
// register our functions
//
	cl_sendarrows = Cvar_Get ("cl_sendarrows", "0", 0);
	Cmd_AddCommand ("bind",Key_Bind_f);
	Cmd_AddCommand ("unbind",Key_Unbind_f);
	Cmd_AddCommand ("unbindall",Key_Unbindall_f);
	Cmd_AddCommand ("bindlist",Key_Bindlist_f);
}

// where a key event went, as the input log's route= names it (Key_Route's value); KEYROUTE_NONE: not taken here
typedef enum
{
	KEYROUTE_NONE, KEYROUTE_WHEEL_CONSOLE, KEYROUTE_WHEEL_DEMO, KEYROUTE_REPEAT_IGNORED, KEYROUTE_ENGINE_CONSOLE,
	KEYROUTE_ENGINE_QUIT, KEYROUTE_LAYER, KEYROUTE_LAYER_REPEAT, KEYROUTE_ESCAPE_RELEASE, KEYROUTE_PUTAWAY,
	KEYROUTE_MAIN_MENU, KEYROUTE_MENU, KEYROUTE_RELEASE, KEYROUTE_BINDING, KEYROUTE_CHAT, KEYROUTE_CONSOLE,
	KEYROUTE_NUM
} keyroute_t;

static const char *const keyroute_names[KEYROUTE_NUM] =
{
	"none", "wheel.console", "wheel.demo", "repeat.ignored", "engine.console", "engine.quit", "layer", "layer.repeat",
	"escape.release", "escape.putaway", "escape.mainmenu", "menu", "release", "binding", "chat", "console"
};

/*
===================
Key_WheelScroll

The mouse wheel scrolls the console; true when it did
===================
*/
static qboolean Key_WheelScroll (int key, qboolean down)
{
	// the wheel scrolls the console like PgUp and PgDn whenever the console is shown
	if ((key == K_MWHEELUP || key == K_MWHEELDOWN)
		&& (cls.key_dest == key_console || (cls.key_dest == key_game && cls.state != ca_active)))
	{
		if (down)
			Key_Console (key == K_MWHEELUP ? K_PGUP : K_PGDN);
		return true;
	}

	return false;
}

/*
===================
Key_WheelDemo

While a demo plays the mouse wheel controls it; true when it did
===================
*/
static qboolean Key_WheelDemo (int key, qboolean down)
{
	// while a demo plays the wheel controls it (cl_demoplay.c)
	if ((key == K_MWHEELUP || key == K_MWHEELDOWN) && cls.key_dest == key_game && CL_DemoPlaying ())
	{
		if (down)
			CL_DemoWheel (key == K_MWHEELUP ? 1 : -1, keydown[K_SHIFT], keydown[K_CTRL]);
		return true;
	}

	return false;
}

/*
===================
Key_Diverted

The mouse wheel's two uses; the route when one took the event
===================
*/
static int Key_Diverted (int key, qboolean down)
{
	if (Key_WheelScroll (key, down))
		return KEYROUTE_WHEEL_CONSOLE;
	if (Key_WheelDemo (key, down))
		return KEYROUTE_WHEEL_DEMO;
	return KEYROUTE_NONE;
}

/*
===================
Key_Repeat

Counts the key's presses; true when it is an auto-repeat the game ignores (a layer that is asked gets every
auto-repeat)
===================
*/
static qboolean Key_Repeat (int key, qboolean down, qboolean layer)
{
	// update auto-repeat status
	if (down)
	{
		key_repeats[key]++;
		// autorepeats are ignored in the game; menus, the console and the chat prompt take them all
		if (cls.key_dest == key_game && cls.state == ca_active && !layer
			&& key_repeats[key] > 1)
			return true;
	}
	else
		key_repeats[key] = 0;

	return false;
}

/*
===================
Key_LayerAsked

Whether a module's screen layer gets the key first: its layer takes input and is on top (the menus' own layers take
every key), or the game has the keys in a running game and a game-mode layer is stacked (they are then asked from the
top down: the layers that take input are above them, and key_menu holds while any is stacked)
===================
*/
static qboolean Key_LayerAsked (void)
{
	return (cls.key_dest == key_menu && !M_MenuShown ())
		|| (cls.key_dest == key_game && cls.state == ca_active && KP_ScreenLayerDepth ());
}

/*
===================
Key_LayerTook

Offers a pressed key to the module's layer on top, or to the game-mode layers from the top down; the route when the key
is done with: KEYROUTE_LAYER when a layer took it, KEYROUTE_LAYER_REPEAT when they declined an auto-repeat, which the
game ignores. A declined first press goes on as if no layer were there (KEYROUTE_NONE).
===================
*/
static int Key_LayerTook (int key)
{
	if (!KP_ScreenLayersKey (key, true, key_repeats[key] - 1))
		return key_repeats[key] > 1 ? KEYROUTE_LAYER_REPEAT : KEYROUTE_NONE;

	if (key != K_ESCAPE)	// the menu key's release never clears these
	{
		keydown[key] = true;
		if (key_repeats[key] == 1)
			key_layer[key] = true;
	}
	return KEYROUTE_LAYER;
}

/*
===================
Key_EngineKey

The keys the engine keeps for itself, the console key and win_f12quit's F12; the route when it took the event
===================
*/
static int Key_EngineKey (int key, qboolean down)
{
	// console key is hardcoded, so the user can never unbind it
	if (key == '`' || key == '~')
	{
		if (down)
		{
			Con_ToggleConsole_f ();
			key_drop_text = true;
		}
		return KEYROUTE_ENGINE_CONSOLE;
	}

	// win_f12quit (as the community patch's "allow f12 to quit"; the patch's cvar name is not known): F12 quits whatever it is bound to
	if (key == K_F12 && down)
	{
		static cvar_t	*win_f12quit;

		if (!win_f12quit)
			win_f12quit = Cvar_Get ("win_f12quit", "0", CVAR_ARCHIVE);
		if (win_f12quit->value)
		{
			Cbuf_AddText ("quit\n");
			return KEYROUTE_ENGINE_QUIT;
		}
	}

	return KEYROUTE_NONE;
}

/*
===================
Key_SendArrow

An arrow key reaches the game as a command
===================
*/
static void Key_SendArrow (int key)
{
	// the arrow keys reach the game as commands when cl_sendarrows is set or a server runs in this process
	if (key_repeats[key] == 1 && (cl_sendarrows->value || Com_ServerState ()))
	{
		if (key == K_LEFTARROW)
			Cbuf_AddText ("cmd leftarrow\n");
		else if (key == K_RIGHTARROW)
			Cbuf_AddText ("cmd rightarrow\n");
		else if (key == K_UPARROW)
			Cbuf_AddText ("cmd uparrow\n");
		else if (key == K_DOWNARROW)
			Cbuf_AddText ("cmd downarrow\n");
	}
}

/*
===================
Key_Extras

What a key press does besides its binding: names an unbound mouse button, starts a demo's view drag, sends an arrow key
===================
*/
static void Key_Extras (int key)
{
	if (key >= 200 && !keybindings[key] && key_repeats[key] == 1)
		Com_Printf ("%s is unbound, hit F4 to set.\n", Key_KeynumToString (key) );

	if (key == K_MOUSE1)
		CL_ViewDrag (true);		// a demo's view is turned by hand while the left button is held

	Key_SendArrow (key);
}

/*
===================
Key_EscapePressed

The menu key pressed with no menu open: puts away the inventory or help computer, or opens the main menu; the route
===================
*/
static int Key_EscapePressed (void)
{
	// layout bit 1 is the scoreboard; 2 and 4 are the inventory and the help computer
	if ((cl.frame.playerstate.stats[STAT_LAYOUTS] & (2 | 4)) && cls.key_dest == key_game)
	{	// put away help computer / inventory
		Cbuf_AddText ("cmd putaway\n");
		return KEYROUTE_PUTAWAY;
	}
	switch (cls.key_dest)
	{
	case key_message:
		Key_Message (K_ESCAPE);
		return KEYROUTE_CHAT;
	case key_menu:		// a module's layer declined it
	case key_game:
	case key_console:
		M_Menu_Main_f ();
		return KEYROUTE_MAIN_MENU;
	default:
		Com_Error (ERR_FATAL, "Bad cls.key_dest");
	}
	return KEYROUTE_NONE;
}

/*
===================
Key_Escape

The menu key's press or release (the route). The release goes to the layer that holds the press, whatever key_dest is
by then (a no-op when none does). A press goes to the menu on top; a module's layer that declined it leaves it to open
the main menu over the layer (a game-mode layer: to do what the game does).
===================
*/
static int Key_Escape (qboolean down, qboolean layer)
{
	// menu key is hardcoded, so the user can never unbind it
	if (!down)
	{
		KP_ScreenLayersKey (K_ESCAPE, false, 0);
		return KEYROUTE_ESCAPE_RELEASE;
	}
	if (cls.key_dest == key_menu && !layer)
	{	// to the menu on top of the stack: it goes back
		KP_ScreenLayersKey (K_ESCAPE, true, key_repeats[K_ESCAPE] - 1);
		return KEYROUTE_MENU;
	}
	return Key_EscapePressed ();
}

/*
===================
Key_Uncount

A key goes up: it no longer counts for BUTTON_ANY, unless a module's layer took its press, which was not counted
===================
*/
static void Key_Uncount (int key)
{
	keydown[key] = false;
	if (key_layer[key])
	{
		key_layer[key] = false;
		return;
	}
	anykeydown--;
	if (anykeydown < 0)
		anykeydown = 0;
}

/*
===================
Key_Released

A key's release: ends a demo's view drag, the release to the layer that holds the press, then the -command of a +
binding (and of the shifted key's), even in console mode
===================
*/
static void Key_Released (int key, unsigned time)
{
	char	*kb;
	char	cmd[1024];

	Key_Uncount (key);
	if (key == K_MOUSE1)
		CL_ViewDrag (false);		// a demo's view is turned by hand while the left button is held

//
// key up events only generate commands if the game key binding is
// a button command (leading + sign).  These will occur even in console mode,
// to keep the character from continuing an action started before a console
// switch.  Button commands include the kenum as a parameter, so multiple
// downs can be matched with ups
//
	KP_ScreenLayersKey (key, false, 0);	// the release to the layer that holds the press
	kb = keybindings[key];
	if (kb && kb[0] == '+')
	{
		Com_sprintf (cmd, sizeof(cmd), "-%s %i %i\n", kb+1, key, time);
		Key_AddBindingText (key, cmd);
	}
	if (keyshift[key] != key)
	{
		kb = keybindings[keyshift[key]];
		if (kb && kb[0] == '+')
		{
			Com_sprintf (cmd, sizeof(cmd), "-%s %i %i\n", kb+1, key, time);
			Key_AddBindingText (keyshift[key], cmd);
		}
	}
}

/*
===================
Key_BindingRuns

Whether a pressed key goes to the interpreter instead of the menu, the console or the chat prompt. layer: a module's
layer declined the key, so its binding runs, as with no layer.
===================
*/
static qboolean Key_BindingRuns (int key, qboolean layer)
{
	// if not a consolekey, send to the interpreter no matter what mode is
	return (cls.key_dest == key_menu && (layer || (menubound[key] && M_MenuShown ())))
	|| (cls.key_dest == key_console && !consolekeys[key])
	|| (cls.key_dest == key_game && ( cls.state == ca_active || !consolekeys[key] ) );
}

/*
===================
Key_RunBinding

Queues a pressed key's binding. A + command gets the key number and the time as parameters; any other command holds
the key events after it until it has run (Key_Waiting), because it may change where the keys go. The wheel holds
nothing: its notches would queue up behind their commands.
===================
*/
static void Key_RunBinding (int key, unsigned time)
{
	char	*kb;
	char	cmd[1024];

	kb = keybindings[key];
	if (kb)
	{
		if (kb[0] == '+')
		{	// button commands add keynum and time as a parm
			Com_sprintf (cmd, sizeof(cmd), "%s %i %i\n", kb, key, time);
			Key_AddBindingText (key, cmd);
			if (!strncmp (kb, "+attack", 7) && cls.key_dest == key_game)
				CL_NetStats_FirePressed (true);		// net.shot times the press from the key event (cl_netstats.c)
		}
		else
		{
			Key_AddBindingText (key, kb);
			Key_AddBindingText (key, "\n");
			if (key != K_MWHEELUP && key != K_MWHEELDOWN && key != K_MWHEELLEFT && key != K_MWHEELRIGHT)
			{
				key_waiting = true;
				key_wait_run = Cbuf_Runs ();
			}
			key_drop_text = cls.key_dest != key_menu;	// a menu's layer that declined the key still gets its character
		}
	}
}

/*
===================
Key_Waiting

True while a command queued by a pressed key has not started to run. The system layer holds the later events until
then, so they go where the command sends them (the letters after the chat key go into the chat line).
===================
*/
qboolean Key_Waiting (void)
{
	return key_waiting && Cbuf_Runs () == key_wait_run;
}

/*
===================
Key_Typed

A pressed key no binding took: the menu on top, the chat prompt or the console gets it (the route)
===================
*/
static int Key_Typed (int key)
{
	if (cls.key_dest == key_menu)
	{	// the key as the keyboard's place gives it: a menu applies shift itself (Key_Shifted)
		KP_ScreenLayersKey (key, true, key_repeats[key] - 1);
		return KEYROUTE_MENU;
	}

	if (shift_down)
		key = keyshift[key];

	switch (cls.key_dest)
	{
	case key_message:
		Key_Message (key);
		return KEYROUTE_CHAT;

	case key_game:
	case key_console:
		Key_Console (key);
		return KEYROUTE_CONSOLE;
	default:
		Com_Error (ERR_FATAL, "Bad cls.key_dest");
	}
	return KEYROUTE_NONE;
}

/*
===================
Key_Route

Where a key event goes: the first step that takes it, in order. The route is what the input log names.
===================
*/
static int Key_Route (int key, qboolean down, unsigned time)
{
	qboolean	layer;
	int			route;

	if (down)
		key_drop_text = false;
	if ((route = Key_Diverted (key, down)) != KEYROUTE_NONE)
		return route;

	layer = Key_LayerAsked ();
	if (Key_Repeat (key, down, layer))
		return KEYROUTE_REPEAT_IGNORED;

	if (key == K_SHIFT)
		shift_down = down;

	if ((route = Key_EngineKey (key, down)) != KEYROUTE_NONE)
		return route;

	if (down && layer && (route = Key_LayerTook (key)) != KEYROUTE_NONE)
		return route;

	if (down)
		Key_Extras (key);

	if (key == K_ESCAPE)
		return Key_Escape (down, layer);

	if (!down)
	{
		Key_Released (key, time);
		return KEYROUTE_RELEASE;
	}

	// track if any key is down for BUTTON_ANY
	keydown[key] = true;
	if (key_repeats[key] == 1)
		anykeydown++;

	if (Key_BindingRuns (key, layer))
	{
		Key_RunBinding (key, time);
		return KEYROUTE_BINDING;
	}
	return Key_Typed (key);
}

// whether the keys are the game's: they go to the game, which is running
static qboolean Key_GameHasKeys (void)
{
	return cls.key_dest == key_game && cls.state == ca_active;
}

/*
===================
Key_LogPrivate

A key that types a character is not named in the log while text can be typed (the console, the chat prompt, a menu or a
layer): its name would spell what the player types, passwords included. Decided when the event starts; the accepted
limit is a typed key released after the game got the keys back (the menu closed on its Enter), which is named.
===================
*/
static qboolean Key_LogPrivate (int key)
{
	return ((key >= 32 && key <= 126) || Key_KeypadKey (key) != key || key == K_KP_SLASH || key == K_KP_MINUS
		|| key == K_KP_PLUS) && !Key_GameHasKeys ();
}

/*
===================
Key_LogEvent

Writes the input.key event of a key event whose note Key_Event opened and ends it. A key the game had before and
after, with no layer asked and no stack change, is at trace level: every key of play would else fill the log's ring at
debug.
===================
*/
static void Key_LogEvent (int key, qboolean down, int route, qboolean typed, qboolean game_before)
{
	char	text[KP_SCREEN_NOTE_TEXT], repeat[24];
	int		level = (game_before && Key_GameHasKeys () && !KP_ScreenLayersNoted ()) ? LL_TRACE : LL_DEBUG;

	if (!KPLOG_ON (LA_INPUT, level))
	{	// trace is off: the note is closed with no text made
		KP_ScreenLayersNoteEnd (NULL, 0);
		return;
	}
	KP_ScreenLayersNoteEnd (text, sizeof(text));
	repeat[0] = 0;
	if (down)
		Com_sprintf (repeat, sizeof(repeat), " repeat=%d", key_repeats[key] > 1 ? key_repeats[key] - 1 : 0);
	KPLOG (LA_INPUT, level, "input.key", "key=%s down=%d%s route=%s %s",
		typed ? "char" : KPLog_Q (Key_KeynumToString (key)), down ? 1 : 0, repeat, keyroute_names[route], text);
}

/*
===================
Key_Event

Called by the system between frames for both key up and key down events
Should NOT be called during an interrupt!
===================
*/
void Key_Event (int key, qboolean down, unsigned time)
{
	qboolean	game_before, typed;
	int			route;

	if (in_script->value)
		return;

	if (!KP_ScreenLayersNoteBegin ())	// logging is off, or a key event is handling this one: no line of its own
	{
		Key_Route (key, down, time);
		return;
	}
	game_before = Key_GameHasKeys ();
	typed = Key_LogPrivate (key);
	route = Key_Route (key, down, time);
	Key_LogEvent (key, down, route, typed, game_before);
}

/*
===================
Key_ClearStates
===================
*/
void Key_ClearStates (void)
{
	int		i;

	KP_ScreenLayersCancel ();	// the layers' presses are cancelled, not released
	anykeydown = false;

	for (i=0 ; i<256 ; i++)
	{
		key_layer[i] = false;
		if ( keydown[i] || key_repeats[i] )
			Key_Event( i, false, 0 );
		keydown[i] = 0;
		key_repeats[i] = 0;
	}
}
