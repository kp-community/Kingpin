/*
Copyright (C) 1997-2001 Id Software, Inc.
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
 * vid_sdl.c: the SDL3 window: starts SDL3's video, loads the renderer, pumps the events and handles the window's own
 * (focus, minimise, move, size, close, Alt+Enter). The rest go to IN_Event (in_sdl.c).
 *
 * The renderer makes the window: the engine offers REFEX_HOST_SDL, the renderer accepts with REFEX_REF_SDL and creates
 * an SDL3 window and GL context, and the engine finds that window when the renderer calls Vid_NewWindow. A renderer
 * that cannot do this (only the original interface, a declined extended one, no SDL3 window) is refused.
 */
#define KPLOG_AREA	LA_VIDEO		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "../client/client.h"
#include "../client/cl_sys.h"
#ifdef _WIN32
#include "../win32/winquake.h"		// the focus helpers of win_focus.c, cl_hwnd
#endif
#include "sdl_local.h"
#include <SDL3/SDL.h>

refexport_t	re;			// the renderer's functions (ref_ex.h)
viddef_t	viddef;		// the size of the screen

cvar_t		*vid_gamma;
cvar_t		*vid_ref;			// the renderer: ref_<vid_ref>.dll (always "gl")
cvar_t		*vid_xpos;			// the window's outer corner (windowed)
cvar_t		*vid_ypos;
cvar_t		*vid_fullscreen;
cvar_t		*vid_size;			// "WxH": a size of the player's choosing; when valid it overrides gl_mode
cvar_t		*vid_nativefs;		// 1: fullscreen at the desktop's size (no display mode change), and the window is resizable

#ifdef _WIN32
HWND		cl_hwnd;			// the game window (CD audio's notifications, cd_win.c); NULL while there is none
#endif

static SDL_SharedObject	*reflib_library;	// the renderer
static qboolean			reflib_active;		// its Init succeeded
static qboolean			vid_started;		// SDL3's video is started (never on a dedicated server)
static SDL_Window		*vid_window;		// the renderer's window (from Vid_NewWindow); NULL while there is none
static qboolean			vid_focused;		// the game window has the keyboard focus (its last focus event)

#define VID_NUM_MODES 7U	/* Kingpin's VID_GetModeInfo accepts modes 0-6 only, and vid_modes holds exactly those 7 entries */

/*
==========================================================================

The renderer's prints

==========================================================================
*/

#define	MAXPRINTMSG	4096

// a renderer print in a log area (kplog.h): VID_Printf is the render area, VID_PrintfArea (refimport slot 21)
// the area ref_gl's file gives (R_Printf: model, map, video)
static void VID_PrintArea (int area, int print_level, char *fmt, va_list argptr)
{
	char		msg[MAXPRINTMSG];

	if ((unsigned)area >= LA_NUM)
		area = LA_RENDER;
	if (print_level == PRINT_DEVELOPER && !KPLOG_ON (area, LL_DEBUG))
		return;		// nobody wants it, so don't format it

	vsnprintf (msg, sizeof(msg), fmt, argptr);

	if (print_level == PRINT_ALL)
		Com_PrintText (area, Com_PrintLevel (msg), 0, msg);
	else if (print_level == PRINT_DEVELOPER)
		Com_PrintText (area, LL_DEBUG, 0, msg);
	else if (print_level == PRINT_ALERT)
	{
		Com_PrintText (area, LL_WARN, 0, msg);
		KPLog_Flush ();
		SDL_ShowSimpleMessageBox (SDL_MESSAGEBOX_WARNING, "PRINT_ALERT", msg, NULL);
	}
}

static void VID_Printf (int print_level, char *fmt, ...)
{
	va_list		argptr;

	va_start (argptr, fmt);
	VID_PrintArea (LA_RENDER, print_level, fmt, argptr);
	va_end (argptr);
}

static void VID_PrintfArea (int area, int print_level, char *fmt, ...)
{
	va_list		argptr;

	va_start (argptr, fmt);
	VID_PrintArea (area, print_level, fmt, argptr);
	va_end (argptr);
}

