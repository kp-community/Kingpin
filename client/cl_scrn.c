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
// cl_scrn.c -- master for refresh, status bar, console, chat, notify, etc

/*

  full screen console
  put up loading plaque
  blanked background with loading plaque
  blanked background with menu
  cinematics
  full screen image for quit and victory

  end of unit intermissions

  */

#define KPLOG_AREA	LA_CLIENT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"
#include "cl_sys.h"
static void SCR_HudBegin (void);
static void SCR_HudEnd (void);

static int	leader_anim_oldframe;		// the old frame
static int	leader_anim_frame;
int	leader_anim_time = 0;		// realtime of the last SCR_DrawClientModel call
int	scr_stoprender = 0;
int	leader_anim_first = 0;		// first frame of the running sequence
cvar_t	*scr_hud;

float		scr_con_current;	// aproaches scr_conlines at scr_conspeed
float		scr_conlines;		// 0.0 to 1.0 lines of console to display

qboolean	scr_initialized;		// ready to draw

int			scr_draw_loading;

vrect_t		scr_vrect;		// position of render window on screen


cvar_t		*scr_viewsize;
cvar_t		*scr_conspeed;
cvar_t		*scr_centertime;
cvar_t		*scr_showturtle;
cvar_t		*scr_showpause;
cvar_t		*scr_printspeed;

cvar_t		*scr_netgraph;
cvar_t		*scr_timegraph;
cvar_t		*scr_debuggraph;
cvar_t		*scr_graphheight;
cvar_t		*scr_graphscale;
cvar_t		*scr_graphshift;
cvar_t		*scr_graphalpha;
cvar_t		*net_noidle;
cvar_t		*scr_drawall;

typedef struct
{
	int		x1, y1, x2, y2;
} dirty_t;

dirty_t		scr_dirty, scr_old_dirty[2];

char		crosshair_pic[MAX_QPATH];
int			crosshair_width, crosshair_height;

void SCR_TimeRefresh_f (void);
void SCR_Loading_f (void);


/*
===============================================================================

BAR GRAPHS

===============================================================================
*/

#define	GRAPH_SAMPLES	4096		// a power of 2: the index wraps with a mask

/*
==============
CL_AddNetgraph

A new packet was just parsed.  The ping is plotted in 15 ms steps.  While a demo plays nothing is timed, so it plots zero;
when the packet acknowledged a command with no movement (an idle command, as cl_async sends) it plots zero too, unless
net_noidle is set or this machine runs the server, so an idle client does not look laggy.
==============
*/
void CL_AddNetgraph (void)
{
	int		i;
	int		in;
	int		dropped;
	float	ping;

	// if using the debuggraph for something else, don't
	// add the net lines
	if (scr_debuggraph->value || scr_timegraph->value)
		return;

	// the graph keeps GRAPH_SAMPLES values: more marks than that are never seen, and the gap can be up to 2^31
	dropped = cls.netchan.dropped;
	if (dropped > GRAPH_SAMPLES)
		dropped = GRAPH_SAMPLES;
	for (i=0 ; i<dropped ; i++)
		SCR_DebugGraph (30, 0x40);

	for (i=0 ; i<cl.surpressCount ; i++)
		SCR_DebugGraph (30, 0xdf);

	// see what the latency was on this packet
	in = cls.netchan.incoming_acknowledged & (CMD_BACKUP-1);
	ping = (cls.realtime - cl.cmd_time[in]) * (1.0f/15);
	if (CL_DemoPlaying ())
		ping = 0;
	else if (!Com_ServerState () && !net_noidle->value
		&& !cl.cmds[in].forwardmove && !cl.cmds[in].sidemove && !cl.cmds[in].upmove)
		ping = 0;
	SCR_DebugGraph (ping, 0xd0);
}


typedef struct
{
	float	value;
	int		color;
} graphsamp_t;


static	int			current;
static	graphsamp_t	values[GRAPH_SAMPLES];

/*
==============
SCR_DebugGraph
==============
*/
void SCR_DebugGraph (float value, int color)
{
	values[current&(GRAPH_SAMPLES-1)].value = value;
	values[current&(GRAPH_SAMPLES-1)].color = color;
	current++;
}

/*
==============
SCR_DrawDebugGraph
==============
*/
void SCR_DrawDebugGraph (void)
{
	int		a, x, y, w, i, h, height;
	float	v;
	int		color;

	//
	// draw the graph, as wide as the screen, from its bottom edge
	//
	w = viddef.width;
	if (w > GRAPH_SAMPLES)
		w = GRAPH_SAMPLES;
	x = viddef.width - w;
	y = viddef.height;
	height = (int)scr_graphheight->value;
	if (scr_graphalpha->value > 0)
		re.DrawFillRGBAlpha (0, y-height, viddef.width, height, 0, 0, 0, scr_graphalpha->value);

	for (a=0 ; a<w ; a++)
	{
		i = (current-1-a) & (GRAPH_SAMPLES-1);
		v = values[i].value;
		color = values[i].color;
		h = (int)(v*scr_graphscale->value + scr_graphshift->value);
		if (h < 0)
			h = 0;
		else if (h > height)
			h = height;
		if (h)
			re.DrawFill (x+w-1-a, y - h, 1,	h, color);
	}
}

/*
===============================================================================

CENTER PRINTING

===============================================================================
*/

char		scr_centerstring[1024];
float		scr_centertime_start;	// for slow victory printing
float		scr_centertime_off;
int			scr_center_lines;
int			scr_erase_center;

/*
==============
SCR_CenterPrint

Called for important messages that should stay in the center of the screen
for a few moments
==============
*/
void SCR_CenterPrint (char *str)
{
	char	*s;

	strncpy (scr_centerstring, str, sizeof(scr_centerstring)-1);
	scr_centertime_off = scr_centertime->value;
	scr_centertime_start = cl.time;

	// count the number of lines for centering
	scr_center_lines = 1;
	s = str;
	while (*s)
	{
		if (*s == '\n')
			scr_center_lines++;
		s++;
	}

	// the centre print replaces the notify lines but not the chat
	Con_ClearNotifyKeepChat ();
}

void SCR_ClearCenterString (void)
{
	scr_centertime_off = 0;
}


// as the community patch: the scoreboard font in grey, 10 pixels a character on lines of 18, ending a third of the way down
void SCR_DrawCenterString (void)
{
	char	*start;
	int		l;
	int		x, y;

	scr_erase_center = 0;
	start = scr_centerstring;

	y = viddef.height/3 - scr_center_lines*18;
	if (y < 0)
		y = 0;

	do	
	{
	// scan the width of the line
		for (l=0 ; l<40 ; l++)
			if (start[l] == '\n' || !start[l])
				break;
		x = (viddef.width - l*10)/2;
		SCR_AddDirtyPoint (x, y);
		Con_DrawText (x, y, start, l, 10, 1.0f, CON_COLOR_ALT, false, 1.0f);
		SCR_AddDirtyPoint (x + l*10, y+18);
			
		y += 18;

		while (*start && *start != '\n')
			start++;

		if (!*start)
			break;
		start++;		// skip the \n
	} while (1);
}

void SCR_CheckDrawCenterString (void)
{
	scr_centertime_off -= cls.frametime;
	
	if (scr_centertime_off <= 0)
		return;

	SCR_HudBegin ();
	SCR_DrawCenterString ();
	SCR_HudEnd ();
}

//=============================================================================

/*
=================
SCR_CalcVrect

Sets scr_vrect, the coordinates of the rendered window
=================
*/
static void SCR_CalcVrect (void)
{
	int		size;

	// bound viewsize
	if (scr_viewsize->value < 40)
		Cvar_Set ("viewsize","40");
	if (scr_viewsize->value > 100)
		Cvar_Set ("viewsize","100");

	size = scr_viewsize->value;

	scr_vrect.width = viddef.width*size/100;
	scr_vrect.height = viddef.height*size/100;

	scr_vrect.x = (viddef.width - scr_vrect.width)/2;
	scr_vrect.y = (viddef.height - scr_vrect.height)/2;
}


/*
=================
SCR_SizeUp_f

Keybinding command
=================
*/
void SCR_SizeUp_f (void)
{
	Cvar_SetValue ("viewsize",scr_viewsize->value+10);
}


/*
=================
SCR_SizeDown_f

Keybinding command
=================
*/
void SCR_SizeDown_f (void)
{
	Cvar_SetValue ("viewsize",scr_viewsize->value-10);
}

/*
=================
SCR_Sky_f

Set a specific sky and rotation speed
=================
*/
void SCR_Sky_f (void)
{
	if (Cmd_Argc() < 2)
	{
		Com_Printf ("Usage: sky <basename>\n");
		return;
	}

	re.SetSky (Cmd_Argv(1));
}

//============================================================================

/*
==================
SCR_Init
==================
*/
void SCR_Init (void)
{
	scr_viewsize = Cvar_Get ("viewsize", "100", CVAR_ARCHIVE);
	scr_conspeed = Cvar_Get ("scr_conspeed", "3", 0);
	scr_showturtle = Cvar_Get ("scr_showturtle", "0", 0);
	scr_showpause = Cvar_Get ("scr_showpause", "1", 0);
	scr_centertime = Cvar_Get ("scr_centertime", "2.5", 0);
	scr_printspeed = Cvar_Get ("scr_printspeed", "8", 0);
	scr_netgraph = Cvar_Get ("netgraph", "0", 0);
	scr_timegraph = Cvar_Get ("timegraph", "0", 0);
	scr_debuggraph = Cvar_Get ("debuggraph", "0", 0);
	scr_graphheight = Cvar_Get ("graphheight", "32", 0);
	scr_graphscale = Cvar_Get ("graphscale", "1", 0);
	scr_graphshift = Cvar_Get ("graphshift", "0", 0);
	scr_graphalpha = Cvar_Get ("graphalpha", "0.5", 0);
	net_noidle = Cvar_Get ("net_noidle", "0", 0);
	scr_drawall = Cvar_Get ("scr_drawall", "0", 0);
	scr_hud = Cvar_Get ("scr_hud", "2", 0);

//
// register our commands
//
	Cmd_AddCommand ("timerefresh",SCR_TimeRefresh_f);
	Cmd_AddCommand ("loading",SCR_Loading_f);
	Cmd_AddCommand ("sizeup",SCR_SizeUp_f);
	Cmd_AddCommand ("sizedown",SCR_SizeDown_f);
	Cmd_AddCommand ("sky",SCR_Sky_f);

	scr_initialized = true;
}


/*
==============
SCR_DrawNet
==============
*/
void SCR_DrawNet (void)
{
	if (cls.netchan.outgoing_sequence - cls.netchan.incoming_acknowledged 
		< CMD_BACKUP-1)
		return;

	SCR_HudBegin ();
	re.DrawPic ((int)(scr_vrect.x / SCR_Active2DScale ())+64, (int)(scr_vrect.y / SCR_Active2DScale ()), "/pics/net.tga");
	SCR_HudEnd ();
}

/*
==============
SCR_DrawPause
==============
*/
void SCR_DrawPause (void)
{
	int		w, h;

	if (!scr_showpause->value)		// turn off for screenshots
		return;

	if (!cl_paused->value)
		return;

	SCR_HudBegin ();
	re.DrawGetPicSize (&w, &h, "/pics/pause.tga");
	re.DrawPic ((viddef.width-w)/2, viddef.height/2 + 8, "/pics/pause.tga");
	SCR_HudEnd ();
}

/*
==============
SCR_DrawLoading
==============
*/
void SCR_DrawLoading (void)
{
	int		w, h;
		
	if (!scr_draw_loading)
		return;

	scr_draw_loading = false;
	re.DrawStretchPic (0, 0, viddef.width, viddef.height, "/pics/conback.tga");
	SCR_HudBegin ();	// the plaque is drawn at the HUD scale, the background fills the real screen
	re.DrawGetPicSize (&w, &h, "/pics/processing.tga");
	re.DrawPic ((viddef.width-w)/2, (viddef.height-h)/2, "/pics/processing.tga");
	SCR_HudEnd ();
}

