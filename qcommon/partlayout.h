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
/*
 * partlayout.h: an entity's part layout (game/kp_part_layout.h) as the engine keeps it, and its text in a KPNP table
 * entry. The server and the client check a layout's groups by the same rule here; the text is how the server sends a
 * layout and the client reads it back. Pure: no engine state, nothing allocated.
 */
#ifndef QCOMMON_PARTLAYOUT_H
#define QCOMMON_PARTLAYOUT_H

#include "../game/q_shared.h"

#define	PL_PART_BITS		10		// model parts 0 to 7, the model, the attached models
#define	PL_PART_MODEL		(1u << 8)
#define	PL_PART_ATTACHED	(1u << 9)
#define	PL_PART_ALL			0x3ffu
#define	PL_MAX_GROUPS		PL_PART_BITS	// masks are disjoint and not empty
#define	PL_MAX_LAYOUTS		255
#define	PL_TABLE_ENTRIES	(PL_MAX_LAYOUTS + 1)
#define	PL_TURN_ENTITY		0u
#define	PL_TURN_DIRECTION	1u
#define	PL_FRAME_ENTITY		0u
#define	PL_FRAME_FIXED		1u
#define	PL_MAX_FACTOR		16.0f
#define	PL_MAX_LENGTH		4096.0f
#define	PL_MAX_FRAME		65535u
#define	PL_GROUP_WORDS		16
#define	PL_GROUP_TEXT		(PL_GROUP_WORDS * 8)			// 128 hexadecimal digits a group
#define	PL_TEXT_MAX			(PL_MAX_GROUPS * PL_GROUP_TEXT)	// 1280

// a group of a layout: the parts it holds and how they are drawn
typedef struct
{
	unsigned	parts;			// PL_PART_* bits, n for model part n
	unsigned	turn;			// PL_TURN_*
	float		yaw_factor, pitch_factor;
	float		yaw_min, yaw_max, pitch_min, pitch_max;
	vec3_t		pivot, offset;	// in the entity's frame
	unsigned	frame_rule;		// PL_FRAME_*
	unsigned	frame;
} partgroup_t;

typedef struct
{
	int			count;			// 0: none
	partgroup_t	groups[PL_MAX_GROUPS];
} partlayout_t;

// whether count groups obey every rule of the extension's SetLayout (game/kp_part_layout.h's BAD_VALUE list but its
// rules on count and a NULL groups, which the caller checks): false for a count outside 1 to PL_MAX_GROUPS too. groups
// is not NULL
qboolean	PL_GroupsValid (const partgroup_t *groups, int count);
// the layout's text into text (size bytes, ending 0): PL_GROUP_TEXT digits a group; its length, or 0 when it does not
// fit. The groups are valid (PL_GroupsValid)
int			PL_LayoutText (const partgroup_t *groups, int count, char *text, size_t size);
// the groups of a text of n bytes: their count (1 to PL_MAX_GROUPS), or 0 for any text that is not a valid layout's
// (the empty text included); groups is written only when it answers above 0
int			PL_ParseLayout (const char *text, size_t n, partgroup_t groups[PL_MAX_GROUPS]);

#endif