// refimport slot 19: a renderer print at a log level, through Com_PrintText like every other print (redirect, the
// dedicated console, qconsole.log), not straight into the log
static void VID_LogPrintf (int area, int level, const char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];

	if ((unsigned)area >= LA_NUM)
		area = LA_RENDER;
	if (!KPLOG_ON (area, level))
		return;
	va_start (argptr, fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr);
	va_end (argptr);
	Com_PrintText (area, level, 0, msg);
}

static void VID_Error (int err_level, char *fmt, ...)
{
	va_list		argptr;
	char		msg[MAXPRINTMSG];

	va_start (argptr, fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr);
	va_end (argptr);

	Com_Error (err_level, "%s", msg);
}

/*
==========================================================================

Video modes

==========================================================================
*/

typedef struct
{
	int		width, height;
} vidmode_t;

static const vidmode_t vid_modes[VID_NUM_MODES] =
{
	{ 640, 480 }, { 800, 600 }, { 960, 720 }, { 1024, 768 }, { 1152, 864 }, { 1280, 960 }, { 1600, 1200 }
};

/*
** VID_ParseSize
**
** "WxH" (also "W H" or "WxH" with spaces) to a size; false if it is not a usable one.
*/
qboolean VID_ParseSize (const char *s, int *width, int *height)
{
	int		w = 0, h = 0;

	if (!s || !*s)
		return false;
	if (sscanf (s, "%d%*[xX ]%d", &w, &h) != 2)
		return false;
	if (w < 320 || h < 240 || w > 16384 || h > 16384)
		return false;

	*width = w;
	*height = h;
	return true;
}

/*
** VID_GetModeInfo
**
** vid_size, when it holds a valid size, overrides the mode number. The classic modes 0-6 keep their meaning.
*/
static qboolean VID_GetModeInfo (int *width, int *height, int mode)
{
	if (vid_size && VID_ParseSize (vid_size->string, width, height))
		return true;

	if (mode < 0 || mode >= (int)VID_NUM_MODES)
		return false;

	*width = vid_modes[mode].width;
	*height = vid_modes[mode].height;
	return true;
}

/*
** The list of sizes the video menu offers: the classic modes plus every fullscreen size of the primary display from
** 640x480 up, plus the size currently in use. Ascending.
*/
#define VID_MAX_LIST 128

static vidlistmode_t	vid_list[VID_MAX_LIST];
static int				vid_list_count;

static void VID_ListAdd (int w, int h, int classic)
{
	int		i, j;

	for (i = 0; i < vid_list_count; i++)
	{
		if (vid_list[i].width == w && vid_list[i].height == h)
		{
			if (classic >= 0)
				vid_list[i].classic = classic;
			return;
		}
	}
	if (vid_list_count >= VID_MAX_LIST)
		return;

	// keep the list sorted by width, then height
	for (i = 0; i < vid_list_count; i++)
	{
		if (vid_list[i].width > w || (vid_list[i].width == w && vid_list[i].height > h))
			break;
	}
	for (j = vid_list_count; j > i; j--)
		vid_list[j] = vid_list[j - 1];
	vid_list[i].width = w;
	vid_list[i].height = h;
	vid_list[i].classic = classic;
	vid_list_count++;
}

int VID_BuildModeList (void)
{
	SDL_DisplayMode	**modes = NULL;
	int				i, n = 0, w, h;

	vid_list_count = 0;

	for (i = 0; i < (int)VID_NUM_MODES; i++)
		VID_ListAdd (vid_modes[i].width, vid_modes[i].height, i);

	if (vid_started)
		modes = SDL_GetFullscreenDisplayModes (SDL_GetPrimaryDisplay (), &n);
	for (i = 0; i < n; i++)
	{
		if (SDL_BITSPERPIXEL (modes[i]->format) < 16 || modes[i]->w < 640 || modes[i]->h < 480)
			continue;
		VID_ListAdd (modes[i]->w, modes[i]->h, -1);
	}
	SDL_free (modes);

	if (vid_size && VID_ParseSize (vid_size->string, &w, &h))
		VID_ListAdd (w, h, -1);

	return vid_list_count;
}

