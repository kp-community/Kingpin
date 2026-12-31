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
// hudset.c: one player's HUD elements, their rules and their room. The rules are the comments of game/kp_hud.h.
// Pure: no engine state. The set owns what it allocates: its element array, each element's slots and each slot's text.

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include "hudset.h"

#define	HS_ALL_SOURCES	((1u << KP_HUD_SOURCE_NUMBER) | (1u << KP_HUD_SOURCE_STAT) | (1u << KP_HUD_SOURCE_CLOCK))

// the fields of an element that must lie in one range, and that range
static const struct
{
	size_t		offset;
	int32_t		lo, hi;
} hs_ranges[] =
{
	{ offsetof (kp_hud_element_t, kind), KP_HUD_KIND_TEXT, KP_HUD_KIND_NUMBER },
	{ offsetof (kp_hud_element_t, anchor), KP_HUD_ANCHOR_TOP_LEFT, KP_HUD_ANCHOR_BOTTOM_RIGHT },
	{ offsetof (kp_hud_element_t, x), -KP_HUD_REACH, KP_HUD_REACH },
	{ offsetof (kp_hud_element_t, y), -KP_HUD_REACH, KP_HUD_REACH },
	{ offsetof (kp_hud_element_t, width), 0, KP_HUD_REACH },
	{ offsetof (kp_hud_element_t, height), 0, KP_HUD_REACH },
	{ offsetof (kp_hud_element_t, depth), 0, KP_HUD_DEPTH_MAX },
	{ offsetof (kp_hud_element_t, align), KP_HUD_ALIGN_LEFT, KP_HUD_ALIGN_RIGHT },
	{ offsetof (kp_hud_element_t, text_scale), KP_HUD_TEXT_SCALE_MIN, KP_HUD_TEXT_SCALE_MAX }
};

// what each kind's slots take (the header's "Which slots take what")
static const struct
{
	int			slots;
	qboolean	text;
	uint32_t	sources;
} hs_kinds[KP_HUD_KIND_NUMBER + 1] =
{
	[KP_HUD_KIND_TEXT] = { KP_HUD_SLOTS, true, 1u << KP_HUD_SOURCE_NUMBER },
	[KP_HUD_KIND_TABLE] = { KP_HUD_SLOTS, true, 1u << KP_HUD_SOURCE_NUMBER },
	[KP_HUD_KIND_LAYOUT] = { KP_HUD_SLOTS, true, 0 },
	[KP_HUD_KIND_PICTURE] = { 0, false, 0 },
	[KP_HUD_KIND_BAR] = { 3, false, HS_ALL_SOURCES },
	[KP_HUD_KIND_NUMBER] = { 1, false, HS_ALL_SOURCES }
};

// what an element costs against the room besides itself: its slots and their text bytes
typedef struct
{
	uint32_t	slots, text;
} hudcost_t;

void HUD_Init (hudset_t *set, const hudroom_t *room, qboolean track)
{
	memset (set, 0, sizeof(*set));
	set->room = *room;
	set->track = track;
}

/*
==============================================================================

RULES

==============================================================================
*/

// whether the kind may have that picture index
static qboolean HS_PictureValid (int32_t kind, int32_t picture, int images)
{
	qboolean	image = picture > 0 && picture < images;

	if (kind == KP_HUD_KIND_PICTURE)
		return image;
	if (kind == KP_HUD_KIND_BAR)
		return picture == 0 || image;
	return picture == 0;
}

int HUD_ElementRule (const kp_hud_element_t *e, int images)
{
	int32_t	v;
	size_t	i;
	int		k;

	for (i = 0; i < sizeof(hs_ranges) / sizeof(hs_ranges[0]); i++)
	{
		memcpy (&v, (const byte *)e + hs_ranges[i].offset, sizeof(v));
		if (v < hs_ranges[i].lo || v > hs_ranges[i].hi)
			return KP_HUD_BAD_VALUE;
	}
	if ((e->flags & ~KP_HUD_FLAGS) || !HS_PictureValid (e->kind, e->picture, images))
		return KP_HUD_BAD_VALUE;
	for (k = 0; k < KP_HUD_COLUMNS; k++)
	{
		if (e->column_x[k] < -KP_HUD_REACH || e->column_x[k] > KP_HUD_REACH || e->column_align[k] > KP_HUD_ALIGN_RIGHT)
			return KP_HUD_BAD_VALUE;
	}
	return KP_HUD_OK;
}

