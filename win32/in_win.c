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
// in_win.c -- windows 95 mouse code

#define KPLOG_AREA	LA_INPUT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <stdint.h>
#include "../client/client.h"
#include "winquake.h"

extern	unsigned	sys_msg_time;

cvar_t	*in_mouse;
static cvar_t	*in_statsframes;	// developer: print in_stats every N frames (a test script cannot queue commands behind a looping alias)
cvar_t	*in_joystick;

qboolean	in_appactive;

// forward-referenced functions
static void IN_RawRegister (void);
static void IN_RawUnregister (void);

/*
============================================================

  MOUSE CONTROL

============================================================
*/

// mouse variables
cvar_t	*m_interpolate;		// IN_Init: Cvar_Get ("m_interpolate")

qboolean	mlooking;

void IN_MLookDown (void) { mlooking = true; }
void IN_MLookUp (void) {
mlooking = false;
if (!freelook->value && lookspring->value)
		IN_CenterView ();
}

int			mouse_buttons;
int			mouse_oldbuttonstate;
POINT		current_pos;
float		mouse_x, mouse_y, old_mouse_x, old_mouse_y;	// counts (fractions are kept: the m_interpolate average must not lose slow movement)
int			mx_accum, my_accum;

int			old_x, old_y;

qboolean	mouseactive;	// false when not focus app

qboolean	mouseinitialized;

// raw input : relative counts straight from the device, no Windows pointer speed or acceleration
static qboolean	raw_registered;		// RegisterRawInputDevices succeeded for the current window
static qboolean	raw_failed;			// it failed: the cursor-centring path is used instead (pointer settings apply there)
static LONG		raw_dx, raw_dy;		// counts accumulated since the last IN_MouseMove
static qboolean	raw_abs_valid;		// absolute devices (remote desktop, tablets): the last position
static LONG		raw_abs_x, raw_abs_y;
static unsigned	raw_total_x, raw_total_y, raw_packets;	// totals for in_stats (cast to int for the sign)
static unsigned	raw_msgs;			// WM_INPUT messages seen, and the last GetRawInputData error (diagnostics)
static int		raw_geterr;

int			window_center_x, window_center_y;
RECT		window_rect;


/*
===========
IN_RawRegisterDevice

RegisterRawInputDevices, with a second route. On this game's executable name Windows applies a compatibility shim
(apphelp: AcGenral.dll is loaded into the process) that makes user32's RegisterRawInputDevices fail with
ERROR_INVALID_PARAMETER, even through GetProcAddress, while the same call from any other executable name succeeds
(measured: the same exe as zzz.exe registers fine). The system call underneath (win32u!NtUserRegisterRawInputDevices,
same arguments) is not intercepted, so it is tried when user32's fails.
===========
*/
static BOOL IN_RawRegisterDevice (RAWINPUTDEVICE *rid)
{
	typedef BOOL (WINAPI *rawreg_t) (PCRAWINPUTDEVICE devices, UINT num, UINT cbsize);
	static rawreg_t	direct;
	static qboolean	direct_tried;
	const char		*route = "failed";
	DWORD			err = 0, err_user32;
	BOOL			ok;

	ok = RegisterRawInputDevices (rid, 1, sizeof (*rid));
	err_user32 = ok ? 0 : GetLastError ();
	if (ok)
		route = "user32";
	else
	{
		if (!direct_tried)
		{
			HMODULE	m;

			direct_tried = true;
			m = GetModuleHandle ("win32u.dll");
			if (m)
				direct = (rawreg_t)GetProcAddress (m, "NtUserRegisterRawInputDevices");
		}
		if (direct)
		{
			SetLastError (0);
			ok = direct (rid, 1, sizeof (*rid));
			if (ok)
				route = "win32u";
			else
				err = GetLastError ();
		}
	}

	// one event per registration, with everything about it (the compatibility fix shows as user32's error 87 and route win32u)
	KPLOG (LA_INPUT, LL_DEBUG, "input.raw.register", "usage_page=%u usage=%u flags=0x%x remove=%d target=0x%p ok=%d route=%s "
		"user32_err=%u win32u_err=%u", (unsigned)rid->usUsagePage, (unsigned)rid->usUsage, (unsigned)rid->dwFlags,
		(rid->dwFlags & RIDEV_REMOVE) != 0, (void *)rid->hwndTarget, ok != 0, route, (unsigned)err_user32, (unsigned)err);
	return ok;
}

