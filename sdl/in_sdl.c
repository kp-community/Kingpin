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
 * in_sdl.c: the SDL3 keyboard and mouse.
 *
 * sdl/vid_sdl.c's pump hands every keyboard and mouse event to IN_Event. Keys, mouse buttons and the wheel go to
 * Key_Event at once, in the order SDL delivers them, with the event's own time moved onto the clock of the frame time.
 * Keys are mapped by physical position (SDL scancodes) to the key numbers, keypad included. Typed characters come from
 * SDL's text input events, as the keyboard layout makes them, and go to Key_Char; the console key types nothing.
 *
 * While the game has the mouse, the window is in SDL's relative mouse mode (cursor hidden and held, unscaled device
 * counts); the motion is summed until IN_ReadMouse reads it. A module's screen layer on top of the menu stack gets the
 * motion instead, at once, so that it comes in order with the buttons: IN_LayerMotion converts it to pixels and the
 * client's IN_LayerMouseMoved decides who gets it. The mouse is free (relative mode off) and its positions are given,
 * with the system's pointer shown, or hidden and held in the window (IN_LayerPointer). A button pressed over the window
 * is released to it wherever the pointer is by then: SDL captures the mouse while a button is held (its default,
 * SDL_HINT_MOUSE_AUTO_CAPTURE), so the release reaches Key_Event, the layer and the binding's - command.
 */
#define KPLOG_AREA	LA_INPUT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "../client/client.h"
#include "sdl_local.h"
#include <SDL3/SDL.h>

static struct
{
	qboolean		failed;			// SDL refused relative mouse mode at the last try (said once)
	SDL_WindowID	grabbed;		// the window in relative mouse mode, or 0
	int				layermode;		// the KP_POINTER_* mode IN_LayerPointer applied (KP_POINTER_GAME: none)
	SDL_WindowID	layerwindow;	// the window it applied that to
	qboolean		hadmouse;		// IN_GrabMouse let go of the mouse since IN_LayerPointer (GAME) last ran
	float			dx, dy;			// motion since the last IN_ReadMouse (fractions are kept)
	double			total_x, total_y;	// totals for in_stats, and the motion events they came in
	unsigned		motions;
	qboolean		consolekey;		// the last key pressed is the console key: the text it makes is not typed
} in_sdl;

/*
 * SDL scancode to key number: the keys of Quake II's scan code table at the same
 * physical places. Keys that table has no number for give 0, as there (Caps Lock, Scroll Lock, the
 * Windows and menu keys, the extra ISO key, F13 and up). The keypad keys are always the keypad numbers, whatever Num
 * Lock says; Num Lock is K_PAUSE, as on Windows, where it shares Pause's scan code.
 */
