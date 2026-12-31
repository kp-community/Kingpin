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
// screen.h

#ifndef CLIENT_SCREEN_H
#define CLIENT_SCREEN_H

void	SCR_Init (void);

void	SCR_UpdateScreen (void);
int		SCR_Drawing (void);			// 1 while a frame is being drawn (inside SCR_UpdateScreen)

void	SCR_SizeUp (void);
void	SCR_SizeDown (void);
void	SCR_CenterPrint (char *str);
void	SCR_ClearCenterString (void);

void	SCR_TouchPics (void);

#define	MAX_CROSSHAIRS	30		// the most crosshair pictures (pics/ch1 ...) the crosshair cvar and the options menu use
int		SCR_CrosshairCount (void);	// how many crosshair pictures there are

void SCR_DrawField (int x, int y, int color, int width, int value, int *offsets);	// 6th parameter = x,y offset pairs per digit (NULL = none)
float SCR_CrosshairSize (void);		// crosshairsize (cl_view.c): the crosshair picture's scale
void SCR_DrawCrosshairIn (int x, int y, int width, int height, float scale2d);	// the crosshair picture centred in a rectangle (cl_view.c), with crosshaircolor and crosshairalpha
float SCR_MenuScale (void);			// the menus' 2D scale (menusize)
int SCR_ConAdvance (void);			// the console's character advance in pixels (con_scale)
float SCR_ConScale (void);			// the console's 2D scale (con_scale)
float SCR_Active2DScale (void);		// the 2D scale in effect while the HUD or the panels are drawn (1 at any other time)
qboolean SCR_HudClassic (void);		// hudsize -1: the HUD is laid out as in the original game
#define	HUDSIZE_DEFAULT	5			// hudsize's default, the community patch's
void SCR_DrawCrosshairName (void);	// name of the player under the crosshair, team coloured
// runs one layout program in the current 2D screen, with no gate: the caller decides whether layouts draw
void SCR_RunLayout (char *s, int hud);
// cl_hud.c: the elements of a game's HUD layer (game/kp_hud.h) in a virtual screen of width x height
void SCR_DrawHudLayer (const hudset_t *set, int width, int height);

void	SCR_RunConsole (void);

extern	float		scr_con_current;
extern	float		scr_conlines;		// lines of console to display

extern	int			sb_lines;

extern	cvar_t		*scr_viewsize;
extern	cvar_t		*scr_hud;		// Kingpin: Cvar_Get("scr_hud", "2"), cycled by svc_hud
extern	cvar_t		*crosshair;

extern	vrect_t		scr_vrect;		// position of render window

extern	char		crosshair_pic[MAX_QPATH];
extern	int			crosshair_width, crosshair_height;

void SCR_AddDirtyPoint (int x, int y);
void SCR_DirtyScreen (void);

//
// scr_cin.c
//
extern	int			cin_video_playing;	// SCR_PlayCinematic sets 1 for a .cin video, 0 for a still image
int SCR_DrawCinematicImage (void);	// still image from SCR_PlayCinematic (fade, then the main menu for credits.tga); returns 0 (credits.tga / fade finished: main menu drawn) or 1 (image drawn with fade)
void SCR_PlayCinematic (char *name);
qboolean SCR_DrawCinematic (void);
void SCR_RunCinematic (void);
void SCR_StopCinematic (void);
void SCR_FinishCinematic (void);

#endif // CLIENT_SCREEN_H
