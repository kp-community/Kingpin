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
// hudstat.h: a stat binding (game/kp_hud.h, Bind): its rules, the stat's value from the source's number, and its wire
// text. It keeps no state; the server, the client and the tests share it. Include q_shared.h before it
#ifndef HUDSTAT_H
#define HUDSTAT_H

#include "../game/kp_hud.h"

#define HUDSTAT_TEXT_LONGEST	116			// the longest value HudStat_Text writes, without its zero
// an integer word, or a velocity component in eighths, is read only from minus this to this
#define HUDSTAT_SOURCE_LIMIT	16777216

// whether b obeys the rules of Bind that need no movement module; images is the size of the level's image table.
// b's size is not looked at
qboolean HudStat_BindingRule (const kp_hud_binding_t *b, int images);
// b's wire value into text (size bytes, at least HUDSTAT_TEXT_LONGEST + 1); false, with text empty, when it does not
// fit
qboolean HudStat_Text (const kp_hud_binding_t *b, char *text, size_t size);
// reads a wire value of length bytes (no zero needed) into *b, with size sizeof (kp_hud_binding_t); false, with *b
// zeroed, for a value that is empty, not well formed, or breaks HudStat_BindingRule for images
qboolean HudStat_Parse (const char *text, size_t length, int images, kp_hud_binding_t *b);
// a record source's number from the record's words, of which floats are float words and ints integer words after
// them; false when the index is not below its kind's count, the float is not finite or the integer is out of range
qboolean HudStat_RecordNumber (const kp_hud_binding_t *b, const int *words, int floats, int ints, float *x);
// SPEED's number from velocity (eighths of a unit a second): index 0 across the ground, 1 in all three axes; false
// when a component it reads is outside +-HUDSTAT_SOURCE_LIMIT
qboolean HudStat_Speed (const int velocity[3], int index, float *x);
// the stat's value for the source's number x, for a b that obeys the rules: NUMBER's number (*level is -1), or
// PICTURE's image index and its *level. last is the level the same binding showed in the frame before, -1 for none.
// False when x is not finite
qboolean HudStat_Value (const kp_hud_binding_t *b, float x, int last, int *value, int *level);

#endif