//=============================================================================

/*
==================
SCR_RunConsole

Scroll it up or down
==================
*/
void SCR_RunConsole (void)
{
// decide on the height of the console
	if (cls.key_dest == key_console)
		scr_conlines = 0.5;		// half screen
	else
		scr_conlines = 0;				// none visible
	
	if (scr_conlines < scr_con_current)
	{
		scr_con_current -= scr_conspeed->value*cls.frametime;
		if (scr_conlines > scr_con_current)
			scr_con_current = scr_conlines;

	}
	else if (scr_conlines > scr_con_current)
	{
		scr_con_current += scr_conspeed->value*cls.frametime;
		if (scr_conlines < scr_con_current)
			scr_con_current = scr_conlines;
	}

}

/*
==================
SCR_DrawConsole
==================
*/
void SCR_DrawConsole (void)
{
	Con_CheckResize ();
	
	if (cls.state == ca_disconnected || cls.state == ca_connecting)
	{	// forced full screen console
		Con_DrawConsole (1.0);
		return;
	}

	if (cls.state != ca_active || !cl.refresh_prepped)
	{	// connected, but can't render
		Con_DrawConsole (0.5);
		re.DrawFill (0, viddef.height/2, viddef.width, viddef.height/2, 0);
		return;
	}

	Con_DrawNotify ();		// the notify and chat lines show under a partly open console too

	if (scr_con_current)
		Con_DrawConsole (scr_con_current);
}

//=============================================================================

/*
================
SCR_BeginLoadingPlaque
================
*/
void SCR_BeginLoadingPlaque (void)
{
	int		was_cin = cl.cinematictime > 0;

	S_StopAllSounds ();
	cl.sound_prepped = false;		// don't play ambients
	CDAudio_Stop ();
	SCR_StopCinematic ();
	if (cls.disable_screen)
		return;
	if (developer->value)
		return;
	if (cls.state == ca_disconnected)
		return;	// if at console, don't bring up the plaque
	if (cls.key_dest == key_console)
		return;
	if (was_cin)
		scr_draw_loading = 2;	// clear to balack first
	else
		scr_draw_loading = 1;
	SCR_UpdateScreen ();
	cls.disable_screen = Sys_Milliseconds ();
	cls.disable_servercount = cl.servercount;
}

/*
================
SCR_EndLoadingPlaque
================
*/
void SCR_EndLoadingPlaque (void)
{
	cls.disable_screen = 0;
	scr_stoprender = 0;
	Con_ClearNotifyKeepChat ();
}

/*
================
SCR_Loading_f
================
*/
void SCR_Loading_f (void)
{
	SCR_BeginLoadingPlaque ();
}

/*
================
SCR_TimeRefresh_f
================
*/
int entitycmpfnc( const entity_t *a, const entity_t *b )
{
	ptrdiff_t	d;

	/*
	** all other models are sorted by model then skin
	*/
	if ( a->model == b->model )
		d = ( char * ) a->skin - ( char * ) b->skin;
	else
		d = ( char * ) a->model - ( char * ) b->model;
	return d < 0 ? -1 : d > 0;
}

void SCR_TimeRefresh_f (void)
{
	int		i;
	int		start, stop;
	float	time;

	if ( cls.state != ca_active )
		return;

	start = Sys_Milliseconds ();

	if (Cmd_Argc() == 2)
	{	// run without page flipping
		re.BeginFrame( 0 );
		for (i=0 ; i<128 ; i++)
		{
			cl.refdef.viewangles[1] = i/128.0*360.0;
			re.RenderFrame (&cl.refdef);
		}
		re.EndFrame();
	}
	else
	{
		for (i=0 ; i<128 ; i++)
		{
			cl.refdef.viewangles[1] = i/128.0*360.0;

			re.BeginFrame( 0 );
			re.RenderFrame (&cl.refdef);
			re.EndFrame();
		}
	}

	stop = Sys_Milliseconds ();
	time = (stop-start)/1000.0;
	Com_Printf ("%f seconds (%f fps)\n", time, 128/time);
}

/*
=================
SCR_AddDirtyPoint
=================
*/
void SCR_AddDirtyPoint (int x, int y)
{
	if (x < scr_dirty.x1)
		scr_dirty.x1 = x;
	if (x > scr_dirty.x2)
		scr_dirty.x2 = x;
	if (y < scr_dirty.y1)
		scr_dirty.y1 = y;
	if (y > scr_dirty.y2)
		scr_dirty.y2 = y;
}

void SCR_DirtyScreen (void)
{
	SCR_AddDirtyPoint (0, 0);
	SCR_AddDirtyPoint (viddef.width-1, viddef.height-1);
}

/*
==============
SCR_TileClear

Clear any parts of the tiled background that were drawn on last frame
==============
*/
void SCR_TileClear (void)
{
	int		i;
	int		top, bottom, left, right;
	dirty_t	clear;

	if (scr_drawall->value)
		SCR_DirtyScreen ();	// for power vr or broken page flippers...

	if (scr_con_current == 1.0)
		return;		// full screen console
	if (scr_viewsize->value == 100)
		return;		// full screen rendering
	if (cl.cinematictime > 0)
		return;		// full screen cinematic

	// erase rect will be the union of the past three frames
	// so tripple buffering works properly
	clear = scr_dirty;
	for (i=0 ; i<2 ; i++)
	{
		if (scr_old_dirty[i].x1 < clear.x1)
			clear.x1 = scr_old_dirty[i].x1;
		if (scr_old_dirty[i].x2 > clear.x2)
			clear.x2 = scr_old_dirty[i].x2;
		if (scr_old_dirty[i].y1 < clear.y1)
			clear.y1 = scr_old_dirty[i].y1;
		if (scr_old_dirty[i].y2 > clear.y2)
			clear.y2 = scr_old_dirty[i].y2;
	}

	scr_old_dirty[1] = scr_old_dirty[0];
	scr_old_dirty[0] = scr_dirty;

	scr_dirty.x1 = 9999;
	scr_dirty.x2 = -9999;
	scr_dirty.y1 = 9999;
	scr_dirty.y2 = -9999;

	// don't bother with anything convered by the console)
	top = scr_con_current*viddef.height;
	if (top >= clear.y1)
		clear.y1 = top;

	if (clear.y2 <= clear.y1)
		return;		// nothing disturbed

	top = scr_vrect.y;
	bottom = top + scr_vrect.height-1;
	left = scr_vrect.x;
	right = left + scr_vrect.width-1;

	if (clear.y1 < top)
	{	// clear above view screen
		i = clear.y2 < top-1 ? clear.y2 : top-1;
		re.DrawTileClear (clear.x1 , clear.y1,
			clear.x2 - clear.x1 + 1, i - clear.y1+1, "/pics/backtile.tga");
		clear.y1 = top;
	}
	if (clear.y2 > bottom)
	{	// clear below view screen
		i = clear.y1 > bottom+1 ? clear.y1 : bottom+1;
		re.DrawTileClear (clear.x1, i,
			clear.x2-clear.x1+1, clear.y2-i+1, "/pics/backtile.tga");
		clear.y2 = bottom;
	}
	if (clear.x1 < left)
	{	// clear left of view screen
		i = clear.x2 < left-1 ? clear.x2 : left-1;
		re.DrawTileClear (clear.x1, clear.y1,
			i-clear.x1+1, clear.y2 - clear.y1 + 1, "/pics/backtile.tga");
		clear.x1 = left;
	}
	if (clear.x2 > right)
	{	// clear left of view screen
		i = clear.x1 > right+1 ? clear.x1 : right+1;
		re.DrawTileClear (i, clear.y1,
			clear.x2-i+1, clear.y2 - clear.y1 + 1, "/pics/backtile.tga");
		clear.x2 = right;
	}

}


//===============================================================


#define STAT_MINUS		10	// num frame for '-' stats digit
/* Five rows, the last one all NULL; the row stride (11 pointers) is what the code reads. */
char		*sb_nums[5][11] = 
{
	{"/pics/hud_0.tga", "/pics/hud_1.tga", "/pics/hud_2.tga", "/pics/hud_3.tga", "/pics/hud_4.tga", "/pics/hud_5.tga", "/pics/hud_6.tga", "/pics/hud_7.tga", "/pics/hud_8.tga", "/pics/hud_9.tga", "/pics/hud_-.tga"},
	{"/pics/ghud_0.tga", "/pics/ghud_1.tga", "/pics/ghud_2.tga", "/pics/ghud_3.tga", "/pics/ghud_4.tga", "/pics/ghud_5.tga", "/pics/ghud_6.tga", "/pics/ghud_7.tga", "/pics/ghud_8.tga", "/pics/ghud_9.tga", "/pics/ghud_-.tga"},
	{"/pics/rhud_0.tga", "/pics/rhud_1.tga", "/pics/rhud_2.tga", "/pics/rhud_3.tga", "/pics/rhud_4.tga", "/pics/rhud_5.tga", "/pics/rhud_6.tga", "/pics/rhud_7.tga", "/pics/rhud_8.tga", "/pics/rhud_9.tga", "/pics/rhud_-.tga"},
	{"/pics/rrhud_0.tga", "/pics/rrhud_1.tga", "/pics/rrhud_2.tga", "/pics/rrhud_3.tga", "/pics/rrhud_4.tga", "/pics/rrhud_5.tga", "/pics/rrhud_6.tga", "/pics/rrhud_7.tga", "/pics/rrhud_8.tga", "/pics/rrhud_9.tga", "/pics/rrhud_-.tga"}
};
int		leader_anim_last = 31;		// last frame of the running sequence
int		leader_anim_seqs[8] = {0, 31, 37, 46, 47, 62, 63, 77};	// the sequences as {first, last} frames: the idle one, then three others

#define	ICON_WIDTH	24
#define	ICON_HEIGHT	24
#define	CHAR_WIDTH	16
#define	ICON_SPACE	8


void DrawHUDString (char *string, int x, int y, int centerwidth, int xor)
{
	int		margin;
	char	line[1024];
	int		width;
	int		i;

	margin = x;

	while (*string)
	{
		// scan out one line of text from the string
		width = 0;
		while (*string && *string != '\n')
			line[width++] = *string++;
		line[width] = 0;

		if (centerwidth)
			x = margin + (centerwidth - width*8)/2;
		else
			x = margin;
		for (i=0 ; i<width ; i++)
		{
			re.DrawChar (x, y, line[i]^xor);
			x += 8;
		}
		if (*string)
		{
			string++;	// skip the \n
			x = margin;
			y += 8;
		}
	}
}


/* draws a multi-line string, optionally centred in width, each character xor-ed with color (called by SCR_RunLayout) */
void SCR_DrawStringLines (char *s, int x, int y, int width, int color)
{
	int		margin;
	int		n, i;
	char	line[1024];

	margin = x;
	while (*s)
	{
		n = 0;
		while (*s && *s != '\n')
			line[n++] = *s++;
		line[n] = 0;
		if (width)
			x = margin + (width - n*8) / 2;
		else
			x = margin;
		for (i=0 ; i<n ; i++)
		{
			re.DrawCharNote (x, y, line[i] ^ color);
			x += 8;
		}
		if (*s)
		{
			s++;
			y += 12;
		}
	}
}