static const byte in_sdl_keymap[SDL_SCANCODE_COUNT] =
{
	[SDL_SCANCODE_A] = 'a', [SDL_SCANCODE_B] = 'b', [SDL_SCANCODE_C] = 'c', [SDL_SCANCODE_D] = 'd',
	[SDL_SCANCODE_E] = 'e', [SDL_SCANCODE_F] = 'f', [SDL_SCANCODE_G] = 'g', [SDL_SCANCODE_H] = 'h',
	[SDL_SCANCODE_I] = 'i', [SDL_SCANCODE_J] = 'j', [SDL_SCANCODE_K] = 'k', [SDL_SCANCODE_L] = 'l',
	[SDL_SCANCODE_M] = 'm', [SDL_SCANCODE_N] = 'n', [SDL_SCANCODE_O] = 'o', [SDL_SCANCODE_P] = 'p',
	[SDL_SCANCODE_Q] = 'q', [SDL_SCANCODE_R] = 'r', [SDL_SCANCODE_S] = 's', [SDL_SCANCODE_T] = 't',
	[SDL_SCANCODE_U] = 'u', [SDL_SCANCODE_V] = 'v', [SDL_SCANCODE_W] = 'w', [SDL_SCANCODE_X] = 'x',
	[SDL_SCANCODE_Y] = 'y', [SDL_SCANCODE_Z] = 'z',

	[SDL_SCANCODE_1] = '1', [SDL_SCANCODE_2] = '2', [SDL_SCANCODE_3] = '3', [SDL_SCANCODE_4] = '4',
	[SDL_SCANCODE_5] = '5', [SDL_SCANCODE_6] = '6', [SDL_SCANCODE_7] = '7', [SDL_SCANCODE_8] = '8',
	[SDL_SCANCODE_9] = '9', [SDL_SCANCODE_0] = '0',

	[SDL_SCANCODE_RETURN] = K_ENTER, [SDL_SCANCODE_ESCAPE] = K_ESCAPE, [SDL_SCANCODE_BACKSPACE] = K_BACKSPACE,
	[SDL_SCANCODE_TAB] = K_TAB, [SDL_SCANCODE_SPACE] = K_SPACE,
	[SDL_SCANCODE_MINUS] = '-', [SDL_SCANCODE_EQUALS] = '=', [SDL_SCANCODE_LEFTBRACKET] = '[',
	[SDL_SCANCODE_RIGHTBRACKET] = ']', [SDL_SCANCODE_BACKSLASH] = '\\',
	[SDL_SCANCODE_NONUSHASH] = '\\',		// the ISO key beside Enter: the backslash key's scan code on Windows
	[SDL_SCANCODE_SEMICOLON] = ';', [SDL_SCANCODE_APOSTROPHE] = '\'', [SDL_SCANCODE_GRAVE] = '`',
	[SDL_SCANCODE_COMMA] = ',', [SDL_SCANCODE_PERIOD] = '.', [SDL_SCANCODE_SLASH] = '/',

	[SDL_SCANCODE_F1] = K_F1, [SDL_SCANCODE_F2] = K_F2, [SDL_SCANCODE_F3] = K_F3, [SDL_SCANCODE_F4] = K_F4,
	[SDL_SCANCODE_F5] = K_F5, [SDL_SCANCODE_F6] = K_F6, [SDL_SCANCODE_F7] = K_F7, [SDL_SCANCODE_F8] = K_F8,
	[SDL_SCANCODE_F9] = K_F9, [SDL_SCANCODE_F10] = K_F10, [SDL_SCANCODE_F11] = K_F11, [SDL_SCANCODE_F12] = K_F12,

	[SDL_SCANCODE_PAUSE] = K_PAUSE, [SDL_SCANCODE_NUMLOCKCLEAR] = K_PAUSE,
	[SDL_SCANCODE_INSERT] = K_INS, [SDL_SCANCODE_HOME] = K_HOME, [SDL_SCANCODE_PAGEUP] = K_PGUP,
	[SDL_SCANCODE_DELETE] = K_DEL, [SDL_SCANCODE_END] = K_END, [SDL_SCANCODE_PAGEDOWN] = K_PGDN,
	[SDL_SCANCODE_RIGHT] = K_RIGHTARROW, [SDL_SCANCODE_LEFT] = K_LEFTARROW, [SDL_SCANCODE_DOWN] = K_DOWNARROW,
	[SDL_SCANCODE_UP] = K_UPARROW,

	[SDL_SCANCODE_KP_DIVIDE] = K_KP_SLASH, [SDL_SCANCODE_KP_MULTIPLY] = '*', [SDL_SCANCODE_KP_MINUS] = K_KP_MINUS,
	[SDL_SCANCODE_KP_PLUS] = K_KP_PLUS, [SDL_SCANCODE_KP_ENTER] = K_KP_ENTER,
	[SDL_SCANCODE_KP_1] = K_KP_END, [SDL_SCANCODE_KP_2] = K_KP_DOWNARROW, [SDL_SCANCODE_KP_3] = K_KP_PGDN,
	[SDL_SCANCODE_KP_4] = K_KP_LEFTARROW, [SDL_SCANCODE_KP_5] = K_KP_5, [SDL_SCANCODE_KP_6] = K_KP_RIGHTARROW,
	[SDL_SCANCODE_KP_7] = K_KP_HOME, [SDL_SCANCODE_KP_8] = K_KP_UPARROW, [SDL_SCANCODE_KP_9] = K_KP_PGUP,
	[SDL_SCANCODE_KP_0] = K_KP_INS, [SDL_SCANCODE_KP_PERIOD] = K_KP_DEL,

	[SDL_SCANCODE_LCTRL] = K_CTRL, [SDL_SCANCODE_LSHIFT] = K_SHIFT, [SDL_SCANCODE_LALT] = K_ALT,
	[SDL_SCANCODE_RCTRL] = K_CTRL, [SDL_SCANCODE_RSHIFT] = K_SHIFT, [SDL_SCANCODE_RALT] = K_ALT,
};

// SDL mouse button to key number (SDL_BUTTON_LEFT is 1); 0 for the buttons the game has no key for
static const byte in_sdl_buttonmap[] = { 0, K_MOUSE1, K_MOUSE3, K_MOUSE2, K_MOUSE4, K_MOUSE5 };

// an event's time (nanoseconds on SDL's clock) on the clock of the frame time and of key event times
static unsigned IN_EventTime (Uint64 timestamp)
{
	Uint64	ticks = SDL_GetTicksNS ();

	return Sys_Milliseconds () - (ticks > timestamp ? (unsigned)((ticks - timestamp) / SDL_NS_PER_MS) : 0U);
}

