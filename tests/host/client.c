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
// the headless test host's client side: no window and no input devices, the null renderer in place of ref_gl, and
// what the host reads of the client's state
#include "../../client/client.h"
#include "../replay/rrtext.h"
#include "../loaders/assets.h"
#include "host.h"

refexport_t	re;
viddef_t	viddef;
cvar_t		*vid_gamma, *vid_ref, *vid_fullscreen;
cvar_t		*win_allowalttab;
unsigned	sys_frame_time;

static void VID_NewWindow (int width, int height)
{
	viddef.width = width;
	viddef.height = height;
}

int Key_StringToKeynum (char *str);		// keys.c

static int	host_numlock = 1;

// the key a word names as bind knows it (a character, or a name: L_ARROW, KP_LEFTARROW, F1, ...); 0 when none is
static int Host_KeyNum (char *name)
{
	int		key = Key_StringToKeynum (name);

	if (key > 0)
		return key;
	Com_Printf ("%s: no key named %s\n", Cmd_Argv (0), name);
	return 0;
}

// host_key KEY...: each KEY (a character or a key's name, with CTRL+, SHIFT+ and ALT+ in front to hold those keys around it)
// goes down and up, as the keyboard would send it. Text is not typed this way: host_char does that.
static void Host_Key_f (void)
{
	static const struct { char *prefix; int key; } mods[] = { { "ctrl+", K_CTRL }, { "shift+", K_SHIFT }, { "alt+", K_ALT } };
	int		i, m, held[3], key;
	char	*name;

	for (i = 1; i < Cmd_Argc (); i++)
	{
		name = Cmd_Argv (i);
		memset (held, 0, sizeof(held));
		for (m = 0; m < 3; m++)
			if (!Q_strncasecmp (name, mods[m].prefix, (int)strlen (mods[m].prefix)) && name[strlen (mods[m].prefix)])
			{
				held[m] = 1;
				name += strlen (mods[m].prefix);
				m = -1;		// another modifier may follow
			}
		key = Host_KeyNum (name);
		if (!key)
			continue;
		for (m = 0; m < 3; m++)
			if (held[m])
				Key_Event (mods[m].key, true, (unsigned)host_time);
		Key_Event (key, true, (unsigned)host_time);
		Key_Event (key, false, (unsigned)host_time);
		for (m = 2; m >= 0; m--)
			if (held[m])
				Key_Event (mods[m].key, false, (unsigned)host_time);
	}
}

// host_keydown KEY / host_keyup KEY: a key held for a while (movement keys)
static void Host_KeyDown_f (void)
{
	int		key = Host_KeyNum (Cmd_Argv (1));

	if (key)
		Key_Event (key, true, (unsigned)host_time);
}

static void Host_KeyUp_f (void)
{
	int		key = Host_KeyNum (Cmd_Argv (1));

	if (key)
		Key_Event (key, false, (unsigned)host_time);
}

// host_char TEXT: the characters TEXT holds are typed, as the keyboard layout makes them (the system layer's text input); the
// words after the first are typed after a space each
static void Host_Char_f (void)
{
	char	*c;
	int		i;

	for (i = 1; i < Cmd_Argc (); i++)
	{
		if (i > 1)
			Key_Char (' ');
		for (c = Cmd_Argv (i); *c; c++)
			Key_Char ((unsigned char)*c);
	}
}

// the events host_input queued, handed to the client by Sys_SendKeyEvents
typedef struct
{
	int			key;		// the key, or 0 for text
	qboolean	down;
	char		text;		// the character typed (key is 0)
	unsigned	time;
} hostinput_t;
static hostinput_t	host_inputs[64];
static int			host_input_count, host_input_next;

