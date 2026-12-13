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
// sdl_local.h -- what the files of sdl/ share

union SDL_Event;

void IN_Event (const union SDL_Event *event);	// a keyboard or mouse event, from the pump

extern qboolean	ActiveApp;	// the game window has the focus and is not minimised (win32/sys_win.c, unix/sys_unix.c)
extern qboolean	Minimized;	// the game window is minimised
