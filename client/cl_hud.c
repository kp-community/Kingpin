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
// cl_hud.c: the layer of elements a game sets on the player's screen (game/kp_hud.h), drawn after the status bar, the
// layout and the inventory, in a virtual screen of its own; each element is placed and drawn as the header's kinds say

#include "client.h"

// the elements drawn this frame, in drawing order; the client's store holds at most HUD_CLIENT_ELEMENTS
static const hudelem_t	*hudl_order[HUD_CLIENT_ELEMENTS];

static char		hudl_text[KP_HUD_TEXT_MAX + 1];		// a slot's text as it is drawn or run

// a line of an element's text: its place, its font and its colour
typedef struct
{
	int		y;
	int		advance;		// one character, in virtual units
	float	scale;			// the scoreboard font's scale
	float	rgb[3], alpha;
} hudline_t;

// whether an element draws this frame, by its flags and the panels STAT_LAYOUTS shows
static qboolean HUDL_Drawn (const kp_hud_element_t *e, int layouts)
{
	if (!e->kind || (e->flags & KP_HUD_FLAG_HIDDEN))
		return false;
	if ((e->flags & KP_HUD_FLAG_HIDE_LAYOUT) && (layouts & 1))
		return false;
	return !((e->flags & KP_HUD_FLAG_HIDE_INVENTORY) && (layouts & 2));
}

// lower depth first; of equal depths, lower id first
static int HUDL_Compare (const void *a, const void *b)
{
	const hudelem_t	*x = *(const hudelem_t * const *)a;
	const hudelem_t	*y = *(const hudelem_t * const *)b;

	if (x->e.depth != y->e.depth)
		return (x->e.depth > y->e.depth) - (x->e.depth < y->e.depth);
	return (x->id > y->id) - (x->id < y->id);
}

// the line slot n of el draws, in a box whose top edge is at top. Its colour is the slot's number when that is not 0,
// else the element's; its opacity is always scaled by the element's alpha.
static void HUDL_Line (hudline_t *l, const hudelem_t *el, int n, int top)
{
	const uint32_t	number = (uint32_t)el->slots[n].number;
	const uint32_t	colour = number ? number : el->e.colour;

	l->y = top + n * (KP_HUD_LINE_HEIGHT * el->e.text_scale / 16);
	l->advance = KP_HUD_CHAR_WIDTH * el->e.text_scale / 16;
	l->scale = el->e.text_scale * (1.0f / 16);
	l->rgb[0] = (float)(colour >> 24 & 255) * (1.0f / 255);
	l->rgb[1] = (float)(colour >> 16 & 255) * (1.0f / 255);
	l->rgb[2] = (float)(colour >> 8 & 255) * (1.0f / 255);
	l->alpha = (float)(el->e.colour & 255) * (1.0f / 255);
	if (number)
		l->alpha *= (float)(number & 255) * (1.0f / 255);
}

// len characters of text on the line, starting at x, centred on it or ending there, as align says
static void HUDL_Draw (const hudline_t *l, int x, int align, const char *text, int len)
{
	const int	width = len * l->advance;

	if (len <= 0)
		return;
	if (align == KP_HUD_ALIGN_CENTRE)
		x -= width / 2;
	else if (align == KP_HUD_ALIGN_RIGHT)
		x -= width;
	Con_DrawText (x, l->y, text, len, l->advance, l->scale, l->rgb, false, l->alpha);
}

// copies a slot's text into hudl_text with each newline as a space, and each tab too unless keep_tabs; returns its
// length
static int HUDL_CopyText (const hudslot_t *s, qboolean keep_tabs)
{
	const int	len = s->len < KP_HUD_TEXT_MAX ? (int)s->len : KP_HUD_TEXT_MAX;
	int			i;

	for (i = 0; i < len; i++)
		hudl_text[i] = (s->text[i] == '\n' || (s->text[i] == '\t' && !keep_tabs)) ? ' ' : s->text[i];
	hudl_text[len] = 0;
	return len;
}

// TEXT: slot n is line n, placed by the element's align within the box's width
static void HUDL_Text (const hudelem_t *el, int left, int top)
{
	const int	x = left + el->e.width * el->e.align / 2;
	hudline_t	line;
	int			n, len;

	for (n = 0; n < el->numslots; n++)
	{
		if (!el->slots[n].len)
			continue;
		len = HUDL_CopyText (&el->slots[n], false);
		HUDL_Line (&line, el, n, top);
		HUDL_Draw (&line, x, el->e.align, hudl_text, len);
	}
}

// TABLE: slot n is row n, its tab-separated cells at the column stops; cells past the last column are not drawn
static void HUDL_Table (const hudelem_t *el, int left, int top)
{
	hudline_t	line;
	int			n, k, len, start, end;

	for (n = 0; n < el->numslots; n++)
	{
		if (!el->slots[n].len)
			continue;
		len = HUDL_CopyText (&el->slots[n], true);
		HUDL_Line (&line, el, n, top);
		for (k = 0, start = 0; k < KP_HUD_COLUMNS && start <= len; k++, start = end + 1)
		{
			end = start;
			while (end < len && hudl_text[end] != '\t')
				end++;
			HUDL_Draw (&line, left + el->e.column_x[k], el->e.column_align[k], hudl_text + start, end - start);
		}
	}
}

// LAYOUT: runs each slot's program from a copy, one at a time in slot order, so a program cannot touch the store or
// carry state into the next
static void HUDL_Layout (const hudelem_t *el)
{
	int		n, len;

	for (n = 0; n < el->numslots; n++)
	{
		len = el->slots[n].len < KP_HUD_TEXT_MAX ? (int)el->slots[n].len : KP_HUD_TEXT_MAX;
		if (!len)
			continue;
		memcpy (hudl_text, el->slots[n].text, (size_t)len);
		hudl_text[len] = 0;
		SCR_RunLayout (hudl_text, (int)scr_hud->value);
	}
}

void SCR_DrawHudLayer (const hudset_t *set, int width, int height)
{
	const int		layouts = cl.frame.playerstate.stats[STAT_LAYOUTS];
	const hudelem_t	*el;
	int				i, count = 0, left, top;

	for (i = 0; i < set->numelems && count < HUD_CLIENT_ELEMENTS; i++)
		if (HUDL_Drawn (&set->elems[i].e, layouts))
			hudl_order[count++] = &set->elems[i];
	// &hudl_order[0], not the bare array, which MSVC wrongly warns about as dropping const
	qsort (&hudl_order[0], (size_t)count, sizeof(hudl_order[0]), HUDL_Compare);

	for (i = 0; i < count; i++)
	{
		el = hudl_order[i];
		HUD_ElementBox (&el->e, width, height, &left, &top);
		switch (el->e.kind)
		{
		case KP_HUD_KIND_TEXT:
			HUDL_Text (el, left, top);
			break;
		case KP_HUD_KIND_TABLE:
			HUDL_Table (el, left, top);
			break;
		case KP_HUD_KIND_LAYOUT:
			HUDL_Layout (el);
			break;
		default:	// a kind this client does not offer, which its store never holds
			break;
		}
	}
}