const vidlistmode_t *VID_ListMode (int i)
{
	if (i < 0 || i >= vid_list_count)
		return NULL;
	return &vid_list[i];
}

/*
==========================================================================

The window

==========================================================================
*/

/*
** VID_NewWindow
**
** The renderer made its window (or the window's size changed): the window is the one its GL context is current in.
*/
static void VID_NewWindow (int width, int height)
{
	viddef.width = width;
	viddef.height = height;

	cl.force_refdef = true;		// can't use a paused refdef

	if (vid_window != SDL_GL_GetCurrentWindow ())
	{
		vid_window = SDL_GL_GetCurrentWindow ();
#ifdef _WIN32
		cl_hwnd = vid_window ? (HWND)SDL_GetPointerProperty (SDL_GetWindowProperties (vid_window),
			SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL) : NULL;
#endif
		if (ActiveApp)
			IN_Activate (true);		// the new window takes the mouse
	}
	if (vid_window)
		SDL_StartTextInput (vid_window);	// typed characters (IN_Event); a new window can have the old one's address
}

// the renderer's window is gone (the renderer shut down)
static void VID_ForgetWindow (void)
{
	vid_window = NULL;
#ifdef _WIN32
	cl_hwnd = NULL;
#endif
}

/*
** VID_Activate
**
** The window gained or lost the focus, or was minimised or restored: the game is active while the window has the
** focus and is not minimised. Input, CD audio and sound follow; while inactive the mouse is released at once.
*/
static void VID_Activate (qboolean focused, qboolean minimized)
{
	vid_focused = focused;
	Minimized = minimized;

	Key_ClearStates ();

	ActiveApp = focused && !minimized;
	if (!ActiveApp)
	{
		IN_Activate (false);
		IN_DeactivateMouse ();		// release the mouse now, not at the next frame
		CDAudio_Activate (false);
		S_Activate (false);
	}
	else
	{
		IN_Activate (true);
		CDAudio_Activate (true);
		S_Activate (true);
	}
#ifdef _WIN32
	WIN_FocusActivate (ActiveApp);
#endif
}

// the focus changed: the game, then the renderer
static void VID_FocusChanged (qboolean focused)
{
	VID_Activate (focused, Minimized);
	if (reflib_active)
		re.AppActivate (focused);
#ifdef _WIN32
	// after: the event shows the state the change led to
	WIN_FocusEvent (focused ? WA_ACTIVE : WA_INACTIVE, focused ? NULL : GetForegroundWindow (), GetTickCount ());
#endif
}

// windowed: the window moved, x, y being its client area's corner; vid_xpos / vid_ypos keep the outer frame's corner
static void VID_WindowMoved (int x, int y)
{
	int		top = 0, left = 0;

	if (vid_fullscreen->value)
		return;

	SDL_GetWindowBordersSize (vid_window, &top, &left, NULL, NULL);
	Cvar_SetValue ("vid_xpos", x - left);
	Cvar_SetValue ("vid_ypos", y - top);
	vid_xpos->modified = false;
	vid_ypos->modified = false;
	if (ActiveApp)
		IN_Activate (true);		// the mouse clip follows the window
}

// windowed: put the window's outer corner at vid_xpos / vid_ypos
static void VID_UpdateWindowPos (void)
{
	int		top = 0, left = 0;

	if (!vid_window)
		return;
	SDL_GetWindowBordersSize (vid_window, &top, &left, NULL, NULL);
	SDL_SetWindowPosition (vid_window, (int)vid_xpos->value + left, (int)vid_ypos->value + top);
}

