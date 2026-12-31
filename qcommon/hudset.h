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
 * hudset.h: one player's HUD elements (game/kp_hud.h) as the engine keeps them: the server's copy of what a game set
 * for a client, and the client's store of what the server sent. Both sides judge an element and count a client's room
 * by the same code here. It uses no engine state and no KPNP library. The set owns its elements, their slots and their
 * text (malloc, realloc, free); whoever holds a set frees it with HUD_Free.
 */
#ifndef QCOMMON_HUDSET_H
#define QCOMMON_HUDSET_H

#include "../game/q_shared.h"
#include "../game/kp_hud.h"

// what a client offers: the kinds it draws (bit k for kind k), the value sources it reads (bit s for source s), and
// how many elements, slots and text bytes it holds at once
typedef struct
{
	uint32_t	kinds, sources, elements, slots, text;
} hudroom_t;

// every kind and every value source game/kp_hud.h defines
#define	HUD_ALL_KINDS		((1u << (KP_HUD_KIND_NUMBER + 1)) - (1u << KP_HUD_KIND_TEXT))
#define	HUD_ALL_SOURCES		((1u << KP_HUD_SOURCE_NUMBER) | (1u << KP_HUD_SOURCE_STAT) | (1u << KP_HUD_SOURCE_CLOCK))

// what this engine's client offers
#define	HUD_CLIENT_KINDS	((1u << KP_HUD_KIND_TEXT) | (1u << KP_HUD_KIND_TABLE) | (1u << KP_HUD_KIND_LAYOUT))
#define	HUD_CLIENT_SOURCES	(1u << KP_HUD_SOURCE_NUMBER)
#define	HUD_CLIENT_ELEMENTS	256
#define	HUD_CLIENT_SLOTS	4096
#define	HUD_CLIENT_TEXT		(256 * 1024)
#define	HUD_CLIENT_ROOM		\
	{HUD_CLIENT_KINDS, HUD_CLIENT_SOURCES, HUD_CLIENT_ELEMENTS, HUD_CLIENT_SLOTS, HUD_CLIENT_TEXT}

typedef struct hudslot_s
{
	int32_t		number;		// for source CLOCK, the level's tick it counts from
	int			source;		// KP_HUD_SOURCE_*
	uint32_t	len;		// text bytes, without the zero
	char		*text;		// len bytes and a zero; NULL when len is 0
	uint32_t	held_len;	// the server: the text bytes the client holds
	qboolean	changed;	// the server: not yet sent
} hudslot_t;

typedef struct hudelem_s
{
	int32_t				id;
	kp_hud_element_t	e;			// e.kind 0: removed, its removal not yet sent (the server)
	hudslot_t			*slots;		// slots 0 to numslots - 1
	int					numslots;
	int					held_slots;	// the server: the slots the client holds
	qboolean			held;		// the server: the client holds an element of this id
	qboolean			changed;	// the server: the element as it is now is not yet sent
	qboolean			reset;		// the server: the client's older element of this id is removed first
} hudelem_t;

typedef struct hudset_s
{
	hudroom_t	room;
	qboolean	track;		// the server's copy: removals and changes are kept until sent
	hudelem_t	*elems;		// ascending id
	int			numelems, maxelems;
	uint32_t	used_elements, used_slots, used_text;	// what counts against the room
} hudset_t;

// a change the server has not sent yet
typedef enum {HUD_SEND_REMOVE, HUD_SEND_ELEMENT, HUD_SEND_SLOT} hudsend_t;
typedef struct
{
	hudsend_t	what;
	int32_t		id;
	int			slot;
} hudchange_t;

void HUD_Init (hudset_t *set, const hudroom_t *room, qboolean track);	// an empty set with that room; frees nothing
void HUD_Free (hudset_t *set);		// frees all the set holds; it is left empty, with no room
// KP_HUD_OK when an element obeys Set's rules, else KP_HUD_BAD_VALUE; images is the size of the level's image table.
// It judges neither the size nor the flags: the caller drops the flag bits game/kp_hud.h does not define
int HUD_ElementRule (const kp_hud_element_t *e, int images);
// KP_HUD_OK when that slot of an element of that kind may hold text (has_text) and a number read through source
// (has_number, with the number itself for STAT's range); else KP_HUD_BAD_VALUE
int HUD_SlotRule (int kind, int slot, qboolean has_text, qboolean has_number, int source, int32_t number);
// KP_HUD_OK, or KP_HUD_NOT_SHOWN for a kind the room lacks or a value that is no kind
int HUD_Shown (const hudset_t *set, int kind);
// sets element id; kind 0 removes it (KP_HUD_NO_ELEMENT when there is none). Else KP_HUD_NOT_SHOWN, KP_HUD_NO_ROOM
// or KP_HUD_OK
int HUD_SetElement (hudset_t *set, int32_t id, const kp_hud_element_t *e);
// sets a slot of element id: its source and number, and its text of len bytes without the bytes game/kp_hud.h drops;
// text may be the slot's own. KP_HUD_BAD_VALUE (a slot or len out of range, or a NULL text with len above 0),
// KP_HUD_NOT_SHOWN (a source outside the room), KP_HUD_NO_ELEMENT, KP_HUD_NO_ROOM or KP_HUD_OK
int HUD_SetSlot (hudset_t *set, int32_t id, int slot, int source, int32_t number, const char *text, size_t len);
int HUD_Remove (hudset_t *set, int32_t id);			// KP_HUD_NO_ELEMENT or KP_HUD_OK
void HUD_Clear (hudset_t *set);						// removes every element
// element id, or NULL; one removed whose removal is not yet sent is not found
const hudelem_t *HUD_Find (const hudset_t *set, int32_t id);
// the first change not yet sent, in the order the server sends them; false when there is none
qboolean HUD_NextChange (const hudset_t *set, hudchange_t *c);
void HUD_ChangeSent (hudset_t *set, const hudchange_t *c);	// the change HUD_NextChange gave was sent
// the top left corner of an element's box on a screen of width x height (the header's placement rule)
void HUD_ElementBox (const kp_hud_element_t *e, int width, int height, int *left, int *top);

#endif