/*
==============
SCR_DrawFieldAlpha

SCR_DrawField with the digits drawn at the given alpha
==============
*/
static void SCR_DrawFieldAlpha (int x, int y, int color, int width, int value, int *offsets, float alpha)
{
	char	num[16], *ptr;
	int		i;
	int		l;
	int		frame;

	if (width < 1)
		return;

	// draw number string
	if (width > 5)
		width = 5;

	if (offsets)
	{
		SCR_AddDirtyPoint (x-10, y-10);
		SCR_AddDirtyPoint (x+width*CHAR_WIDTH+12, y+33);
	}
	else
	{
		SCR_AddDirtyPoint (x, y);
		SCR_AddDirtyPoint (x+width*CHAR_WIDTH+2, y+23);
	}

	Com_sprintf (num, sizeof(num), "%i", value);
	l = strlen(num);
	if (l > width)
		l = width;
	x += 2 + CHAR_WIDTH*(width - l);

	ptr = num;
	i = 0;
	while (*ptr && l)
	{
		if (*ptr == '-')
			frame = STAT_MINUS;
		else
			frame = *ptr -'0';

		// per-digit offsets come in x,y pairs
		if (offsets)
			re.DrawPicAlpha (x+offsets[i*2],offsets[i*2+1]+y,sb_nums[color][frame],alpha);
		else
			re.DrawPicAlpha (x,y,sb_nums[color][frame],alpha);
		x += CHAR_WIDTH;
		ptr++;
		l--;
		i++;
	}
}

void SCR_DrawField (int x, int y, int color, int width, int value, int *offsets)
{
	SCR_DrawFieldAlpha (x, y, color, width, value, offsets, 0.75f);
}

/* SCR_DrawFieldScaled -- SCR_DrawField with a float scale and DrawStretchPicAlpha */
void SCR_DrawFieldScaled (int x, int y, int color, int width, int value, float scale)
{
	char	num[16], *ptr;
	int		l;
	int		frame;
	int		w, h;

	if (width < 1)
		return;

	if (width > 5)
		width = 5;

	Com_sprintf (num, sizeof(num), "%i", value);
	l = strlen(num);
	if (l > width)
		l = width;
	x += (int)((2 + 16*(width - l)) * scale);

	ptr = num;
	while (*ptr && l)
	{
		if (*ptr == '-')
			frame = STAT_MINUS;
		else
			frame = *ptr -'0';

		re.DrawGetPicSize (&w, &h, sb_nums[color][frame]);
		re.DrawStretchPicAlpha (x, y, (int)(w*scale), (int)(h*scale), sb_nums[color][frame], 0.75);
		x += (int)(scale*16);
		ptr++;
		l--;
	}
}


/*
===============
SCR_CrosshairPicName

The crosshair picture: pics/ch<n>.pcx, or pics/ch<n>.tga with a Targa file
===============
*/
static void SCR_CrosshairPicName (char *name, int size, int n, qboolean tga)
{
	Com_sprintf (name, size, "/pics/ch%i.%s", n, tga ? "tga" : "pcx");
}

/*
===============
SCR_CrosshairCount

How many crosshairs there are (as in MonkeyHarris's community patch): the pictures pics/ch1, ch2, ... (.pcx or .tga),
counted up to the first one missing, at most MAX_CROSSHAIRS. The crosshair cvar picks one of them (0 = none).
===============
*/
int SCR_CrosshairCount (void)
{
	char	name[MAX_QPATH];
	int		n;

	for (n = 0 ; n < MAX_CROSSHAIRS ; n++)
	{
		SCR_CrosshairPicName (name, sizeof(name), n + 1, false);
		if (FS_LoadFile (name + 1, NULL) <= 0)
		{
			SCR_CrosshairPicName (name, sizeof(name), n + 1, true);
			if (FS_LoadFile (name + 1, NULL) <= 0)
				break;
		}
	}
	return n;
}

/*
===============
SCR_TouchPics

Allows rendering code to cache all needed sbar graphics
===============
*/
void SCR_TouchPics (void)
{
	int		i, j;

	for (i=0 ; i<2 ; i++)
		for (j=0 ; j<11 ; j++)
			re.RegisterPic (sb_nums[i][j]);

	if (crosshair->value)
	{
		// the .pcx picture, else the .tga one; the crosshair is off when there is neither
		SCR_CrosshairPicName (crosshair_pic, sizeof(crosshair_pic), (int)crosshair->value, false);
		re.DrawGetPicSize (&crosshair_width, &crosshair_height, crosshair_pic);
		if (crosshair_width <= 0)
		{
			SCR_CrosshairPicName (crosshair_pic, sizeof(crosshair_pic), (int)crosshair->value, true);
			re.DrawGetPicSize (&crosshair_width, &crosshair_height, crosshair_pic);
			if (crosshair_width <= 0)
				crosshair_pic[0] = 0;
		}
	}
}

/* local declaration: SCR_DrawClientModel (below) draws the model of a client, sized to the screen;
   called by the "leader" layout command with (0, 0, clientinfo) */
void SCR_DrawClientModel (int x, int y, clientinfo_t *ci);

/* one of the three armor bars of "hnum": a base overlay (0x400 flag = heavy, else light), then a colour by amount
   (blinks when low); returns the amount with the heavy flag removed */
static inline int SCR_DrawArmorBar (int x, int y, int value, char *lt, char *hv, char *green, char *yellow, char *red, char *red2, float flagalpha)
{
	if (value > 0x400)
	{
		re.DrawPicAlpha (x, y, hv, flagalpha);
		value -= 0x400;
	}
	else if (value)
		re.DrawPicAlpha (x, y, lt, flagalpha);
	if (value >= 0x4b)
		re.DrawPicAlpha (x, y, green, 1.0f);
	else if (value >= 0x32)
		re.DrawPicAlpha (x, y, yellow, 1.0f);
	else if (value >= 0x19)
		re.DrawPicAlpha (x, y, red, 1.0f);
	else if (value)
	{
		if ((cl.time / 0xff) & 1)
			re.DrawPicAlpha (x, y, red2, 1.0f);
		else
			re.DrawPicAlpha (x, y, red, 1.0f);
	}
	return value;
}


#define	STAT_LAYOUTS		13

//=======================================================

/* renders a model into a rectangle given in HUD pixels: RenderFrame takes real pixels, and leaves the 2D scale at 1 */
static void SCR_RenderHudModel (refdef_t *refdef)
{
	float	s = SCR_Active2DScale ();

	refdef->x = (int)(refdef->x * s);
	refdef->y = (int)(refdef->y * s);
	refdef->width = (int)(refdef->width * s);
	refdef->height = (int)(refdef->height * s);
	re.RenderFrame (refdef);
	if (s > 1.0f)
		re.Set2DScale (s);
}

/* draws a rotating model, half translucent (solid in the classic HUD), into a rectangle (layout "model"-style element, called by SCR_RunLayout) */
void SCR_DrawLayoutModel (int x, int y, struct model_s *model, int width, int height)
{
	refdef_t	refdef;
	entity_t	ent;
	vec3_t		forward;

	memset (&refdef, 0, sizeof(refdef));
	refdef.x = x;
	refdef.y = y;
	refdef.width = width;
	refdef.height = height;
	refdef.fov_x = 40;
	refdef.fov_y = CalcFov (refdef.fov_x, (float)width, (float)height);

	memset (&ent, 0, sizeof(ent));
	refdef.time = cls.realtime*0.001;
	AngleVectors (cl.viewangles, forward, NULL, NULL);

	ent.model = model;
	ent.flags = RF_DIMLIGHT | RF_DEPTHHACK;
	ent.origin[0] = 61;
	ent.origin[1] = 10;
	ent.origin[2] = 5;
	ent.oldorigin[0] = 61;
	ent.oldorigin[1] = 10;
	ent.oldorigin[2] = 5;
	ent.renderfx2 |= RF2_PASSLIGHT | RF2_NOSHADOW | RF2_DIR_LIGHTS | RF2_FLAMESHOOTER | RF2_FLAMESHOOTER_MOD | RF2_MODULUS_FRAME | RF2_8 | RF2_16;
	if (!SCR_HudClassic ())
	{
		ent.flags |= RF_TRANSLUCENT;
		ent.alpha = 0.5f;
		ent.renderfx2 &= ~RF2_DIR_LIGHTS;
	}
	ent.angles[1] = (cls.realtime*0.001) * 22.5;
	ent.model_lighting.num_dir_lights = 2;
	ent.model_lighting.light_colors[0][0] = 1;
	ent.model_lighting.light_colors[0][1] = 1;
	ent.model_lighting.light_colors[0][2] = 1;
	ent.model_lighting.light_orgs[0][0] = 100;
	ent.model_lighting.light_orgs[0][1] = 100;
	ent.model_lighting.light_orgs[0][2] = 0;
	ent.model_lighting.light_intensities[0] = 512;
	ent.model_lighting.light_colors[1][0] = 0.2f;
	ent.model_lighting.light_colors[1][1] = 0.2f;
	ent.model_lighting.light_colors[1][2] = 0.2f;
	ent.model_lighting.light_orgs[1][0] = 0;
	ent.model_lighting.light_orgs[1][1] = 0;
	ent.model_lighting.light_orgs[1][2] = 0;
	ent.model_lighting.light_intensities[1] = 1024;

	refdef.areabits = 0;
	refdef.num_entities = 1;
	refdef.entities = &ent;
	refdef.lightstyles = 0;
	refdef.rdflags = RDF_NOWORLDMODELALPHA;
	SCR_RenderHudModel (&refdef);
}

/*
==================
SCR_DrawClientModel

Kingpin addition: draws the model of a clientinfo (all its MDX parts plus the first
weapon model) rotated into a rectangle, with a small idle animation sequencer (a 100 ms frame clock that now and then
switches to one of three alternative sequences).  Called by the "leader" layout command.
==================
*/
void SCR_DrawClientModel (int x, int y, clientinfo_t *ci)
{
	refdef_t	refdef;
	entity_t	ents[9];
	vec3_t		forward;
	float		backlerp;
	int			i, n;
	int pt0;
	int			idx;

	memset (&refdef, 0, sizeof(refdef));
	refdef.x = x;
	refdef.y = y;
	refdef.fov_x = 40;
	if (SCR_HudClassic ())
	{
		refdef.width = (viddef.width * 2) / 3;
		refdef.fov_y = CalcFov (refdef.fov_x, (float)refdef.width, (float)viddef.height);
		refdef.height = viddef.height + 4;
	}
	else
	{
		refdef.width = (int)(viddef.width * 0.5f + 40 + viddef.height * 0.16f);
		refdef.fov_y = 45;
		refdef.height = viddef.height;
	}
	n = 0;
	refdef.time = cls.realtime*0.001;

	memset (ents, 0, sizeof(ents));
	if (leader_anim_time == 0)
	{
		leader_anim_frame = leader_anim_first + 1;
		leader_anim_oldframe = leader_anim_first;
	}
	else if (cls.realtime / 200 != leader_anim_time / 200)
	{
		leader_anim_oldframe = leader_anim_frame;
		leader_anim_frame++;
		if (leader_anim_frame > leader_anim_last)
		{
			if (leader_anim_first == 0 && 20 > Q_rand() % 100)
			{
				idx = Q_rand() % 3;
				pt0 = 1 + idx;
				leader_anim_first = leader_anim_seqs[(pt0) * 2];
				leader_anim_last = leader_anim_seqs[(pt0) * 2 + 1];
			}
			else
			{
				leader_anim_first = leader_anim_seqs[0];
				leader_anim_last = leader_anim_seqs[1];
			}
			leader_anim_frame = leader_anim_first;
		}
	}
	leader_anim_time = cls.realtime;

	backlerp = 1.0 - (cls.realtime * 0.005 - (float)(cls.realtime / 200));
	AngleVectors (cl.viewangles, forward, NULL, NULL);

	for (i=0 ; i<MAX_MODEL_PARTS ; i++)	// the original game indexes model/skin by n, not i: same parts only while the filled parts are contiguous from 0
	{
		if (ci->model[i]) {
			ents[n].model = ci->model[n];
			ents[n].skinnum = 0;
			ents[n].skin = ci->skin[n];
			ents[n].flags = RF_DIMLIGHT | RF_DEPTHHACK;
			ents[n].origin[0] = 61;
			ents[n].origin[1] = 10;
			ents[n].origin[2] = -26;
			VectorCopy (ents[n].origin, ents[n].oldorigin);
			ents[n].frame = 32;
			ents[n].oldframe = 0;
			ents[n].backlerp = 0;
			ents[n].angles[1] = 200;
			ents[n].renderfx2 |= RF2_NOSHADOW | RF2_DIR_LIGHTS;
			ents[n].origin[0] = 120;
			ents[n].origin[1] = 8;
			ents[n].origin[2] = -10;
			VectorCopy (ents[n].origin, ents[n].oldorigin);
			ents[n].frame = leader_anim_frame;
			ents[n].oldframe = leader_anim_oldframe;
			ents[n].backlerp = backlerp;
			n++;
		}
	}

	/* the weapon */
	ents[n].model = ci->weaponmodel[0];
	ents[n].skinnum = 0;
	ents[n].flags = RF_DIMLIGHT | RF_DEPTHHACK;
	ents[n].origin[0] = 61;
	ents[n].origin[1] = 10;
	ents[n].origin[2] = -26;
	VectorCopy (ents[n].origin, ents[n].oldorigin);
	ents[n].frame = 32;
	ents[n].oldframe = 0;
	ents[n].backlerp = 0;
	ents[n].angles[1] = 200;
	ents[n].renderfx2 |= RF2_NOSHADOW | RF2_DIR_LIGHTS;
	ents[n].origin[0] = 120;
	ents[n].origin[1] = 8;
	ents[n].origin[2] = -10;
	VectorCopy (ents[n].origin, ents[n].oldorigin);
	ents[n].frame = leader_anim_frame;
	ents[n].oldframe = leader_anim_oldframe;
	ents[n].backlerp = backlerp;
	n++;

	for (i=0 ; i<n ; i++) {
		ents[i].renderfx2 |= RF2_DIR_LIGHTS;
		ents[i].model_lighting.num_dir_lights = 2;
		ents[i].model_lighting.light_colors[0][0] = 1;
		ents[i].model_lighting.light_colors[0][1] = 1;
		ents[i].model_lighting.light_colors[0][2] = 1;
		VectorScale (forward, 128, ents[i].model_lighting.light_orgs[0]);
		ents[i].model_lighting.light_intensities[0] = 384;
		ents[i].model_lighting.light_colors[1][0] = 0.15f;
		ents[i].model_lighting.light_colors[1][1] = 0.15f;
		ents[i].model_lighting.light_colors[1][2] = 0.15f;
		ents[i].model_lighting.light_orgs[1][0] = 0;
		ents[i].model_lighting.light_orgs[1][1] = 0;
		ents[i].model_lighting.light_orgs[1][2] = 0;
		ents[i].model_lighting.light_intensities[1] = 1024;
	}

	refdef.areabits = 0;
	refdef.num_entities = n;
	refdef.entities = ents;
	refdef.lightstyles = 0;
	refdef.rdflags = RDF_NOWORLDMODELALPHA;
	SCR_RenderHudModel (&refdef);
}