// an event of the renderer's window; those of a window already destroyed are dropped
static void VID_WindowEvent (const SDL_WindowEvent *w)
{
	if (!vid_window || w->windowID != SDL_GetWindowID (vid_window))
		return;

	switch (w->type)
	{
	case SDL_EVENT_WINDOW_FOCUS_GAINED:
		VID_FocusChanged (true);
		break;
	case SDL_EVENT_WINDOW_FOCUS_LOST:
		VID_FocusChanged (false);
		break;
	case SDL_EVENT_WINDOW_MINIMIZED:
		VID_Activate (vid_focused, true);
		break;
	case SDL_EVENT_WINDOW_RESTORED:
	case SDL_EVENT_WINDOW_MAXIMIZED:
		VID_Activate (vid_focused, false);
		break;
	case SDL_EVENT_WINDOW_EXPOSED:
		SCR_DirtyScreen ();		// force entire screen to update next frame
		break;
	case SDL_EVENT_WINDOW_MOVED:
		VID_WindowMoved (w->data1, w->data2);
		break;
	case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
		// the renderer follows the window's size itself (its CheckResize); the mouse clip needs to follow too
		if (!Minimized && !vid_fullscreen->value && ActiveApp)
			IN_Activate (true);
		break;
	case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
		Cbuf_AddText ("quit\n");
		break;
	default:
		break;
	}
}

#ifdef _WIN32
/*
================
VID_MessageHook

Each message SDL's message loop takes from the queue, before SDL handles it. SDL makes the characters of every key
press; the console key's are not made: it opens and closes the console, so it types nothing (not even a dead key)
whatever the keyboard layout puts on it. The CD's notifications go to cd_win.c, which loops its tracks on them.
================
*/
static bool SDLCALL VID_MessageHook (void *userdata, MSG *msg)
{
	if (msg->message == WM_KEYDOWN && ((msg->lParam >> 16) & 0x1ff) == 0x29)
	{
		DispatchMessage (msg);
		return false;	// SDL does not translate or dispatch it
	}
	if (msg->message == MM_MCINOTIFY)
	{
		CDAudio_MessageHandler (msg->hwnd, msg->message, msg->wParam, msg->lParam);
		return false;
	}
	return true;
}
#endif

/*
================
VID_PumpEvents

Every pending event: the window's own here, keys and mouse to IN_Event. Alt+Enter toggles fullscreen.
================
*/
void VID_PumpEvents (void)
{
	SDL_Event	e;

	if (!vid_started)
		return;

	while (SDL_PollEvent (&e))
	{
		perf_msgs++;
		if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST)
		{
			VID_WindowEvent (&e.window);
			continue;
		}
		switch (e.type)
		{
		case SDL_EVENT_QUIT:		// asked from outside the window (a signal, the session ending)
			Cbuf_AddText ("quit\n");
			continue;
		case SDL_EVENT_KEY_DOWN:
			perf_msgs_key++;
			if ((e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER)
				&& (e.key.mod & SDL_KMOD_ALT) && !e.key.repeat)
			{
				Cvar_SetValue ("vid_fullscreen", !vid_fullscreen->value);
				continue;
			}
			break;
		case SDL_EVENT_KEY_UP:
		case SDL_EVENT_TEXT_INPUT:
			perf_msgs_key++;
			break;
		case SDL_EVENT_MOUSE_MOTION:
			perf_msgs_move++;
			break;
		default:
			break;
		}
		IN_Event (&e);
	}
}

/*
================
Sys_SendKeyEvents

The events of the frame, then the frame time
================
*/
void Sys_SendKeyEvents (void)
{
	int			timed = cl_lag_on || perf_on;		// the pump's time is wanted (the counter is read only then)
	double		t0 = 0;

	if (timed)
		t0 = Sys_MicroSeconds ();
	VID_PumpEvents ();
	if (timed)
		perf_pump2_us += Sys_MicroSeconds () - t0;

	sys_frame_time = Sys_Milliseconds ();
}

int Sys_NumLockOn (void)
{
	return (SDL_GetModState () & SDL_KMOD_NUM) != 0;
}

// the clipboard's text, in memory the caller frees with free (); NULL when there is none
char *Sys_GetClipboardData (void)
{
	char	*text, *data = NULL;

	if (!vid_started || !SDL_HasClipboardText ())
		return NULL;
	text = SDL_GetClipboardText ();
	if (text && *text)
	{
		data = malloc (strlen (text) + 1);
		if (data)
			strcpy (data, text);
	}
	SDL_free (text);
	return data;
}