// host_input EVENT...: queues a burst of events, as the system layer has them after a stall; their times are 10 ms
// apart and the last is now. KEY+ and KEY- press and release a key (a character or a key's name); =C types the
// character C. Sys_SendKeyEvents hands them over in order and holds them while Key_Waiting, as the SDL pump does.
static void Host_Input_f (void)
{
	int			i, n = Cmd_Argc () - 1;
	char		name[32], *arg;
	size_t		len;
	hostinput_t	*in;

	host_input_count = host_input_next = 0;
	if (n > (int)(sizeof(host_inputs) / sizeof(host_inputs[0])))
	{
		Com_Printf ("host_input: more than %d events\n", (int)(sizeof(host_inputs) / sizeof(host_inputs[0])));
		return;
	}
	for (i = 1; i <= n; i++)
	{
		arg = Cmd_Argv (i);
		len = strlen (arg);
		in = &host_inputs[host_input_count];
		memset (in, 0, sizeof(*in));
		in->time = (unsigned)host_time - 10 * (n - i);
		if (arg[0] == '=' && arg[1])
			in->text = arg[1];
		else if (len >= 2 && len < sizeof(name) && (arg[len - 1] == '+' || arg[len - 1] == '-'))
		{
			memcpy (name, arg, len - 1);
			name[len - 1] = 0;
			in->key = Host_KeyNum (name);
			in->down = arg[len - 1] == '+';
			if (!in->key)
				continue;
		}
		else
		{
			Com_Printf ("host_input: %s is not KEY+, KEY- or =C\n", arg);
			continue;
		}
		host_input_count++;
	}
}

// host_charcode N: the character with the code N is typed (one a command line cannot hold, such as the double quote)
static void Host_CharCode_f (void)
{
	Key_Char (atoi (Cmd_Argv (1)));
}

// host_conhas TEXT: in how many lines of the console's text TEXT is found
static void Host_ConHas_f (void)
{
	char	line[512];
	int		l, n = 0, width = con.linewidth < (int)sizeof(line) - 1 ? con.linewidth : (int)sizeof(line) - 1;

	for (l = 0; l < con.totallines; l++)
	{
		memcpy (line, con.text + l * con.linewidth, width);
		line[width] = 0;
		if (strstr (line, Cmd_Argv (1)))
			n++;
	}
	Com_Printf ("host_conhas [%s] %d\n", Cmd_Argv (1), n);
}

// host_lastevent EVENT: the text of the newest record in the log's ring that is the event EVENT ("input.key"), as
// "host_lastevent TEXT", or "host_lastevent EVENT none"
static void Host_LastEvent_f (void)
{
	static char	buf[4096];
	const char	*event = Cmd_Argv (1);
	size_t		len = strlen (event);
	unsigned	seq = KPLog_Next (), first = KPLog_First ();
	logrecord_t	r;

	while (seq-- > first)
	{
		if (KPLog_Record (seq, &r, buf, sizeof(buf)) && (r.flags & LF_EVENT)
			&& !strncmp (r.text, event, len) && r.text[len] == ' ')
		{
			Com_Printf ("host_lastevent %s\n", r.text);
			return;
		}
	}
	Com_Printf ("host_lastevent %s none\n", event);
}

// host_numlock 0|1: what Sys_NumLockOn says
static void Host_NumLock_f (void)
{
	host_numlock = atoi (Cmd_Argv (1));
}

static char	host_clipboard[MAXCMDLINE];		// the clipboard's text; empty when it holds nothing

// host_clipboard TEXT...: the clipboard holds the words, joined by spaces, with each ' turned into " (a command
// line cannot hold a " inside a quoted word); with no words it is empty
static void Host_Clipboard_f (void)
{
	char	*c;
	int		i, len = 0;

	host_clipboard[0] = 0;
	for (i = 1; i < Cmd_Argc () && len < (int)sizeof(host_clipboard) - 1; i++)
	{
		Com_sprintf (host_clipboard + len, (int)sizeof(host_clipboard) - len, "%s%s", i > 1 ? " " : "", Cmd_Argv (i));
		len = (int)strlen (host_clipboard);
	}
	for (c = host_clipboard; *c; c++)
		if (*c == '\'')
			*c = '"';
}

// host_conline, host_chatline, host_keydest: what the typed lines hold, and where the keys go, written to the console
static void Host_ConLine_f (void)
{
	Com_Printf ("host_conline [%s] %d\n", key_lines[edit_line] + 1, key_linepos - 1);
}

static void Host_ChatLine_f (void)
{
	Com_Printf ("host_chatline [%s] %d\n", chat_buffer, chat_bufferpos);
}