int HUD_SlotRule (int kind, int slot, qboolean has_text, qboolean has_number, int source, int32_t number)
{
	if (kind < KP_HUD_KIND_TEXT || kind > KP_HUD_KIND_NUMBER || slot < 0 || slot >= hs_kinds[kind].slots)
		return KP_HUD_BAD_VALUE;
	if (has_text && !hs_kinds[kind].text)
		return KP_HUD_BAD_VALUE;
	if (!has_number)
		return KP_HUD_OK;
	if (source < KP_HUD_SOURCE_NUMBER || source > KP_HUD_SOURCE_CLOCK || !(hs_kinds[kind].sources & (1u << source)))
		return KP_HUD_BAD_VALUE;
	if (source == KP_HUD_SOURCE_STAT && (number < 0 || number >= KP_HUD_STATS))
		return KP_HUD_BAD_VALUE;
	return KP_HUD_OK;
}

int HUD_Shown (const hudset_t *set, int kind)
{
	if (kind < KP_HUD_KIND_TEXT || kind > KP_HUD_KIND_NUMBER || !(set->room.kinds & (1u << kind)))
		return KP_HUD_NOT_SHOWN;
	return KP_HUD_OK;
}

void HUD_ElementBox (const kp_hud_element_t *e, int width, int height, int *left, int *top)
{
	int64_t	column = e->anchor % 3, row = e->anchor / 3;

	// worked in doubled units, so the halves are exact; the one division rounds toward zero
	*left = (int)(((int64_t)width * column + 2 * (int64_t)e->x - (int64_t)e->width * column) / 2);
	*top = (int)(((int64_t)height * row + 2 * (int64_t)e->y - (int64_t)e->height * row) / 2);
}

/*
==============================================================================

ELEMENTS AND THEIR COUNT

==============================================================================
*/