/*
===========
IN_RawRegister

Asks for WM_INPUT from every mouse (HID generic desktop, usage 2) on the game window. Called when the game takes the
mouse, so raw packets only arrive while it wants them. If the registration fails, the cursor-centring path stays in use.
===========
*/
static void IN_RawRegister (void)
{
	RAWINPUTDEVICE	rid;

	raw_dx = raw_dy = 0;
	raw_abs_valid = false;

	if (raw_registered)
		return;

	rid.usUsagePage = 0x01;		// HID_USAGE_PAGE_GENERIC
	rid.usUsage = 0x02;			// HID_USAGE_GENERIC_MOUSE
	rid.dwFlags = 0;			// not RIDEV_NOLEGACY: the button and wheel messages keep working
	rid.hwndTarget = cl_hwnd;

	if (IN_RawRegisterDevice (&rid))
	{
		raw_registered = true;
		if (raw_failed)
			Com_Printf ("raw mouse input is available again\n");
		raw_failed = false;
	}
	else if (!raw_failed)
	{
		raw_failed = true;
		Com_Printf ("raw mouse input registration failed (error %d): using the cursor mouse path, Windows pointer settings apply\n", (int)GetLastError ());
	}
}

/*
===========
IN_RawUnregister
===========
*/
static void IN_RawUnregister (void)
{
	RAWINPUTDEVICE	rid;

	raw_dx = raw_dy = 0;
	if (!raw_registered)
		return;
	raw_registered = false;

	rid.usUsagePage = 0x01;
	rid.usUsage = 0x02;
	rid.dwFlags = RIDEV_REMOVE;
	rid.hwndTarget = NULL;		// required with RIDEV_REMOVE
	IN_RawRegisterDevice (&rid);
}

/*
===========
IN_RawInput

WM_INPUT: adds the packet's relative movement to the frame's total. Called from MainWndProc.
===========
*/
void IN_RawInput (HRAWINPUT hri)
{
	RAWINPUT	ri;
	UINT		size;
	LONG		dx, dy;

	raw_msgs++;
	size = sizeof (ri);
	if (GetRawInputData (hri, RID_INPUT, &ri, &size, sizeof (RAWINPUTHEADER)) == (UINT)-1)
	{
		raw_geterr = (int)GetLastError ();
		return;
	}
	if (ri.header.dwType != RIM_TYPEMOUSE || !mouseactive || !raw_registered)
		return;

	if (ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)
	{
		// remote desktop, tablets and some virtual machines send absolute positions (0..65535 over the screen)
		LONG	ax, ay;

		ax = (LONG)((int64_t)ri.data.mouse.lLastX * GetSystemMetrics (SM_CXSCREEN) / 65535);
		ay = (LONG)((int64_t)ri.data.mouse.lLastY * GetSystemMetrics (SM_CYSCREEN) / 65535);
		if (raw_abs_valid)
		{
			dx = ax - raw_abs_x;
			dy = ay - raw_abs_y;
		}
		else
			dx = dy = 0;
		raw_abs_x = ax;
		raw_abs_y = ay;
		raw_abs_valid = true;
	}
	else
	{
		dx = ri.data.mouse.lLastX;
		dy = ri.data.mouse.lLastY;
	}

	raw_dx += dx;
	raw_dy += dy;
	raw_total_x += dx;
	raw_total_y += dy;
	raw_packets++;
}

/*
===========
IN_RawShutdown

The window is going away (vid_restart, quit): the registration goes with it.
===========
*/
void IN_RawShutdown (void)
{
	IN_RawUnregister ();
}

/*
===========
IN_Stats_f

Developer command: raw input counters and the exact view angles, for checking sensitivity * m_yaw * counts.
===========
*/
static void IN_Stats_f (void)
{
	CURSORINFO	ci;
	int			level;

	// the game thread's own view of the cursor: the ShowCursor display count (read by undoing a ShowCursor call) and CURSOR_SHOWING
	level = ShowCursor (TRUE) - 1;
	ShowCursor (FALSE);
	ci.cbSize = sizeof (ci);
	if (!GetCursorInfo (&ci))
		ci.flags = 0;

	Com_Printf ("in_stats: raw %d failed %d active %d packets %u total %d %d viewangles %.4f %.4f %.4f sens %g m_yaw %g m_pitch %g interp %g msgs %u geterr %d cursorlevel %d showing %d\n",
		raw_registered, raw_failed, mouseactive, raw_packets, (int)raw_total_x, (int)raw_total_y,
		cl.viewangles[PITCH], cl.viewangles[YAW], cl.viewangles[ROLL], sensitivity->value, m_yaw->value, m_pitch->value, m_interpolate->value, raw_msgs, raw_geterr,
		level, (int)(ci.flags & CURSOR_SHOWING));
}