// a wheel event: one key press and release for each whole click of the wheel
static void IN_Wheel (const SDL_MouseWheelEvent *w)
{
	unsigned	time = IN_EventTime (w->timestamp);
	int			key, i;

	key = w->integer_y > 0 ? K_MWHEELUP : K_MWHEELDOWN;
	for (i = abs (w->integer_y); i > 0; i--)
	{
		Key_Event (key, true, time);
		Key_Event (key, false, time);
	}

	key = w->integer_x > 0 ? K_MWHEELRIGHT : K_MWHEELLEFT;
	for (i = abs (w->integer_x); i > 0; i--)
	{
		Key_Event (key, true, time);
		Key_Event (key, false, time);
	}
}

// the window's pixels per SDL coordinate unit
static float IN_WindowDensity (SDL_Window *window)
{
	float	density = window ? SDL_GetWindowPixelDensity (window) : 1.0f;

	return density > 0 ? density : 1.0f;
}

/*
 * The motion for a module's screen layer on top of the menu stack, true when the client took it as a layer's
 * (IN_LayerMouseMoved): the pointer's motion and place in the window's pixels, in both modes.
 */
static qboolean IN_LayerMotion (const SDL_MouseMotionEvent *m)
{
	float	density = IN_WindowDensity (SDL_GetWindowFromID (m->windowID));

	return IN_LayerMouseMoved (m->xrel * density, m->yrel * density, m->x * density, m->y * density);
}

// a mouse's motion (touch and pen are not mice): a module's screen layer's, or summed for the view while the window
// holds the mouse
static void IN_Motion (const SDL_MouseMotionEvent *m)
{
	if (m->which == SDL_TOUCH_MOUSEID || m->which == SDL_PEN_MOUSEID || IN_LayerMotion (m) || !in_sdl.grabbed)
		return;
	in_sdl.dx += m->xrel;
	in_sdl.dy += m->yrel;
	in_sdl.total_x += m->xrel;
	in_sdl.total_y += m->yrel;
	in_sdl.motions++;
}

/*
===========
IN_Event

A keyboard or mouse event from sdl/vid_sdl.c's pump
===========
*/
void IN_Event (const SDL_Event *event)
{
	switch (event->type)
	{
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP:
		// auto-repeats are key downs too: Key_Event decides which keys repeat
		if ((unsigned)event->key.scancode < SDL_SCANCODE_COUNT)
			Key_Event (in_sdl_keymap[event->key.scancode], event->key.down, IN_EventTime (event->key.timestamp));
		if (event->key.down)
			in_sdl.consolekey = event->key.scancode == SDL_SCANCODE_GRAVE;
		break;

	case SDL_EVENT_TEXT_INPUT:
		// UTF-8: Key_Char takes printable ASCII, and every byte of a longer character is above it
		if (!in_sdl.consolekey)
		{
			const char	*c;

			for (c = event->text.text; *c; c++)
				Key_Char ((byte)*c);
		}
		break;

	case SDL_EVENT_MOUSE_BUTTON_DOWN:
	case SDL_EVENT_MOUSE_BUTTON_UP:
		if (mouseinitialized && event->button.button < sizeof (in_sdl_buttonmap) && in_sdl_buttonmap[event->button.button])
			Key_Event (in_sdl_buttonmap[event->button.button], event->button.down, IN_EventTime (event->button.timestamp));
		break;

	case SDL_EVENT_MOUSE_WHEEL:
		IN_Wheel (&event->wheel);
		break;

	case SDL_EVENT_MOUSE_MOTION:
		IN_Motion (&event->motion);
		break;

	default:
		break;
	}
}

/*
===========
IN_GrabMouse

Takes the mouse (the renderer's window goes into relative mouse mode), or lets it go
===========
*/
void IN_GrabMouse (qboolean grab)
{
	SDL_Window	*window;

	in_sdl.dx = in_sdl.dy = 0;

	if (!grab)
	{
		if (!in_sdl.grabbed)
			return;
		window = SDL_GetWindowFromID (in_sdl.grabbed);		// NULL when that window is gone (vid_restart)
		in_sdl.grabbed = 0;
		in_sdl.hadmouse = true;
		if (window)
			SDL_SetWindowRelativeMouseMode (window, false);
		Com_DPrintf ("IN_GrabMouse: cursor released\n");
		return;
	}

	window = SDL_GL_GetCurrentWindow ();
	if (!window)
		return;		// VID_NewWindow has the mouse taken again when there is one
	if (!SDL_SetWindowRelativeMouseMode (window, true))
	{
		if (!in_sdl.failed)
			Com_Printf ("SDL relative mouse mode failed (%s): the mouse does not move the view\n", SDL_GetError ());
		in_sdl.failed = true;
		return;
	}
	in_sdl.grabbed = SDL_GetWindowID (window);
	in_sdl.failed = false;
	Com_DPrintf ("IN_GrabMouse: relative mouse mode on\n");
}