// the index of element id, or where it would go when *found is false; an element whose removal is not yet sent is
// found too
static int HS_Index (const hudset_t *set, int32_t id, qboolean *found)
{
	int		lo = 0, hi = set->numelems, mid;

	while (lo < hi)
	{
		mid = lo + (hi - lo) / 2;
		if (set->elems[mid].id < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	*found = lo < set->numelems && set->elems[lo].id == id;
	return lo;
}

const hudelem_t *HUD_Find (const hudset_t *set, int32_t id)
{
	qboolean	found;
	int			index = HS_Index (set, id, &found);

	if (!found || !set->elems[index].e.kind)
		return NULL;
	return &set->elems[index];
}

static uint32_t HS_Larger (uint32_t a, uint32_t b)
{
	return a > b ? a : b;
}

// how many slots the element's array holds: the larger of those set and those the client holds
static int HS_SlotSpan (const hudelem_t *el)
{
	return el->numslots > el->held_slots ? el->numslots : el->held_slots;
}

// what the element costs: each slot and each text byte, at the larger of what is set and what the client holds
static hudcost_t HS_Cost (const hudelem_t *el)
{
	hudcost_t	cost = { (uint32_t)HS_SlotSpan (el), 0 };
	uint32_t	i;

	for (i = 0; i < cost.slots; i++)
		cost.text += HS_Larger (el->slots[i].len, el->slots[i].held_len);
	return cost;
}

// updates the set's counts after el's cost changed from before
static void HS_Recount (hudset_t *set, const hudcost_t *before, const hudelem_t *el)
{
	hudcost_t	after = HS_Cost (el);

	set->used_slots = set->used_slots - before->slots + after.slots;
	set->used_text = set->used_text - before->text + after.text;
}

// whether the room holds the set with one element's cost going from before to after
static qboolean HS_Fits (const hudset_t *set, const hudcost_t *before, const hudcost_t *after)
{
	uint64_t	slots = (uint64_t)set->used_slots + after->slots - before->slots;
	uint64_t	text = (uint64_t)set->used_text + after->text - before->text;

	return slots <= set->room.slots && text <= set->room.text;
}

// frees the element's texts and slot array
static void HS_FreeSlots (hudelem_t *el)
{
	int		i, span = HS_SlotSpan (el);

	for (i = 0; i < span; i++)
		free (el->slots[i].text);
	free (el->slots);
	el->slots = NULL;
	el->numslots = el->held_slots = 0;
}

// empties the element's slots; what the client holds of them stays counted
static void HS_EmptySlots (hudelem_t *el)
{
	int		i, span = HS_SlotSpan (el);

	for (i = 0; i < span; i++)
	{
		free (el->slots[i].text);
		el->slots[i].text = NULL;
		el->slots[i].len = 0;
		el->slots[i].number = 0;
		el->slots[i].source = KP_HUD_SOURCE_NUMBER;
		el->slots[i].changed = false;
	}
	el->numslots = 0;
	if (!el->held_slots)
		HS_FreeSlots (el);
}

// takes element index out of the set and frees what it holds
static void HS_Delete (hudset_t *set, int index)
{
	hudelem_t	*el = &set->elems[index];
	hudcost_t	cost = HS_Cost (el);

	set->used_elements--;
	set->used_slots -= cost.slots;
	set->used_text -= cost.text;
	HS_FreeSlots (el);
	memmove (el, el + 1, (size_t)(set->numelems - index - 1) * sizeof(*el));
	set->numelems--;
}

// doubles the element array; false when it cannot grow
static qboolean HS_GrowElements (hudset_t *set)
{
	hudelem_t	*elems;
	int			count;

	if (set->maxelems > INT_MAX / 2)
		return false;
	count = set->maxelems ? set->maxelems * 2 : 16;
	if ((size_t)count > SIZE_MAX / sizeof(*elems))
		return false;
	elems = realloc (set->elems, (size_t)count * sizeof(*elems));
	if (!elems)
		return false;
	set->elems = elems;
	set->maxelems = count;
	return true;
}

// a new element id at index; false when the room has no element left or the array cannot grow
static qboolean HS_Insert (hudset_t *set, int index, int32_t id, const kp_hud_element_t *e)
{
	hudelem_t	*el;

	if (set->used_elements >= set->room.elements)
		return false;
	if (set->numelems == set->maxelems && !HS_GrowElements (set))
		return false;
	el = &set->elems[index];
	memmove (el + 1, el, (size_t)(set->numelems - index) * sizeof(*el));
	memset (el, 0, sizeof(*el));
	el->id = id;
	el->e = *e;
	el->changed = set->track;
	set->numelems++;
	set->used_elements++;
	return true;
}

// removes element index; one the client holds stays, marked removed, until its removal is sent
static void HS_RemoveAt (hudset_t *set, int index)
{
	hudelem_t	*el = &set->elems[index];
	hudcost_t	before;

	if (!el->held)
	{
		HS_Delete (set, index);
		return;
	}
	before = HS_Cost (el);
	HS_EmptySlots (el);
	memset (&el->e, 0, sizeof(el->e));
	el->changed = true;
	el->reset = false;
	HS_Recount (set, &before, el);
}

int HUD_SetElement (hudset_t *set, int32_t id, const kp_hud_element_t *e)
{
	hudelem_t	*el;
	hudcost_t	before;
	qboolean	found;
	int			index;

	if (!e->kind)
		return HUD_Remove (set, id);
	if (HUD_Shown (set, e->kind) != KP_HUD_OK)
		return KP_HUD_NOT_SHOWN;
	index = HS_Index (set, id, &found);
	if (!found)
		return HS_Insert (set, index, id, e) ? KP_HUD_OK : KP_HUD_NO_ROOM;
	el = &set->elems[index];
	if (!memcmp (&el->e, e, sizeof(*e)))
		return KP_HUD_OK;
	if (el->e.kind != e->kind)
	{
		// a new kind starts empty, and so does a removed element set again; the client's old element is removed first,
		// or it would keep its slots
		before = HS_Cost (el);
		HS_EmptySlots (el);
		el->reset = el->held;
		HS_Recount (set, &before, el);
	}
	el->e = *e;
	el->changed = set->track;
	return KP_HUD_OK;
}

int HUD_Remove (hudset_t *set, int32_t id)
{
	qboolean	found;
	int			index = HS_Index (set, id, &found);

	if (!found || !set->elems[index].e.kind)
		return KP_HUD_NO_ELEMENT;
	HS_RemoveAt (set, index);
	return KP_HUD_OK;
}

void HUD_Clear (hudset_t *set)
{
	int		i;

	// from the end, so a deletion moves only elements already done
	for (i = set->numelems - 1; i >= 0; i--)
	{
		if (set->elems[i].e.kind)
			HS_RemoveAt (set, i);
	}
}

void HUD_Free (hudset_t *set)
{
	int		i;

	for (i = 0; i < set->numelems; i++)
		HS_FreeSlots (&set->elems[i]);
	free (set->elems);
	memset (set, 0, sizeof(*set));
}

/*
==============================================================================

SLOTS

==============================================================================
*/

// whether a slot's text keeps byte c: control bytes are dropped, but not the tab or the newline
static qboolean HS_Kept (byte c)
{
	return (c >= 32 && c != 127) || c == '\t' || c == '\n';
}

static uint32_t HS_KeptLength (const char *text, size_t len)
{
	uint32_t	kept = 0;
	size_t		i;

	for (i = 0; i < len; i++)
	{
		if (HS_Kept ((byte)text[i]))
			kept++;
	}
	return kept;
}

// whether text's kept bytes equal stored; the caller has checked the lengths match
static qboolean HS_SameText (const char *stored, const char *text, size_t len)
{
	size_t	i, j = 0;

	for (i = 0; i < len; i++)
	{
		if (HS_Kept ((byte)text[i]) && stored[j++] != text[i])
			return false;
	}
	return true;
}

static void HS_CopyKept (char *out, const char *text, size_t len)
{
	size_t	i;

	for (i = 0; i < len; i++)
	{
		if (HS_Kept ((byte)text[i]))
			*out++ = text[i];
	}
	*out = 0;
}

// whether the set still fits the room once that slot of el holds a text of kept bytes
static qboolean HS_SlotFits (const hudset_t *set, const hudelem_t *el, int slot, uint32_t kept)
{
	hudcost_t	before = HS_Cost (el), after = before;
	uint32_t	held = 0;

	if (slot < HS_SlotSpan (el))
	{
		held = el->slots[slot].held_len;
		after.text -= HS_Larger (el->slots[slot].len, held);
	}
	after.slots = HS_Larger (before.slots, (uint32_t)slot + 1);
	after.text += HS_Larger (kept, held);
	return HS_Fits (set, &before, &after);
}

// grows el's slot array to count slots, the new ones empty; false when it cannot
static qboolean HS_GrowSlots (hudelem_t *el, int count)
{
	int			span = HS_SlotSpan (el);
	hudslot_t	*slots = realloc (el->slots, (size_t)count * sizeof(*slots));

	if (!slots)
		return false;
	memset (slots + span, 0, (size_t)(count - span) * sizeof(*slots));
	el->slots = slots;
	return true;
}

// refuses a slot, length or text pointer that would read or write out of bounds, and a source the client does not read
static int HS_SlotArguments (const hudset_t *set, int slot, int source, const char *text, size_t len)
{
	if (slot < 0 || slot >= KP_HUD_SLOTS || len > KP_HUD_TEXT_MAX || (len && !text))
		return KP_HUD_BAD_VALUE;
	if (source < KP_HUD_SOURCE_NUMBER || source > KP_HUD_SOURCE_CLOCK || !(set->room.sources & (1u << source)))
		return KP_HUD_NOT_SHOWN;
	return KP_HUD_OK;
}

// whether slot of el already holds want's source and number and text's kept bytes
static qboolean HS_SameSlot (const hudelem_t *el, int slot, const hudslot_t *want, const char *text, size_t len)
{
	const hudslot_t	*s;

	if (slot >= el->numslots)
		return false;
	s = &el->slots[slot];
	return s->source == want->source && s->number == want->number && s->len == want->len
		&& HS_SameText (s->text, text, len);
}

// slot of el, already in its array, becomes want, whose text the set now owns
static void HS_StoreSlot (hudset_t *set, hudelem_t *el, int slot, const hudslot_t *want)
{
	hudcost_t	before = HS_Cost (el);
	hudslot_t	*s = &el->slots[slot];

	if (el->numslots <= slot)
		el->numslots = slot + 1;
	free (s->text);
	s->text = want->text;
	s->len = want->len;
	s->source = want->source;
	s->number = want->number;
	s->changed = set->track;
	HS_Recount (set, &before, el);
}

int HUD_SetSlot (hudset_t *set, int32_t id, int slot, int source, int32_t number, const char *text, size_t len)
{
	hudslot_t	want = { .number = number, .source = source };
	hudelem_t	*el;
	qboolean	found;
	int			index, status = HS_SlotArguments (set, slot, source, text, len);

	if (status != KP_HUD_OK)
		return status;
	index = HS_Index (set, id, &found);
	if (!found || !set->elems[index].e.kind)
		return KP_HUD_NO_ELEMENT;
	el = &set->elems[index];
	want.len = HS_KeptLength (text, len);
	if (HS_SameSlot (el, slot, &want, text, len))
		return KP_HUD_OK;
	if (!HS_SlotFits (set, el, slot, want.len))
		return KP_HUD_NO_ROOM;
	if (want.len)
	{
		want.text = malloc ((size_t)want.len + 1);
		if (!want.text)
			return KP_HUD_NO_ROOM;
	}
	if (slot >= HS_SlotSpan (el) && !HS_GrowSlots (el, slot + 1))
	{
		free (want.text);
		return KP_HUD_NO_ROOM;
	}
	if (want.text)
		HS_CopyKept (want.text, text, len);
	HS_StoreSlot (set, el, slot, &want);
	return KP_HUD_OK;
}

/*
==============================================================================

CHANGES NOT YET SENT (the server's copy)

==============================================================================
*/

static qboolean HS_Change (hudchange_t *c, hudsend_t what, int32_t id, int slot)
{
	c->what = what;
	c->id = id;
	c->slot = slot;
	return true;
}

qboolean HUD_NextChange (const hudset_t *set, hudchange_t *c)
{
	const hudelem_t	*el;
	int				i, s;

	for (i = 0, el = set->elems; i < set->numelems; i++, el++)
	{
		if (el->reset || (!el->e.kind && el->changed))
			return HS_Change (c, HUD_SEND_REMOVE, el->id, 0);
	}
	for (i = 0, el = set->elems; i < set->numelems; i++, el++)
	{
		if (el->e.kind && el->changed)
			return HS_Change (c, HUD_SEND_ELEMENT, el->id, 0);
	}
	for (i = 0, el = set->elems; i < set->numelems; i++, el++)
	{
		for (s = 0; s < el->numslots; s++)
		{
			if (el->slots[s].changed)
				return HS_Change (c, HUD_SEND_SLOT, el->id, s);
		}
	}
	return false;
}

// the removal of element index was sent: a removed element is deleted; one that was set again or given a new kind
// no longer counts what the client held
static void HS_RemovalSent (hudset_t *set, int index)
{
	hudelem_t	*el = &set->elems[index];
	hudcost_t	before;
	int			i, span;

	if (!el->e.kind)
	{
		HS_Delete (set, index);
		return;
	}
	if (!el->reset)
		return;
	before = HS_Cost (el);
	span = HS_SlotSpan (el);
	for (i = 0; i < span; i++)
		el->slots[i].held_len = 0;
	el->held = el->reset = false;
	el->held_slots = 0;
	if (!el->numslots)
		HS_FreeSlots (el);
	HS_Recount (set, &before, el);
}

// slot of el was sent: the client now holds it as it is set
static void HS_SlotSent (hudset_t *set, hudelem_t *el, int slot)
{
	hudcost_t	before;

	if (slot < 0 || slot >= el->numslots || !el->slots[slot].changed)
		return;
	before = HS_Cost (el);
	el->slots[slot].held_len = el->slots[slot].len;
	el->slots[slot].changed = false;
	if (el->held_slots <= slot)
		el->held_slots = slot + 1;
	HS_Recount (set, &before, el);
}

void HUD_ChangeSent (hudset_t *set, const hudchange_t *c)
{
	hudelem_t	*el;
	qboolean	found;
	int			index = HS_Index (set, c->id, &found);

	if (!found)
		return;
	el = &set->elems[index];
	if (c->what == HUD_SEND_REMOVE)
		HS_RemovalSent (set, index);
	else if (c->what == HUD_SEND_ELEMENT && el->e.kind && el->changed && !el->reset)
	{
		el->changed = false;
		el->held = true;
	}
	else if (c->what == HUD_SEND_SLOT)
		HS_SlotSent (set, el, c->slot);
}
