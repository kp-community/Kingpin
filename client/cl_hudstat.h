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
// cl_hudstat.h: the level's stat bindings (game/kp_hud.h, Bind) on the client, and each bound stat's value in the
// frame. It needs cl_predcore.h's prediction_t: client.h includes that first
#ifndef CL_HUDSTAT_H
#define CL_HUDSTAT_H

#include "../game/kp_hud.h"

typedef struct
{
	kp_hud_binding_t	bindings[KP_HUD_BINDINGS];	// by number; size 0: none
	int					count;						// the highest binding held, plus one
	struct
	{
		qboolean	on;				// a binding gives the stat this frame
		int			binding;		// which one
		int			value, level;	// the stat, and PICTURE's level (-1 for NUMBER)
	}					stats[MAX_STATS];
} clhudstat_t;

// sets binding index from a wire value of length bytes (0: no binding); images is the size of the level's image table.
// A value HudStat_Parse refuses leaves no binding and prints a line, once a level
void CL_HudStatSet (clhudstat_t *h, int index, const char *value, size_t length, int images);
// works out each bound stat from p, where the frame's prediction run ended. predicted is false when the client did
// not predict its own player in this frame: no binding gives a stat then
void CL_HudStatFrame (clhudstat_t *h, const prediction_t *p, qboolean predicted);
// the stat a layout reads: stat's bound value in this frame, else server_value (the snapshot's)
int CL_HudStat (const clhudstat_t *h, int stat, int server_value);

#endif