/*
===========
IN_MouseGrabbed

True while the window is in relative mouse mode (IN_GrabMouse took the mouse and it has not been let go)
===========
*/
qboolean IN_MouseGrabbed (void)
{
	return in_sdl.grabbed != 0;
}

/*
===========
IN_LayerPointer

Applies how a module's screen layer on top uses the mouse (KP_POINTER_SYSTEM or KP_POINTER_OWN: the pointer shown, or
hidden and held in the window; the mouse is not in relative mode), or gives back what it changed (KP_POINTER_GAME).
A layer that takes the mouse from the game, or finds the pointer outside the window, has the pointer put at the
window's centre. Does nothing when the mode is the one applied to the window already
===========
*/
void IN_LayerPointer (int mode)
{
	SDL_Window	*window, *applied;
	qboolean	hadmouse = in_sdl.hadmouse;
	int			w, h;

	if (mode == KP_POINTER_GAME)
	{
		in_sdl.hadmouse = false;
		if (in_sdl.layermode == KP_POINTER_GAME)
			return;		// no layer, none applied: no SDL call
	}
	window = SDL_GL_GetCurrentWindow ();
	applied = SDL_GetWindowFromID (in_sdl.layerwindow);	// NULL when that window is gone (vid_restart)
	if (mode == in_sdl.layermode && window == applied)
		return;

	if (in_sdl.layermode != KP_POINTER_GAME)
	{
		SDL_ShowCursor ();
		if (applied)
			SDL_SetWindowMouseGrab (applied, false);
	}
	if (mode == KP_POINTER_GAME || !window)
	{
		in_sdl.layermode = KP_POINTER_GAME;
		in_sdl.layerwindow = 0;
		return;
	}

	// the pointer is put at the centre when the game had the mouse just before, or it is outside the window; a layer
	// replacing another one leaves it where it is
	if (in_sdl.layermode == KP_POINTER_GAME && (hadmouse || SDL_GetMouseFocus () != window))
	{
		SDL_GetWindowSize (window, &w, &h);
		SDL_WarpMouseInWindow (window, w / 2.0f, h / 2.0f);
	}
	in_sdl.hadmouse = false;
	if (mode == KP_POINTER_OWN)
	{
		SDL_HideCursor ();
		SDL_SetWindowMouseGrab (window, true);
	}
	in_sdl.layermode = mode;
	in_sdl.layerwindow = SDL_GetWindowID (window);
}

/*
===========
IN_PointerPosition

Where the pointer is in the renderer's window, in its pixels; false when there is no window or the pointer is not
over it. While a button pressed over the window is held SDL keeps the window's focus as the pointer leaves it, and the
position then lies outside the window
===========
*/
qboolean IN_PointerPosition (float *x, float *y)
{
	SDL_Window	*window = SDL_GL_GetCurrentWindow ();
	float		density;

	if (!window || SDL_GetMouseFocus () != window)
		return false;
	density = IN_WindowDensity (window);
	SDL_GetMouseState (x, y);
	*x *= density;
	*y *= density;
	return true;
}

/*
===========
IN_ReadMouse
===========
*/
qboolean IN_ReadMouse (int *mx, int *my)
{
	if (!in_sdl.grabbed)
		return false;

	*mx = (int)in_sdl.dx;
	*my = (int)in_sdl.dy;
	in_sdl.dx -= *mx;
	in_sdl.dy -= *my;
	return true;
}

/*
===========
IN_Stats_f

Developer command: relative mouse mode, the motion received and the view angles, for checking sensitivity * m_yaw *
counts
===========
*/
void IN_Stats_f (void)
{
	SDL_Window	*window = in_sdl.grabbed ? SDL_GetWindowFromID (in_sdl.grabbed) : NULL;
	const char	*video = SDL_GetCurrentVideoDriver ();

	Com_Printf ("in_stats: video %s relative %d failed %d active %d motions %u total %.2f %.2f viewangles %.4f %.4f %.4f sens %g m_yaw %g m_pitch %g interp %g cursor %d\n",
		video ? video : "none", window && SDL_GetWindowRelativeMouseMode (window), in_sdl.failed, mouseactive,
		in_sdl.motions, in_sdl.total_x, in_sdl.total_y,
		cl.viewangles[PITCH], cl.viewangles[YAW], cl.viewangles[ROLL], sensitivity->value, m_yaw->value, m_pitch->value,
		m_interpolate->value, SDL_CursorVisible ());
}