static const char	*keydest_names[] = { "game", "console", "message", "menu" };

static void Host_KeyDest_f (void)
{
	Com_Printf ("host_keydest %s\n", keydest_names[cls.key_dest]);
}

// host_menu: how many menus are open (the screen layers' stack) and where the keys go
static void Host_Menu_f (void)
{
	Com_Printf ("host_menu depth %d keys %s\n", KP_ScreenLayerDepth (), keydest_names[cls.key_dest]);
}

// host_anykey LABEL: how many keys are held down (BUTTON_ANY's count), after the label: a scene gives each check its
// own label, so that an earlier line with the same count does not stand for a later check
static void Host_AnyKey_f (void)
{
	Com_Printf ("host_anykey %s %d\n", Cmd_Argv (1), anykeydown);
}

// host_demo: whether a demo is playing, at what speed (0 is stopped) and how many of its messages have been played
static void Host_Demo_f (void)
{
	Com_Printf ("host_demo playing %d speed %g messages %d\n", CL_DemoPlaying (), CL_DemoSpeed (), CL_DemoFrames ());
}

// host_unprep: what a vid_restart does to the client before the renderer is loaded again (sdl/vid_sdl.c): the world is no
// longer registered, while the sounds stay; the next frame registers the map again
static void Host_Unprep_f (void)
{
	cl.refresh_prepped = false;
}

// host_regs: how many map registrations the renderer has begun (re.BeginRegistration); host_state: the client's state and the
// server's
static int	host_registrations;
static void	(*host_begin_registration) (char *map);

static void Host_BeginRegistration (char *map)
{
	host_registrations++;
	host_begin_registration (map);
}

static void	(*host_free_images) (void);
static int	host_frees;

// the call is a debug event of the log, so that a test sees where in a change of the sources it comes
static void Host_FreeImages (void)
{
	KPLOG (LA_RENDER, LL_DEBUG, "host.freeimages", "n=%d", ++host_frees);
	host_free_images ();
}

static void Host_Regs_f (void)
{
	Com_Printf ("host_regs %d\n", host_registrations);
}

static void Host_State_f (void)
{
	Com_Printf ("host_state client %d server %d\n", (int)cls.state, (int)Com_ServerState ());
}

// host_spoof ADDRESS WORD TEXT: a connectionless datagram "WORD\nTEXT\n" from ADDRESS reaches the client
static void Host_Spoof_f (void)
{
	char	data[MAX_MSGLEN];
	int		len;

	if (Cmd_Argc () != 4)
	{
		Com_Printf ("usage: host_spoof ADDRESS WORD TEXT\n");
		return;
	}
	len = snprintf (data, sizeof(data), "\377\377\377\377%s\n%s\n", Cmd_Argv (2), Cmd_Argv (3));
	if (len < 0 || len >= (int)sizeof(data))
	{
		Com_Printf ("host_spoof: the text is too long\n");
		return;
	}
	if (!Host_QueueForClient (Cmd_Argv (1), data, len + 1))
		Com_Printf ("host_spoof: %s is no address\n", Cmd_Argv (1));
}

// host_netdrop MS: every datagram the server sends the client is lost for the next MS milliseconds of the virtual clock
// (net_queue.c); what the client sends still arrives. A link that is down for a while (the scene kpnp_starved)
static void Host_NetDrop_f (void)
{
	int		msec = atoi (Cmd_Argv (1));

	if (Cmd_Argc () != 2 || msec < 1 || msec > 60000)
	{
		Com_Printf ("usage: host_netdrop MS (1 to 60000)\n");
		return;
	}
	Host_NetDrop (msec);
	Com_Printf ("host_netdrop %d\n", msec);
}

// ---- host_parts ----

static int	parts_entities[8];		// the server entities whose scene entries the next scene lists, in the order asked
static qboolean	parts_origin[8];	// and whether each one's lines give the entry's origin
static int	parts_count;
static int	parts_handle;			// the scene registration, made by the first host_parts