/*
===========
IN_ActivateMouse

Called when the window gains focus or changes in some way
===========
*/
void IN_ActivateMouse (void)
{
	if (!mouseinitialized)
		return;
	if (!in_mouse->value)
	{
		mouseactive = false;
		return;
	}
	if (mouseactive)
		return;

	mouseactive = true;

	// the client area (the fullscreen window has no frame, so it is the whole window)
	{
		POINT	tl, br;
		RECT	cr;

		GetClientRect (cl_hwnd, &cr);
		tl.x = cr.left;  tl.y = cr.top;
		br.x = cr.right; br.y = cr.bottom;
		ClientToScreen (cl_hwnd, &tl);
		ClientToScreen (cl_hwnd, &br);
		window_rect.left = tl.x;  window_rect.top = tl.y;
		window_rect.right = br.x; window_rect.bottom = br.y;
	}
	// stay inside the virtual desktop (the window may be on a monitor left of or below the primary one)
	{
		int		vx = GetSystemMetrics (SM_XVIRTUALSCREEN);
		int		vy = GetSystemMetrics (SM_YVIRTUALSCREEN);

		if (window_rect.left < vx)
			window_rect.left = vx;
		if (window_rect.top < vy)
			window_rect.top = vy;
		if (window_rect.right > vx + GetSystemMetrics (SM_CXVIRTUALSCREEN))
			window_rect.right = vx + GetSystemMetrics (SM_CXVIRTUALSCREEN);
		if (window_rect.bottom > vy + GetSystemMetrics (SM_CYVIRTUALSCREEN))
			window_rect.bottom = vy + GetSystemMetrics (SM_CYVIRTUALSCREEN);
	}

	window_center_x = (window_rect.right + window_rect.left)/2;
	window_center_y = (window_rect.top + window_rect.bottom)/2;

	SetCursorPos (window_center_x, window_center_y);

	old_x = window_center_x;
	old_y = window_center_y;

	IN_RawRegister ();

	Com_DPrintf ("IN_ActivateMouse: cursor clipped to %ld,%ld-%ld,%ld\n", window_rect.left, window_rect.top, window_rect.right, window_rect.bottom);
	SetCapture ( cl_hwnd );
	ClipCursor (&window_rect);
	while (ShowCursor (FALSE) >= 0)
		;
}


/*
===========
IN_DeactivateMouse

Called when the window loses focus
===========
*/
void IN_DeactivateMouse (void)
{
	if (!mouseinitialized)
		return;
	if (!mouseactive)
		return;

	IN_RawUnregister ();

	mouseactive = false;

	Com_DPrintf ("IN_DeactivateMouse: cursor released\n");
	ClipCursor (NULL);
	ReleaseCapture ();
	while (ShowCursor (TRUE) < 0)
		;
}



/*
===========
IN_StartupMouse
===========
*/
void IN_StartupMouse (void)
{
	cvar_t		*cv;

	cv = Cvar_Get ("in_initmouse", "1", CVAR_NOSET);
	if ( !cv->value ) 
		return; 

	mouseinitialized = true;
	mouse_buttons = 5;		// MOUSE4 / MOUSE5 (XBUTTON1 / XBUTTON2) as the community patch
}

/*
===========
IN_MouseEvent
===========
*/
void IN_MouseEvent (int mstate)
{
	int		i;

	if (!mouseinitialized)
		return;

// perform button actions
	for (i=0 ; i<mouse_buttons ; i++)
	{
		int		key = i < 3 ? K_MOUSE1 + i : K_MOUSE4 + i - 3;	// K_MOUSE1 + 3 is K_JOY1

		if ( (mstate & (1<<i)) &&
			!(mouse_oldbuttonstate & (1<<i)) )
		{
			Key_Event (key, true, sys_msg_time);
		}

		if ( !(mstate & (1<<i)) &&
			(mouse_oldbuttonstate & (1<<i)) )
		{
				Key_Event (key, false, sys_msg_time);
		}
	}	
		
	mouse_oldbuttonstate = mstate;
}