/*
================
SCR_LayoutStat

The stat a layout (or the status bar) names: a binding's value where one applies (cl_hudstat.c), else the snapshot's.
The index comes from text the server sent, so it is checked: for one out of range it returns false and *value is 0.
================
*/
static qboolean SCR_LayoutStat (int index, int *value)
{
	if (index < 0 || index >= MAX_STATS)
	{
		*value = 0;
		return false;
	}
	*value = CL_HudStat (&cl.hudstat, index, cl.frame.playerstate.stats[index]);
	return true;
}

/*
==============
HUD layout

The status bar program positions items in a 640x480 reference. hudsize -1 (classic) draws it as kingpin.exe does:
positions stretched by width/640 and height/480, pictures and numbers at their own size. hudsize 0 to 10 (the
community patch's sizes) keep each item at its reference offset from the nearest edge (or from the centre), so the
layout is the same at every aspect ratio, and scale it all (the 2D projection of the renderer, see re.Set2DScale) at
resolutions above 600 pixels high.
==============
*/
cvar_t	*hudsize;
static viddef_t	hud_savedvid;
static int		hud_active;

/* The cap that keeps the 2D layers' virtual screen at least 640x480 (the smaller of width / 640 and height / 480),
   and never below 1. */
static float SCR_Clamp2DScale (float s)
{
	float	cap;

	cap = viddef.width * (1.0f/640);
	if (viddef.height * (1.0f/480) < cap)
		cap = viddef.height * (1.0f/480);
	if (s > cap)
		s = cap;
	if (s < 1)
		s = 1;
	return s;
}

/* the HUD's scale at a hudsize, as in the community patch: 0 is the original size and 10 or more the largest, the
   screen's height / 600. Between them the virtual screen's height goes down in equal steps. */
static float SCR_HudScaleAt (float size)
{
	float	virtual_height;

	if (size > 10)
		size = 10;
	virtual_height = viddef.height - (viddef.height - 600) * size * 0.1f;
	return SCR_Clamp2DScale (viddef.height / virtual_height);
}

/* the HUD's scale for the hudsize setting; 1 in classic (-1), on a screen up to 600 pixels high, and with a renderer
   that cannot scale 2D */
static float SCR_HudScale (void)
{
	if (!hudsize)
		hudsize = Cvar_Get ("hudsize", va ("%d", HUDSIZE_DEFAULT), CVAR_ARCHIVE);
	if (hudsize->value < 0 || viddef.height <= 600 || !re.Set2DScale)		// ref-ex: the original renderer cannot scale 2D
		return 1;
	return SCR_HudScaleAt (hudsize->value);
}

/* the layout's scale: the HUD's, except in classic, where it takes the default hudsize's so that its text grows with
   the screen */
static float SCR_LayoutScale (void)
{
	if (!SCR_HudClassic () || viddef.height <= 600 || !re.Set2DScale)
		return SCR_HudScale ();
	return SCR_HudScaleAt (HUDSIZE_DEFAULT);
}

/* the inventory's scale: the screen's height / 600 at any hudsize, as in the community patch; 1 up to 600 pixels high
   and with a renderer that cannot scale 2D */
static float SCR_InventoryScale (void)
{
	if (viddef.height <= 600 || !re.Set2DScale)
		return 1;
	return SCR_Clamp2DScale (viddef.height / 600.0f);
}

/* menusize: 0 = automatic as the community patch (p12): screen height / 600, so the menu lines are 20 pixels apart at
   1600x1200 (measured on the patch's screenshots; the rule is fitted to that one size). A value of 1 or more (console
   only) is that factor. Either way never below 1, and capped like the other 2D layers so the virtual screen stays
   >= 640x480; 1 up to 600 pixels high. Uses the real screen size, so call it outside SCR_HudBegin. */
cvar_t	*menusize;
float SCR_MenuScale (void)
{
	float	s;

	if (!menusize)
		menusize = Cvar_Get ("menusize", "0", CVAR_ARCHIVE);
	if (viddef.height <= 600 || !re.Set2DScale)		// ref-ex: the original renderer cannot scale 2D
		return 1;
	s = menusize->value >= 1 ? menusize->value : viddef.height * (1.0f/600);
	return SCR_Clamp2DScale (s);
}

/*
The console's character advance in pixels, as the community patch (p12): con_scale 0 is automatic, screen height / 111
(whole pixels, so 9 at 1080 and 12 at 1421), else 8 * con_scale; never below 8. Not capped by the 640x480 rule of the
menus and the HUD, but the advance shrinks until 78 columns fit across the screen (so con_scale 3 at 1280x720 draws at 16
pixels). con_scale may still be NULL: Con_Init sizes the console before it exists (viddef is empty then, so the advance
is 8).
*/
int SCR_ConAdvance (void)
{
	int		adv, avail;

	if (!re.Set2DScale)		// ref-ex: the original renderer cannot scale 2D
		return 8;
	if (con_scale && con_scale->value != 0)
		adv = (int)(con_scale->value * 8);
	else
		adv = viddef.height / 111;
	if (adv < 8)
		adv = 8;
	avail = viddef.width - 16;
	if (adv > 8 && avail / adv < 78)
	{
		adv = avail / 78;
		if (adv < 8)
			adv = 8;
	}
	return adv;
}

/* the console's scale: its advance over the original's 8 pixels (text is drawn in a virtual screen of that scale) */
float SCR_ConScale (void)
{
	return SCR_ConAdvance () * (1.0f/8);
}

/* the 2D scale in effect while the HUD or the panels are drawn (1 at any other time) */
static float	hud_scale_active = 1;
float SCR_Active2DScale (void)
{
	return hud_scale_active;
}

/* until SCR_HudEnd, 2D is drawn s times larger, in a virtual screen (viddef) s times smaller. Does nothing at a
   scale of 1 or less, or when a scale is already set. */
static void SCR_ScaleBegin (float s)
{
	if (s <= 1.0f || hud_active)
		return;
	hud_active = 1;
	hud_scale_active = s;
	hud_savedvid = viddef;
	re.Set2DScale (s);
	viddef.width = (int)(hud_savedvid.width / s);
	viddef.height = (int)(hud_savedvid.height / s);
}

static void SCR_HudBegin (void)
{
	SCR_ScaleBegin (SCR_HudScale ());
}

static void SCR_HudEnd (void)
{
	if (!hud_active)
		return;
	hud_active = 0;
	hud_scale_active = 1;
	viddef = hud_savedvid;
	re.Set2DScale (1);
}

// sets the HUD's scale again, after a HudDrawing registrant that may have changed it (re.Set2DScale)
static void SCR_HudScaleAgain (void)
{
	if (re.Set2DScale)
		re.Set2DScale (hud_scale_active);
}

// HudDrawing on one side of the status display, when this eye's view was drawn; the drawing is in the HUD's units
static void SCR_HudDrawing (qboolean view, kpframeevent_t event)
{
	kpframe_t	f;

	if (!view || !KP_FrameEventsHas (event))
		return;		// nothing is set up for a side no one draws on
	V_HudValues (&f);
	f.screen_width = viddef.width;
	f.screen_height = viddef.height;
	SCR_HudBegin ();
	f.hud_width = viddef.width;
	f.hud_height = viddef.height;
	f.hud_scale = SCR_Active2DScale ();
	KP_FrameEventsFire (event, &f, SCR_HudScaleAgain);
	SCR_HudEnd ();
}

/* hudsize -1: the HUD is laid out as in kingpin.exe (also used by console.c for the chat lines) */
qboolean SCR_HudClassic (void)
{
	SCR_HudScale ();		// registers hudsize
	return hudsize->value < 0;
}

// reference position (640x480 space) to screen position: classic stretches it with the screen, otherwise it keeps
// its offset from the nearest edge or the centre
static int HudX (int v)
{
	if (SCR_HudClassic ())
		return (int)((float)viddef.width * 0.0015625f * v);
	if (v <= 200)
		return v;
	if (v >= 440)
		return viddef.width - (640 - v);
	return v - 320 + viddef.width / 2;
}

static int HudY (int v)
{
	if (SCR_HudClassic ())
		return (int)((float)viddef.height * 0.0020833334f * v);
	if (v <= 160)
		return v;
	if (v >= 320)
		return viddef.height - (480 - v);
	return v - 240 + viddef.height / 2;
}

/* The community patch (p12) moves some status bar items from kingpin.exe's places; hudsize 0 to 10 follow it, classic
   does not. HudPX/HudPY: a reference position plus the patch's move. The moves were measured from the patch's pictures
   at 640x480 (poison.dm2, 25 frames; not taken from its code). Items without a move are where kingpin.exe has them. */
/* Items the patch leaves where kingpin.exe puts them: stretched with the screen (in the scaled HUD's own pixels, so the
   picture grows with hudsize but its place does not). Measured for the face (168, 438) at 1600x1200, hudsize 0, 5, 10. */
static int HudSX (int v)
{
	return (int)((float)viddef.width * 0.0015625f * v);
}

static int HudSY (int v)
{
	return (int)((float)viddef.height * 0.0020833334f * v);
}

static int HudPX (int v, int move)
{
	return HudX (SCR_HudClassic () ? v : v + move);
}