// an angle in degrees as the scene lines print it: -180 to 180 in tenths, never "-0.0"
static float Parts_Angle (float a)
{
	a = fmodf (a, 360);
	if (a > 180)
		a -= 360;
	else if (a <= -180)
		a += 360;
	return floorf (a * 10 + 0.5f) / 10;
}

// a length as the scene lines print it: in tenths, never "-0.0"
static float Parts_Length (float v)
{
	return floorf (v * 10 + 0.5f) / 10;
}

static void Parts_List (int number, qboolean origin)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };
	const entity_t	*ent;
	char			where[96];
	int				i, count = KP_SceneEntityCount ();

	where[0] = 0;
	for (i = 0; i < count; i++)
	{
		ent = KP_SceneEntity (i, &info);
		if (!ent || info.kind != KP_SCENE_SERVER || info.number != number)
			continue;
		if (origin)
			snprintf (where, sizeof(where), " origin %.1f,%.1f,%.1f", Parts_Length (ent->origin[0]),
				Parts_Length (ent->origin[1]), Parts_Length (ent->origin[2]));
		Com_Printf ("host_parts %d part %d%s angles %.1f,%.1f,%.1f frame %d\n", number, info.part, where,
			Parts_Angle (ent->angles[0]), Parts_Angle (ent->angles[1]), Parts_Angle (ent->angles[2]), ent->frame);
	}
	Com_Printf ("host_parts %d end\n", number);
}

static void Parts_SceneAssembled (void *user, const kpframe_t *frame)
{
	int		i;

	for (i = 0; i < parts_count; i++)
		Parts_List (parts_entities[i], parts_origin[i]);
	parts_count = 0;
}

static const kpframeevents_t	parts_events = { KPFRAMEEVENTS_INIT, .SceneAssembled = Parts_SceneAssembled };

// host_parts N [origin]: at the next scene, prints one line for each scene entry of server entity N, in the scene's
// order, then "host_parts N end" (tests/README.md gives the lines' form); up to eight entities a scene. It registers in
// the modules' table because a scene records where an entry came from only for a module's registration
static void Host_Parts_f (void)
{
	int			number = atoi (Cmd_Argv (1));
	qboolean	origin = Cmd_Argc () == 3 && !strcmp (Cmd_Argv (2), "origin");

	if ((Cmd_Argc () != 2 && !origin) || number < 1 || number >= MAX_EDICTS
		|| parts_count == (int)(sizeof (parts_entities) / sizeof (parts_entities[0])))
	{
		Com_Printf ("usage: host_parts ENTITY [origin] (up to eight a scene)\n");
		return;
	}
	if (!parts_handle)
		parts_handle = KP_FrameEventsAdd (&parts_events, NULL);
	parts_origin[parts_count] = origin;
	parts_entities[parts_count++] = number;
}