// brings the game window to the front (a command from the local front end)
void Sys_AppActivate (void)
{
	if (!vid_window)
		return;
	SDL_RestoreWindow (vid_window);
	SDL_RaiseWindow (vid_window);
}

/*
==========================================================================

The renderer

==========================================================================
*/

/*
============
VID_Restart_f

Console command to re-start the video mode and refresh DLL. We do this
simply by setting the modified flag for the vid_ref variable, which will
cause the entire video mode and refresh DLL to be reset on the next frame.
============
*/
static void VID_Restart_f (void)
{
	vid_ref->modified = true;
}

// unloads the renderer (its Shutdown has run, or its Init never did)
static void VID_FreeReflib (void)
{
	SDL_UnloadObject (reflib_library);
	memset (&re, 0, sizeof(re));
	reflib_library = NULL;
	reflib_active = false;
	VID_ForgetWindow ();
}

// stops the engine: the renderer name cannot make its window with SDL3 (why says what it lacks)
static void VID_Refuse (const char *name, const char *why)
{
	VID_FreeReflib ();
	Com_Error (ERR_FATAL, "%s %s. This engine needs the renderer it was shipped with (one that makes its window with "
		"SDL3): install the ref_gl of the same package.", name, why);
}

/*
==============
VID_LoadRefresh

Loads the renderer through the extended interface, offering it SDL3. False when its Init fails (the caller tries
again with the default driver and mode); a renderer that has no extended interface, declines it or makes no SDL3
window stops the engine with a message.
==============
*/
static qboolean VID_LoadRefresh (const char *name)
{
	refimport_t		ri;
	GetRefAPIEx_t	GetRefAPIEx;
	double			vid_t0 = KPLog_Time ();		// the video.init event's ms
	int				abi;

	if (reflib_active)
	{
		re.Shutdown ();
		VID_FreeReflib ();
	}

	Com_Printf ("------- Loading %s -------\n", name);

	if ((reflib_library = SDL_LoadObject (name)) == NULL)
	{
		Com_Printf ("%s could not be loaded: %s\n", name, SDL_GetError ());
		return false;
	}

	memset (&ri, 0, sizeof(ri));
	ri.size = sizeof(ri);					// the extended import table (ref_ex.h)
	ri.abi = REFEX_ABI;
	ri.caps = REFEX_HOST_ENTITY_ANIM | REFEX_HOST_TRAIL_FX | REFEX_HOST_SDL;
	ri.refdef_size = sizeof(refdef_t);
	ri.Cmd_AddCommand = Cmd_AddCommand;
	ri.Cmd_RemoveCommand = Cmd_RemoveCommand;
	ri.Cmd_Argc = Cmd_Argc;
	ri.Cmd_Argv = Cmd_Argv;
	ri.Cmd_ExecuteText = Cbuf_ExecuteText;
	ri.Con_Printf = VID_Printf;
	ri.Sys_Error = VID_Error;
	ri.FS_LoadFile = FS_LoadFile;
	ri.FS_FreeFile = FS_FreeFile;
	ri.FS_Gamedir = FS_Gamedir;
	ri.Cvar_Get = Cvar_Get;
	ri.Cvar_Set = Cvar_Set;
	ri.Cvar_SetValue = Cvar_SetValue;
	ri.Vid_GetModeInfo = VID_GetModeInfo;
	ri.Vid_MenuInit = VID_MenuInit;
	ri.Vid_NewWindow = VID_NewWindow;
	ri.Com_ServerState = Com_ServerState;
	ri.FS_FileGamedir = FS_FileGamedir;
	ri.Log_Event = KPLog_Event;			// slots 18-20: the log (kplog.h)
	ri.Log_Printf = VID_LogPrintf;
	ri.log_max = kplog_max;
	ri.Con_PrintfArea = VID_PrintfArea;	// slot 21

	// which renderer this is (path, SHA-256); SDL's handle is the system's module handle (HMODULE, dlopen handle)
	KPLog_Module (name, reflib_library);

	memset (&re, 0, sizeof(re));
	GetRefAPIEx = (GetRefAPIEx_t)SDL_LoadFunction (reflib_library, "GetRefAPIEx");
	if (!GetRefAPIEx)
	{
		VID_Refuse (name, "has only the original renderer interface");
		return false;
	}
	re.size = sizeof(re);
	abi = GetRefAPIEx (&ri, &re);
	if (abi != REFEX_ABI || (size_t)re.size < REFEXPORT_SIZE_RETAIL || (size_t)re.size > sizeof(re))
	{
		Com_Printf ("%s declined the extended interface (abi %d, size %d)\n", name, re.abi, re.size);
		VID_Refuse (name, "declined the extended interface");
		return false;
	}
	RefEx_Clip (&re, (size_t)re.size);
	if (!(re.caps & REFEX_REF_SDL))
	{
		VID_Refuse (name, "does not make its window with SDL3");
		return false;
	}
	Com_Printf ("%s: extended interface (%d-byte export table)\n", name, re.size);

	if (re.Init (NULL, NULL) == -1)		// REFEX_REF_SDL: the window is SDL's, Init takes no instance or window procedure
	{
		re.Shutdown ();
		VID_FreeReflib ();
		return false;
	}

#ifdef _WIN32
	Sys_InstallCrashHandler ();		// again, in case the GL driver installed its own filter (sys_crash.c)
#endif

	Com_Printf ("------------------------------------\n");
	reflib_active = true;

	// a renderer loaded again (vid_restart, a driver change) is one wide event; the first load is part of the startup
	// event (common.c)
	{
		static int	loads;
		char		fields[1024];

		if (loads++ && re.LogFields && KPLOG_ON (LA_VIDEO, LL_INFO))
		{
			re.LogFields (0, fields, sizeof(fields));
			KPLOG (LA_VIDEO, LL_INFO, "video.init", "ref=%s ms=%d %s", KPLog_Q (name), (int)((KPLog_Time () - vid_t0) * 1000.0 + 0.5), fields);
		}
	}
#ifdef _WIN32
	// the compatibility fix may start its Alt+Tab thread once there is a window (once is enough: it is not restarted)
	{
		static qboolean	window_checked;

		if (!window_checked)
		{
			window_checked = true;
			Sys_StopCompatThreads ("window");
		}
	}
	if (KPLOG_ON (LA_VIDEO, LL_DEBUG))
		VID_WinState (LL_DEBUG);		// the new window: styles, fullscreen, the monitor it covers
#endif

	return true;
}