static int HudPY (int v, int move)
{
	return HudY (SCR_HudClassic () ? v : v + move);
}

// the name of picture index in the level's image table, for the renderer's calls, which take a plain char pointer
static char *SCR_ImageName (int index)
{
	return (char *)CL_TableName (RT_IMAGES, index);
}

// after STAT_HIDE_HUD clears, layout programs stay hidden for this many more calls of SCR_ExecuteLayoutString
static int		hud_skip = 0;

/*
Whether layout programs draw this frame: only in a loaded level, not while STAT_HIDE_HUD is set (the end picture
excepted), and not for the few calls after it clears. With countdown the call also starts or counts down that wait.
*/
static qboolean SCR_LayoutGate (qboolean countdown)
{
	if (cls.state != ca_active || !cl.refresh_prepped)
		return false;
	if (cl.frame.playerstate.stats[STAT_HIDE_HUD] && !cl.frame.playerstate.stats[STAT_ENDPIC])
	{
		if (countdown)
			hud_skip = 8;
		return false;
	}
	if (hud_skip)
	{
		if (countdown)
			hud_skip--;
		return false;
	}
	return true;
}

// whether the status bar shows this frame: scr_hud is on and layout programs draw
static qboolean SCR_HudShown (void)
{
	return scr_hud->value && SCR_LayoutGate (false);
}

// runs the status bar's or the layout's program when layout programs draw this frame; hud is scr_hud's value
void SCR_ExecuteLayoutString (char *s, int hud)
{
	if (s[0] && SCR_LayoutGate (true))
		SCR_RunLayout (s, hud);
}

