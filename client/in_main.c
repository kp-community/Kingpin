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
// in_main.c -- the mouse on every platform: when the game takes it, and its movement

#define KPLOG_AREA	LA_INPUT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"

static cvar_t	*in_mouse;
static cvar_t	*in_statsframes;	// developer: print in_stats every N frames (a test script cannot queue commands behind a looping alias)
cvar_t	*in_joystick;
cvar_t	*m_interpolate;

qboolean	mlooking;
qboolean	mouseactive;	// false when not focus app
qboolean	mouseinitialized;

static qboolean	in_appactive;
static float	old_mouse_x, old_mouse_y;	// counts (fractions are kept: the m_interpolate average must not lose slow movement)

static void IN_MLookDown (void) { mlooking = true; }
static void IN_MLookUp (void)
{
	mlooking = false;
	if (!freelook->value && lookspring->value)
		IN_CenterView ();
}

/*
===========
IN_Init
===========
*/
void IN_Init (void)
{
	// mouse variables
	m_interpolate			= Cvar_Get ("m_interpolate",			"1",		0);
	in_mouse				= Cvar_Get ("in_mouse",					"1",		CVAR_ARCHIVE);
	in_statsframes			= Cvar_Get ("in_statsframes",			"0",		0);

	in_joystick				= Cvar_Get ("in_joystick",				"0",		CVAR_ARCHIVE);

	// centering
	Cvar_Get ("v_centermove",	"0.15",	0);
	Cvar_Get ("v_centerspeed",	"500",	0);

	Cmd_AddCommand ("+mlook", IN_MLookDown);
	Cmd_AddCommand ("-mlook", IN_MLookUp);

	Cmd_AddCommand ("in_stats", IN_Stats_f);

	mouseinitialized = Cvar_Get ("in_initmouse", "1", CVAR_NOSET)->value != 0;
	IN_StartupJoystick ();
}

/*
===========
IN_ActivateMouse

Called when the window gains focus or changes in some way
===========
*/
static void IN_ActivateMouse (void)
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
	IN_GrabMouse (true);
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

	mouseactive = false;
	IN_GrabMouse (false);
}

/*
===========
IN_Shutdown
===========
*/
void IN_Shutdown (void)
{
	IN_LayerPointer (KP_POINTER_GAME);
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
	mouseactive = mouseinitialized && !active;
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
	int			mode;

	if (in_statsframes && in_statsframes->value > 0 && ++statsn >= in_statsframes->value)
	{
		statsn = 0;
		IN_Stats_f ();
	}

	if (!mouseinitialized)
		return;

	if (!in_mouse || !in_appactive || in_script->value)
	{
		IN_LayerPointer (KP_POINTER_GAME);
		IN_DeactivateMouse ();
		return;
	}

	// a module's screen layer on top of the menu stack says how it uses the mouse (kpscreen.h): the mouse is free
	// for it, and the pointer's positions are given
	mode = KP_ScreenLayerPointer ();
	if (mode != KP_POINTER_GAME)
	{
		IN_DeactivateMouse ();
		IN_LayerPointer (mode);
		return;
	}
	IN_LayerPointer (KP_POINTER_GAME);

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
IN_LayerMouseMoved

The mouse moved (pixels). False when no module's screen layer on top uses the mouse, or with in_script set (the pointer
mode of a layer is not applied then, as for the keys): the motion is the view's. Otherwise true: the motion goes to the
layer, except while the mouse is still held for the view (IN_Frame has not yet let it go for the layer), when it goes to
nobody and the view never turns, and while the window is not active (the motion of a pointer over the window in the
background goes to nobody)
===========
*/
qboolean IN_LayerMouseMoved (float dx, float dy, float x, float y)
{
	if (in_script->value || KP_ScreenLayerPointer () == KP_POINTER_GAME)
		return false;
	if (!in_appactive || IN_MouseGrabbed ())
		return true;
	KP_ScreenLayersMouse (dx, dy, x, y);
	return true;
}

/*
===========
IN_MouseMove
===========
*/
static void IN_MouseMove (usercmd_t *cmd)
{
	int		mx, my;
	float	mouse_x, mouse_y;

	if (!mouseactive)
		return;

	if (!IN_ReadMouse (&mx, &my))
		return;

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
}

/*
===========
IN_Move
===========
*/
void IN_Move (usercmd_t *cmd)
{
	IN_MouseMove (cmd);

	if (in_appactive)
		IN_JoyMove (cmd);
}