/*
============
VID_CheckChanges

This function gets called once just before drawing each frame, and it's sole purpose in life
is to check to see if any of the video mode parameters have changed, and if they have to
update the rendering DLL and/or video mode to match.
============
*/
void VID_CheckChanges (void)
{
	char		name[MAX_OSPATH];
	qboolean	triedogl = false;

#ifdef _WIN32
	WIN_FocusFrame ();
#endif

	/*
	** a changed gl_mode (with vid_size left alone) selects that classic mode again
	*/
	{
		cvar_t *glm = Cvar_FindVar ("gl_mode");

		if (glm && glm->modified && vid_size && !vid_size->modified && vid_size->string[0])
			Cvar_Set ("vid_size", "");
	}

	if (vid_ref->modified)
	{
		cl.force_refdef = true;		// can't use a paused refdef
		S_ClearBuffer ();
	}
	while (vid_ref->modified)
	{
		/*
		** refresh has changed
		*/
		vid_ref->modified = false;
		vid_fullscreen->modified = true;
		cl.refresh_prepped = false;
		cls.disable_screen = true;

		Cvar_Set ("vid_ref", "gl");
#ifdef _WIN32
		Com_sprintf (name, sizeof(name), "ref_%s.dll", vid_ref->string);	// beside kingpin.exe (the DLL search order)
#else
		{
			const char	*dir = SDL_GetBasePath ();	// the executable's folder

			Com_sprintf (name, sizeof(name), "%sref_%s.so", dir ? dir : "", vid_ref->string);
		}
#endif

		/* vid_gamma -1 (no saved value yet): set the default before loading, so the renderer loads once.
		   The original loaded, then set the default and loaded the whole renderer again. */
		if (vid_gamma->value < 0)
			Cvar_Set ("vid_gamma", "0.5");	/* the 1.2 community patch's default (the original game: 0.6; see retail.cfg) */

		if (!VID_LoadRefresh (name))
		{
			if (triedogl)
			{
				Com_Error (ERR_FATAL, "Hardware Device not found.\n\nAn OpenGL supported video card is required\nto run Kingpin.\n\nPlease make sure you have an OpenGL\nsupported card installed, and the latest\ndrivers from the manufacturer.\n");
				return;
			}
			Cvar_Set ("gl_mode", "0");
			Cvar_Set ("gl_driver", "opengl32");
			triedogl = true;
			vid_ref->modified = true;

			/*
			** drop the console if we fail to load a refresh
			*/
			if (cls.state == ca_active && cls.key_dest != key_console)
				Con_ToggleConsole_f ();
		}
		cls.disable_screen = false;
	}

	/*
	** update our window position
	*/
	if (vid_xpos->modified || vid_ypos->modified)
	{
		if (!vid_fullscreen->value)
			VID_UpdateWindowPos ();

		vid_xpos->modified = false;
		vid_ypos->modified = false;
	}
}