/*
Runs a layout program, Quake II's layout language with Kingpin's own commands, positioned for a 640x480 screen. A
command with an index out of range (a client, a picture or a configstring) is skipped; the rest still draws.
*/
void SCR_RunLayout (char *s, int hud)
{
	static cvar_t	*maxclients = 0;
	static int		zero_offsets[6] = {0};
	int		x, y;
	int		value;
	char	*token;
	int		index;
	clientinfo_t	*ci;
	float	sx, sy;
	char	*p;
	int		a, b, c, n, i;
	int		ix, iy, step;
	int		pw, ph, gx, gy;
	float	alpha, fy;
	int		idx;
	int		bits;
	int		yi;				// "yi": how far y moves down after each line of text
	float	picalpha;		// "pica": the alpha of "pic" and "picn" pictures

	sx = (float)viddef.width * 0.0015625f;
	sy = (float)viddef.height * 0.0020833334f;

	if (!maxclients && Com_ServerState ())
		maxclients = Cvar_Get ("maxclients", "0", 0);

	x = 0;
	y = 0;
	yi = 0;
	picalpha = 0.75f;

	if (cl.frame.playerstate.stats[STAT_FORCE_HUD])
		hud = 2;

	while (s)
	{
		token = COM_Parse (&s);
		if (!strcmp(token, "xl"))
		{
			token = COM_Parse (&s);
			x = atoi(token);
			continue;
		}
		if (!strcmp(token, "xr"))
		{
			token = COM_Parse (&s);
			x = atoi(token) + viddef.width;
			continue;
		}
		if (!strcmp(token, "xv"))
		{
			token = COM_Parse (&s);
			x = atoi (token) - 160 + viddef.width/2;
			continue;
		}

		if (!strcmp(token, "yt"))
		{
			token = COM_Parse (&s);
			y = atoi(token);
			continue;
		}
		if (!strcmp(token, "yb"))
		{
			token = COM_Parse (&s);
			y = atoi(token) + viddef.height;
			continue;
		}
		if (!strcmp(token, "yv"))
		{
			token = COM_Parse (&s);
			y = atoi (token) - 120 + viddef.height/2;
			continue;
		}
		if (!strcmp (token, "xm"))
		{
			token = COM_Parse (&s);
			x = atoi(token) + viddef.width / 2;
			continue;
		}
		if (!strcmp (token, "ym"))
		{
			// the original game stores this into x (not y); kept as it is
			token = COM_Parse (&s);
			x = atoi (token) + viddef.height / 2;
			continue;
		}

		// Community patch tokens: "yi N" moves y down by N after every "ds", "dmstr" and "dt" line; "pica N" sets the alpha
		// of pictures to N percent; "pic N" draws the picture the stat N (8 to 31) holds; "dt" is "ds" with the text given
		if (!strcmp (token, "yi"))
		{
			token = COM_Parse (&s);
			yi = atoi (token);
			continue;
		}

		if (!strcmp (token, "pica"))
		{
			token = COM_Parse (&s);
			picalpha = atoi (token) * 0.01f;
			continue;
		}

		if (!strcmp (token, "pic"))
		{
			token = COM_Parse (&s);
			n = atoi (token);
			if (n >= 8 && SCR_LayoutStat (n, &index) && index >= 0 && index < cl.num_images && SCR_ImageName (index)[0])
			{
				SCR_AddDirtyPoint (x, y);
				SCR_AddDirtyPoint (x+23, y+23);
				re.DrawPicAlpha (x, y, SCR_ImageName (index), picalpha);
			}
			continue;
		}

		if (!strcmp (token, "dt"))
		{	// text line: colour digits, client index (the name fills 13 columns), then the text
			float	col[3];
			char	name[MAX_QPATH];
			char	line[MAX_TOKEN_CHARS + 16];

			token = COM_Parse (&s);
			col[0] = col[1] = col[2] = 0;
			for (i=0 ; i<3 && token[i] ; i++)
				col[i] = (token[i] - '0') * 0.1f;
			token = COM_Parse (&s);
			index = atoi (token);
			strcpy (name, "(unknown)");
			if (index >= 0 && index < MAX_CLIENTS)
			{
				p = strchr (cl.configstrings[CS_PLAYERSKINS + index], '\\');
				if (p)
				{
					n = p - cl.configstrings[CS_PLAYERSKINS + index];
					if (n > 13)
						n = 13;
					Com_sprintf (name, sizeof(name), "%.*s", n, cl.configstrings[CS_PLAYERSKINS + index]);
				}
			}
			token = COM_Parse (&s);
			Com_sprintf (line, sizeof(line), "%-13s%s", name, token);
			DrawStringScoreboard (x, y, line, col);
			y += yi;
			continue;
		}

		if (!strcmp (token, "leader"))
		{
			float	col[3];
			char	buf[256];

			token = COM_Parse (&s);
			index = atoi (token);
			if (index >= MAX_CLIENTS || index < 0)
				continue;
			ci = &cl.clientinfo[index];
			if (!ci->model[0])
				ci = &cl.baseclientinfo;
			SCR_DrawClientModel (0, 0, ci);
			sprintf (buf, "Current Kingpin");
			col[0] = 0.4f;
			col[1] = 0.4f;
			col[2] = 0.2f;
			DrawStringScoreboard (viddef.width / 4 - (int)(strlen (buf) / 2) * 10, 30, buf, col);
			sprintf (buf, "%s", ci->name);
			col[0] = 1.0f;
			col[1] = 1.0f;
			col[2] = 1.0f;
			DrawStringScoreboard (viddef.width / 4 - (int)(strlen (buf) / 2) * 10, viddef.height - 0x50, buf, col);
			continue;
		}

		if (!strcmp (token, "ds"))
		{	// scoreboard line: colour digits, client index, then three numbers
			float	col[3];
			char	name[64];
			char	tmp[64];

			token = COM_Parse (&s);
			p = token;
			col[0] = (p[0] - '0') * 0.1;
			col[1] = (p[1] - '0') * 0.1;
			col[2] = (p[2] - '0') * 0.1;
			token = COM_Parse (&s);
			index = atoi (token);
			name[0] = 0;
			if (index != 999)
			{
				if (index >= 0 && index < MAX_CLIENTS)		// (no such player: "(unknown)")
					strcpy (name, cl.configstrings[CS_PLAYERSKINS + index]);
				p = strstr (name, "\\");
				if (p)
					*p = 0;
				else
					strcpy (name, "(unknown)");
				n = strlen (name);
				if (n > 13)
					name[13] = 0;
				else if (n < 13)
				{
					for (i=13-n ; i>0 ; i--)
						strcat (name, " ");
				}
			}
			token = COM_Parse (&s);
			a = atoi (token);
			token = COM_Parse (&s);
			b = atoi (token);
			token = COM_Parse (&s);
			c = atoi (token);
			Com_sprintf (tmp, sizeof(tmp), "%4i %4i %5i", a, b, c);
			strcat (name, tmp);
			DrawStringScoreboard (x, y, name, col);
			y += yi;
			continue;
		}

		if (!strcmp (token, "dmstr"))
		{	// coloured string
			float	col[3];

			token = COM_Parse (&s);
			p = token;
			col[0] = (p[0] - '1') * 0.1;
			col[1] = (p[1] - '1') * 0.1;
			col[2] = (p[2] - '1') * 0.1;
			token = COM_Parse (&s);
			p = token;
			DrawStringScoreboard (x, y, p, col);
			y += yi;
			continue;
		}

		if (!strcmp (token, "teampic"))
		{
			char	buf[256];

			token = COM_Parse (&s);
			n = atoi (token);
			sprintf (buf, "/pics/team%i_icon.tga", n);
			if (n == 1)
				re.DrawStretchPicAlpha (x, y + 20, 256, 512, buf, 0.2f);
			else
				re.DrawStretchPicAlpha (x, y + 20, 256, 256, buf, 0.2f);
		}

		if (!strcmp (token, "teams"))
		{
			int		score_x = viddef.width - (SCR_HudClassic () ? 0x75 : 0x88);

			fy = (float)HudY(260);
			fy = fy + (viddef.height - 480) * 0.25;
			re.DrawPicAlpha (viddef.width - 0x25, (int)fy, "/pics/team1_icon.tga", 0.75f);
			value = cl.frame.playerstate.stats[STAT_TEAM1_SCORE];
			n = 0;
			if (cl.frame.playerstate.stats[STAT_TEAM1_FLASH] == 2)
				n = (cl.time / 0xff) & 1;
			else if (cl.frame.playerstate.stats[STAT_TEAM1_FLASH] == 0)
				n = 1;
			if (!(cl.frame.playerstate.stats[STAT_TEAM1_FLASH] == 1 && ((cl.time / 0xff) & 1) == 0))
				SCR_DrawField (score_x, (int)(fy + 36.0f), cl.frame.playerstate.stats[STAT_TEAM1_FLASH] + n, 5, value, 0);
			fy = fy + 68.0f;
			re.DrawPicAlpha (viddef.width - 0x25, (int)fy, "/pics/team2_icon.tga", 0.75f);
			value = cl.frame.playerstate.stats[STAT_TEAM2_SCORE];
			n = 0;
			if (cl.frame.playerstate.stats[STAT_TEAM2_FLASH] == 2)
				n = (cl.time / 0xff) & 1;
			else if (cl.frame.playerstate.stats[STAT_TEAM2_FLASH] == 0)
				n = 1;
			if (!(cl.frame.playerstate.stats[STAT_TEAM2_FLASH] == 1 && ((cl.time / 0xff) & 1) == 0))
				SCR_DrawField (score_x, (int)(fy + 12.0f), cl.frame.playerstate.stats[STAT_TEAM2_FLASH] + n, 5, value, 0);
			continue;
		}

		if (!strcmp (token, "tscore"))
		{
			int		t, score;
			token = COM_Parse (&s);
			index = atoi (token);
			n = 0;
			if (index >= MAX_STATS		// (keeps the sums below from overflowing)
				|| !SCR_LayoutStat (index + 0x1b, &t) || !SCR_LayoutStat (index + 0x19, &score))
				continue;
			if (t == 2)
				n = (cl.time / 0xff) & 1;
			else if (t == 0)
				n = 1;
			SCR_DrawField (x, y, t + n, 5, score, 0);
			continue;
		}

		if (!strcmp (token, "bagcash"))
		{
			value = cl.frame.playerstate.stats[STAT_BAGCASH];
			iy = HudY(32);
			SCR_DrawField (HudX(570), iy, 1, 4, value, 0);
			x = 0x21c;
			if (value <= 9)
				x = 0x249;
			else if (value <= 99)
				x = 0x23a;
			else if (value <= 999)
				x = 0x22b;
			SCR_DrawLayoutModel (HudX(x), iy, cl_mod_money, 32, 32);
			continue;
		}

		if (!strcmp(token, "client"))
		{
			token = COM_Parse (&s);
			x = atoi (token) - 160 + viddef.width/2;
			token = COM_Parse (&s);
			y = atoi (token) - 120 + viddef.height/2;
			SCR_AddDirtyPoint (x, y);
			SCR_AddDirtyPoint (x+159, y+31);
			token = COM_Parse (&s);		// skin / unused
			token = COM_Parse (&s);
			index = atoi (token);
			if (index >= MAX_CLIENTS || index < 0)
				continue;
			ci = &cl.clientinfo[index];
			if (!ci->model[0])
				ci = &cl.baseclientinfo;
			token = COM_Parse (&s);
			a = atoi (token);	// score
			token = COM_Parse (&s);
			b = atoi (token);	// ping
			token = COM_Parse (&s);
			c = atoi (token);	// time
			DrawAltString (x+32, y, ci->name);
			DrawString (x+32, y+8,  "Score: ");
			DrawAltString (x+ 88, y+8,  va("%i", a));
			DrawString (x+32, y+16, va("Ping:  %i", b));
			DrawString (x+32, y+24, va("Time:  %i", c));
			continue;
		}

		if (!strcmp(token, "ctf"))
		{
			char	block[80];

			token = COM_Parse (&s);
			x = atoi (token) - 160 + viddef.width/2;
			token = COM_Parse (&s);
			y = atoi (token) - 120 + viddef.height/2;
			SCR_AddDirtyPoint (x, y);
			SCR_AddDirtyPoint (x+159, y+31);
			token = COM_Parse (&s);
			index = atoi (token);
			if (index >= MAX_CLIENTS || index < 0)
				continue;
			ci = &cl.clientinfo[index];
			token = COM_Parse (&s);
			a = atoi (token);	// score
			token = COM_Parse (&s);
			b = atoi (token);	// ping
			if (b > 999)
				b = 999;

			sprintf(block, "%3d %3d %-12.12s", a, b, ci->name);

			if (index == cl.playernum)
				DrawAltString (x, y, block);
			else
				DrawString (x, y, block);
			continue;
		}

		if (!strcmp(token, "picn"))
		{	// draw a pic from a name
			token = COM_Parse (&s);
			SCR_AddDirtyPoint (x, y);
			SCR_AddDirtyPoint (x+23, y+23);
			re.DrawPicAlpha (x, y, token, picalpha);
			continue;
		}

		if (!strcmp (token, "picnote"))
		{
			x = -0x78 - (-HudX(325));
			y = -0xa0 - (-HudY(300));
			re.DrawPicAlpha (x, y, "/pics/note.tga", 0.5f);
			token = COM_Parse (&s);
			SCR_DrawStringLines (token, x + 0x10, y + 0x1b, 0, 0x80);
			token = COM_Parse256 (&s);
			SCR_DrawStringLines (token, x + 0x10, y + 0x4b, 0, 0x80);
			continue;
		}

		if (!strcmp(token, "num"))
		{	// draw a number
			token = COM_Parse (&s);
			a = atoi (token);
			token = COM_Parse (&s);
			if (!SCR_LayoutStat (atoi (token), &value))
				continue;
			SCR_DrawField (x, y, 0, a, value, 0);
			continue;
		}

		if (!strcmp(token, "hnum"))
		{	// health number
			int		offs[6] = {0, 0, 0, 3, 0, 6};

			value = cl.frame.playerstate.stats[STAT_ENDPIC];
			if (value == 100)
			{
				re.DrawStretchPicAlpha (0, 0, viddef.width, viddef.height, "/pics/end.tga", 0.0f);
				return;
			}
			if (value)
			{
				re.DrawStretchPicAlpha (0, 0, viddef.width, viddef.height, "/pics/end.tga", value * 0.1);
				return;
			}
			ix = HudPX(63, 27);		// patch: health number 27 right, 28 up
			iy = HudPY(448, -28);
			value = cl.frame.playerstate.stats[STAT_HEALTH];
			if (value > 25)
				SCR_DrawField (ix, iy, 0, 3, value, offs);	// green
			else if ((cl.time / 0xff) & 1)
				SCR_DrawField (ix, iy, 2, 3, value, offs);
			else
				SCR_DrawField (ix, iy, 3, 3, value, offs);

			value = cl.frame.playerstate.stats[STAT_ARMOR3];
			gx = HudPX(20, 10);		// patch: armour figure 10 right
			gy = HudY(384);
			re.DrawPicAlpha (gx, gy, "/pics/armor.tga", 0.75f);
			if (value > 0x400)
			{
				re.DrawPicAlpha (gx, gy, "/pics/armor_hv_l.tga", 0.75f);
				value -= 0x400;
			}
			else if (value)
				re.DrawPicAlpha (gx, gy, "/pics/armor_lt_l.tga", 0.75f);
			if (value >= 0x4b)
				re.DrawPicAlpha (gx, gy, "/pics/armor_lg.tga", 1.0f);
			else if (value >= 0x32)
				re.DrawPicAlpha (gx, gy, "/pics/armor_ly.tga", 1.0f);
			else if (value >= 0x19)
				re.DrawPicAlpha (gx, gy, "/pics/armor_lr.tga", 1.0f);
			else if (value)
			{
				if ((cl.time / 0xff) & 1)
					re.DrawPicAlpha (gx, gy, "/pics/armor_lr2.tga", 1.0f);
				else
					re.DrawPicAlpha (gx, gy, "/pics/armor_lr.tga", 1.0f);
			}
			SCR_DrawFieldScaled (SCR_HudClassic () ? (int)sx : 1, 0x37 - (-HudY(384)), 0, 3, value, 0.5f);
			value = SCR_DrawArmorBar (gx, gy, cl.frame.playerstate.stats[STAT_ARMOR2], "/pics/armor_lt_b.tga", "/pics/armor_hv_b.tga",
				"/pics/armor_bg.tga", "/pics/armor_by.tga", "/pics/armor_br.tga", "/pics/armor_br2.tga", 1.0f);
			SCR_DrawFieldScaled (SCR_HudClassic () ? (int)sx : 1, 0x23 - (-HudY(384)), 0, 3, value, 0.5f);
			value = SCR_DrawArmorBar (gx, gy, cl.frame.playerstate.stats[STAT_ARMOR1], "/pics/armor_lt_h.tga", "/pics/armor_hv_h.tga",
				"/pics/armor_hg.tga", "/pics/armor_hy.tga", "/pics/armor_hr.tga", "/pics/armor_hr2.tga", 1.0f);
			x = SCR_HudClassic () ? (int)sx : 1;
			y = 15 - (-HudY(384));
			SCR_DrawFieldScaled (x, y, 0, 3, value, 0.5f);
			continue;
		}

		if (!strcmp (token, "frags"))
		{
			int		offs[8] = {0, 0, 0, 3, 0, 6, 0, 9};

			value = cl.frame.playerstate.stats[STAT_CASH];		// patch move as the cash of cnum (assumed: not seen in deathmatch)
			if (value >= 0)
				SCR_DrawField (HudPX(570, -14), HudPY(6, 8), 1, 4, value, offs);
			else if ((cl.time / 0xff) & 1)
				SCR_DrawField (HudPX(570, -14), HudPY(6, 8), 2, 4, value, offs);
			else
				SCR_DrawField (HudPX(570, -14), HudPY(6, 8), 3, 4, value, offs);
		}

		if (!strcmp (token, "cnum") && hud >= 2)
		{	// cash, notepad and inventory icons
			int		offs[8];

			step = HudY(35);
			offs[0] = 0; offs[1] = 0; offs[2] = 0; offs[3] = 3; offs[4] = 0; offs[5] = 6; offs[6] = 0; offs[7] = 9;

			if (cl.frame.playerstate.stats[0xb])
				re.DrawPicAlpha ((HudSX(630) - 40), HudSY(375), "/pics/h_notepad3.tga",	// patch: stays at kingpin.exe's stretched place, like the face
					cl.frame.playerstate.stats[0xb] * 0.0025);
			value = cl.frame.playerstate.stats[STAT_CASH];
			if (value <= 9999 && value >= 0)
			{
				SCR_DrawField (HudPX(570, -14), HudPY(6, 8), 1, 4, value, offs);		// patch: cash 14 left, 8 down
				x = 0x21c;
				if (value <= 9)
					x = 0x249;
				else if (value <= 99)
					x = 0x23a;
				else if (value <= 999)
					x = 0x22b;
				re.DrawPicAlpha (HudPX(x, -15), HudPY(3, 7), "/pics/h_money.tga", 0.25f);	// patch: 15 left, 7 down (seen with 3 digits)
			}
			else
			{
				// cash overflow: money pic with two flickering flames (flame y approximate)
				re.DrawPicAlpha (HudPX(540, -15), HudPY(3, 7), "/pics/h_money.tga", 1.0f);	// patch move derived from the cash pic
				for (i = 0; i < 2; i++)
				{
					int		jx, jy;

					jy = (Q_rand () & 15) - 64;
					jx = (Q_rand () & 7) - 4;
					if (SCR_HudClassic ())		// kingpin.exe scales the jitter, not the position
						re.DrawPicAlpha ((int)(jx * sx + 625.0f), (int)(jy * sy), "/sprites/fire.tga", 0.5f);
					else
						re.DrawPicAlpha (jx + HudPX(625, -15), jy, "/sprites/fire.tga", 0.5f);
				}
			}
			bits = cl.frame.playerstate.stats[STAT_HUD_INV];
			x = HudX(600);
			y = HudY(10);
			if (bits & 1)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_bat.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_bat.tga", 0.75f);
			}
			if (bits & 2)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_coil.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_coil.tga", 0.75f);
			}
			if (bits & 4)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_watch.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_watch.tga", 0.75f);
			}
			if (bits & 8)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_safedocs.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_safedocs.tga", 0.75f);
			}
			if (bits & 0x10)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_fuse.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_fuse.tga", 0.75f);
			}
			if (bits & 0x20)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_valve.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_valve.tga", 0.75f);
			}
			if (bits & 0x40)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_lizzyhead.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_lizzyhead.tga", 0.75f);
			}
			if (bits & 0x80)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_bottle.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_bottle.tga", 0.75f);
			}
			if (bits & 0x100)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_oilcan.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_oilcan.tga", 0.75f);
			}
			if (bits & 0x200)
			{
				y += step;
				re.DrawGetPicSize (&pw, &ph, "/pics/h_ticket.tga");
				re.DrawStretchPicAlpha (x, y, (int)(pw * 0.6), (int)(ph * 0.6), "/pics/h_ticket.tga", 0.75f);
			}
			continue;
		}

		if (!strcmp (token, "hire") && hudguys->value)
		{	// the two "hired guys" health pictures with their status overlays
			int		ix, iy;

			value = cl.frame.playerstate.stats[STAT_HUD_HIRE1];
			if (value)
			{
				if (value == 100)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man100.tga", 0.8f);
				}
				else if (value >= 90)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man90.tga", 0.8f);
				}
				else if (value >= 80)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man80.tga", 0.8f);
				}
				else if (value >= 70)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man70.tga", 0.8f);
				}
				else if (value >= 60)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man60.tga", 0.8f);
				}
				else if (value >= 50)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man50.tga", 0.8f);
				}
				else if (value >= 40)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man40.tga", 0.8f);
				}
				else if (value >= 30)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man30.tga", 0.8f);
				}
				else if (value >= 20)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man20.tga", 0.8f);
				}
				else if (value >= 10)
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man10.tga", 0.8f);
				}
				else
				{
					iy = HudY(417);
					ix = HudX(482);
					re.DrawPicAlpha (ix, iy, "/pics/h_man00.tga", 0.8f);
				}
				switch (cl.frame.playerstate.stats[STAT_HUD_HIRE1_CMD])
				{
				case 1:
					re.DrawPicAlpha (ix, iy, "/pics/h_man_at.tga", 0.8f);
					break;
				case 2:
					re.DrawPicAlpha (ix, iy, "/pics/h_man_hold.tga", 0.8f);
					break;
				case 3:
					if ((cl.frame.servertime / 100) & 2)
						re.DrawPicAlpha (ix, iy, "/pics/h_man_at.tga", 0.8f);
					break;
				}
			}
			x = 0x202;
			y = 0x1a1;
			value = cl.frame.playerstate.stats[STAT_HUD_HIRE2];
			if (value)
			{
				if (value == 100)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man100.tga", 0.8f);
				}
				else if (value >= 90)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man90.tga", 0.8f);
				}
				else if (value >= 80)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man80.tga", 0.8f);
				}
				else if (value >= 70)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man70.tga", 0.8f);
				}
				else if (value >= 60)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man60.tga", 0.8f);
				}
				else if (value >= 50)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man50.tga", 0.8f);
				}
				else if (value >= 40)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man40.tga", 0.8f);
				}
				else if (value >= 30)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man30.tga", 0.8f);
				}
				else if (value >= 20)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man20.tga", 0.8f);
				}
				else if (value >= 10)
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man10.tga", 0.8f);
				}
				else
				{
					iy = HudY(417);
					ix = HudX(514);
					re.DrawPicAlpha (ix, iy, "/pics/h_man00.tga", 0.8f);
				}
				switch (cl.frame.playerstate.stats[STAT_HUD_HIRE2_CMD])
				{
				case 1:
					re.DrawPicAlpha (ix, iy, "/pics/h_man_at.tga", 0.8f);
					break;
				case 2:
					re.DrawPicAlpha (ix, iy, "/pics/h_man_hold.tga", 0.8f);
					break;
				case 3:
					if ((cl.frame.servertime / 100) & 2)
						re.DrawPicAlpha (ix, iy, "/pics/h_man_at.tga", 0.8f);
					break;
				}
			}
		}

		if (!strcmp (token, "talk") && hudtalk->value && (!Com_ServerState () || (int)maxclients->value == 1))
		{	// talking heads (single player conversations)
			value = cl.frame.playerstate.stats[STAT_HUD_ENEMY_TALK];
			if (value)
				alpha = (cl.frame.playerstate.stats[STAT_HUD_ENEMY_TALK_TIME] * 0.00392156862745098) * 0.6;
			idx = ((cl.frame.servertime / 100) >> 1) % 6 + 1;	// servertime / 100: the 10 Hz frame count, at any update rate
			switch (value)
			{
			case 1:
				if (idx == 1)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_pos.tga", alpha);
				else if (idx == 2)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_pos1.tga", alpha);
				else if (idx == 3)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_pos2.tga", alpha);
				else if (idx == 4)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_pos3.tga", alpha);
				else if (idx == 5)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_pos2.tga", alpha);
				else
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_pos1.tga", alpha);
				break;
			case 2:
				if (idx == 1)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_negx.tga", alpha);
				else if (idx == 2)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_negx1.tga", alpha);
				else if (idx == 3)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_negx2.tga", alpha);
				else if (idx == 4)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_negx3.tga", alpha);
				else if (idx == 5)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_negx2.tga", alpha);
				else
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_negx1.tga", alpha);
				break;
			case 3:
				if (idx == 1)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_neg.tga", alpha);
				else if (idx == 2)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_neg1.tga", alpha);
				else if (idx == 3)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_neg2.tga", alpha);
				else if (idx == 4)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_neg3.tga", alpha);
				else if (idx == 5)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_neg2.tga", alpha);
				else
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_neg1.tga", alpha);
				break;
			case 4:
				if (idx == 1)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_posq.tga", alpha);
				else if (idx == 2)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_posq1.tga", alpha);
				else if (idx == 3)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_posq2.tga", alpha);
				else if (idx == 4)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_posq3.tga", alpha);
				else if (idx == 5)
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_posq2.tga", alpha);
				else
					re.DrawPicAlpha (HudSX(168), HudSY(438), "/pics/head_posq1.tga", alpha);
				break;
			}

			value = cl.frame.playerstate.stats[STAT_HUD_SELF_TALK];
			if (value)
				alpha = cl.frame.playerstate.stats[STAT_HUD_SELF_TALK_TIME] * 0.00392156862745098;
			x = 0x76;
			y = 0x1b6;
			switch (value)
			{
			case 1:
				re.DrawPicAlpha (HudX(118), HudY(438), "/pics/pos.tga", alpha);
				re.DrawPicAlpha (HudX(118), HudY(438), "/pics/head.tga", alpha * 0.5f);
				break;
			case 5:
				re.DrawPicAlpha (HudX(118), HudY(438), "/pics/neutral.tga", alpha);
				re.DrawPicAlpha (HudX(118), HudY(438), "/pics/head.tga", alpha * 0.5f);
				break;
			case 8:
				re.DrawPicAlpha (HudX(118), HudY(438), "/pics/pos.tga", alpha);
				re.DrawPicAlpha (HudX(118), HudY(438), "/pics/head.tga", alpha * 0.5f);
				break;
			case 3:
			case 7:
				re.DrawPicAlpha (HudX(118), HudY(436), "/pics/neg.tga", alpha);
				re.DrawPicAlpha (HudX(118), HudY(438), "/pics/head.tga", alpha * 0.5f);
				break;
			case 9:
				re.DrawPicAlpha (HudX(118), HudY(438), "/pics/head.tga", alpha * 0.5f);
				break;
			}
		}

		if (!strcmp(token, "anum"))
		{	// ammo count and its icon
			int		offs[6] = {0, 0, 0, -3, 0, -6};
			int		w, h;
			value = cl.frame.playerstate.stats[STAT_AMMO];
			if (value <= 5 && value < 0)	// the original game tests both
				continue;
			x = HudPX(562, -22);		// patch: ammo 22 left, 13 up
			y = HudPY(453, -13);
			if (value > 5)
				SCR_DrawField (x, y, 0, 3, value, offs);	// green
			else if ((cl.time / 0xff) & 1)
				SCR_DrawField (x, y, 2, 3, value, offs);
			else
				SCR_DrawField (x, y, 3, 3, value, offs);
			token = COM_Parse (&s);
			if (!SCR_LayoutStat (atoi (token), &index))
				continue;
			if (index < 0 || index >= cl.num_images)
				continue;
			{
				re.DrawGetPicSize (&w, &h, SCR_ImageName (index));		// patch: ammo icon 11 left, 8 up
				re.DrawStretchPicAlpha (HudPX(606, -11), HudPY(438, -8), (int)(w * 0.75), (int)(h * 0.75), SCR_ImageName (index), 0.75f);
			}
			continue;
		}

		if (!strcmp(token, "wanum"))
		{	// weapon clip count
			int		offs[4] = {0, 0, 0, -3};
			value = cl.frame.playerstate.stats[STAT_CLIP];
			if (value <= 5 && value < 0)	// the original game tests both
				continue;
			if (value > 1)
			{
				SCR_DrawField (HudPX(598, -10), HudPY(414, -19), 0, 2, value, offs);		// patch: clip count 10 left, 19 up
			continue;
			}
			else if ((cl.time / 0xff) & 1)
			{
				SCR_DrawField (HudPX(598, -10), HudPY(414, -19), 2, 2, value, offs);
				continue;
			}
			else
			{
				SCR_DrawField (HudPX(598, -10), HudPY(414, -19), 3, 2, value, offs);
				continue;
			}
		}


		if (!strcmp(token, "stat_string"))
		{	// the original game reuses it for the weapon icon (+ clip fade) and the stat 0 number
			int		w, h;
			token = COM_Parse (&s);
			if (!SCR_LayoutStat (atoi (token), &index) || index < 0 || index >= MAX_CONFIGSTRINGS)
				continue;
			token = COM_Parse (&s);
			if (!SCR_LayoutStat (atoi (token), &index))
				continue;
			if (index < 0 || index >= cl.num_images)
				continue;
			re.DrawGetPicSize (&w, &h, SCR_ImageName (index));
			alpha = cl.frame.playerstate.stats[0x11] * 0.00392156862745098;
			value = cl.frame.playerstate.stats[STAT_CASH_PICKUP];
			if (SCR_HudClassic ())
			{
				re.DrawStretchPicAlpha (HudX(302), HudY(438), (int)(w * 0.8), (int)(h * 0.8), SCR_ImageName (index), alpha);
				if (value)
					SCR_DrawField (HudX(335), HudY(445), 1, 3, value, zero_offsets);
				continue;
			}

			// at its own size, centred, 20 pixels to the right when the cash pickup number goes with it
			ix = (viddef.width - w) / 2;
			if (value)
				ix += 20;
			iy = HudY(438);
			if (iy > viddef.height - h)
				iy = viddef.height - h;
			re.DrawPicAlpha (ix, iy, SCR_ImageName (index), alpha);
			if (value)
				SCR_DrawFieldAlpha (ix - 52, iy + (h - 20) / 2, 1, 3, value, zero_offsets, alpha);
			continue;
		}

		if (!strcmp(token, "cstring"))
		{
			token = COM_Parse (&s);
			DrawHUDString (token, x, y, 320, 0);
			continue;
		}

		if (!strcmp(token, "string"))
		{
			token = COM_Parse (&s);
			DrawString (x, y, token);
			continue;
		}

		if (!strcmp(token, "cstring2"))
		{
			token = COM_Parse (&s);
			DrawHUDString (token, x, y, 320,0x80);
			continue;
		}

		if (!strcmp(token, "string2"))
		{
			token = COM_Parse (&s);
			DrawAltString (x, y, token);
			continue;
		}

		if (!strcmp(token, "if"))
		{	// draw a string if the stat is non-zero; otherwise skip to endif
			token = COM_Parse (&s);
			if (!SCR_LayoutStat (atoi (token), &value) || !value)
			{	// skip to endif
				while (s && strcmp(token, "endif") )
				{
					token = COM_Parse (&s);
				}
			}

			continue;
		}


	}
}


