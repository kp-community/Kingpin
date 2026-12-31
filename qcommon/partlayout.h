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
 * partlayout.h: an entity's part layout (game/kp_entity.h) as the engine keeps it, and its text in a KPNP table
 * entry. The server and the client check a layout's groups by the same rule here; the text is how the server sends a
 * layout and the client reads it back. Pure: no engine state, nothing allocated.
 */
#ifndef QCOMMON_PARTLAYOUT_H
#define QCOMMON_PARTLAYOUT_H

#include "../game/q_shared.h"
#include "../game/kp_entity.h"

#define	PL_PART_BITS		10		// model parts 0 to 7, the model, the attached models
#define	PL_PART_MODEL		KP_ENTITY_LAYOUT_MODEL
#define	PL_PART_ATTACHED	KP_ENTITY_LAYOUT_ATTACHED
#define	PL_PART_ALL			KP_ENTITY_LAYOUT_ALL
#define	PL_MAX_GROUPS		KP_ENTITY_LAYOUT_GROUPS
#define	PL_MAX_LAYOUTS		KP_ENTITY_LAYOUT_MAX
#define	PL_TABLE_ENTRIES	(PL_MAX_LAYOUTS + 1)
#define	PL_TURN_ENTITY		KP_ENTITY_LAYOUT_TURN_ENTITY
#define	PL_TURN_DIRECTION	KP_ENTITY_LAYOUT_TURN_DIRECTION
#define	PL_FRAME_ENTITY		KP_ENTITY_LAYOUT_FRAME_ENTITY
#define	PL_FRAME_FIXED		KP_ENTITY_LAYOUT_FRAME_FIXED
#define	PL_MAX_FACTOR		KP_ENTITY_LAYOUT_MAX_FACTOR
#define	PL_MAX_LENGTH		KP_ENTITY_LAYOUT_MAX_LENGTH
#define	PL_MAX_FRAME		KP_ENTITY_LAYOUT_MAX_FRAME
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

// whether count groups obey LayoutDefine's rules for its groups (game/kp_entity.h); false for a count outside 1 to
// PL_MAX_GROUPS. The caller checks that groups is not NULL, and handles LayoutDefine's count 0 itself
qboolean	PL_GroupsValid (const partgroup_t *groups, int count);
// writes the layout's text into text (size bytes, ending 0), PL_GROUP_TEXT digits a group. Returns its length, or 0
// when it does not fit. The caller passes groups that PL_GroupsValid accepts
int			PL_LayoutText (const partgroup_t *groups, int count, char *text, size_t size);
// the groups of a text of n bytes: their count (1 to PL_MAX_GROUPS), or 0 for any text that is not a valid layout's
// (the empty text included); groups is written only when it answers above 0
int			PL_ParseLayout (const char *text, size_t n, partgroup_t groups[PL_MAX_GROUPS]);

#endif