/*
============
VID_Init
============
*/
void VID_Init (void)
{
	int		v;

	/* Create the video variables so we know how to start the graphics drivers */
	vid_ref = Cvar_Get ("vid_ref", "gl", CVAR_ARCHIVE);
	vid_xpos = Cvar_Get ("vid_xpos", "3", CVAR_ARCHIVE);
	vid_ypos = Cvar_Get ("vid_ypos", "22", CVAR_ARCHIVE);
	vid_fullscreen = Cvar_Get ("vid_fullscreen", "0", CVAR_ARCHIVE);
	vid_size = Cvar_Get ("vid_size", "", CVAR_ARCHIVE);
	vid_nativefs = Cvar_Get ("vid_nativefs", "1", CVAR_ARCHIVE);	/* 1 as the community patch: fullscreen at the desktop resolution (no display mode change) */
	vid_gamma = Cvar_Get ("vid_gamma", "-1", CVAR_ARCHIVE);

	/* Add some console commands that we want to handle */
	Cmd_AddCommand ("vid_restart", VID_Restart_f);

#ifdef _WIN32
	WIN_FocusInit ();		/* win_allowalttab, vid_front, vid_winstate, minimize; the keyboard hook */
	SDL_SetWindowsMessageHook (VID_MessageHook, NULL);
#endif

	/* the window's close button is a "quit" of its own (VID_WindowEvent); a fullscreen window minimises when it loses
	   the focus */
	SDL_SetHint (SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
	SDL_SetHint (SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "1");
	if (!SDL_Init (SDL_INIT_VIDEO))
		Com_Error (ERR_FATAL, "SDL3 video could not start: %s", SDL_GetError ());
	vid_started = true;
#ifdef _WIN32
	Sys_CreateSessionWindow ();
#endif
	v = SDL_GetVersion ();
	Com_Printf ("SDL3 %d.%d.%d (built with %d.%d.%d), video driver %s\n", SDL_VERSIONNUM_MAJOR (v), SDL_VERSIONNUM_MINOR (v),
		SDL_VERSIONNUM_MICRO (v), SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION, SDL_GetCurrentVideoDriver ());

	/* Start the graphics mode and load refresh DLL */
	VID_CheckChanges ();
}

/*
============
VID_Shutdown
============
*/
void VID_Shutdown (void)
{
#ifdef _WIN32
	WIN_FocusShutdown ();
#endif
	if (reflib_active)
	{
		re.Shutdown ();
		VID_FreeReflib ();
	}
	if (vid_started)
	{
		SDL_Quit ();
		vid_started = false;
	}
}
