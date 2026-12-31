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
// cl_inv.c -- client inventory screen

#include "client.h"

/*
================
CL_ParseInventory
================
*/
void CL_ParseInventory (void)
{
	int		i;

	for (i=0 ; i<MAX_ITEMS ; i++)
		cl.inventory[i] = MSG_ReadShort (&net_message);
}


#define	INV_LINE_HEIGHT	12			// the community patch's line spacing, 1.5 times the original game's 8
#define	INV_SPREAD_Y	78			// the height, in units from the top, that the patch moves the lines away from
#define	INV_GLYPH_SCALE	0.6f		// draws the font's 22 unit glyph with a capital about 8 units high

static const float	inv_text_bright[3] = { 0.88f, 0.88f, 0.88f };
static const float	inv_text_grey[3] = { 0.59f, 0.59f, 0.59f };

// draws one line of the inventory as the community patch does: in capitals of the hi-res scoreboard font, a character
// every 8 units
static void Inv_DrawString (int x, int y, const char *string, const float *color)
{
	// a capital starts about a unit below the glyph's top
	Con_DrawText (x, y - 1, string, (int)strlen (string), 8, INV_GLYPH_SCALE, color, true, 1.0f);
}

/*
================
CL_DrawInventory
================
*/
#define	DISPLAY_ITEMS	40

void CL_DrawInventory (void)
{
	int		i, j;
	int		num, selected_num, item;
	int		index[MAX_ITEMS];
	char	string[1024];
	int		x, y;
	char	binding[1024];
	char	*bind;
	int		selected;
	int		top, shown;

	selected = cl.frame.playerstate.stats[STAT_SELECTED_ITEM];

	num = 0;
	selected_num = 0;
	for (i=0 ; i<MAX_ITEMS ; i++)
	{
		if (i==selected)
			selected_num = num;
		if (cl.inventory[i])
		{
			index[num] = i;
			num++;
		}
	}

	// the community patch's place: each line is 1.5 times as far from the height INV_SPREAD_Y as in the original game
	x = (viddef.width-256)/2*2;
	y = INV_SPREAD_Y + ((viddef.height-240)/4 - INV_SPREAD_Y) * INV_LINE_HEIGHT / 8;

	// as many items as fit below the two heading lines, at most DISPLAY_ITEMS
	shown = (viddef.height - y) / INV_LINE_HEIGHT - 2;
	if (shown > DISPLAY_ITEMS)
		shown = DISPLAY_ITEMS;

	// determine scroll point
	top = selected_num - shown/2;
	if (num - top < shown)
		top = num - shown;
	if (top < 0)
		top = 0;

	// repaint everything next frame
	SCR_DirtyScreen ();

	re.DrawStretchPic (0, 0, viddef.width, viddef.height, "/pics/backround.tga");
	Inv_DrawString (x, y, "hotkey ### item", inv_text_bright);
	Inv_DrawString (x, y + INV_LINE_HEIGHT, "------ --- ----", inv_text_bright);
	y += 2 * INV_LINE_HEIGHT;
	for (i=top ; i<num && i < top+shown ; i++)
	{
		item = index[i];
		// search for a binding
		Com_sprintf (binding, sizeof(binding), "use %s", cl.configstrings[CS_ITEMS+item]);
		bind = "";
		for (j=0 ; j<256 ; j++)
			if (keybindings[j] && !stricmp (keybindings[j], binding))
			{
				bind = Key_KeynumToString(j);
				break;
			}

		Com_sprintf (string, sizeof(string), "%6s %3i %s", bind, cl.inventory[item],
			cl.configstrings[CS_ITEMS+item] );
		Inv_DrawString (x, y, string, item == selected ? inv_text_bright : inv_text_grey);
		y += INV_LINE_HEIGHT;
	}

	CL_DrawInventoryPlayerModel ();
}