/*
================
SCR_DrawStats

The status bar is a small layout program that
is based on the stats array
================
*/
/* Q2 SCR_DrawStats; Kingpin passes the status bar layout and scr_hud */
void SCR_DrawStats (void)
{
	if (scr_hud->value)
	{
		SCR_HudBegin ();
		SCR_ExecuteLayoutString (cl.configstrings[CS_STATUSBAR], (int)scr_hud->value);
		SCR_HudEnd ();
	}
}

/*
==============
SCR_DrawFPS

showfps 1 (the community patch's name; was cl_showfps): "FPS: n | m", the frames over the last second and the longest frame in it in ms, centred near
the bottom of the screen in characters a 96th of its height tall (at least 8 pixels), the words alternating in two colours.
A demo that does not play at its normal speed shows the speed, the time into the demo and how much of the file has played instead (also with showfps 0),
in the same characters.
==============
*/
static void SCR_DrawFPSText (const char *text)
{
	static const float	colors[2][3] = {{0.7f, 0.7f, 0.55f}, {0.9f, 0.9f, 0.7f}};
	int		size = viddef.height / 96;
	int		x, y, c = 0;
	const char	*s;

	if (size < 8)
		size = 8;
	x = (viddef.width - (int)strlen (text) * size) / 2;
	y = (int)(viddef.height - size * 1.7f);
	for (s = text ; *s ; s++, x += size)
	{
		if (*s == ' ')
			c ^= 1;
		re.DrawCharScoreboard (x, y, (unsigned char)*s, colors[c], size / 11.0f, 1.0f);
	}
}