/*
===========
IN_MouseMove
===========
*/
void IN_MouseMove (usercmd_t *cmd)
{
	int		mx, my;

	if (!mouseactive)
		return;

	if (raw_registered)
	{
		// raw counts since the last command; the cursor is not moved (it is clipped to the window and hidden)
		mx = raw_dx;
		my = raw_dy;
		raw_dx = raw_dy = 0;
	}
	else
	{
		// fallback: find mouse movement from the cursor's distance to the window centre
		if (!GetCursorPos (&current_pos))
			return;

		mx = current_pos.x - window_center_x;
		my = current_pos.y - window_center_y;
	}

#if 0
	if (!mx && !my)
		return;
#endif

	if (m_interpolate->value)
	{
		mouse_x = (mx + old_mouse_x) * 0.5f;
		mouse_y = (my + old_mouse_y) * 0.5f;
	}
	else
	{
		mouse_x = mx;
		mouse_y = my;
	}

	old_mouse_x = mx;
	old_mouse_y = my;

	mouse_x *= sensitivity->value;
	mouse_y *= sensitivity->value;

// add mouse X/Y movement to cmd
	if ( (in_strafe.state & 1) || (lookstrafe->value && mlooking ))
		cmd->sidemove += m_side->value * mouse_x;
	else
		cl.viewangles[YAW] -= m_yaw->value * mouse_x;

	if ( (mlooking || freelook->value) && !(in_strafe.state & 1))
	{
		cl.viewangles[PITCH] += m_pitch->value * mouse_y;
	}
	else
	{
		cmd->forwardmove -= m_forward->value * mouse_y;
	}

	// fallback only: force the mouse to the center, so there's room to move
	if (!raw_registered && (mx || my))
		SetCursorPos (window_center_x, window_center_y);
}


/*
=========================================================================

VIEW CENTERING

=========================================================================
*/

cvar_t	*v_centermove;
cvar_t	*v_centerspeed;


/*
===========
IN_Init
===========
*/
void IN_Init (void)
{
	// mouse variables
	m_interpolate				= Cvar_Get ("m_interpolate",				"1",		0);
    in_mouse				= Cvar_Get ("in_mouse",					"1",		CVAR_ARCHIVE);
	in_statsframes			= Cvar_Get ("in_statsframes",			"0",		0);

	in_joystick				= Cvar_Get ("in_joystick",				"0",		CVAR_ARCHIVE);

	// centering
	v_centermove			= Cvar_Get ("v_centermove",				"0.15",		0);
	v_centerspeed			= Cvar_Get ("v_centerspeed",			"500",		0);

	Cmd_AddCommand ("+mlook", IN_MLookDown);
	Cmd_AddCommand ("-mlook", IN_MLookUp);

	Cmd_AddCommand ("in_stats", IN_Stats_f);

	IN_StartupMouse ();
	IN_StartupJoystick ();
}

/*
===========
IN_Shutdown
===========
*/
void IN_Shutdown (void)
{
	IN_DeactivateMouse ();
}


/*
===========
IN_Activate

Called when the main window gains or loses focus.
The window may have been destroyed and recreated
between a deactivate and an activate.
===========
*/
void IN_Activate (qboolean active)
{
	in_appactive = active;
	mouseactive = !active;		// force a new window check or turn off
}


/*
==================
IN_Frame

Called every frame, even if not generating commands
==================
*/
void IN_Frame (void)
{
	static int	statsn;

	if (in_statsframes && in_statsframes->value > 0 && ++statsn >= in_statsframes->value)
	{
		statsn = 0;
		IN_Stats_f ();
	}

	if (!mouseinitialized)
		return;

	if (!in_mouse || !in_appactive || in_script->value)
	{
		IN_DeactivateMouse ();
		return;
	}

	if ( !cl.refresh_prepped
		|| cls.key_dest == key_console
		|| cls.key_dest == key_menu)
	{
		// temporarily deactivate if in fullscreen
		if (Cvar_VariableValue ("vid_fullscreen") == 0)
		{
			IN_DeactivateMouse ();
			return;
		}
	}

	IN_ActivateMouse ();
}

/*
===========
IN_Move
===========
*/
void IN_Move (usercmd_t *cmd)
{
	IN_MouseMove (cmd);

	if (ActiveApp)
		IN_JoyMove (cmd);
}


/*
===================
IN_ClearStates
===================
*/
void IN_ClearStates (void)
{
	mx_accum = 0;
	my_accum = 0;
	raw_dx = raw_dy = 0;
	mouse_oldbuttonstate = 0;
}
