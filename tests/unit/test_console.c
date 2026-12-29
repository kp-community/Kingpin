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
// unit tests of the console's notify lines (client/console.c): what clears them, and chat lines that keep their time
#include "acutest.h"
#include "../../client/console.c"		// NOLINT(bugprone-suspicious-include): the unit under test
#include "fakes.h"


// what console.c reads of the client, the keyboard, the menu, the file system and the log: nothing the notify lines use
client_state_t	cl;
client_static_t	cls;
viddef_t		viddef;
refexport_t		re;
cvar_t			*cl_oldchat;
char			chat_buffer[MAXCMDLINE];
int				chat_bufferpos;
qboolean		chat_team;
char			key_lines[32][MAXCMDLINE];
int				edit_line, key_edittime, key_linepos;
const char		*kplog_area_names[LA_NUM];

qboolean CL_DownloadLine (char *text, int size) { (void)text; (void)size; return false; }
void Cbuf_AddText (char *text) { (void)text; }
void Cmd_AddCommand (char *cmd_name, xcommand_t function) { (void)cmd_name; (void)function; }
int Cmd_Argc (void) { return 0; }
char *Cmd_Argv (int arg) { (void)arg; return ""; }
const char *Com_ReleaseText (void) { return ""; }
int Com_ServerState (void) { return 0; }
cvar_t *Cvar_Set (char *var_name, char *value) { (void)var_name; (void)value; return NULL; }
void Cvar_SetValue (char *var_name, float value) { (void)var_name; (void)value; }
char *Cvar_VariableString (char *var_name) { (void)var_name; return ""; }
float Cvar_VariableValue (char *var_name) { (void)var_name; return 0; }
void FS_CreatePath (char *path) { (void)path; }
char *FS_Gamedir (void) { return ""; }
qboolean FS_NameInGame (const char *name) { (void)name; return true; }
FILE *FS_fopen (const char *path, const char *mode) { (void)path; (void)mode; return NULL; }
int FS_remove (const char *path) { (void)path; return 0; }
int KPLog_ConsoleWants (int area, int level, int flags) { (void)area; (void)level; (void)flags; return 1; }
unsigned KPLog_First (void) { return 0; }
unsigned KPLog_Next (void) { return 0; }
int KPLog_Record (unsigned seq, logrecord_t *r, char *buf, int bufsize) { (void)seq; (void)r; (void)buf; (void)bufsize; return 0; }
void KPLog_SetConsoleSink (kplog_consink_t sink, void (*levels_changed) (void)) { (void)sink; (void)levels_changed; }
void M_ForceMenuOff (void) {}
void M_Menu_Main_f (void) {}
void SCR_AddDirtyPoint (int x, int y) { (void)x; (void)y; }
int SCR_ConAdvance (void) { return 8; }
float SCR_ConScale (void) { return 1; }
void SCR_EndLoadingPlaque (void) {}
qboolean SCR_HudClassic (void) { return false; }

static void console_start (void)
{
	memset (&con, 0, sizeof(con));
	memset (&cls, 0, sizeof(cls));
	con.initialized = true;
	con.linewidth = 80;
	con.totallines = 100;
	con.current = -1;
	con.display = -1;
	cls.realtime = 1000;
}

// the time of the newest printed line
static float newest_time (void)
{
	return CON_TIME (con.current);
}

static void test_clear_keeps_chat (void)
{
	int		ordinary, chat;

	console_start ();
	Con_PrintRaw ("an ordinary line\n", 0, LL_INFO, true);
	ordinary = con.current;
	Con_PrintRaw ("bob: hello\n", LF_CHAT, LL_INFO, true);
	chat = con.current;
	TEST_CHECK (CON_TIME (ordinary) == 1000);
	TEST_CHECK (CON_TIME (chat) == 1000);

	Con_ClearNotifyKeepChat ();
	TEST_CHECK (CON_TIME (ordinary) == 0);
	TEST_CHECK (CON_TIME (chat) == 1000);
}

static void test_clear_all (void)
{
	console_start ();
	Con_PrintRaw ("an ordinary line\n", 0, LL_INFO, true);
	Con_PrintRaw ("bob: hello\n", LF_CHAT, LL_INFO, true);
	Con_ClearNotify ();
	TEST_CHECK (CON_TIME (con.current) == 0);
	TEST_CHECK (CON_TIME (con.current - 1) == 0);
}

// a chat line printed after a clear shows as usual
static void test_chat_after_clear (void)
{
	console_start ();
	Con_ClearNotifyKeepChat ();
	Con_PrintRaw ("bob: hi\n", LF_CHAT, LL_INFO, true);
	TEST_CHECK (newest_time () == 1000);
}

TEST_LIST = {
	{ "clear_keeps_chat", test_clear_keeps_chat },
	{ "clear_all", test_clear_all },
	{ "chat_after_clear", test_chat_after_clear },
	{ NULL, NULL }
};