static void SCR_DrawFPS (void)
{
	static cvar_t	*cl_showfps;
	static double	t0, last;
	static int		frames;
	static float	maxms;
	static char		text[64];
	char			speed[64];
	double			now;
	int				seconds;

	if (!cl_showfps)
		cl_showfps = Cvar_Get ("showfps", "0", CVAR_ARCHIVE);	// community-patch name (was cl_showfps)
	if (CL_DemoSpeed () != 1)
	{
		seconds = CL_DemoSeconds ();
		Com_sprintf (speed, sizeof(speed), "SPEED: %gx | %d:%02d | %d%%", CL_DemoSpeed (), seconds / 60, seconds % 60, CL_DemoPercent ());
		SCR_DrawFPSText (speed);
		t0 = 0;
		return;
	}
	if (!cl_showfps->value)
	{
		t0 = 0;
		return;
	}

	now = Sys_MicroSeconds ();
	if (!t0)
	{
		t0 = last = now;
		frames = 0;
		maxms = 0;
		text[0] = 0;
	}
	frames++;
	if ((now - last) / 1000 > maxms)
		maxms = (float)((now - last) / 1000);
	last = now;
	if (now - t0 >= 1000000.0)
	{
		Com_sprintf (text, sizeof(text), "FPS: %d | %d", (int)(frames * 1000000.0 / (now - t0) + 0.5), (int)maxms);
		t0 = now;
		frames = 0;
		maxms = 0;
	}
	if (text[0])
		SCR_DrawFPSText (text);
}

/* draws the panels a game sent, each at its own scale: the layout while bit 0 of STAT_LAYOUTS is set, the inventory
   while bit 1 is */
static void SCR_DrawPanels (void)
{
	int		shown = cl.frame.playerstate.stats[STAT_LAYOUTS];

	if (shown & 1)
	{
		SCR_ScaleBegin (SCR_LayoutScale ());
		SCR_ExecuteLayoutString (cl.layout, (int)scr_hud->value);
		SCR_HudEnd ();
	}
	if (shown & 2)
	{
		SCR_ScaleBegin (SCR_InventoryScale ());
		CL_DrawInventory ();
		SCR_HudEnd ();
	}
}

// draws the game's elements (cl.hud) at the status bar's scale, while the status bar shows
static void SCR_DrawGameHud (void)
{
	if (!cl.hud.numelems || !SCR_HudShown ())
		return;
	SCR_HudBegin ();
	SCR_DrawHudLayer (&cl.hud, viddef.width, viddef.height);
	SCR_HudEnd ();
}

/*
==================
SCR_SkinTeamChar

The character a team game compares to tell team mates apart: the 11th one from the '/' in a player's configstring
("name\model/skins"), or -1 when the client number is out of range or the string has no such character.
==================
*/
static int SCR_SkinTeamChar (int client)
{
	const char	*p;

	if (client < 0 || client >= MAX_CLIENTS)
		return -1;
	p = strchr (cl.configstrings[CS_PLAYERSKINS + client], '\\');
	if (p)
		p = strchr (p + 1, '/');
	if (!p || strlen (p) <= 10)
		return -1;
	return (unsigned char)p[10];
}

/*
==================
SCR_DrawCrosshairName

Kingpin addition: finds the player entity nearest the crosshair
(within 2048 units, in the view cone, not hidden behind a wall) and prints its
name as "( name )" at the bottom centre, in red for an enemy, green for a team
mate (team compared by the skin string), grey when teams are not in use.
==================
*/
void SCR_DrawCrosshairName (void)
{
	char		buf[128];
	trace_t		tr;
	vec3_t		fwd;
	vec3_t		dir;
	entity_state_t	*ent;
	double		d;
	float		dist;
	float		best_dist;
	float		dot;
	int			best;
	int			i;
	char		*p;
	int			mine, other;

	fwd[0] = cl.v_forward[0];
	fwd[1] = cl.v_forward[1];
	best = -1;
	best_dist = 2048;
	fwd[2] = cl.v_forward[2];

	for (i = 0; i < cl.frame.num_entities; i++)
	{
		ent = &cl_parse_entities[(cl.frame.parse_entities + i) & (MAX_PARSE_ENTITIES-1)];

		if (ent->number > MAX_CLIENTS || !ent->solid)
			continue;
		if (ent->number == cl.playernum + 1)
			continue;
		if (!cl.configstrings[CS_PLAYERSKINS + ent->number - 1][0])
			continue;

		VectorSubtract (ent->origin, cl.pred.origin, dir);
		dist = VectorNormalize (dir);
		if (dist > best_dist)
			continue;

		if (dist > 512.0)
			d = 512.0;
		else
			d = dist;
		dot = DotProduct (dir, fwd);
		if (!(dot > d * 0.0001171875 + 0.9))
			continue;

		tr = CL_PMTrace (cl.pred.origin, vec3_origin, vec3_origin, ent->origin);
		if (!(tr.fraction * dist > dist - 64))
			continue;

		best_dist = dist;
		best = ent->number;
	}

	if (best <= 0)
		return;

	strcpy (buf, "( ");
	strcat (buf, cl.configstrings[CS_PLAYERSKINS + best - 1]);
	p = strstr (buf, "\\");
	if (!p)
		return;
	*p = 0;
	strcat (buf, " )");

	dir[0] = 0.5f; dir[1] = 0.5f; dir[2] = 0.5f;
	if (strstr (cl.configstrings[CS_STATUSBAR], "teams "))
	{
		mine = SCR_SkinTeamChar (cl.playernum);
		other = SCR_SkinTeamChar (best - 1);
		if (mine >= 0 && other >= 0)
		{
			if (other != mine)
			{
				dir[0] = 0.8f;
				dir[1] = 0.3f;
			}
			else
			{
				dir[0] = 0.3f;
				dir[1] = 0.8f;
			}
			dir[2] = 0.3f;
		}
	}

	// crosshairnames (as the community patch's "crosshair names"; the value order follows its menu): 0 = above the
	// crosshair, 1 = below it (the default, as the community patch), 2 = the bottom centre (the original game). Characters are 10 pixels apart.
	{
		static cvar_t	*crosshairnames;
		int				where, half, len = (int)strlen (buf);

		if (!crosshairnames)
			crosshairnames = Cvar_Get ("crosshairnames", "1", CVAR_ARCHIVE);
		where = (int)crosshairnames->value;
		if (where == 0 || where == 1)
		{
			half = (int)(crosshair_height * SCR_CrosshairSize ()) / 2;
			if (half < 4)
				half = 4;
			DrawStringScoreboard (scr_vrect.x + scr_vrect.width / 2 - len * 5,
				scr_vrect.y + scr_vrect.height / 2 + (where == 0 ? -half - 8 - 12 : half + 8), buf, dir);
			return;
		}
	}
	DrawStringScoreboard (viddef.width / 2 - (int)(strlen (buf) / 2), viddef.height - 32, buf, dir);
}

//=======================================================

static int	scr_draw_depth;		// SCR_UpdateScreen is drawing: a frame is being drawn

// 1 while a frame is being drawn (the scene and the HUD hold image and model pointers)
int SCR_Drawing (void)
{
	return scr_draw_depth > 0;
}

// after an error's jump: no frame is being drawn, and the HUD layer the error interrupted is ended, so the screen
// size and the 2D scale are the real ones again
void CL_DrawingReset (void)
{
	scr_draw_depth = 0;
	SCR_HudEnd ();
}

/*
==================
SCR_UpdateScreen

This is called every frame, and can also be called explicitly to flush
text to the screen.
==================
*/
/* Quake II 3.19's, with Kingpin's HUD layers and the frame events' HudDrawing. */
void SCR_UpdateScreen (void)
{
	int numframes;
	int i;
	float separation[2] = { 0, 0 };
	qboolean view;

	// if the screen is disabled (loading plaque is up, or vid mode changing)
	// do nothing at all
	if (cls.disable_screen)
	{
		if (Sys_Milliseconds() - cls.disable_screen > 120000)
		{
			cls.disable_screen = 0;
			Com_Printf ("Loading plaque timed out.\n");
		}
		return;
	}

	if (scr_stoprender)
		scr_draw_loading = 2;

	if (!scr_initialized || !con.initialized)
		return;				// not initialized yet

	/*
	** range check cl_camera_separation so we don't inadvertently fry someone's
	** brain
	*/
	if ( cl_stereo_separation->value > 1.0 )
		Cvar_SetValue( "cl_stereo_separation", 1.0 );
	else if ( cl_stereo_separation->value < 0 )
		Cvar_SetValue( "cl_stereo_separation", 0.0 );

	if ( cl_stereo->value )
	{
		numframes = 2;
		separation[0] = -cl_stereo_separation->value / 2;
		separation[1] =  cl_stereo_separation->value / 2;
	}		
	else
	{
		separation[0] = 0;
		separation[1] = 0;
		numframes = 1;
	}

	scr_draw_depth++;
	for ( i = 0; i < numframes; i++ )
	{
		re.BeginFrame( separation[i] );

		if (scr_draw_loading == 2)
		{	//  loading plaque over black screen
			int		w, h;

			re.CinematicSetPalette(NULL);
			scr_draw_loading = 1;
			re.DrawStretchPic (0, 0, viddef.width, viddef.height, "/pics/conback.tga");
			SCR_HudBegin ();
			re.DrawGetPicSize (&w, &h, "/pics/processing.tga");
			re.DrawPic ((viddef.width-w)/2, (viddef.height-h)/2, "/pics/processing.tga");
			SCR_HudEnd ();
//			re.EndFrame();
//			return;
		} 
		// if a cinematic is supposed to be running, handle menus
		// and console specially (a module's layer is drawn over the cinematic)
		else if (cl.cinematictime > 0)
		{
			if (M_MenuShown ())
			{
				if (cl.cinematicpalette_active)
				{
					re.CinematicSetPalette(NULL);
					cl.cinematicpalette_active = false;
				}
				M_Draw ();
//				re.EndFrame();
//				return;
			}
			else if (cls.key_dest == key_console)
			{
				if (cl.cinematicpalette_active)
				{
					re.CinematicSetPalette(NULL);
					cl.cinematicpalette_active = false;
				}
				SCR_DrawConsole ();
//				re.EndFrame();
//				return;
			}
			else
			{
				if (cin_video_playing)
					SCR_DrawCinematic();
				else
					SCR_DrawCinematicImage ();
				M_Draw ();	// a module's layer, or a game-mode layer
			}
		}
		else 
		{

			// make sure the game palette is active
			if (cl.cinematicpalette_active)
			{
				re.CinematicSetPalette(NULL);
				cl.cinematicpalette_active = false;
			}

			// do 3D refresh drawing, and then update the screen
			SCR_CalcVrect ();

			// clear any dirty part of the background
			SCR_TileClear ();

			view = V_RenderView ( separation[i], i );
			SCR_HudDrawing (view, KP_HUDDRAWING_BEFORESTATUS);

			SCR_DrawStats ();
			SCR_DrawPanels ();
			SCR_DrawGameHud ();
			SCR_HudDrawing (view, KP_HUDDRAWING_AFTERSTATUS);

			SCR_DrawNet ();
			SCR_CheckDrawCenterString ();

			if (!Com_ServerState() || deathmatch->value || (cl.attractloop && CL_DemoSpeed () == 0))
				SCR_DrawCrosshairName ();

			if (scr_timegraph->value)
				SCR_DebugGraph (cls.frametime*300, 0xe7);

			if (scr_debuggraph->value || scr_timegraph->value || scr_netgraph->value)
				SCR_DrawDebugGraph ();

			SCR_DrawPause ();

			SCR_DrawFPS ();

			SCR_DrawConsole ();

			M_Draw ();

			SCR_DrawLoading ();
		}
	}
	{
		// the buffer swap, timed for the frame trace and the perf window (cl_main.c)
		double			t0 = CL_LagMs ();

		re.EndFrame();
		CL_LagPresent (t0);
	}
	scr_draw_depth--;
}