// the null renderer, loaded through its GetRefAPIEx as the engine loads a renderer library (sdl/vid_sdl.c), with
// the imports it uses
void VID_Init (void)
{
	refimport_t	ri;

	vid_ref = Cvar_Get ("vid_ref", "gl", CVAR_ARCHIVE);
	vid_fullscreen = Cvar_Get ("vid_fullscreen", "0", CVAR_ARCHIVE);
	vid_gamma = Cvar_Get ("vid_gamma", "0.5", CVAR_ARCHIVE);
	win_allowalttab = Cvar_Get ("win_allowalttab", "1", CVAR_ARCHIVE);
	Cmd_AddCommand ("host_key", Host_Key_f);
	Cmd_AddCommand ("host_keydown", Host_KeyDown_f);
	Cmd_AddCommand ("host_keyup", Host_KeyUp_f);
	Cmd_AddCommand ("host_char", Host_Char_f);
	Cmd_AddCommand ("host_input", Host_Input_f);
	Cmd_AddCommand ("host_numlock", Host_NumLock_f);
	Cmd_AddCommand ("host_charcode", Host_CharCode_f);
	Cmd_AddCommand ("host_conhas", Host_ConHas_f);
	Cmd_AddCommand ("host_lastevent", Host_LastEvent_f);
	Cmd_AddCommand ("host_clipboard", Host_Clipboard_f);
	Cmd_AddCommand ("host_conline", Host_ConLine_f);
	Cmd_AddCommand ("host_chatline", Host_ChatLine_f);
	Cmd_AddCommand ("host_keydest", Host_KeyDest_f);
	Cmd_AddCommand ("host_menu", Host_Menu_f);
	Cmd_AddCommand ("host_anykey", Host_AnyKey_f);
	Cmd_AddCommand ("host_demo", Host_Demo_f);
	Cmd_AddCommand ("host_unprep", Host_Unprep_f);
	Cmd_AddCommand ("host_regs", Host_Regs_f);
	Cmd_AddCommand ("host_state", Host_State_f);
	Cmd_AddCommand ("host_spoof", Host_Spoof_f);
	Cmd_AddCommand ("host_netdrop", Host_NetDrop_f);
	Cmd_AddCommand ("host_parts", Host_Parts_f);
	Assets_AddCommands ();
	Host_FrameEventsInit ();
	Host_ScreenLayersInit ();
	Host_PoseTestInit ();

	memset (&ri, 0, sizeof(ri));
	ri.size = sizeof(ri);
	ri.abi = REFEX_ABI;
	ri.caps = REFEX_HOST_ENTITY_ANIM | REFEX_HOST_TRAIL_FX | REFEX_HOST_AREABYTES;
	ri.refdef_size = sizeof(refdef_t);
	ri.Sys_Error = Com_Error;
	ri.FS_LoadFile = FS_LoadFile;
	ri.FS_FreeFile = FS_FreeFile;
	ri.FS_Gamedir = FS_Gamedir;
	ri.Cvar_Get = Cvar_Get;
	ri.Vid_NewWindow = VID_NewWindow;
	memset (&re, 0, sizeof(re));
	re.size = sizeof(re);
	if (GetRefAPIEx (&ri, &re) != REFEX_ABI || !re.Init (NULL, NULL))
		Com_Error (ERR_FATAL, "the null renderer did not start");
	host_begin_registration = re.BeginRegistration;
	re.BeginRegistration = Host_BeginRegistration;
	host_free_images = re.FreeImages;
	re.FreeImages = Host_FreeImages;
}

void VID_Shutdown (void)
{
	if (re.Shutdown)
		re.Shutdown ();
	memset (&re, 0, sizeof(re));
}

void VID_CheckChanges (void)
{
}

int VID_BuildModeList (void)
{
	return 0;
}

const vidlistmode_t *VID_ListMode (int i)
{
	return NULL;
}

qboolean VID_ParseSize (const char *s, int *width, int *height)
{
	return false;
}

void Sys_SendKeyEvents (void)
{
	const hostinput_t	*in;

	sys_frame_time = (unsigned)host_time;
	while (!Key_Waiting () && host_input_next < host_input_count)
	{
		in = &host_inputs[host_input_next++];
		if (in->key)
			Key_Event (in->key, in->down, in->time);
		else
			Key_Char ((byte)in->text);
	}
}

void Sys_AppActivate (void)
{
}

char *Sys_GetClipboardData (void)
{
	char	*copy;

	if (!host_clipboard[0])
		return NULL;
	copy = malloc (strlen (host_clipboard) + 1);
	if (copy)
		strcpy (copy, host_clipboard);
	return copy;
}

int Sys_NumLockOn (void)
{
	return host_numlock;
}

void IN_GrabMouse (qboolean grab)
{
}

qboolean IN_ReadMouse (int *mx, int *my)
{
	return false;
}

qboolean IN_MouseGrabbed (void)
{
	return false;
}

void IN_LayerPointer (int mode)
{
}

qboolean IN_PointerPosition (float *x, float *y)
{
	return false;
}

void IN_Stats_f (void)
{
}

int Host_ClientActive (void)
{
	return cls.state == ca_active;
}

void Host_WriteConfigstrings (FILE *f)
{
	rr_buf_t	b = { 0 };
	int			i;

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		if (!cl.configstrings[i][0])
			continue;
		RR_Printf (&b, "cs %d ", i);
		RR_PutString (&b, cl.configstrings[i]);
		RR_Printf (&b, "\n");
	}
	if (b.p)
		fwrite (b.p, 1, b.len, f);
	free (b.p);
}
