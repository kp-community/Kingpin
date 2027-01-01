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
#define KPLOG_AREA	LA_CLIENT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <ctype.h>
#include "client.h"
#include "../client/qmenu.h"
#include "cl_srvlist.h"
#include "cl_sys.h"

/*
Menu scale (menusize, 0 = automatic): the menus are laid out and drawn in a virtual screen of
width/s x height/s (re.Set2DScale, as for the HUD), so M_VW/M_VH are the menu's screen size. The Kingpin menus have
no mouse cursor (keyboard only), so there is nothing to hit-test. 3D viewports (player setup) are in real pixels.
*/
int M_VW (void)
{
	float	s = SCR_MenuScale ();

	if (s <= 1.0f)
		return viddef.width;
	return (int)(viddef.width / s);
}

int M_VH (void)
{
	float	s = SCR_MenuScale ();

	if (s <= 1.0f)
		return viddef.height;
	return (int)(viddef.height / s);
}


static int	m_main_cursor;

#define NUM_CURSOR_FRAMES 15

static char *menu_in_sound		= "misc/menu1.wav";
static char *menu_move_sound	= "misc/menu1.wav";
static char *menu_out_sound		= "misc/menu1.wav";
// in, move, out (all "misc/menu1.wav" in the original game), then this one, played when the last menu closes
static char *menu_exit_sound	= "misc/menu3.wav";
char	*main_menu_amb_sound = "misc/menuamb.wav";

void M_Menu_Main_f (void);
	void M_Menu_Game_f (void);
		void M_Menu_LoadGame_f (void);
		void M_Menu_SaveGame_f (void);
		void M_Menu_PlayerConfig_f (void);
			void M_Menu_DownloadOptions_f (void);
		void M_Menu_Credits_f( void );
/* Quake II's download-options menu is gone in Kingpin; its M_Menu_DownloadOptions_f
   prototype in this block survived. */
	void M_Menu_Multiplayer_f( void );
		void M_Menu_JoinServer_f (void);
			void M_Menu_AddressBook_f( void );
		void M_Menu_StartServer_f (void);
			void M_Menu_DMOptions_f (void);
			void DMOptionsFunc( void *self );
	void M_Menu_Video_f (void);
	void M_Menu_Options_f (void);
		void M_Menu_Keys_f (void);
	void M_Menu_Quit_f (void);

	void M_Menu_Credits( void );

qboolean	m_entersound;		// play after drawing a frame, so caching
								// won't disrupt the sound

//=============================================================================
/* Support Routines */

// each menu is a screen layer (kpscreen.h), registered when it is first opened
typedef struct
{
	void		(*draw) (void);
	const char	*(*key) (int k);
	int			handle;
} menulayer_t;

static menulayer_t	m_menus[KP_MAX_UPSTREAM_LAYERS];
static int			m_nummenus;

static void M_LayerDrawing (void *user, const kpscreen_t *screen);
static int M_KeyPressed (void *user, int key, int repeat);
static void M_LayerPopped (void *user);

static const kpscreenlayer_t	m_layer = { KPSCREENLAYER_INIT, .LayerDrawing = M_LayerDrawing, .KeyPressed = M_KeyPressed,
	.LayerPopped = M_LayerPopped };

// the menu on top of the stack, NULL when the top is not a menu or the stack is empty
static const menulayer_t *M_TopMenu (void)
{
	int		i, top = KP_ScreenLayerTop ();

	for (i = 0; i < m_nummenus; i++)
	{
		if (m_menus[i].handle == top)
			return &m_menus[i];
	}
	return NULL;
}

// whether the menu drawn by draw is on the stack, under other menus or not; with draw NULL, whether any menu is (a
// module's layer may be over it, or left once the menus are closed)
static qboolean M_MenuStacked (void (*draw) (void))
{
	int		i;

	for (i = 0; i < m_nummenus; i++)
	{
		if ((!draw || m_menus[i].draw == draw) && KP_ScreenLayerStacked (m_menus[i].handle))
			return true;
	}
	return false;
}

void M_Banner( char *name );	/* Kingpin's M_Banner draws nothing (empty body, defined after Multiplayer_MenuDraw) */

/* prototypes for functions defined after their first use */
static void PlayerSetupFunc( void *unused );
void JoinNetworkServerFunc( void *unused );
void StartNetworkServerFunc( void *unused );
void Multiplayer_MenuDraw (void);
static void Keys_MenuInit( void );
static void KeyCursorDrawFunc( menuframework_s *menu );
static void DrawKeyBindingFunc( void *self );
static void M_FindKeysForCommand (char *command, int *twokeys);
static void Keys_MenuDraw (void);
static const char *Keys_MenuKey( int key );
static void M_UnbindCommand (char *command);
static void KeyBindingFunc( void *self );
void NoviceGameFunc( void *data );
static void StartGame( void );
void EasyGameFunc( void *data );
void MediumGameFunc( void *data );
void HardGameFunc( void *data );
void RealGameFunc( void *data );
void LoadGameFunc( void *unused );
void SaveGameFunc( void *unused );
void CreditsFunc( void *unused );
static void DMFlagCallback( void *self );
static qboolean PlayerConfig_ScanDirectories( void );
static void FreeFileList( char **list, int n );
static int pmicmpfnc( const void *_a, const void *_b );
static const char *M_MenuName (void (*draw) (void));

void M_PushMenu ( void (*draw) (void), const char *(*key) (int k) )
{
	menulayer_t	*m;
	int		i;

	for (i = 0; i < m_nummenus && (m_menus[i].draw != draw || m_menus[i].key != key); i++)
		;
	m = &m_menus[i];
	if (i == m_nummenus)
	{
		if (m_nummenus == KP_MAX_UPSTREAM_LAYERS)
		{
			Com_Printf ("M_PushMenu: more than %i menus, this one is not opened\n", KP_MAX_UPSTREAM_LAYERS);
			return;
		}
		m->draw = draw;
		m->key = key;
		m->handle = KP_ScreenLayerAddUpstream (&m_layer, m);
		if (!m->handle)
			return;
		KP_ScreenLayerName (m->handle, M_MenuName (draw));
		m_nummenus++;
	}

	// a menu already open drops back to its level, so hotkeys do not stack menus
	if (!KP_ScreenLayerPush (m->handle, KP_POINTER_GAME))
		return;

	if (Cvar_VariableValue ("maxclients") == 1 
		&& Com_ServerState ())
		Cvar_Set ("paused", "1");

	m_entersound = true;
}

/*
M_LayerPopped

A menu left the stack, by whatever route (closed, or taken off by a module's layer pushed below it): once no menu is
left on it, the main menu no longer covers the screen and the game it paused goes on
*/
static void M_LayerPopped (void *user)
{
	if (M_MenuStacked (NULL))
		return;
	m_mainmenu_active = 0;
	Cvar_Set ("paused", "0");
}

/*
M_ForceMenuOff

As in MonkeyHarris's community patch, the menu on screen gets its escape key first (so it can apply or write what it holds,
as the player setup and options menus do), and the leave sound plays when the enter sound has not been played yet. Every
layer that takes input leaves the stack, modules' included; game-mode layers stay (a disconnect removes them).
*/
void M_ForceMenuOff (void)
{
	const menulayer_t	*top = M_TopMenu ();

	m_mainmenu_active = 0;
	if (top)
	{
		top->key (K_ESCAPE);
		if (m_entersound)
			S_StartLocalSound( menu_exit_sound );
	}
	KP_ScreenLayersClear (false);
	cls.key_dest = key_game;	// the one write out of key_menu outside kpscreen.c: after the layers are cleared
	Key_ClearStates ();
	Cvar_Set ("paused", "0");
}

void M_PopMenu (void)
{
	S_StartLocalSound( menu_out_sound );
	if (KP_ScreenLayerDepth () < 1)
		Com_Error (ERR_FATAL, "M_PopMenu: depth < 1");
	KP_ScreenLayerPop (KP_ScreenLayerTop ());

	if (!M_MenuStacked (NULL))
	{
		if (cls.key_dest != key_menu)
			M_ForceMenuOff ();
		S_StartLocalSound( menu_exit_sound );
	}
}


const char *Default_MenuKey( menuframework_s *m, int key )
{
	const char *sound = NULL;
	menucommon_s *item;

	if ( m )
	{
		if ( ( item = Menu_ItemAtCursor( m ) ) != 0 )
		{
			if ( item->type == MTYPE_FIELD )
			{
				if ( Field_Key( ( menufield_s * ) item, key ) )
					return NULL;
			}
		}
	}

	switch ( key )
	{
	case K_ESCAPE:
		M_PopMenu();
		return menu_out_sound;
	case K_KP_UPARROW:
	case K_UPARROW:
		if ( m )
		{
			m->cursor--;
			Menu_AdjustCursor( m, -1 );
			sound = menu_move_sound;
		}
		break;
	case K_TAB:
		if ( m )
		{
			m->cursor++;
			Menu_AdjustCursor( m, 1 );
			sound = menu_move_sound;
		}
		break;
	case K_KP_DOWNARROW:
	case K_DOWNARROW:
		if ( m )
		{
			m->cursor++;
			Menu_AdjustCursor( m, 1 );
			sound = menu_move_sound;
		}
		break;
	case K_KP_LEFTARROW:
	case K_LEFTARROW:
		if ( m )
		{
			Menu_SlideItem( m, -1 );
			sound = menu_move_sound;
		}
		break;
	case K_KP_RIGHTARROW:
	case K_RIGHTARROW:
		if ( m )
		{
			Menu_SlideItem( m, 1 );
			sound = menu_move_sound;
		}
		break;

	case K_MOUSE1:
	case K_MOUSE2:
	case K_MOUSE3:
	case K_JOY1:
	case K_JOY2:
	case K_JOY3:
	case K_JOY4:
	case K_AUX1:
	case K_AUX2:
	case K_AUX3:
	case K_AUX4:
	case K_AUX5:
	case K_AUX6:
	case K_AUX7:
	case K_AUX8:
	case K_AUX9:
	case K_AUX10:
	case K_AUX11:
	case K_AUX12:
	case K_AUX13:
	case K_AUX14:
	case K_AUX15:
	case K_AUX16:
	case K_AUX17:
	case K_AUX18:
	case K_AUX19:
	case K_AUX20:
	case K_AUX21:
	case K_AUX22:
	case K_AUX23:
	case K_AUX24:
	case K_AUX25:
	case K_AUX26:
	case K_AUX27:
	case K_AUX28:
	case K_AUX29:
	case K_AUX30:
	case K_AUX31:
	case K_AUX32:
		
	case K_KP_ENTER:
	case K_ENTER:
		if ( m )
			Menu_SelectItem( m );
		sound = menu_move_sound;
		break;
	}

	return sound;
}

//=============================================================================

/*
================
M_DrawCharacter

Draws one solid graphics character
cx and cy are in 320*240 coordinates, and will be centered on
higher res screens.
================
*/
void M_DrawCharacter (int cx, int cy, int num)
{
	re.DrawChar ( cx + ((M_VW() - 320)>>1), cy + ((M_VH() - 240)>>1), num);
}

void M_Print (int cx, int cy, char *str)
{
	while (*str)
	{
		M_DrawCharacter (cx, cy, (*str)+128);
		str++;
		cx += 8;
	}
}

/* Kingpin 1.21 has no M_PrintWhite (Quake II defines it here). The declaration is kept. */
void M_PrintWhite (int cx, int cy, char *str);

/* Kingpin 1.21 has no M_DrawPic (Quake II defines it here). The declaration is kept. */
void M_DrawPic (int x, int y, char *pic);


/* Kingpin 1.21 has no M_DrawCursor (Quake II defines it here). The declaration is kept. */
void M_DrawCursor( int x, int y, int f );

/* Kingpin 1.21 has no M_DrawTextBox (Quake II defines it here). The declaration is kept. */
void M_DrawTextBox (int x, int y, int width, int lines);

		
/*
=======================================================================

MAIN MENU

=======================================================================
*/
#define	MAIN_ITEMS	5


/* the main menu items (name, x, y at 640x480, animation frame), 0-terminated; frames 0..11 map to a pic suffix */
typedef struct
{
	char	*name;
	int		x, y;
	char	frame;
} main_item_t;
main_item_t	main_menu_items[] = {
	{"m_game", 108, 65, 0},
	{"m_gang", 64, 105, 0},
	{"m_option", 56, 155, 0},
	{"m_visuals", 100, 201, 0},
	{"m_exit", 98, 237, 0},
	{NULL, 0, 0, 0}
};
static int main_menu_snd_time = 0;
static int main_menu_anim_time = 0;
void M_Main_Draw (void)
{
	int		w, h;
	float	sx, sy;
	int		i, now;
	char	buf[80];
	int		jitter = 0;
	int		tick = 0;
	char	*suffix[12] = { "", "", "", "", "", "2", "2", "2", "2", "2", "3", "3" };

	sx = M_VW() * 0.0015625f;
	sy = M_VH() * 0.0020833334f;
	m_mainmenu_active = 1;
	now = Sys_Milliseconds ();

		if (!main_menu_snd_time || now >= main_menu_snd_time)
	{
		S_StartLocalSound (main_menu_amb_sound);
		main_menu_snd_time = now + 500;
	}
	if (!main_menu_anim_time || now >= main_menu_anim_time)
	{
		tick = 1;
		main_menu_anim_time = now + 25;
	}
	if ((Q_rand () & 31) == 22)
		jitter = 1;

	re.DrawStretchPic (0, 0, M_VW(), M_VH(), "/pics/backround.tga");

	re.DrawGetPicSize( &w, &h, "/pics/main.tga");
	re.DrawStretchPic (0, 0, (int)(w * sx), (int)(h * sy), "/pics/main.tga");

	re.DrawGetPicSize (&w, &h, "/pics/kingpin.tga");
	re.DrawStretchPicAlpha ((int)(sx * 373), (int)(sy * 349), (int)(w * sx), (int)(h * sy), "/pics/kingpin.tga", 1);

	for (i = 0; main_menu_items[i].name; i++)
	{
		if (i != m_main_cursor && main_menu_items[i].frame)
		{
			strcpy (buf, "/pics/");
			strcat (buf, main_menu_items[i].name);
			strcat (buf, suffix[(int)main_menu_items[i].frame]);
			strcat (buf, ".tga");
			re.DrawGetPicSize (&w, &h, buf);
			re.DrawStretchPicAlpha ((int)(main_menu_items[i].x * sx), (int)(main_menu_items[i].y * sy), (int)(w * sx), (int)(h * sy), buf, 1);
			if (tick && main_menu_items[i].frame)
				main_menu_items[i].frame--;
		}
	}

	if (tick && main_menu_items[m_main_cursor].frame < 11)
		main_menu_items[m_main_cursor].frame++;

	strcpy (buf, "/pics/");
	strcat (buf, main_menu_items[m_main_cursor].name);
	strcat (buf, suffix[(int)main_menu_items[m_main_cursor].frame]);
	strcat (buf, ".tga");
	re.DrawGetPicSize (&w, &h, buf);
	re.DrawStretchPicAlpha ((int)(main_menu_items[m_main_cursor].x * sx) + jitter*2, (int)(main_menu_items[m_main_cursor].y * sy) + jitter*2, (int)(w * sx), (int)(h * sy), buf, 1);
}


const char *M_Main_Key (int key)
{
	const char *sound = menu_move_sound;

	switch (key)
	{
	case K_ESCAPE:
		M_PopMenu ();
		break;

	case K_KP_DOWNARROW:
	case K_DOWNARROW:
		if (++m_main_cursor >= MAIN_ITEMS)
			m_main_cursor = 0;
		return sound;

	case K_KP_UPARROW:
	case K_UPARROW:
		if (--m_main_cursor < 0)
			m_main_cursor = MAIN_ITEMS - 1;
		return sound;

	case K_KP_ENTER:
	case K_ENTER:
		m_entersound = true;

		switch (m_main_cursor)
		{
		case 0:
			M_Menu_Game_f ();
			break;

		case 1:
			M_Menu_Multiplayer_f();
			break;

		case 2:
			M_Menu_Options_f ();
			break;

		case 3:
			M_Menu_Video_f ();
			break;

		case 4:
			M_Menu_Quit_f ();
			break;
		}
	}

	return NULL;
}


void M_Menu_Main_f (void)
{
	M_PushMenu (M_Main_Draw, M_Main_Key);
}

/*
=======================================================================

MULTIPLAYER MENU

=======================================================================
*/
static menuframework_s	s_multiplayer_menu;
static menuaction_s		s_join_network_server_action;
static menuaction_s		s_start_network_server_action;
static menuaction_s		s_player_setup_action;

void Multiplayer_MenuInit( void )
{
	s_multiplayer_menu.x = M_VW() * 0.50 - 64;
	s_multiplayer_menu.nitems = 0;
	s_multiplayer_menu.xoffset = 0;
	s_multiplayer_menu.yoffset = 15;

	s_join_network_server_action.generic.type	= MTYPE_ACTION;
	s_join_network_server_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_join_network_server_action.generic.x		= 0;
	s_join_network_server_action.generic.y		= 0;
	s_join_network_server_action.generic.name	= " join network server";
	s_join_network_server_action.generic.callback = JoinNetworkServerFunc;

	s_start_network_server_action.generic.type	= MTYPE_ACTION;
	s_start_network_server_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_start_network_server_action.generic.x		= 0;
	s_start_network_server_action.generic.y		= 10;
	s_start_network_server_action.generic.name	= " start network server";
	s_start_network_server_action.generic.callback = StartNetworkServerFunc;

	s_player_setup_action.generic.type	= MTYPE_ACTION;
	s_player_setup_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_player_setup_action.generic.x		= 0;
	s_player_setup_action.generic.y		= 20;
	s_player_setup_action.generic.name	= " player setup";
	s_player_setup_action.generic.callback = PlayerSetupFunc;

	Menu_AddItem( &s_multiplayer_menu, ( void * ) &s_join_network_server_action );
	Menu_AddItem( &s_multiplayer_menu, ( void * ) &s_start_network_server_action );
	Menu_AddItem( &s_multiplayer_menu, ( void * ) &s_player_setup_action );

	Menu_SetStatusBar( &s_multiplayer_menu, NULL );

	Menu_Center( &s_multiplayer_menu );
}

/* PlayerSetupFunc: opens the player setup menu. */
static void PlayerSetupFunc( void *unused )
{
	M_Menu_PlayerConfig_f();
}

void JoinNetworkServerFunc( void *unused )
{
	M_Menu_JoinServer_f();
}

void StartNetworkServerFunc( void *unused )
{
	M_Menu_StartServer_f ();
}

const char *Multiplayer_MenuKey( int key )
{
	return Default_MenuKey( &s_multiplayer_menu, key );
}

void M_Menu_Multiplayer_f( void )
{
	Multiplayer_MenuInit();
	M_PushMenu( Multiplayer_MenuDraw, Multiplayer_MenuKey );
}

void Multiplayer_MenuDraw (void)
{
	M_Banner( "m_banner_multiplayer" );

	Menu_AdjustCursor( &s_multiplayer_menu, 1 );
	Menu_Draw( &s_multiplayer_menu );
}

void M_Banner( char *name )
{
}

/* Quake II 3.19 code, kept as it is. */
void M_Menu_Keys_f (void)
{
	Keys_MenuInit();
	M_PushMenu( Keys_MenuDraw, Keys_MenuKey );
}

/*
=======================================================================

KEYS MENU

=======================================================================
*/
/* the actions and their order follow the community patch (p12): "chat" and "team chat" after the
orders, then the weapons (next / previous and the eight slots). "next weapon" was the second row in the original. An empty
command is an empty line.
*/
char *bindnames[][2] =
{
{"+attack", "attack"},
{"+forward", "walk forward"},
{"+back", "backpedal"},
{"+left", "turn left"},
{"+right", "turn right"},
{"+speed", "sneak"},
{"+moveleft", "step left"},
{"+moveright", "step right"},
{"+strafe", "sidestep"},
{"+lookup", "look up"},
{"+lookdown", "look down"},
{"centerview", "center view"},
{"+mlook", "mouse look"},
{"+klook", "keyboard look"},
{"+moveup", "up / jump"},
{"+movedown", "down / crouch"},
{"inven", "inventory"},
{"invuse", "use item"},
{"invdrop", "drop item"},
{"invprev", "prev notebook page"},
{"invnext", "next notebook page"},
{"cmd help", "notebook"},
{"+activate", "activate"},
{"holster", "holster"},
{"flashlight", "flashlight"},
{"hud", "hud"},
{"reload", "reload"},
{"", ""},
{"key1", "Positive / Follow"},
{"key2", "Give Special Orders"},
{"key3", "Negative /   Hold"},
{"messagemode", "chat"},
{"messagemode2", "team chat"},
{"", ""},
{"weapnext", "next weapon"},
{"weapprev", "previous weapon"},
{"use pipe", "pipe"},
{"use pistol", "pistol"},
{"use shotgun", "shotgun"},
{"use tommygun", "tommygun"},
{"use heavy machinegun", "heavy machinegun"},
{"use grenade launcher", "grenade launcher"},
{"use bazooka", "bazooka"},
{"use flamethrower", "flamethrower"},
{ 0, 0 }
};

#define NUM_BINDNAMES	( sizeof( bindnames ) / sizeof( bindnames[0] ) - 1 )

int				keys_cursor;
static int		bind_grab;
static int		keys_pitch = 10;		// line pitch: 10 as the community patch, 9 (the original) when the screen is too low for 10

static menuframework_s	s_keys_menu;
static menuaction_s		s_keys_actions[NUM_BINDNAMES];
static menuseparator_s	s_keys_blanklines[NUM_BINDNAMES];

// the lines modules added (kpscreen.h), after one empty line, as the menu's own copies: line NUM_BINDNAMES + j is the
// j-th of them
static kpcontrolline_t	s_keys_module[KP_MAX_CONTROLS];
static menuaction_s		s_keys_module_actions[KP_MAX_CONTROLS];
static menuseparator_s	s_keys_module_gap;
static int				s_keys_module_count;

// with more lines than fit above the status bar (at 640x480 upstream's and 7 of the module's), the menu scrolls: the
// menu's first and nshown are the window, and its y is s_keys_top less the rows above the window
static int				s_keys_top;		// the menu's y when it is built
static int				s_keys_rows;	// the lines that fit above the status bar

_Static_assert( NUM_BINDNAMES + 1 + KP_MAX_CONTROLS <= MAXMENUITEMS, "the controls menu's lines fit a menu" );

// the command that keys are bound to on a line
static char *M_LineCommand( int index )
{
	return index < (int)NUM_BINDNAMES ? bindnames[index][0] : s_keys_module[index - NUM_BINDNAMES].command;
}

// whether keys may be bound or cleared on a line: a module's line only while the module's control is registered
static qboolean M_LineListed( int index )
{
	return index < (int)NUM_BINDNAMES || KP_ControlListed( s_keys_module[index - NUM_BINDNAMES].handle );
}

// an empty line at row
static void Keys_AddGap( menuseparator_s *s, int row )
{
	memset( s, 0, sizeof( *s ) );
	s->generic.type = MTYPE_SEPARATOR;
	s->generic.y = row * keys_pitch;
	Menu_AddItem( &s_keys_menu, ( void * ) s );
}

// a line at row that binds keys to the command of line (M_LineCommand)
static void Keys_AddLine( menuaction_s *a, int line, int row, const char *name )
{
	memset( a, 0, sizeof( *a ) );
	a->generic.type	= MTYPE_ACTION;
	a->generic.flags	= QMF_GRAYED;
	a->generic.y		= row * keys_pitch;
	a->generic.ownerdraw = DrawKeyBindingFunc;
	a->generic.localdata[0] = line;
	a->generic.name	= name;
	Menu_AddItem( &s_keys_menu, ( void * ) a );
}

static void Keys_AddModuleLines( void )
{
	int j;

	for ( j = 0; j < KP_MAX_CONTROLS && KP_ControlLine( j, &s_keys_module[j] ); j++ )
		;
	s_keys_module_count = j;
	if ( !s_keys_module_count )
		return;

	Keys_AddGap( &s_keys_module_gap, NUM_BINDNAMES );
	for ( j = 0; j < s_keys_module_count; j++ )
		Keys_AddLine( &s_keys_module_actions[j], NUM_BINDNAMES + j, NUM_BINDNAMES + 1 + j, s_keys_module[j].label );
}

// whether the lines scroll: a module added a line and they do not fit above the status bar
static qboolean Keys_Scrolls( void )
{
	return s_keys_module_count && s_keys_menu.nitems > s_keys_rows;
}

// the window of lines shown: all of them when they fit or no module added a line, else the cursor's line and the
// window (a whole screen of lines, or fewer at the end) around it
static void Keys_Window( void )
{
	menuframework_s *m = &s_keys_menu;

	if ( !Keys_Scrolls() )
	{
		m->first = m->nshown = 0;
		m->y = s_keys_top;
		return;
	}

	if ( m->cursor < m->first )
		m->first = m->cursor;
	else if ( m->cursor >= m->first + s_keys_rows )
		m->first = m->cursor - s_keys_rows + 1;
	if ( m->first > m->nitems - s_keys_rows )
		m->first = m->nitems - s_keys_rows;
	if ( m->first < 0 )
		m->first = 0;
	m->nshown = s_keys_rows;
	m->y = s_keys_top - m->first * keys_pitch;
}

// how far a key moves the cursor when the lines scroll, 0 for any other key
static int Keys_ScrollStep( int key )
{
	switch ( key )
	{
	case K_KP_PGUP:
	case K_PGUP:
		return 1 - s_keys_rows;
	case K_KP_PGDN:
	case K_PGDN:
		return s_keys_rows - 1;
	case K_KP_HOME:
	case K_HOME:
		return -s_keys_menu.nitems;
	case K_KP_END:
	case K_END:
		return s_keys_menu.nitems;
	case K_MWHEELUP:
		return -MENU_WHEEL_LINES;
	case K_MWHEELDOWN:
		return MENU_WHEEL_LINES;
	}
	return 0;
}

// the keys that move the cursor by more than a line when the lines scroll: false for any other key, or when the lines
// fit. A step that ends on an empty line goes on in its direction.
static qboolean Keys_Scroll( int key )
{
	menuframework_s *m = &s_keys_menu;
	int step, old = m->cursor;

	if ( !Keys_Scrolls() )
		return false;
	step = Keys_ScrollStep( key );
	if ( !step )
		return false;

	Keys_Window();		// first as the cursor has it, before the step (other keys may have moved it)
	m->first += step;
	m->cursor += step;
	if ( m->cursor < 0 )
		m->cursor = 0;
	if ( m->cursor > m->nitems - 1 )
		m->cursor = m->nitems - 1;
	Menu_AdjustCursor( m, step < 0 ? -1 : 1 );
	Keys_Window();
	return m->cursor != old;
}

static void Keys_MenuInit( void )
{
	int i;

	keys_pitch = M_VH() >= 560 ? 10 : 9;

	s_keys_menu.x = M_VW() * 0.50;
	s_keys_menu.nitems = 0;
	s_keys_menu.cursordraw = KeyCursorDrawFunc;
	s_keys_menu.xoffset = 10;
	s_keys_menu.yoffset = -30;

	for ( i = 0; i < (int)NUM_BINDNAMES; i++ )
	{
		if ( !bindnames[i][0][0] )
			Keys_AddGap( &s_keys_blanklines[i], i );
		else
			Keys_AddLine( &s_keys_actions[i], i, i, bindnames[i][1] );
	}
	Keys_AddModuleLines();

	// fewer lines than when it was last open: the cursor stays on a line
	if ( s_keys_menu.cursor >= s_keys_menu.nitems )
		s_keys_menu.cursor = s_keys_menu.nitems - 1;
	Menu_AdjustCursor( &s_keys_menu, 1 );

	Menu_SetStatusBar( &s_keys_menu, "enter to change, backspace to clear" );
	Menu_Center( &s_keys_menu );

	s_keys_top = s_keys_menu.y;
	s_keys_rows = ( Menu_StatusBarTop() - s_keys_top ) / keys_pitch;
	Keys_Window();
}

static void KeyCursorDrawFunc( menuframework_s *menu )
{
	if ( bind_grab )
		re.DrawChar( M_VW() / 5 + menu->x, menu->y + menu->cursor * keys_pitch, '=' );
	else
		re.DrawChar( M_VW() / 5 + menu->x, menu->y + menu->cursor * keys_pitch, 12 + ( ( int ) ( Sys_Milliseconds() / 250 ) & 1 ) );
}

static void DrawKeyBindingFunc( void *self )
{
	int keys[2];
	menuaction_s *a = ( menuaction_s * ) self;

	M_FindKeysForCommand( M_LineCommand( a->generic.localdata[0] ), keys);
		
	if (keys[0] == -1)
	{
		Menu_DrawString( a->generic.x + a->generic.parent->x + 16, a->generic.y + a->generic.parent->y, "???" );
	}
	else
	{
		int x;
		const char *name;

		name = Key_KeynumToString (keys[0]);

		Menu_DrawString( a->generic.x + a->generic.parent->x + 16, a->generic.y + a->generic.parent->y, name );

		x = strlen(name) * 8;

		if (keys[1] != -1)
		{
			Menu_DrawString( a->generic.x + a->generic.parent->x + 24 + x, a->generic.y + a->generic.parent->y, "or" );
			Menu_DrawString( a->generic.x + a->generic.parent->x + 48 + x, a->generic.y + a->generic.parent->y, Key_KeynumToString (keys[1]) );
		}
	}
}

static void M_FindKeysForCommand (char *command, int *twokeys)
{
	int		count;
	int		j;
	char	*b;

	twokeys[0] = twokeys[1] = -1;
	count = 0;

	for (j=0 ; j<256 ; j++)
	{
		b = keybindings[j];
		if (!b)
			continue;
		if (!Q_stricmp (b, command) )		// the whole command (the original compared a prefix, so "messagemode" found "messagemode2")
		{
			twokeys[count] = j;
			count++;
			if (count == 2)
				break;
		}
	}
}

// where the status bar's text ends on the screen, centred as Menu_DrawStatusBar puts it
static int Keys_StatusEnd( void )
{
	int l = s_keys_menu.statusbar ? (int)strlen( s_keys_menu.statusbar ) : 0;

	return ( M_VW() / 16 - l / 2 ) * 8 + l * 8 + M_VW() / 5;
}

static void Keys_MenuDraw (void)
{
	Menu_AdjustCursor( &s_keys_menu, 1 );
	Keys_Window();
	Menu_Draw( &s_keys_menu );

	// lines hidden above and below, at the right end of the status bar (the version is at its left end), after
	// Menu_Draw, whose fill would cover them; left out where the centred status text would reach them (a menu narrower
	// than about 610). Menu_DrawChar adds M_VW() / 5 to x.
	if ( s_keys_menu.nshown && Keys_StatusEnd() <= M_VW() - 32 )
	{
		int x = M_VW() - M_VW() / 5;

		if ( s_keys_menu.first > 0 )
			Menu_DrawString( x - 32, Menu_StatusBarTop(), "^" );
		if ( s_keys_menu.first + s_keys_menu.nshown < s_keys_menu.nitems )
			Menu_DrawString( x - 16, Menu_StatusBarTop(), "v" );
	}
}

static const char *Keys_MenuKey( int key )
{
	menuaction_s *item = ( menuaction_s * ) Menu_ItemAtCursor( &s_keys_menu );

	if ( bind_grab )
	{	
		if ( key != K_ESCAPE && key != '`' && M_LineListed( item->generic.localdata[0] ) )
		{
			char cmd[1024];
			char *command = M_LineCommand( item->generic.localdata[0] );

			// the new key replaces the command's old keys (as in MonkeyHarris's community patch)
			M_UnbindCommand( command );
			Com_sprintf (cmd, sizeof(cmd), "bind \"%s\" \"%s\"\n", Key_KeynumToString(key), command);
			Cbuf_InsertText (cmd);
		}
		
		Menu_SetStatusBar( &s_keys_menu, "enter to change, backspace to clear" );
		bind_grab = false;
		return menu_out_sound;
	}

	switch ( key )
	{
	case K_KP_ENTER:
	case K_ENTER:
		if ( !M_LineListed( item->generic.localdata[0] ) )
			return NULL;		// a control removed while the menu is open
		KeyBindingFunc( item );
		return menu_in_sound;
	case K_BACKSPACE:		// delete bindings
	case K_DEL:				// delete bindings
	case K_KP_DEL:
		if ( M_LineListed( item->generic.localdata[0] ) )
			M_UnbindCommand( M_LineCommand( item->generic.localdata[0] ) );
		return menu_out_sound;
	default:
		if ( Keys_Scroll( key ) )
			return menu_move_sound;
		return Default_MenuKey( &s_keys_menu, key );
	}
}

static void M_UnbindCommand (char *command)
{
	int		j;
	char	*b;

	for (j=0 ; j<256 ; j++)
	{
		b = keybindings[j];
		if (!b)
			continue;
		if (!Q_stricmp (b, command) )		// the whole command, as M_FindKeysForCommand
			Key_SetBinding (j, "");
	}
}

static void KeyBindingFunc( void *unused )
{
	bind_grab = true;

	Menu_SetStatusBar( &s_keys_menu, "press a key or button for this action" );
}


/*
=======================================================================

OPTIONS MENU (the controls menu of Quake II)

the items and their order follow the community patch (p12, v1.21p12.0.3), from its screenshots.
The original items p12 dropped (sound quality, sound compatibility, props,
reset defaults) are gone from the menu; their cvars stay (console). Fireworks, blood time and directional lighting moved
to the video menu, as in p12. Every item writes its cvar only when it is changed, so opening the menu never rounds a
value that has no entry (a value from the console shows as the nearest entry).
Not built yet (a later batch): reverb, buffer / delay, raw mouse input, auto-redownload.
=======================================================================
*/

static menuframework_s	s_options_menu;
static menuaction_s		s_options_customize_options_action;
static menuaction_s		s_options_console_action;
static menuslider_s		s_options_sfxvolume_slider;
static menulist_s		s_options_cdvolume_box;
static menulist_s		s_options_focus_box;			// s_focus
static menulist_s		s_options_models_box;			// s_models
static menuslider_s		s_options_sensitivity_slider;
static menulist_s		s_options_invertmouse_box;
static menulist_s		s_options_freelook_box;
static menulist_s		s_options_lookspring_box;
static menulist_s		s_options_lookstrafe_box;
static menulist_s		s_options_alwaysrun_box;
static menulist_s		s_options_joystick_box;
static menulist_s		s_options_crosshair_box;
static menulist_s		s_options_chsize_box;			// crosshairsize
static menulist_s		s_options_chcolor_box;			// crosshaircolor
static menulist_s		s_options_chnames_box;			// crosshairnames
static menulist_s		s_options_hudtalk_box;
static menulist_s		s_options_hudguys_box;
static menulist_s		s_options_cl_captions_box;
static menuslider_s		s_options_conbright_slider;		// con_brightness
static menuslider_s		s_options_conalpha_slider;		// con_alpha
static menulist_s		s_options_conscale_box;			// con_scale
static menulist_s		s_options_conwidth_box;			// con_maxwidth
static menulist_s		s_options_notify_box;			// con_notifylines
static menulist_s		s_options_chatlines_box;		// cl_chatlines
static menulist_s		s_options_old_chat_box;
static menulist_s		s_options_shotfmt_box;			// screenshot_quality / screenshot_format
static menulist_s		s_options_shotname_box;			// screenshot_name
static menulist_s		s_options_cpusleep_box;			// cpusleep
static menulist_s		s_alt_tab_list;					// win_allowalttab
static menulist_s		s_options_f12quit_box;			// win_f12quit

static int				s_options_y;

// the lines modules added (kpscreen.h): the menu's own copies, filled when it is built
static kpentryline_t	s_options_entries[KP_MAX_MENU_ENTRIES];
static menuaction_s		s_options_entry_actions[KP_MAX_MENU_ENTRIES];

static int			s_crosshair_count;						// SCR_CrosshairCount() when the menu was built
static char			crosshair_numbers[MAX_CROSSHAIRS + 1][4];
static const char	*crosshair_names[MAX_CROSSHAIRS + 2];	// "none", the numbers, 0

// the crosshair colour list (as MonkeyHarris's community patch): each entry's crosshaircolor value, then "custom" for
// a value that is none of these, which stays as it is until another entry is chosen
static char			*s_chcolor_values[] = { "0", "999", "900", "090", "009", "990", "909", "099", "090-900", "999-900" };
#define	CHCOLOR_PRESETS	( sizeof( s_chcolor_values ) / sizeof( s_chcolor_values[0] ) )
static const char	*s_chcolor_names[CHCOLOR_PRESETS + 2] =
	{ "original", "white", "red", "green", "blue", "yellow", "magenta", "cyan", "health", "health2", 0, 0 };
static char			s_chcolor_custom[16];			// the crosshaircolor value when the menu was built, if it is not a preset

static const float	s_chsize_values[] = { 1, 1.5f, 2, 2.5f, 3, 4 };
static const float	s_conscale_values[] = { 0, 1, 1.125f, 1.25f, 1.375f, 1.5f, 1.625f, 1.75f, 1.875f, 2 };
static const float	s_conwidth_values[] = { 0, 40, 60, 80, 100, 120, 126, 160 };
static const float	s_chatlines_values[] = { 4, 5, 6, 8, 10, 12, 16 };
static const int	s_shot_quality[] = { 0, 0, 100, 95, 90, 85 };		// png, targa, then JPEG qualities

// the entry of v[0..n-1] nearest x (display only: the cvar is not changed)
static int M_NearestIndex (const float *v, int n, float x)
{
	int i, best = 0;

	for ( i = 1; i < n; i++ )
		if ( fabs( v[i] - x ) < fabs( v[best] - x ) )
			best = i;
	return best;
}

// places the next item s_options_y below the previous one (gap: an empty line first) and adds it
static void Options_Add( void *item, qboolean gap )
{
	menucommon_s *c = ( menucommon_s * ) item;

	if ( gap && s_options_menu.nitems )
		s_options_y += 10;
	c->x = 0;
	c->y = s_options_y;
	s_options_y += 10;
	Menu_AddItem( &s_options_menu, item );
}

static void Options_Action( menuaction_s *a, const char *name, void (*callback)( void * ) )
{
	a->generic.type = MTYPE_ACTION;
	a->generic.name = name;
	a->generic.callback = callback;
}

// a module's line chosen: its layer goes over this menu (nothing happens when the line has been removed since)
static void ModuleEntryFunc( void *self )
{
	KP_MenuEntryPush( ( ( menuaction_s * ) self )->generic.localdata[0] );
}

// the modules' lines, after one empty line
static void Options_AddModuleEntries( void )
{
	int i;

	for ( i = 0; i < KP_MAX_MENU_ENTRIES && KP_MenuEntryLine( i, &s_options_entries[i] ); i++ )
	{
		menuaction_s *a = &s_options_entry_actions[i];

		memset( a, 0, sizeof( *a ) );
		Options_Action( a, s_options_entries[i].label, ModuleEntryFunc );
		a->generic.localdata[0] = s_options_entries[i].handle;
		Options_Add( a, i == 0 );
	}
}

static void Options_List( menulist_s *l, const char *name, const char **names, void (*callback)( void * ) )
{
	l->generic.type = MTYPE_SPINCONTROL;
	l->generic.name = name;
	l->generic.callback = callback;
	l->itemnames = names;
}

static void Options_Slider( menuslider_s *s, const char *name, float min, float max, void (*callback)( void * ) )
{
	s->generic.type = MTYPE_SLIDER;
	s->generic.name = name;
	s->generic.callback = callback;
	s->minvalue = min;
	s->maxvalue = max;
}

static float ClampCvar( float min, float max, float value )
{
	if ( value < min ) return min;
	if ( value > max ) return max;
	return value;
}

static void UpdateVolumeFunc( void *unused )
{
	Cvar_SetValue( "s_volume", s_options_sfxvolume_slider.curvalue * 0.1f );
}

static void UpdateCDVolumeFunc( void *unused )
{
	Cvar_SetValue( "cd_nocd", !s_options_cdvolume_box.curvalue );
}

static void FocusFunc( void *unused )
{
	Cvar_SetValue( "s_focus", s_options_focus_box.curvalue );
}

static void ModelSoundsFunc( void *unused )
{
	Cvar_SetValue( "s_models", s_options_models_box.curvalue );
}

static void MouseSpeedFunc( void *unused )
{
	Cvar_SetValue( "sensitivity", s_options_sensitivity_slider.curvalue / 2.0F );
}

static void InvertMouseFunc( void *unused )
{
	Cvar_SetValue( "m_pitch", -m_pitch->value );
}

static void FreeLookFunc( void *unused )
{
	Cvar_SetValue( "freelook", s_options_freelook_box.curvalue );
}

/* LookspringFunc / LookstrafeFunc: Kingpin stores the cvar's own truth value (nonzero -> 1), not the list's curvalue */
static void LookspringFunc( void *unused )
{
	Cvar_SetValue( "lookspring", lookspring->value == 0 );
}

static void LookstrafeFunc( void *unused )
{
	Cvar_SetValue( "lookstrafe", lookstrafe->value == 0 );
}

static void AlwaysRunFunc( void *unused )
{
	Cvar_SetValue( "cl_run", s_options_alwaysrun_box.curvalue );
}

static void JoystickFunc( void *unused )
{
	Cvar_SetValue( "in_joystick", s_options_joystick_box.curvalue );
}

static void CrosshairFunc( void *unused )
{
	Cvar_SetValue( "crosshair", s_options_crosshair_box.curvalue );
}

static void CrosshairSizeFunc( void *unused )
{
	Cvar_SetValue( "crosshairsize", s_chsize_values[s_options_chsize_box.curvalue] );
}

// the list entry for a crosshaircolor value: a preset's own entry (the whole numbers 1 to 6 of the earlier versions show
// as the preset of the same colour), else "custom", which then keeps the value
static int M_CrosshairColorEntry( const char *value )
{
	static const int	numbers[7] = { 0, 1, 3, 4, 5, 6, 7 };		// 0 to 6 -> the list entry
	int		i;

	s_chcolor_names[CHCOLOR_PRESETS] = 0;
	for ( i = 0; i < (int)CHCOLOR_PRESETS; i++ )
		if ( !strcmp( value, s_chcolor_values[i] ) )
			return i;
	if ( !value[0] )
		return 0;
	if ( value[0] >= '0' && value[0] <= '6' && !value[1] )
		return numbers[value[0] - '0'];
	Com_sprintf( s_chcolor_custom, sizeof( s_chcolor_custom ), "%s", value );
	s_chcolor_names[CHCOLOR_PRESETS] = "custom";
	return CHCOLOR_PRESETS;
}

#ifdef _MSC_VER
#pragma optimize( "", off )
#endif
static void CrosshairColorFunc( void *unused )
{
	if ( s_options_chcolor_box.curvalue < (int)CHCOLOR_PRESETS )
		Cvar_Set( "crosshaircolor", s_chcolor_values[s_options_chcolor_box.curvalue] );
	else
		Cvar_Set( "crosshaircolor", s_chcolor_custom );
}
#ifdef _MSC_VER
#pragma optimize( "", on )
#endif

static void CrosshairNamesFunc( void *unused )
{
	Cvar_SetValue( "crosshairnames", s_options_chnames_box.curvalue );
}

static void HudTalkFunc( void *unused )
{
	Cvar_SetValue( "hudtalk", s_options_hudtalk_box.curvalue );
}

static void HudGuysFunc( void *unused )
{
	Cvar_SetValue( "hudguys", s_options_hudguys_box.curvalue );
}

/* the "captions" option callback */
static void CaptionsFunc( void *unused )
{
	Cvar_SetValue( "cl_captions", s_options_cl_captions_box.curvalue );
}

static void ConBrightnessFunc( void *unused )
{
	Cvar_SetValue( "con_brightness", s_options_conbright_slider.curvalue * 0.1f );
}

static void ConAlphaFunc( void *unused )
{
	Cvar_SetValue( "con_alpha", s_options_conalpha_slider.curvalue * 0.1f );
}

static void ConScaleFunc( void *unused )
{
	Cvar_SetValue( "con_scale", s_conscale_values[s_options_conscale_box.curvalue] );
}

static void ConWidthFunc( void *unused )
{
	Cvar_SetValue( "con_maxwidth", s_conwidth_values[s_options_conwidth_box.curvalue] );
}

static void NotifyLinesFunc( void *unused )
{
	Cvar_SetValue( "con_notifylines", s_options_notify_box.curvalue + 4 );
}

static void ChatLinesFunc( void *unused )
{
	Cvar_SetValue( "cl_chatlines", s_chatlines_values[s_options_chatlines_box.curvalue] );
}

static void OldChatFunc( void *unused )
{
	Cvar_SetValue( "cl_oldchat", s_options_old_chat_box.curvalue );
}

// png (our default, quality 0 and screenshot_format png), targa (quality 0, format tga), JPEG at 100 / 95 / 90 / 85
static void ScreenshotFormatFunc( void *unused )
{
	int i = s_options_shotfmt_box.curvalue;

	Cvar_SetValue( "screenshot_quality", s_shot_quality[i] );
	if ( i == 0 )
		Cvar_Set( "screenshot_format", "png" );
	else if ( i == 1 )
		Cvar_Set( "screenshot_format", "tga" );
}

static void ScreenshotNameFunc( void *unused )
{
	Cvar_SetValue( "screenshot_name", s_options_shotname_box.curvalue );
}

static void CpuSleepFunc( void *unused )
{
	Cvar_SetValue( "cpusleep", s_options_cpusleep_box.curvalue );
}

static void AllowAltTabFunc( void *unused )
{
	Cvar_SetValue( "win_allowalttab", s_alt_tab_list.curvalue );
}

static void F12QuitFunc( void *unused )
{
	Cvar_SetValue( "win_f12quit", s_options_f12quit_box.curvalue );
}

static void CustomizeControlsFunc( void *unused )
{
	M_Menu_Keys_f();
}

/* "go to console" (as the community patch: always offered; the original showed it only with developer set) */
static void ConsoleFunc( void *unused )
{
	/*
	** the proper way to do this is probably to have ToggleConsole_f accept a parameter
	*/
	if ( cl.attractloop )
	{
		Cbuf_AddText ("killserver\n");
		return;
	}

	Key_ClearTyping ();
	Con_ClearNotify ();

	M_ForceMenuOff ();
	cls.key_dest = key_console;
}

static void ControlsSetMenuItemValues( void )
{
	int i;

	s_options_sfxvolume_slider.curvalue		= Cvar_VariableValue( "s_volume" ) * 10;
	s_options_cdvolume_box.curvalue 		= !Cvar_VariableValue("cd_nocd");
	s_options_focus_box.curvalue			= Cvar_Get( "s_focus", "1", CVAR_ARCHIVE )->value != 0;
	s_options_models_box.curvalue			= Cvar_Get( "s_models", "1", CVAR_ARCHIVE )->value != 0;
	s_options_sensitivity_slider.curvalue	= ( sensitivity->value ) * 2;

	s_options_invertmouse_box.curvalue		= m_pitch->value < 0;

	Cvar_SetValue( "freelook", ClampCvar( 0, 1, freelook->value ) );
	s_options_freelook_box.curvalue			= freelook->value;

	Cvar_SetValue( "lookspring", ClampCvar( 0, 1, lookspring->value ) );
	s_options_lookspring_box.curvalue		= lookspring->value;

	Cvar_SetValue( "lookstrafe", ClampCvar( 0, 1, lookstrafe->value ) );
	s_options_lookstrafe_box.curvalue		= lookstrafe->value;

	Cvar_SetValue( "cl_run", ClampCvar( 0, 1, cl_run->value ) );
	s_options_alwaysrun_box.curvalue		= cl_run->value;

	Cvar_SetValue( "in_joystick", ClampCvar( 0, 1, in_joystick->value ) );
	s_options_joystick_box.curvalue		= in_joystick->value;

	i = (int)crosshair->value;		// a number with no picture shows as "none" (the cvar is not changed)
	s_options_crosshair_box.curvalue		= ( i < 0 || i > s_crosshair_count ) ? 0 : i;
	s_options_chsize_box.curvalue = M_NearestIndex( s_chsize_values, sizeof( s_chsize_values ) / sizeof( s_chsize_values[0] ),
		Cvar_Get( "crosshairsize", "1", CVAR_ARCHIVE )->value );
	s_options_chcolor_box.curvalue = M_CrosshairColorEntry( Cvar_Get( "crosshaircolor", "0", CVAR_ARCHIVE )->string );
	i = (int)Cvar_Get( "crosshairnames", "1", CVAR_ARCHIVE )->value;
	s_options_chnames_box.curvalue = ( i < 0 || i > 2 ) ? 2 : i;

	Cvar_SetValue( "hudtalk", ClampCvar( 0, 1, hudtalk->value ) );
	s_options_hudtalk_box.curvalue = hudtalk->value;

	Cvar_SetValue( "hudguys", ClampCvar( 0, 1, hudguys->value ) );
	s_options_hudguys_box.curvalue = hudguys->value;

	Cvar_SetValue( "cl_captions", ClampCvar( 0, 1, cl_captions->value ) );
	s_options_cl_captions_box.curvalue = cl_captions->value;

	s_options_conbright_slider.curvalue = Cvar_Get( "con_brightness", "1", CVAR_ARCHIVE )->value * 10;
	s_options_conalpha_slider.curvalue = Cvar_Get( "con_alpha", "1", CVAR_ARCHIVE )->value * 10;
	s_options_conscale_box.curvalue = M_NearestIndex( s_conscale_values, sizeof( s_conscale_values ) / sizeof( s_conscale_values[0] ),
		Cvar_Get( "con_scale", "0", CVAR_ARCHIVE )->value );
	s_options_conwidth_box.curvalue = M_NearestIndex( s_conwidth_values, sizeof( s_conwidth_values ) / sizeof( s_conwidth_values[0] ),
		Cvar_Get( "con_maxwidth", "126", CVAR_ARCHIVE )->value );
	i = (int)Cvar_Get( "con_notifylines", "4", CVAR_ARCHIVE )->value;
	s_options_notify_box.curvalue = i < 4 ? 0 : i > 10 ? 6 : i - 4;
	s_options_chatlines_box.curvalue = M_NearestIndex( s_chatlines_values, sizeof( s_chatlines_values ) / sizeof( s_chatlines_values[0] ),
		Cvar_Get( "cl_chatlines", "8", CVAR_ARCHIVE )->value );

	Cvar_SetValue( "cl_oldchat", ClampCvar( 0, 1, cl_oldchat->value ) );
	s_options_old_chat_box.curvalue = cl_oldchat->value;

	{
		// the renderer registers these at the first screenshot (gl_rmisc.c); the same defaults
		int		q = (int)Cvar_Get( "screenshot_quality", "95", CVAR_ARCHIVE )->value;
		cvar_t	*fmt = Cvar_Get( "screenshot_format", "png", CVAR_ARCHIVE );

		if ( q > 0 )
		{
			float jpeg[4] = { 100, 95, 90, 85 };

			s_options_shotfmt_box.curvalue = 2 + M_NearestIndex( jpeg, 4, (float)q );
		}
		else
			s_options_shotfmt_box.curvalue = !Q_stricmp( fmt->string, "tga" ) ? 1 : 0;
		s_options_shotname_box.curvalue = Cvar_Get( "screenshot_name", "0", CVAR_ARCHIVE )->value != 0;
	}

	s_options_cpusleep_box.curvalue = Cvar_Get( "cpusleep", "0", CVAR_ARCHIVE )->value != 0;
	s_alt_tab_list.curvalue = win_allowalttab->value != 0;
	s_options_f12quit_box.curvalue = Cvar_Get( "win_f12quit", "0", CVAR_ARCHIVE )->value != 0;
}

void Options_MenuInit( void )
{
	int i;

	static const char *cd_music_items[] = { "disabled", "enabled", 0 };
	static const char *yesno_names[] = { "no", "yes", 0 };
	static const char *chsize_names[] = { "1x", "1.5x", "2x", "2.5x", "3x", "4x", 0 };
	static const char *chnames_names[] = { "above", "below", "bottom", 0 };
	static const char *conscale_names[] = { "auto", "100%", "113%", "125%", "138%", "150%", "163%", "175%", "188%", "200%", 0 };
	static const char *conwidth_names[] = { "full", "40", "60", "80", "100", "120", "126", "160", 0 };
	static const char *notify_names[] = { "4", "5", "6", "7", "8", "9", "10", 0 };
	static const char *chatlines_names[] = { "4", "5", "6", "8", "10", "12", "16", 0 };
	static const char *shotfmt_names[] = { "png", "targa", "jpeg (100% qual)", "jpeg (95% qual)", "jpeg (90% qual)", "jpeg (85% qual)", 0 };
	static const char *shotname_names[] = { "default", "map name", 0 };

	Cvar_Get( "win_allowalttab", "1", CVAR_ARCHIVE );

	// the crosshairs: none, then 1, 2, ... for the pictures there are (as in MonkeyHarris's community patch)
	s_crosshair_count = SCR_CrosshairCount();
	crosshair_names[0] = "none";
	for ( i = 1; i <= s_crosshair_count; i++ )
	{
		Com_sprintf( crosshair_numbers[i], sizeof( crosshair_numbers[i] ), "%i", i );
		crosshair_names[i] = crosshair_numbers[i];
	}
	crosshair_names[i] = 0;

	s_options_menu.x = M_VW() / 2;
	s_options_menu.y = M_VH() / 2 - 58;
	s_options_menu.nitems = 0;
	s_options_menu.xoffset = 30;
	s_options_menu.yoffset = -15;
	s_options_y = 0;

	Options_Slider( &s_options_sfxvolume_slider, "effects volume", 0, 10, UpdateVolumeFunc );
	Options_List( &s_options_cdvolume_box, "CD music", cd_music_items, UpdateCDVolumeFunc );
	Options_List( &s_options_focus_box, "mute when inactive", yesno_names, FocusFunc );
	Options_List( &s_options_models_box, "custom model sounds", yesno_names, ModelSoundsFunc );

	Options_Slider( &s_options_sensitivity_slider, "mouse speed", 2, 22, MouseSpeedFunc );
	Options_List( &s_options_invertmouse_box, "invert mouse", yesno_names, InvertMouseFunc );
	Options_List( &s_options_freelook_box, "free look", yesno_names, FreeLookFunc );
	Options_List( &s_options_lookspring_box, "lookspring", yesno_names, LookspringFunc );
	Options_List( &s_options_lookstrafe_box, "lookstrafe", yesno_names, LookstrafeFunc );
	Options_List( &s_options_alwaysrun_box, "always run", yesno_names, AlwaysRunFunc );
	Options_List( &s_options_joystick_box, "use joystick", yesno_names, JoystickFunc );

	Options_List( &s_options_crosshair_box, "crosshair", crosshair_names, CrosshairFunc );
	Options_List( &s_options_chsize_box, "crosshair size", chsize_names, CrosshairSizeFunc );
	Options_List( &s_options_chcolor_box, "crosshair color", s_chcolor_names, CrosshairColorFunc );
	Options_List( &s_options_chnames_box, "crosshair names", chnames_names, CrosshairNamesFunc );

	Options_List( &s_options_hudtalk_box, "talk icons", yesno_names, HudTalkFunc );
	Options_List( &s_options_hudguys_box, "hire icons", yesno_names, HudGuysFunc );
	Options_List( &s_options_cl_captions_box, "captions", yesno_names, CaptionsFunc );

	Options_Slider( &s_options_conbright_slider, "console brightness", 0, 10, ConBrightnessFunc );
	Options_Slider( &s_options_conalpha_slider, "console opacity", 1, 10, ConAlphaFunc );
	Options_List( &s_options_conscale_box, "console font size", conscale_names, ConScaleFunc );
	Options_List( &s_options_conwidth_box, "console line width", conwidth_names, ConWidthFunc );
	Options_List( &s_options_notify_box, "notification lines", notify_names, NotifyLinesFunc );
	Options_List( &s_options_chatlines_box, "chat display lines", chatlines_names, ChatLinesFunc );
	Options_List( &s_options_old_chat_box, "old chat display", yesno_names, OldChatFunc );

	Options_List( &s_options_shotfmt_box, "screenshot format", shotfmt_names, ScreenshotFormatFunc );
	Options_List( &s_options_shotname_box, "screenshot naming", shotname_names, ScreenshotNameFunc );
	Options_List( &s_options_cpusleep_box, "lower cpu usage", yesno_names, CpuSleepFunc );
	Options_List( &s_alt_tab_list, "allow alt-tab/enter", yesno_names, AllowAltTabFunc );
	Options_List( &s_options_f12quit_box, "allow f12 to quit", yesno_names, F12QuitFunc );

	Options_Action( &s_options_customize_options_action, "customize controls", CustomizeControlsFunc );
	Options_Action( &s_options_console_action, "go to console", ConsoleFunc );

	ControlsSetMenuItemValues();

	Options_Add( &s_options_sfxvolume_slider, false );
	if ( !cl_parental_lock->value )		// the CD music item is hidden by the parental lock (as the original)
		Options_Add( &s_options_cdvolume_box, false );
	Options_Add( &s_options_focus_box, false );
	Options_Add( &s_options_models_box, false );

	Options_Add( &s_options_sensitivity_slider, true );
	Options_Add( &s_options_invertmouse_box, false );
	Options_Add( &s_options_freelook_box, false );
	Options_Add( &s_options_lookspring_box, false );
	Options_Add( &s_options_lookstrafe_box, false );
	Options_Add( &s_options_alwaysrun_box, false );
	Options_Add( &s_options_joystick_box, false );

	Options_Add( &s_options_crosshair_box, true );
	Options_Add( &s_options_chsize_box, false );
	Options_Add( &s_options_chcolor_box, false );
	Options_Add( &s_options_chnames_box, false );

	Options_Add( &s_options_hudtalk_box, true );
	Options_Add( &s_options_hudguys_box, false );
	Options_Add( &s_options_cl_captions_box, false );

	Options_Add( &s_options_conbright_slider, true );
	Options_Add( &s_options_conalpha_slider, false );
	Options_Add( &s_options_conscale_box, false );
	Options_Add( &s_options_conwidth_box, false );
	Options_Add( &s_options_notify_box, false );
	Options_Add( &s_options_chatlines_box, false );
	Options_Add( &s_options_old_chat_box, false );

	Options_Add( &s_options_shotfmt_box, true );
	Options_Add( &s_options_shotname_box, false );
	Options_Add( &s_options_cpusleep_box, false );
	Options_Add( &s_alt_tab_list, false );
	Options_Add( &s_options_f12quit_box, false );

	Options_Add( &s_options_customize_options_action, true );
	Options_Add( &s_options_console_action, false );
	Options_AddModuleEntries();

	// fewer lines than when it was last open: the cursor stays on a line
	if ( s_options_menu.cursor >= s_options_menu.nitems )
		s_options_menu.cursor = s_options_menu.nitems - 1;

	Menu_Center( &s_options_menu );
}

void Options_MenuDraw (void)
{
	M_Banner( "m_banner_options" );
	Menu_AdjustCursor( &s_options_menu, 1 );
	Menu_Draw( &s_options_menu );

	// the crosshair as it is drawn in the game, to the right of its list (a blend of colours sweeps here)
	SCR_DrawCrosshairIn( M_VW() / 5 + s_options_menu.x + s_options_crosshair_box.generic.x + 16 + 9 * 8,
		s_options_menu.y + s_options_crosshair_box.generic.y - 12, 32, 32, SCR_MenuScale() );
}

const char *Options_MenuKey( int key )
{
	if ( key == K_ESCAPE )
		CL_WriteConfiguration();
	return Default_MenuKey( &s_options_menu, key );
}

void M_Menu_Options_f (void)
{
	Options_MenuInit();
	M_PushMenu ( Options_MenuDraw, Options_MenuKey );
}

/*
=======================================================================

VIDEO MENU

=======================================================================
*/

void M_Menu_Video_f (void)
{
	VID_MenuInit();
	M_PushMenu( VID_MenuDraw, VID_MenuKey );
}

/*
=============================================================================

END GAME MENU

=============================================================================
*/
static int credits_start_time;
static const char **credits;
static char *creditsBuffer;
static const char *idcredits[] =
{
	"+KINGPIN",
	"+LIFE OF CRIME",
	"",
	"+BY",
	"",
	"+XATRIX ENTERTAINMENT, INC.",
	"",
	"",
	"",
	"",
	"",
	"",
	"+ORIGINAL CONCEPT, DESIGN AND DIRECTION",
	"Drew Markham",
	"",
	"",
	"+LEAD PROGRAMMER",
	"Rafael Paiz",
	"",
	"",
	"+CG SUPERVISOR AND ANIMATION DIRECTION",
	"Barry Dempsey",
	"",
	"",
	"+ART DIRECTION",
	"Michael \"Maxx\" Kaufman",
	"",
	"",
	"+TECHNICAL LEAD AND SENIOR LEVEL DESIGN",
	"Dan Koppel",
	"",
	"",
	"+SENIOR LEVEL DESIGN",
	"Mal Blackwell",
	"",
	"",
	"+A.I. AND EFFECTS PROGRAMMING",
	"Ryan Feltrin",
	"",
	"",
	"+CHARACTER ART AND DESIGN",
	"Corky Lehmkuhl",
	"",
	"",
	"+SENIOR ANIMATOR AND MODELER",
	"Jason Hoover",
	"",
	"",
	"+SENIOR GAME PROGRAMMER",
	"Joseph Aurili",
	"",
	"",
	"+ARTISTS",
	"Claire Praderie-Markham",
	"Viktor Antonov",
	"",
	"",
	"+LEVEL DESIGN",
	"Aaron Barber",
	"Richard Farrelly",
	"Alex Mayberry",
	"",
	"",
	"+LEAD CHARACTER ANIMATOR",
	"+AND MOTION CAPTURE",
	"Amit Doron",
	"",
	"",
	"+ANIMATOR",
	"Dominique Drozdz",
	"",
	"",
	"+GAME PROGRAMMING AND AUDIO ENGINEERING",
	"Sherman Archibald",
	"",
	"",
	"+ADDITIONAL TOOLS PROGRAMMING",
	"Robert Duffy",
	"Tim Wright",
	"Alexander Malmberg",
	"",
	"",
	"+3D CHARACTER ANIMATION TOOLS PROGRAMMING",
	"Gerry Tyra, SA Technology",
	"Mark Rubin",
	"",
	"",
	"+SOUND DESIGN AND FOLEY ARTIST",
	"Gary Bradfield",
	"",
	"",
	"+PRODUCTION COORDINATOR",
	"Vicki Sylvester",
	"",
	"",
	"+PRODUCTION ASSISTANT",
	"Joey Geiger",
	"",
	"",
	"+NETWORK ADMINISTRATION",
	"+AND ADDITIONAL DIALOG",
	"Steve Goldberg",
	"",
	"",
	"+ADMINISTRATION",
	"Max Yoshikawa",
	"Minnie Mayberry",
	"",
	"",
	"+ADDITIONAL BAG MAN MAPS",
	"Brandon Fish",
	"Dave \"KungFu\" Ward",
	"",
	"",
	"+GAME TESTERS",
	"Dan \"The Humongous\" Levin",
	"Edward \"Agent Smith\" Kang",
	"Chris Bokitch",
	"Mike Weber",
	"Steve Rosenthal",
	"",
	"",
	"+PRODUCTION BABIES",
	"Mark Benjamin Paiz",
	"Jake Harrison Kaufman",
	"Pauline Marie Markham",
	"",
	"",
	"",
	"",
	"",
	"",
	"+MUSIC WRITTEN AND PERFORMED",
	"+BY",
	"+CYPRESS HILL",
	"B-Real",
	"DJ Muggs",
	"Sen Dog",
	"Bobo",
	"",
	"",
	"",
	"",
	"",
	"",
	"+EXECUTIVE PRODUCERS",
	"Drew Markham",
	"Greg Goodrich",
	"",
	"",
	"",
	"",
	"",
	"",
	"+CHARACTER VOICES WRITTEN AND PERFORMED",
	"+BY",
	"Drew Markham",
	"",
	"",
	"+FEMALE VOICES",
	"Tasia Valenza",
	"Zeena Wild",
	"",
	"",
	"+ADDITIONAL VOICES",
	"B-Real",
	"DJ Muggs",
	"Sen Dog",
	"Bobo",
	"",
	"",
	"+MOTION CAPTURE ACTOR AND STUNTMAN",
	"Brian Simpson",
	"",
	"",
	"+MOTION CAPTURE ACTRESS",
	"Shawn Wolfe",
	"",
	"",
	"",
	"",
	"",
	"",
	"+SPECIAL THANKS",
	"+TO",
	"+OUR FRIENDS AT ID SOFTWARE",
	"",
	"John Carmack",
	"John Cash",
	"Adrian Carmack",
	"Kevin Cloud",
	"Kenneth Scott",
	"Paul Steed",
	"Graeme Devine",
	"Tim Willits",
	"Christian Antkow",
	"Paul Jaquays",
	"Brandon James",
	"Todd Hollenshead",
	"Anna Kang",
	"Miss Donna Jackson",
	"",
	"",
	"",
	"",
	"",
	"",
	"+SPECIAL THANKS",
	"+TO",
	"+INTERPLAY PRODUCTIONS",
	"",
	"",
	"+INTERPLAY KINGPIN",
	"Brian Fargo",
	"",
	"",
	"+VICE PRESIDENT OF MARKETING",
	"Cal Morrell",
	"",
	"",
	"+MARKETING MANAGER",
	"Alison Quirion",
	"",
	"",
	"+PUBLIC RELATIONS",
	"Erin Courtney",
	"Lisa Fleury",
	"",
	"",
	"+CONSIGLIERE",
	"Phil Terzian",
	"",
	"",
	"+INTERNATIONAL AFFAIRS",
	"Aileen McKeagney",
	"Richard Barker",
	"Sue Ganz-Schmitt",
	"Kellee McKeever",
	"",
	"",
	"+INTERPLAY PRODUCER",
	"Alan Barasch",
	"",
	"",
	"+ADDITIONAL PROGRAMMING",
	"Darren Monahan",
	"",
	"",
	"+VIDEO COMPRESSION",
	"Bill Stoudt",
	"",
	"",
	"+DIRECTOR OF QUALITY ASSURANCE",
	"Jeremy Barnes",
	"",
	"",
	"+QUALITY ASSURANCE MANAGERS",
	"Greg Baumeister",
	"Mike Motoda",
	"",
	"",
	"+PROJECT SUPERVISOR",
	"Jeremy Ray",
	"",
	"",
	"+COMPATIBILITY TECHNICIANS",
	"Josh Walters",
	"Derek Gibbs",
	"John Parker",
	"Dave Parkyn",
	"",
	"",
	"+IS TECHNICIANS",
	"Bill Delk",
	"Tom Quast",
	"",
	"",
	"+QUALITY ASSURANCE TESTERS",
	"Dany Martinez",
	"Ismael Quijano",
	"Richard Avalos",
	"Ed Hyland",
	"Henry Lee",
	"Rob Lark",
	"Shanna Takayama",
	"Kevin Osburn",
	"Jay Nielson",
	"Sean Johnson",
	"Rob Giampa",
	"Mark Holtzclaw",
	"Monica Vallejo",
	"Stephen Hearst",
	"Erik Hernandez",
	"Harold Kim",
	"Cory Nelson",
	"Don Pierce",
	"Gabriel Dibble",
	"Jason Holmes",
	"",
	"",
	"",
	"",
	"",
	"",
	"+SPECIAL THANKS",
	"+TO",
	"+ACTIVISION",
	"",
	"Marty Stratton",
	"Marc Bennett",
	"Steve Stringer",
	"Sean Dunn",
	"Mitch Lasky",
	"Brian Kelly",
	"",
	"",
	"+ACTIVISION QUALITY ASSURANCE",
	"Daniel Whittier",
	"Jeff Nachbaur",
	"Glenn Ige",
	"Michael Spann",
	"Gary Bolduc",
	"Eric Baudoin",
	"Mark Robertshaw",
	"Tim Vanlaw",
	"Jason Wong",
	"Neil Barizo",
	"",
	"",
	"",
	"",
	"",
	"",
	"+THE PRODUCERS WISH TO THANK FOR",
	"+ALL THEIR HELP AND SUPPORT",
	"",
	"Don Maggi",
	"Wes Stevens",
	"Tricia Eherman",
	"Jermaine Rogers",
	"Paul Vais",
	"Henk \"The Original Ripper\" Hartong",
	"Bill \"Weez\" Dugan",
	"Mary Jane",
	"",
	"",
	"",
	"",
	"",
	"",
	"+\"16 MEN TIL THERE'S NO MEN LEFT\"",
	"Written by: Louis Freese/ Lawrence Muggerud",
	"",
	"(C)1998 BMG SONGS, INC. (ASCAP)/",
	"HITS FROM DA BONG MUSIC (ASCAP)/",
	"SOUL ASSASSINS MUSIC/",
	"MCA MUSIC PUBLISHING.",
	"All Rights On Behalf Of Hits From Da Bong Music.",
	"Administered By BMG Songs, Inc.",
	"",
	"Performed by Cypress Hill",
	"Courtesy of Ruffhouse/Columbia Records",
	"by arrangement with Sony Music New Media Licensing",
	"",
	"",
	"",
	"",
	"+\"LIGHTNING STRIKES\"",
	"Written by: Louis Freese/ Senen Reyes/",
	"Lawrence Muggerud",
	"",
	"(C)1998 BMG SONGS, INC.(ASCAP)/",
	"HITS FROM DA BONG MUSIC (ASCAP)/",
	"PHREAKAS ADA PHUNK MUSIC (ASCAP)/",
	"SOUL ASSASSINS MUSIC/",
	"MCA MUSIC PUBLISHING.",
	"All Rights On Behalf Of Hits From Da Bong Music",
	"And Phreakas Ada Phunk Music.",
	"Administered By BMG Songs, Inc.",
	"",
	"Performed by Cypress Hill",
	"Courtesy of Ruffhouse/Columbia Records",
	"by arrangement with Sony Music New Media Licensing",
	"",
	"",
	"",
	"",
	"+\"CHECKMATE\"",
	"Written by: Louis Freese/ Senen Reyes/",
	"Lawrence Muggerud",
	"",
	"(C)1998 BMG SONGS, INC.(ASCAP)/",
	"HITS FROM DA BONG MUSIC (ASCAP)/",
	"PHREAKAS ADA PHUNK MUSIC (ASCAP)/",
	"SOUL ASSASSINS MUSIC/",
	"MCA MUSIC PUBLISHING.",
	"All Rights On Behalf Of Hits From Da Bong Music",
	"And Phreakas Ada Phunk Music.",
	"Administered By BMG Songs, Inc.",
	"",
	"Performed by Cypress Hill",
	"Courtesy of Ruffhouse/Columbia Records",
	"by arrangement with Sony Music New Media Licensing",
	"",
	"",
	"",
	"",
	"For more information contact us at",
	"",
	"+WWW.CYPRESSONLINE.COM",
	"",
	"",
	"",
	"",
	"",
	"",
	"The characters and incidents portrayed and",
	"the names herein are fictitious, and any",
	"similarity to the name, character or history",
	"of any person living or dead is entirely",
	"coincidental and unintentional.",
	"",
	"Celebrity voices are impersonated",
	"",
	"",
	"",
	"",
	"",
	"",
	"KINGPIN: Life of Crime: (c)1999 Xatrix",
	"Entertainment, Inc. All rights reserved.",
	"This product contains software technology",
	"licensed from ID Software, Inc. (\"ID Technology\").",
	"ID Technology (c)1996, 1997, 1998, 1999",
	"ID Software, Inc. All rights reserved",
	"Kingpin, Kingpin: Life of Crime, Interplay,",
	"the Interplay logo, and \"By Gamers. For Gamers.\"",
	"are trademarks of Interplay Productions.",
	"Xatrix and the Xatrix logo are trademarks of",
	"Xatrix Entertainment, Inc. All rights reserved.",
	"",
	"",
	"",
	"",
	"",
	"",
	"+www.xatrix.com",
	"",
	"",
	"",
	"",
	"",
	"",
	0
};


void M_Credits_MenuDraw( void )
{
	int i, y;

	re.DrawStretchPic( 0, 0, M_VW(), M_VH(), "/pics/credits.tga" );

	/*
	** draw the credits
	*/
	for ( i = 0, y = M_VH() - ( ( cls.realtime - credits_start_time ) / 40.0F ); credits[i] && y < M_VH(); y += 10, i++ )
	{
		int j, stringoffset = 0;
		int bold = false;

		if ( y <= -8 )
			continue;

		if ( credits[i][0] == '+' )
		{
			bold = true;
			stringoffset = 1;
		}
		else
		{
			bold = false;
			stringoffset = 0;
		}

		for ( j = 0; credits[i][j+stringoffset]; j++ )
		{
			int x;

			x = ( M_VW() - strlen( credits[i] ) * 8 - stringoffset * 8 ) / 2 + ( j + stringoffset ) * 8;

			if ( bold )
				re.DrawChar( x, y, credits[i][j+stringoffset] + 128 );
			else
				re.DrawChar( x, y, credits[i][j+stringoffset] );
		}
	}

	if ( y < 0 )
		credits_start_time = cls.realtime;
}

const char *M_Credits_Key( int key )
{
	switch (key)
	{
	case K_ESCAPE:
		if (creditsBuffer)
			FS_FreeFile (creditsBuffer);
		M_PopMenu ();
		break;
	}

	return menu_out_sound;

}

/*
=============================================================================

GAME MENU

=============================================================================
*/

static int		m_game_cursor;

static menuframework_s	s_game_menu;
static menuaction_s		s_novice_game_action;
static menuaction_s		s_easy_game_action;
static menuaction_s		s_medium_game_action;
static menuaction_s		s_hard_game_action;
static menuaction_s		s_real_game_action;
static menuaction_s		s_load_game_action;
static menuaction_s		s_save_game_action;
static menuaction_s		s_credits_action;
static menuseparator_s	s_blankline;


void M_Menu_Credits_f( void )
{
	creditsBuffer = NULL;
	credits = idcredits;
	credits_start_time = cls.realtime;
	M_PushMenu( M_Credits_MenuDraw, M_Credits_Key);
}









void Game_MenuInit( void )
{
	s_game_menu.x = M_VW() * 0.50;
	s_game_menu.nitems = 0;
	s_game_menu.xoffset = -50;
	s_game_menu.yoffset = 0;

	s_novice_game_action.generic.type	= MTYPE_ACTION;
	s_novice_game_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_novice_game_action.generic.x		= 0;
	s_novice_game_action.generic.y		= 0;
	s_novice_game_action.generic.name	= "novice";
	s_novice_game_action.generic.callback = NoviceGameFunc;

	s_easy_game_action.generic.type	= MTYPE_ACTION;
	s_easy_game_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_easy_game_action.generic.x		= 0;
	s_easy_game_action.generic.y		= 10;
	s_easy_game_action.generic.name	= "easy";
	s_easy_game_action.generic.callback = EasyGameFunc;

	s_medium_game_action.generic.type	= MTYPE_ACTION;
	s_medium_game_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_medium_game_action.generic.x		= 0;
	s_medium_game_action.generic.y		= 20;
	s_medium_game_action.generic.name	= "medium";
	s_medium_game_action.generic.callback = MediumGameFunc;

	s_hard_game_action.generic.type	= MTYPE_ACTION;
	s_hard_game_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_hard_game_action.generic.x		= 0;
	s_hard_game_action.generic.y		= 30;
	s_hard_game_action.generic.name	= "hard";
	s_hard_game_action.generic.callback = HardGameFunc;

	s_real_game_action.generic.type	= MTYPE_ACTION;
	s_real_game_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_real_game_action.generic.x		= 0;
	s_real_game_action.generic.y		= 41;
	s_real_game_action.generic.name	= "real";
	s_real_game_action.generic.callback = RealGameFunc;

	s_blankline.generic.type = MTYPE_SEPARATOR;

	s_load_game_action.generic.type	= MTYPE_ACTION;
	s_load_game_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_load_game_action.generic.x		= 0;
	s_load_game_action.generic.y		= 70;
	s_load_game_action.generic.name	= "load game";
	s_load_game_action.generic.callback = LoadGameFunc;

	s_save_game_action.generic.type	= MTYPE_ACTION;
	s_save_game_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_save_game_action.generic.x		= 0;
	s_save_game_action.generic.y		= 80;
	s_save_game_action.generic.name	= "save game";
	s_save_game_action.generic.callback = SaveGameFunc;

	s_credits_action.generic.type	= MTYPE_ACTION;
	s_credits_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_credits_action.generic.x		= 0;
	s_credits_action.generic.y		= 95;
	s_credits_action.generic.name	= "credits";
	s_credits_action.generic.callback = CreditsFunc;

	Menu_AddItem( &s_game_menu, ( void * ) &s_novice_game_action );

	Menu_AddItem( &s_game_menu, ( void * ) &s_easy_game_action );
	Menu_AddItem( &s_game_menu, ( void * ) &s_medium_game_action );
	Menu_AddItem( &s_game_menu, ( void * ) &s_hard_game_action );
	Menu_AddItem( &s_game_menu, ( void * ) &s_real_game_action );
	Menu_AddItem( &s_game_menu, ( void * ) &s_blankline );
	Menu_AddItem( &s_game_menu, ( void * ) &s_load_game_action );
	Menu_AddItem( &s_game_menu, ( void * ) &s_save_game_action );
	Menu_AddItem( &s_game_menu, ( void * ) &s_blankline );
	Menu_AddItem( &s_game_menu, ( void * ) &s_credits_action );

	Menu_Center( &s_game_menu );
	s_game_menu.cursor = 2;
}

// Kingpin has five skill levels (novice, easy, medium, hard, real); each sets "skill" to its number and enters StartGame
void NoviceGameFunc( void *data )
{
	Cvar_ForceSet( "skill", "0" );
	StartGame();
}

static void StartGame( void )
{
	// disable updates and start the cinematic going
	cl.servercount = -1;
	M_ForceMenuOff ();
	Cvar_SetValue( "deathmatch", 0 );
	Cbuf_AddText ("loading ; killserver ; wait ; newgame\n");
	cls.key_dest = key_game;
}

void EasyGameFunc( void *data )
{
	Cvar_ForceSet( "skill", "1" );
	StartGame();
}

void MediumGameFunc( void *data )
{
	Cvar_ForceSet( "skill", "2" );
	StartGame();
}

void HardGameFunc( void *data )
{
	Cvar_ForceSet( "skill", "3" );
	StartGame();
}

void RealGameFunc( void *data )
{
	Cvar_ForceSet( "skill", "4" );
	StartGame();
}

void LoadGameFunc( void *unused )
{
	M_Menu_LoadGame_f ();
}

void SaveGameFunc( void *unused )
{
	M_Menu_SaveGame_f();
}

void CreditsFunc( void *unused )
{
	M_Menu_Credits_f();
}

void Game_MenuDraw( void )
{
	M_Banner( "m_banner_game" );
	Menu_AdjustCursor( &s_game_menu, 1 );
	Menu_Draw( &s_game_menu );
}

const char *Game_MenuKey( int key )
{
	return Default_MenuKey( &s_game_menu, key );
}

void M_Menu_Game_f (void)
{
	Game_MenuInit();
	M_PushMenu( Game_MenuDraw, Game_MenuKey );
	m_game_cursor = 1;
}

/*
=============================================================================

LOADGAME MENU

=============================================================================
*/

#define	MAX_SAVEGAMES	15

static menuframework_s	s_savegame_menu;

static menuframework_s	s_loadgame_menu;
static menuaction_s		s_loadgame_actions[MAX_SAVEGAMES];
static menuseparator_s	s_loadgame_title;		// Kingpin: the "Load Game" heading

char		m_savestrings[MAX_SAVEGAMES][32];
qboolean	m_savevalid[MAX_SAVEGAMES];

void Create_Savestrings (void)
{
	int		i;
	FILE	*f;
	char	name[MAX_OSPATH];

	for (i=0 ; i<MAX_SAVEGAMES ; i++)
	{
		Com_sprintf (name, sizeof(name), "%s/save/save%i/server.ssv", FS_Gamedir(), i);
		f = FS_fopen (name, "rb");
		if (!f)
		{
			strcpy (m_savestrings[i], "<EMPTY>");
			m_savevalid[i] = false;
		}
		else
		{
			FS_Read (m_savestrings[i], sizeof(m_savestrings[i]), f);
			fclose (f);
			m_savevalid[i] = true;
		}
	}
}

void LoadGameCallback( void *self )
{
	menuaction_s *a = ( menuaction_s * ) self;

	if ( m_savevalid[ a->generic.localdata[0] ] )
		Cbuf_AddText (va("load save%i\n",  a->generic.localdata[0] ) );
	M_ForceMenuOff ();
}

void LoadGame_MenuInit( void )
{
	int i;
	int y;

	s_loadgame_menu.x = M_VW() / 2 - 120;
	s_loadgame_menu.y = M_VH() / 2 - 58;
	s_loadgame_menu.nitems = 0;
	s_loadgame_menu.xoffset = 90;
	s_loadgame_menu.yoffset = -10;

	s_loadgame_title.generic.type = MTYPE_SEPARATOR;
	s_loadgame_title.generic.name = "Load Game";
	s_loadgame_title.generic.x = 20;
	s_loadgame_title.generic.y = 0;
	Menu_AddItem( &s_loadgame_menu, &s_loadgame_title );

	Create_Savestrings();

	for ( i = 0, y = 30; y < 180; i++, y += 10 )
	{
		s_loadgame_actions[i].generic.name			= m_savestrings[i];
		s_loadgame_actions[i].generic.flags			= QMF_LEFT_JUSTIFY;
		s_loadgame_actions[i].generic.localdata[0]	= i;
		s_loadgame_actions[i].generic.callback		= LoadGameCallback;

		s_loadgame_actions[i].generic.x = 0;
		s_loadgame_actions[i].generic.y = y;
		if (y > 30)	// separate from autosave
			s_loadgame_actions[i].generic.y += 10;

		s_loadgame_actions[i].generic.type = MTYPE_ACTION;

		Menu_AddItem( &s_loadgame_menu, &s_loadgame_actions[i] );
	}

	Menu_Center( &s_loadgame_menu );
	s_loadgame_menu.cursor = 1;
}

void LoadGame_MenuDraw( void )
{
	M_Banner( "m_banner_load_game" );
//	Menu_AdjustCursor( &s_loadgame_menu, 1 );
	Menu_Draw( &s_loadgame_menu );
}

const char *LoadGame_MenuKey( int key )
{
	if ( key == K_ESCAPE || key == K_ENTER )
	{
		s_savegame_menu.cursor = s_loadgame_menu.cursor - 1;
		if ( s_savegame_menu.cursor < 0 )
			s_savegame_menu.cursor = 0;
	}
	return Default_MenuKey( &s_loadgame_menu, key );
}

void M_Menu_LoadGame_f (void)
{
	LoadGame_MenuInit();
	M_PushMenu( LoadGame_MenuDraw, LoadGame_MenuKey );
}


/*
=============================================================================

SAVEGAME MENU

=============================================================================
*/
static menuframework_s	s_savegame_menu;
static menuaction_s		s_savegame_actions[MAX_SAVEGAMES];

void SaveGameCallback( void *self )
{
	menuaction_s *a = ( menuaction_s * ) self;

	Cbuf_AddText (va("save save%i\n", a->generic.localdata[0] ));
	M_ForceMenuOff ();
}

void SaveGame_MenuDraw( void )
{
	M_Banner( "m_banner_save_game" );
	Menu_AdjustCursor( &s_savegame_menu, 1 );
	Menu_Draw( &s_savegame_menu );
}

static menuseparator_s	s_savegame_title;

void SaveGame_MenuInit( void )
{
	int i;

	s_savegame_menu.x = M_VW() / 2 - 120;
	s_savegame_menu.y = M_VH() / 2 - 58;
	i = 0;
	s_savegame_menu.nitems = 0;
	s_savegame_menu.xoffset = 80;
	s_savegame_menu.yoffset = -10;

	s_savegame_title.generic.type = MTYPE_SEPARATOR;
	s_savegame_title.generic.name = "Save Game";
	s_savegame_title.generic.x = 20;
	s_savegame_title.generic.y = 0;
	Menu_AddItem( &s_savegame_menu, &s_savegame_title );

	Create_Savestrings();

	// don't include the autosave slot
	for ( i = 0; i < 14; i++ )
	{
		s_savegame_actions[i].generic.name = m_savestrings[i+1];
		s_savegame_actions[i].generic.localdata[0] = i+1;
		s_savegame_actions[i].generic.flags = QMF_LEFT_JUSTIFY;
		s_savegame_actions[i].generic.callback = SaveGameCallback;

		s_savegame_actions[i].generic.x = 0;
		s_savegame_actions[i].generic.y = ( i ) * 10 + 30;

		s_savegame_actions[i].generic.type = MTYPE_ACTION;

		Menu_AddItem( &s_savegame_menu, &s_savegame_actions[i] );
	}

	Menu_Center( &s_savegame_menu );
	s_savegame_menu.cursor = 1;
}

const char *SaveGame_MenuKey( int key )
{
	if ( key == K_ENTER || key == K_ESCAPE )
	{
		s_loadgame_menu.cursor = s_savegame_menu.cursor - 1;
		if ( s_loadgame_menu.cursor < 0 )
			s_loadgame_menu.cursor = 0;
	}
	return Default_MenuKey( &s_savegame_menu, key );
}

void M_Menu_SaveGame_f (void)
{
	if (!Com_ServerState())
		return;		// not playing a game

	SaveGame_MenuInit();
	M_PushMenu( SaveGame_MenuDraw, SaveGame_MenuKey );
	Create_Savestrings ();
}


/*
=============================================================================

JOIN SERVER MENU

=============================================================================
*/
#define MAX_LOCAL_SERVERS	128		// servers kept (broadcast answers, the address book and servers.txt)
#define JS_MAX_ROWS			40		// rows on screen at most
#define JS_COLS				SRVL_MAX_COLS	// the most characters of one row; the row width follows the screen (js_layout, see JoinServer_MenuInit)
#define JS_FIRST_ROW		3		// the menu items before the rows: address book, title, refresh

static menuframework_s	s_joinserver_menu;
static menuseparator_s	s_joinserver_server_title;
static menuaction_s		s_joinserver_search_action;
static menuaction_s		s_joinserver_address_book_action;
static menuaction_s		s_joinserver_server_actions[JS_MAX_ROWS];

int		m_num_servers;
#define	NO_SERVER_STRING	"<no server>"

// the servers heard from, kept sorted by players (most first, no count last), then by name, then by arrival order
typedef struct
{
	netadr_t	adr;
	char		info[96];		// "name map n/m": the server's info string, or built from a GameSpy reply
	char		gametype[24];	// from a GameSpy reply, else empty
	int			ping;			// ms, -1 unknown
	int			seq;			// arrival order
} joinserver_t;

static joinserver_t	js_servers[MAX_LOCAL_SERVERS];
static int			js_seq;
static int			js_full_printed;
static char			js_rowtext[JS_MAX_ROWS][SRVL_ROW_SIZE + 24];
static srvl_layout_t	js_layout;		// the row layout: width and columns that fit between the plaque and the screen edge
static int			js_nrows;		// rows that fit on this screen
static int			js_first;		// the server shown in the first row
static int			js_inited;

// Most players first (as the community patch); a server whose info text has no "n/m" goes last; then the name, ignoring case, then arrival order.
static int JS_Compare (const void *pa, const void *pb)
{
	const joinserver_t	*a = pa, *b = pb;
	char	aname[96], bname[96];
	int		anum, bnum, max, d;

	SRVL_SplitInfo (a->info, aname, sizeof(aname), NULL, 0, &anum, &max);
	SRVL_SplitInfo (b->info, bname, sizeof(bname), NULL, 0, &bnum, &max);
	if (anum != bnum)
		return anum < bnum ? 1 : -1;
	d = Q_stricmp (aname, bname);
	if (d)
		return d;
	return a->seq - b->seq;
}

// One row from the server's info text ("name map n/m", as Quake II's info reply or built from a GameSpy reply). J1, as the community patch:
// the players first, then (ours) the ping, then the whole name to the end of the row; the map and game type columns are gone so the name has
// the room. A name longer than the row (rare: 50 and more characters at 1600x1200) still ends with "...".
static void JS_FormatRow (char *out, size_t outsize, const joinserver_t *s)
{
	char	name[96], map[SRVL_MAP_W * 4 + 8], n[SRVL_MAX_COLS + 1], pl[16], pg[16];
	int		num, max, namew = js_layout.cols - 11;

	SRVL_SplitInfo (s->info, name, sizeof(name), map, sizeof(map), &num, &max);
	if (namew > SRVL_MAX_COLS)
		namew = SRVL_MAX_COLS;
	SRVL_FitText (n, sizeof(n), name, namew, "...");
	if (num >= 0 && max >= 0)
		Com_sprintf (pl, sizeof(pl), "%2d/%-2d", num > 99 ? 99 : num, max > 99 ? 99 : max);
	else
		strcpy (pl, "  -  ");
	if (s->ping >= 0)
		Com_sprintf (pg, sizeof(pg), "%4i", s->ping > 9999 ? 9999 : s->ping);
	else
		strcpy (pg, "  --");
	Com_sprintf (out, (int)outsize, "%s %s %s", pl, pg, n);
}

// Rebuilds the menu items from the list: sorts, clamps the scroll position, writes the row texts.
// follow: keep the cursor on the server it was on (the list may have been re-sorted); else the cursor stays on its screen row.
static void JS_Rebuild (qboolean follow)
{
	netadr_t	seladr;
	qboolean	hadsel = false;
	int			i, nvis, cur, count = m_num_servers;

	if (!js_inited)
		return;

	cur = s_joinserver_menu.cursor;
	if (follow && count > 0 && cur >= JS_FIRST_ROW && js_first + cur - JS_FIRST_ROW < count)
	{
		seladr = js_servers[js_first + cur - JS_FIRST_ROW].adr;
		hadsel = true;
	}

	qsort (js_servers, count, sizeof(js_servers[0]), JS_Compare);

	if (hadsel)
	{
		for (i = 0; i < count; i++)
			if (NET_CompareAdr (js_servers[i].adr, seladr))
				break;
		if (i < count)
		{
			if (i < js_first)
				js_first = i;
			else if (i >= js_first + js_nrows)
				js_first = i - js_nrows + 1;
			cur = JS_FIRST_ROW + i - js_first;
		}
	}
	if (js_first > count - js_nrows)
		js_first = count - js_nrows;
	if (js_first < 0)
		js_first = 0;

	nvis = count - js_first;
	if (nvis > js_nrows)
		nvis = js_nrows;

	s_joinserver_menu.nitems = 0;
	Menu_AddItem (&s_joinserver_menu, &s_joinserver_address_book_action);
	Menu_AddItem (&s_joinserver_menu, &s_joinserver_server_title);
	Menu_AddItem (&s_joinserver_menu, &s_joinserver_search_action);

	if (count == 0)
	{
		strcpy (js_rowtext[0], NO_SERVER_STRING);
		Menu_AddItem (&s_joinserver_menu, &s_joinserver_server_actions[0]);
		nvis = 1;
	}
	else
		for (i = 0; i < nvis; i++)
		{
			JS_FormatRow (js_rowtext[i], sizeof(js_rowtext[i]), &js_servers[js_first + i]);
			Menu_AddItem (&s_joinserver_menu, &s_joinserver_server_actions[i]);
		}

	if (cur >= s_joinserver_menu.nitems)
		cur = s_joinserver_menu.nitems - 1;
	if (cur < 0)
		cur = 0;
	s_joinserver_menu.cursor = cur;
}

void M_AddToServerList (netadr_t adr, char *info, int ping, const char *gametype)
{
	joinserver_t	s;
	char			name[96];
	int				i, j, num, max, cur = s_joinserver_menu.cursor;
	qboolean		follow = true;

	while ( *info == ' ' )
		info++;

	s.adr = adr;
	strncpy (s.info, info, sizeof(s.info) - 1);
	s.info[sizeof(s.info) - 1] = 0;
	s.ping = ping;
	strncpy (s.gametype, gametype ? gametype : "", sizeof(s.gametype) - 1);
	s.gametype[sizeof(s.gametype) - 1] = 0;
	s.seq = js_seq;

	// one entry per address: a second answer (a refresh, or broadcast and list both reaching it) replaces the first
	for (i=0 ; i<m_num_servers ; i++)
		if (NET_CompareAdr (js_servers[i].adr, adr))
			break;

	if (i < m_num_servers)
		s.seq = js_servers[i].seq;
	else if (m_num_servers < MAX_LOCAL_SERVERS)
	{
		m_num_servers++;
		js_seq++;
	}
	else
	{
		// full: a server with players takes the place of the last one if it comes before it; an empty one is not listed
		i = 0;
		for (j = 1; j < m_num_servers; j++)
			if (JS_Compare (&js_servers[j], &js_servers[i]) > 0)
				i = j;
		SRVL_SplitInfo (s.info, name, sizeof(name), NULL, 0, &num, &max);
		if (num <= 0 || JS_Compare (&s, &js_servers[i]) > 0)
		{
			if (!js_full_printed)
			{
				Com_Printf ("server list full (%i servers); servers with fewer players are not shown\n", MAX_LOCAL_SERVERS);
				js_full_printed = 1;
			}
			return;
		}
		// the cursor was on the server pushed out: it stays on its screen row
		follow = !(cur >= JS_FIRST_ROW && js_first + cur - JS_FIRST_ROW == i);
		js_seq++;
	}
	js_servers[i] = s;

	JS_Rebuild (follow);
}


// The server shown on a row's menu item, or NULL for a row without one.
static joinserver_t *JS_RowServer (void *self)
{
	int		index = js_first + (int)(( menuaction_s * ) self - s_joinserver_server_actions);

	if (index < 0 || index >= m_num_servers)
		return NULL;
	return &js_servers[index];
}

void JoinServerFunc( void *self )
{
	char			buffer[128];
	joinserver_t	*s = JS_RowServer (self);

	if (!s)
		return;

	Com_sprintf (buffer, sizeof(buffer), "connect %s\n", NET_AdrToString (s->adr));
	Cbuf_AddText (buffer);
	M_ForceMenuOff ();
}

// The status line of a server row: the server's address; nothing for a row without a server.
static void JoinServerStatus( void *self )
{
	joinserver_t	*s = JS_RowServer (self);

	if (s)
		Menu_DrawStatusBar (NET_AdrToString (s->adr));
}

void AddressBookFunc( void *self )
{
	M_Menu_AddressBook_f();
}

void SearchLocalGames( void )
{
	static int	last_search;
	int			now = Sys_Milliseconds ();

	// a new search clears the list and asks the master server; within CL_SEARCH_INTERVAL of the last one (the menu opened again, the
	// refresh button pressed) the servers stay listed and only the pings are sent again
	js_first = 0;
	if (last_search && now - last_search < CL_SEARCH_INTERVAL)
	{
		JS_Rebuild (false);
		CL_PingServers_f();
		return;
	}
	last_search = now;

	m_num_servers = 0;
	js_seq = 0;
	js_full_printed = 0;
	JS_Rebuild (false);

	{
		// right of the plaque, where the list is (M_DrawCharacter centres x on a 320x240 area)
		int		px = s_joinserver_menu.x + M_VW() / 5 - 16 - ((M_VW() - 320) >> 1);

		M_Print( px, 192, "Searching for servers..." );
		M_Print( px, 200, "please be patient." );
	}

	// the text box won't show up unless we do a buffer swap
	re.EndFrame();

	// send out info packets
	CL_PingServers_f();
}

void SearchLocalGamesFunc( void *self )
{
	SearchLocalGames();
}

void JoinServer_MenuInit( void )
{
	int i, top, rowsw, w = 0, h = 0, plaque_right, left, strip;

	// the list: as many rows as fit between the top of the list and the status line (at 640x480 virtual: 35, at most JS_MAX_ROWS)
	top = 50;
	js_nrows = (M_VH() - 24 - top - 40 - 14) / 10;
	if (js_nrows > JS_MAX_ROWS)
		js_nrows = JS_MAX_ROWS;
	if (js_nrows < 8)
		js_nrows = 8;

	// The main menu's plaque (pics/main.tga, 347 of 640 virtual pixels wide, stretched with the screen as M_Main_Draw does) stays on the left behind
	// this menu, so the list lives in the strip to the right of it: its left edge is the plaque's right edge plus room for the cursor, its right
	// edge the screen edge less a margin. The columns that fit decide the row layout (the game type only when there is room, long names cut with "...").
	re.DrawGetPicSize (&w, &h, "/pics/main.tga");
	if (w <= 0)
		w = 347;
	plaque_right = (int)(w * (M_VW() * 0.0015625f));
	left = plaque_right + 8;		// J1: the rows start at the plaque's edge and run to the screen edge, as the community patch's list
	strip = M_VW() - 8 - left;
	SRVL_Layout (&js_layout, strip / 8);	// only js_layout.cols is used (JS_FormatRow)
	rowsw = js_layout.cols * 8;
	if (left + rowsw > M_VW() - 8)
		left = M_VW() - 8 - rowsw;		// the minimum width does not fit the strip: it moves left, onto the plaque, rather than off the screen

	// Menu_DrawChar adds M_VW()/5, the left justified items sit 16 left of their x
	s_joinserver_menu.x = left - M_VW() / 5 + 16;
	s_joinserver_menu.y = top;
	s_joinserver_menu.nitems = 0;
	s_joinserver_menu.cursor = 0;
	s_joinserver_menu.xoffset = 0;
	s_joinserver_menu.yoffset = 0;

	s_joinserver_address_book_action.generic.type	= MTYPE_ACTION;
	s_joinserver_address_book_action.generic.name	= "address book";
	s_joinserver_address_book_action.generic.flags	= QMF_LEFT_JUSTIFY;
	s_joinserver_address_book_action.generic.x		= 0;
	s_joinserver_address_book_action.generic.y		= 0;
	s_joinserver_address_book_action.generic.callback = AddressBookFunc;

	s_joinserver_search_action.generic.type = MTYPE_ACTION;
	s_joinserver_search_action.generic.name	= "refresh server list";
	s_joinserver_search_action.generic.flags	= QMF_LEFT_JUSTIFY;
	s_joinserver_search_action.generic.x	= 0;
	s_joinserver_search_action.generic.y	= 10;
	s_joinserver_search_action.generic.callback = SearchLocalGamesFunc;
	s_joinserver_search_action.generic.statusbar = "search for servers";

	s_joinserver_server_title.generic.type = MTYPE_SEPARATOR;
	s_joinserver_server_title.generic.name = "connect to... (most players first)";
	s_joinserver_server_title.generic.x    = (int)strlen (s_joinserver_server_title.generic.name) * 8 - 24;	// the text starts where the rows do (it is drawn right to left)
	s_joinserver_server_title.generic.y	   = 30;

	for ( i = 0; i < JS_MAX_ROWS; i++ )
	{
		s_joinserver_server_actions[i].generic.type	= MTYPE_ACTION;
		s_joinserver_server_actions[i].generic.name	= js_rowtext[i];
		s_joinserver_server_actions[i].generic.flags	= QMF_LEFT_JUSTIFY;
		s_joinserver_server_actions[i].generic.x		= 0;
		s_joinserver_server_actions[i].generic.y		= 40 + i*10;
		s_joinserver_server_actions[i].generic.callback = JoinServerFunc;
		s_joinserver_server_actions[i].generic.statusbarfunc = JoinServerStatus;
	}
	strcpy (js_rowtext[0], NO_SERVER_STRING);

	js_inited = 1;
	SearchLocalGames();
}

void JoinServer_MenuDraw(void)
{
	char	line[80];
	int		y, nvis;

	CL_RefreshServerPings ();

	M_Banner( "m_banner_join_server" );
	Menu_Draw( &s_joinserver_menu );

	// below the list: which servers are shown, when there are more than rows
	nvis = m_num_servers - js_first;
	if (nvis > js_nrows)
		nvis = js_nrows;
	if (m_num_servers > js_nrows)
	{
		y = s_joinserver_menu.y + 40 + nvis * 10 + 4;
		Com_sprintf (line, sizeof(line), "%s%i-%i of %i servers  %s",
			js_first > 0 ? "^ " : "  ", js_first + 1, js_first + nvis, m_num_servers, js_first + nvis < m_num_servers ? "v" : "");
		Menu_DrawString( s_joinserver_menu.x - 16, y, line );
	}
	else if (m_num_servers > 1)
	{
		y = s_joinserver_menu.y + 40 + nvis * 10 + 4;
		Com_sprintf (line, sizeof(line), "%i servers, most players first", m_num_servers);
		Menu_DrawString( s_joinserver_menu.x - 16, y, line );
	}
}


const char *JoinServer_MenuKey( int key )
{
	int		row, count = m_num_servers, nvis, scroll = 0;
	qboolean	onrow;

	nvis = count - js_first;
	if (nvis > js_nrows)
		nvis = js_nrows;
	row = s_joinserver_menu.cursor - JS_FIRST_ROW;
	onrow = count > 0 && row >= 0 && row < nvis;

	switch ( key )
	{
	case K_KP_UPARROW:
	case K_UPARROW:
		if (onrow && row == 0 && js_first > 0)
			scroll = -1;
		break;
	case K_KP_DOWNARROW:
	case K_DOWNARROW:
	case K_TAB:
		if (onrow && row == nvis - 1 && js_first + nvis < count)
			scroll = 1;
		break;
	case K_KP_PGUP:
	case K_PGUP:
		if (count > js_nrows && js_first > 0)
			scroll = -(js_nrows - 1);
		break;
	case K_KP_PGDN:
	case K_PGDN:
		if (count > js_nrows && js_first + nvis < count)
			scroll = js_nrows - 1;
		break;
	case K_MWHEELUP:
		if (js_first > 0)
			scroll = -MENU_WHEEL_LINES;
		break;
	case K_MWHEELDOWN:
		if (js_first + nvis < count)
			scroll = MENU_WHEEL_LINES;
		break;
	}

	if (scroll)
	{
		int		old = js_first;

		js_first += scroll;
		if (js_first > count - js_nrows)
			js_first = count - js_nrows;
		if (js_first < 0)
			js_first = 0;
		if (js_first != old)
		{
			JS_Rebuild (false);
			return menu_move_sound;
		}
		return NULL;
	}
	return Default_MenuKey( &s_joinserver_menu, key );
}

void M_Menu_JoinServer_f (void)
{
	JoinServer_MenuInit();
	M_PushMenu( JoinServer_MenuDraw, JoinServer_MenuKey );
}

void DMOptionsFunc( void *self )
{
	M_Menu_DMOptions_f();
}


/*
=============================================================================

START SERVER MENU

=============================================================================
*/
static menuframework_s s_startserver_menu;
static char **mapnames = 0;
static int	  nummaps;

static menuaction_s	s_startserver_start_action;
static menuaction_s	s_startserver_dmoptions_action;
static menufield_s	s_timelimit_field;
static menufield_s	s_fraglimit_field;
static menufield_s	s_maxclients_field;
static menufield_s	s_hostname_field;
static menufield_s	s_cashlimit_field;
static menulist_s	s_realgame_box;
static menulist_s	s_startmap_list;
static menulist_s	s_rules_box;

void StartServer_LoadMapList( void );


static void StartServer_FreeMapList( void )
{
	int i;

	if ( mapnames )
	{
		for ( i = 0; i < nummaps; i++ )
			free( mapnames[i] );
		free( mapnames );
	}
	mapnames = 0;
	nummaps = 0;
}

/* StartServer_LoadMapList: the maps.lst loader that Quake II has inline at the top of StartServer_MenuInit; Kingpin
   moved it out and reads maps.lst or (rules box = 1) teammaps.lst. The previous list is freed only once the new one is
   read. */
void StartServer_LoadMapList( void )
{
	char *listnames[2] = { "maps", "teammaps" };
	char mapsname[1024];
	char *buffer;
	char *s;
	char **newnames = 0;
	char **grown;
	int length;
	int count = 0;
	int capacity = 0;
	FILE *fp;

	Com_sprintf( mapsname, sizeof( mapsname ), "%s/%s.lst", FS_Gamedir(), listnames[s_rules_box.curvalue] );
	/* the list is read into a block with a zero byte after it: COM_Parse stops only at a zero byte */
	if ( ( fp = FS_fopen( mapsname, "rb" ) ) == 0 )
	{
		char *loaded;

		if ( ( length = FS_LoadFile( va( "%s.lst", listnames[s_rules_box.curvalue] ), ( void ** ) &loaded ) ) == -1 )
			Com_Error( ERR_DROP, "couldn't find %s.lst\n", listnames[s_rules_box.curvalue] );
		buffer = malloc( length + 1 );
		memcpy( buffer, loaded, length );
		FS_FreeFile( loaded );
	}
	else
	{
		length = FS_filelength( fp );
		if ( length < 0 )
		{
			fclose( fp );
			Com_Error( ERR_DROP, "%s is too large", mapsname );
		}
		buffer = malloc( length + 1 );
		length = (int)fread( buffer, 1, length, fp );
		fclose( fp );
	}
	buffer[length] = 0;

	s = buffer;
	for ( ;; )
	{
		char  shortname[MAX_TOKEN_CHARS];
		char  longname[MAX_TOKEN_CHARS];
		char  scratch[200];
		int		j, l;

		strcpy( shortname, COM_Parse( &s ) );
		if ( !shortname[0] )
			break;
		l = strlen(shortname);
		for (j=0 ; j<l ; j++)
			shortname[j] = toupper(shortname[j]);
		strcpy( longname, COM_Parse( &s ) );
		Com_sprintf( scratch, sizeof( scratch ), "%s\n%s", longname, shortname );

		if ( count + 1 >= capacity )
		{
			capacity = capacity ? capacity * 2 : 32;
			if ( ( grown = realloc( newnames, sizeof( char * ) * capacity ) ) == 0 )
				Com_Error( ERR_FATAL, "out of memory reading the map list" );
			newnames = grown;
		}
		newnames[count] = malloc( strlen( scratch ) + 1 );
		strcpy( newnames[count], scratch );
		count++;
		newnames[count] = 0;
	}
	free( buffer );

	if ( count == 0 )
	{
		free( newnames );
		Com_Error( ERR_DROP, "no maps in %s.lst\n", listnames[s_rules_box.curvalue] );
	}

	StartServer_FreeMapList();
	mapnames = newnames;
	nummaps = count;
}

/* RulesChangeFunc: Kingpin's rules box only reloads the map list (maps.lst / teammaps.lst) and restarts the map spinner,
   and sets the statusbars of the maxclients field and the dmoptions action. */
void RulesChangeFunc ( void *self )
	{
		s_maxclients_field.generic.statusbar = NULL;
		s_startserver_dmoptions_action.generic.statusbar = NULL;
	StartServer_LoadMapList();
	s_startmap_list.curvalue = 0;
	s_startmap_list.itemnames = ( const char ** ) mapnames;
}

/* Quake II 3.19 code, kept as it is. */
void StartServerActionFunc( void *self )
{
	char	startmap[1024];
	int		timelimit;
	int		fraglimit;
	int		maxclients;
	int		cashlimit;

	strcpy( startmap, strchr( mapnames[s_startmap_list.curvalue], '\n' ) + 1 );

	maxclients  = atoi( s_maxclients_field.buffer );
	timelimit	= atoi( s_timelimit_field.buffer );
	fraglimit	= atoi( s_fraglimit_field.buffer );
	cashlimit	= atoi( s_cashlimit_field.buffer );

	Cvar_SetValue( "maxclients", ClampCvar( 0, maxclients, maxclients ) );
	Cvar_SetValue ("timelimit", ClampCvar( 0, timelimit, timelimit ) );
	Cvar_SetValue ("fraglimit", ClampCvar( 0, fraglimit, fraglimit ) );
	Cvar_SetValue ("cashlimit", ClampCvar( 0, cashlimit, cashlimit ) );
	Cvar_Set("hostname", s_hostname_field.buffer );
	Cvar_SetValue ("deathmatch", 1 );
	Cvar_SetValue ("teamplay", s_rules_box.curvalue );	// deathmatch is always true for rogue games, right?
		Cvar_SetValue ("coop", 0 );			// FIXME - this might need to depend on which game we're running
		Cvar_SetValue ("dm_realmode", s_realgame_box.curvalue );

	Cbuf_AddText (va("map %s\n", startmap));

	M_ForceMenuOff ();
}

void StartServer_MenuInit( void )
{
	static const char *dm_coop_names[] =
	{
		"deathmatch",
		"bagman / teamplay",
		0
	};
//=======
//PGM
	static const char *yesno_names[] =
	{
		"no",
		"yes",
//		"deathball",
		0
	};

	StartServer_LoadMapList();

	/*
	** initialize the menu stuff
	*/
	s_startserver_menu.x = M_VW() * 0.50;
	s_startserver_menu.nitems = 0;

	s_startmap_list.generic.type = MTYPE_SPINCONTROL;
	s_startmap_list.generic.x	= 0;
	s_startmap_list.generic.y	= 0;
	s_startmap_list.generic.name	= "initial map";
	s_startmap_list.itemnames = ( const char ** ) mapnames;

	s_rules_box.generic.type = MTYPE_SPINCONTROL;
	s_rules_box.generic.x	= 0;
	s_rules_box.generic.y	= 20;
	s_rules_box.generic.name	= "rules";
	s_rules_box.itemnames = dm_coop_names;

	s_rules_box.curvalue = Cvar_VariableValue( "teamplay" ) != 0;
	s_rules_box.generic.callback = RulesChangeFunc;

	s_timelimit_field.generic.type = MTYPE_FIELD;
	s_timelimit_field.generic.name = "time limit";
	s_timelimit_field.generic.flags = QMF_NUMBERSONLY;
	s_timelimit_field.generic.x	= 0;
	s_timelimit_field.generic.y	= 36;
	s_timelimit_field.generic.statusbar = "0 = no limit";
	s_timelimit_field.length = 3;
	s_timelimit_field.visible_length = 3;
	Field_SetText( &s_timelimit_field, Cvar_VariableString("timelimit") );

	s_fraglimit_field.generic.type = MTYPE_FIELD;
	s_fraglimit_field.generic.name = "frag limit";
	s_fraglimit_field.generic.flags = QMF_NUMBERSONLY;
	s_fraglimit_field.generic.x	= 0;
	s_fraglimit_field.generic.y	= 54;
	s_fraglimit_field.generic.statusbar = "0 = no limit";
	s_fraglimit_field.length = 3;
	s_fraglimit_field.visible_length = 3;
	Field_SetText( &s_fraglimit_field, Cvar_VariableString("fraglimit") );

	s_cashlimit_field.generic.type = MTYPE_FIELD;
	s_cashlimit_field.generic.name = "cash limit";
	s_cashlimit_field.generic.flags = QMF_NUMBERSONLY;
	s_cashlimit_field.generic.x	= 0;
	s_cashlimit_field.generic.y	= 72;
	s_cashlimit_field.generic.statusbar = "0 = no limit";
	s_cashlimit_field.length = 5;
	s_cashlimit_field.visible_length = 5;
	Field_SetText( &s_cashlimit_field, Cvar_VariableString( "cashlimit" ) );

	/*
	** maxclients determines the maximum number of players that can join
	** the game.  If maxclients is only "1" then we should default the menu
	** option to 8 players, otherwise use whatever its current value is. 
	** Clamping will be done when the server is actually started.
	*/
	s_maxclients_field.generic.type = MTYPE_FIELD;
	s_maxclients_field.generic.name = "max players";
	s_maxclients_field.generic.flags = QMF_NUMBERSONLY;
	s_maxclients_field.generic.x	= 0;
	s_maxclients_field.generic.y	= 90;
	s_maxclients_field.generic.statusbar = NULL;
	s_maxclients_field.length = 3;
	s_maxclients_field.visible_length = 3;
	if ( Cvar_VariableValue( "maxclients" ) == 1 )
		Field_SetText( &s_maxclients_field, "8" );
	else 
		Field_SetText( &s_maxclients_field, Cvar_VariableString("maxclients") );

	s_hostname_field.generic.type = MTYPE_FIELD;
	s_hostname_field.generic.name = "hostname";
	s_hostname_field.generic.flags = 0;
	s_hostname_field.generic.x	= 0;
	s_hostname_field.generic.y	= 108;
	s_hostname_field.generic.statusbar = 0;
	s_hostname_field.length = 12;
	s_hostname_field.visible_length = 12;
	Field_SetText( &s_hostname_field, Cvar_VariableString("hostname") );

	s_realgame_box.generic.type = MTYPE_SPINCONTROL;
	s_realgame_box.generic.name = "real-mode";
	s_realgame_box.generic.x	= 0;
	s_realgame_box.generic.y	= 126;
	s_realgame_box.itemnames = yesno_names;
	s_realgame_box.curvalue = Cvar_VariableValue( "dm_realmode" );

	s_startserver_dmoptions_action.generic.type = MTYPE_ACTION;
	s_startserver_dmoptions_action.generic.name	= " deathmatch flags";
	s_startserver_dmoptions_action.generic.flags= QMF_LEFT_JUSTIFY;
	s_startserver_dmoptions_action.generic.x	= 24;
	s_startserver_dmoptions_action.generic.y	= 153;
	s_startserver_dmoptions_action.generic.statusbar = 0;
	s_startserver_dmoptions_action.generic.callback = DMOptionsFunc;

	s_startserver_start_action.generic.type = MTYPE_ACTION;
	s_startserver_start_action.generic.name	= " begin";
	s_startserver_start_action.generic.flags= QMF_LEFT_JUSTIFY;
	s_startserver_start_action.generic.x	= 24;
	s_startserver_start_action.generic.y	= 183;
	s_startserver_start_action.generic.callback = StartServerActionFunc;

	Menu_AddItem( &s_startserver_menu, &s_startmap_list );
	Menu_AddItem( &s_startserver_menu, &s_rules_box );
	Menu_AddItem( &s_startserver_menu, &s_timelimit_field );
	Menu_AddItem( &s_startserver_menu, &s_fraglimit_field );
	Menu_AddItem( &s_startserver_menu, &s_cashlimit_field );
	Menu_AddItem( &s_startserver_menu, &s_maxclients_field );
	Menu_AddItem( &s_startserver_menu, &s_hostname_field );
	Menu_AddItem( &s_startserver_menu, &s_realgame_box );
	Menu_AddItem( &s_startserver_menu, &s_startserver_dmoptions_action );
	Menu_AddItem( &s_startserver_menu, &s_startserver_start_action );

	Menu_Center( &s_startserver_menu );

	// call this now to set proper inital state
	RulesChangeFunc ( NULL );
}

void StartServer_MenuDraw(void)
{
	Menu_Draw( &s_startserver_menu );
}

const char *StartServer_MenuKey( int key )
{
	if ( key == K_ESCAPE )
		StartServer_FreeMapList();

	return Default_MenuKey( &s_startserver_menu, key );
}

void M_Menu_StartServer_f (void)
{
	StartServer_MenuInit();
	M_PushMenu( StartServer_MenuDraw, StartServer_MenuKey );
}

/*
=============================================================================

DMOPTIONS BOOK MENU

=============================================================================
*/
static char dmoptions_statusbar[128];

static menuframework_s s_dmoptions_menu;

static menulist_s	s_friendlyfire_box;
static menulist_s	s_falls_box;
static menulist_s	s_weapons_stay_box;
static menulist_s	s_health_box;
static menulist_s	s_spawn_farthest_box;
static menulist_s	s_teamplay_box;
static menulist_s	s_samelevel_box;
static menulist_s	s_force_respawn_box;
static menulist_s	s_armor_box;
static menulist_s	s_allow_exit_box;
static menulist_s	s_infinite_ammo_box;
static menulist_s	s_fixed_fov_box;
static menulist_s	s_autoteams_box;

//ROGUE
//ROGUE


void DMOptions_MenuInit( void )
{
	static const char *yes_no_names[] =
	{
		"no", "yes", 0
	};
	int dmflags = Cvar_VariableValue( "dmflags" );

	s_dmoptions_menu.x = M_VW() * 0.50;
	s_dmoptions_menu.nitems = 0;

	s_falls_box.generic.type = MTYPE_SPINCONTROL;
	s_falls_box.generic.x	= 0;
	s_falls_box.generic.y	= 0;
	s_falls_box.generic.name	= "falling damage";
	s_falls_box.generic.callback = DMFlagCallback;
	s_falls_box.itemnames = yes_no_names;
	s_falls_box.curvalue = ( dmflags & DF_NO_FALLING ) == 0;

	s_weapons_stay_box.generic.type = MTYPE_SPINCONTROL;
	s_weapons_stay_box.generic.x	= 0;
	s_weapons_stay_box.generic.y	= 10;
	s_weapons_stay_box.generic.name	= "weapons stay";
	s_weapons_stay_box.generic.callback = DMFlagCallback;
	s_weapons_stay_box.itemnames = yes_no_names;
	s_weapons_stay_box.curvalue = ( dmflags & DF_WEAPONS_STAY ) != 0;

	s_health_box.generic.type = MTYPE_SPINCONTROL;
	s_health_box.generic.x	= 0;
	s_health_box.generic.y	= 20;
	s_health_box.generic.callback = DMFlagCallback;
	s_health_box.generic.name	= "allow health";
	s_health_box.itemnames = yes_no_names;
	s_health_box.curvalue = ( dmflags & DF_NO_HEALTH ) == 0;

	s_armor_box.generic.type = MTYPE_SPINCONTROL;
	s_armor_box.generic.x	= 0;
	s_armor_box.generic.y	= 30;
	s_armor_box.generic.name	= "allow armor";
	s_armor_box.generic.callback = DMFlagCallback;
	s_armor_box.itemnames = yes_no_names;
	s_armor_box.curvalue = ( dmflags & DF_NO_ARMOR ) == 0;

	s_spawn_farthest_box.generic.type = MTYPE_SPINCONTROL;
	s_spawn_farthest_box.generic.x	= 0;
	s_spawn_farthest_box.generic.y	= 40;
	s_spawn_farthest_box.generic.name	= "spawn farthest";
	s_spawn_farthest_box.generic.callback = DMFlagCallback;
	s_spawn_farthest_box.itemnames = yes_no_names;
	s_spawn_farthest_box.curvalue = ( dmflags & DF_SPAWN_FARTHEST ) != 0;

	s_samelevel_box.generic.type = MTYPE_SPINCONTROL;
	s_samelevel_box.generic.x	= 0;
	s_samelevel_box.generic.y	= 50;
	s_samelevel_box.generic.name	= "same map";
	s_samelevel_box.generic.callback = DMFlagCallback;
	s_samelevel_box.itemnames = yes_no_names;
	s_samelevel_box.curvalue = ( dmflags & DF_SAME_LEVEL ) != 0;

	s_force_respawn_box.generic.type = MTYPE_SPINCONTROL;
	s_force_respawn_box.generic.x	= 0;
	s_force_respawn_box.generic.y	= 60;
	s_force_respawn_box.generic.name	= "force respawn";
	s_force_respawn_box.generic.callback = DMFlagCallback;
	s_force_respawn_box.itemnames = yes_no_names;
	s_force_respawn_box.curvalue = ( dmflags & DF_FORCE_RESPAWN ) != 0;

	s_teamplay_box.generic.type = MTYPE_SPINCONTROL;
	s_teamplay_box.generic.x	= 0;
	s_teamplay_box.generic.y	= 70;
	s_teamplay_box.generic.name	= "teamplay by model & skin";
	s_teamplay_box.generic.callback = DMFlagCallback;
	s_teamplay_box.itemnames = yes_no_names;
	s_teamplay_box.curvalue = ( dmflags & DF_MODELTEAMS ) != 0;

	s_allow_exit_box.generic.type = MTYPE_SPINCONTROL;
	s_allow_exit_box.generic.x	= 0;
	s_allow_exit_box.generic.y	= 80;
	s_allow_exit_box.generic.name	= "allow exit";
	s_allow_exit_box.generic.callback = DMFlagCallback;
	s_allow_exit_box.itemnames = yes_no_names;
	s_allow_exit_box.curvalue = ( dmflags & DF_ALLOW_EXIT ) != 0;

	s_infinite_ammo_box.generic.type = MTYPE_SPINCONTROL;
	s_infinite_ammo_box.generic.x	= 0;
	s_infinite_ammo_box.generic.y	= 90;
	s_infinite_ammo_box.generic.name	= "infinite ammo";
	s_infinite_ammo_box.generic.callback = DMFlagCallback;
	s_infinite_ammo_box.itemnames = yes_no_names;
	s_infinite_ammo_box.curvalue = ( dmflags & DF_INFINITE_AMMO ) != 0;

	s_fixed_fov_box.generic.type = MTYPE_SPINCONTROL;
	s_fixed_fov_box.generic.x	= 0;
	s_fixed_fov_box.generic.y	= 100;
	s_fixed_fov_box.generic.name	= "fixed FOV";
	s_fixed_fov_box.generic.callback = DMFlagCallback;
	s_fixed_fov_box.itemnames = yes_no_names;
	s_fixed_fov_box.curvalue = ( dmflags & DF_FIXED_FOV ) != 0;

	s_friendlyfire_box.generic.type = MTYPE_SPINCONTROL;
	s_friendlyfire_box.generic.x	= 0;
	s_friendlyfire_box.generic.y	= 110;
	s_friendlyfire_box.generic.name	= "Friendly Damage";
	s_friendlyfire_box.generic.callback = DMFlagCallback;
	s_friendlyfire_box.itemnames = yes_no_names;
	s_friendlyfire_box.curvalue = ( dmflags & DF_NO_FRIENDLY_FIRE ) == 0;

	s_autoteams_box.generic.type = MTYPE_SPINCONTROL;
	s_autoteams_box.generic.x	= 0;
	s_autoteams_box.generic.y	= 120;
	s_autoteams_box.generic.name	= "Auto Assign Teams";
	s_autoteams_box.generic.callback = DMFlagCallback;
	s_autoteams_box.itemnames = yes_no_names;
	s_autoteams_box.curvalue = ( dmflags & DF_AUTO_JOIN_TEAM ) != 0;
//ROGUE
//============

	Menu_AddItem( &s_dmoptions_menu, &s_falls_box );
	Menu_AddItem( &s_dmoptions_menu, &s_weapons_stay_box );
	Menu_AddItem( &s_dmoptions_menu, &s_health_box );
	Menu_AddItem( &s_dmoptions_menu, &s_armor_box );
	Menu_AddItem( &s_dmoptions_menu, &s_spawn_farthest_box );
	Menu_AddItem( &s_dmoptions_menu, &s_samelevel_box );
	Menu_AddItem( &s_dmoptions_menu, &s_force_respawn_box );
	Menu_AddItem( &s_dmoptions_menu, &s_teamplay_box );
	Menu_AddItem( &s_dmoptions_menu, &s_allow_exit_box );
	Menu_AddItem( &s_dmoptions_menu, &s_infinite_ammo_box );
	Menu_AddItem( &s_dmoptions_menu, &s_fixed_fov_box );
	Menu_AddItem( &s_dmoptions_menu, &s_friendlyfire_box );
	Menu_AddItem( &s_dmoptions_menu, &s_autoteams_box );
//ROGUE
//=======

	Menu_Center( &s_dmoptions_menu );

	// set the original dmflags statusbar
	DMFlagCallback( 0 );
	Menu_SetStatusBar( &s_dmoptions_menu, dmoptions_statusbar );
}

/* DMFlagCallback: Kingpin's box set; the bit values are the Quake II DF_ ones (friendly fire 256, falling 8, weapons stay 4,
   exit 4096, health 1, spawn farthest 512, model teams 128, same level 32, force respawn 1024, armor 2048, infinite ammo 8192, fixed FOV 32768)
   plus the auto assign teams box (DF_AUTO_JOIN_TEAM, 2) */
static void DMFlagCallback( void *self )
{
	menulist_s *f = ( menulist_s * ) self;
	int flags;
	int bit = 0;

	flags = Cvar_VariableValue( "dmflags" );

	if ( f == &s_friendlyfire_box )
	{
		if ( f->curvalue )
			flags &= ~DF_NO_FRIENDLY_FIRE;
		else
			flags |= DF_NO_FRIENDLY_FIRE;
		goto setvalue;
	}
	else if ( f == &s_falls_box )
	{
		if ( f->curvalue )
			flags &= ~DF_NO_FALLING;
		else
			flags |= DF_NO_FALLING;
		goto setvalue;
	}
	else if ( f == &s_weapons_stay_box )
		bit = DF_WEAPONS_STAY;
	else if ( f == &s_allow_exit_box )
		bit = DF_ALLOW_EXIT;
	else if ( f == &s_health_box )
	{
		if ( f->curvalue )
			flags &= ~DF_NO_HEALTH;
		else
			flags |= DF_NO_HEALTH;
		goto setvalue;
	}
	else if ( f == &s_spawn_farthest_box )
		bit = DF_SPAWN_FARTHEST;
	else if ( f == &s_teamplay_box )
	{
		if ( f->curvalue )
			flags |= DF_MODELTEAMS;
		else
			flags &= ~DF_MODELTEAMS;
		goto setvalue;
	}
	else if ( f == &s_samelevel_box )
		bit = DF_SAME_LEVEL;
	else if ( f == &s_force_respawn_box )
		bit = DF_FORCE_RESPAWN;
	else if ( f == &s_armor_box )
	{
		if ( f->curvalue )
			flags &= ~DF_NO_ARMOR;
		else
			flags |= DF_NO_ARMOR;
		goto setvalue;
	}
	else if ( f == &s_infinite_ammo_box )
		bit = DF_INFINITE_AMMO;
	else if ( f == &s_fixed_fov_box )
		bit = DF_FIXED_FOV;
	else if ( f == &s_autoteams_box )
		bit = DF_AUTO_JOIN_TEAM;
//ROGUE
//=======

	if ( f )
	{
		if ( f->curvalue == 0 )
			flags &= ~bit;
		else
			flags |= bit;
	}

setvalue:
	Cvar_SetValue ("dmflags", flags);

	Com_sprintf( dmoptions_statusbar, sizeof( dmoptions_statusbar ), "dmflags = %d", flags );

}

void DMOptions_MenuDraw(void)
{
	Menu_Draw( &s_dmoptions_menu );
}

const char *DMOptions_MenuKey( int key )
{
	return Default_MenuKey( &s_dmoptions_menu, key );
}

void M_Menu_DMOptions_f (void)
{
	DMOptions_MenuInit();
	M_PushMenu( DMOptions_MenuDraw, DMOptions_MenuKey );
}
/*
=============================================================================

ADDRESS BOOK MENU

=============================================================================
*/
#define NUM_ADDRESSBOOK_ENTRIES 9

static menuframework_s	s_addressbook_menu;
static menufield_s		s_addressbook_fields[NUM_ADDRESSBOOK_ENTRIES];

void AddressBook_MenuInit( void )
{
	int i;

	s_addressbook_menu.x = M_VW() / 2 - 142;
	s_addressbook_menu.y = M_VH() / 2 - 58;
	s_addressbook_menu.nitems = 0;

	for ( i = 0; i < NUM_ADDRESSBOOK_ENTRIES; i++ )
	{
		cvar_t *adr;
		char buffer[20];

		Com_sprintf( buffer, sizeof( buffer ), "adr%d", i );

		adr = Cvar_Get( buffer, "", CVAR_ARCHIVE );

		s_addressbook_fields[i].generic.type = MTYPE_FIELD;
		s_addressbook_fields[i].generic.name = 0;
		s_addressbook_fields[i].generic.callback = 0;
		s_addressbook_fields[i].generic.x		= 0;
		s_addressbook_fields[i].generic.y		= i * 18 + 0;
		s_addressbook_fields[i].generic.localdata[0] = i;
		s_addressbook_fields[i].length			= 60;
		s_addressbook_fields[i].visible_length	= 30;

		Field_SetText( &s_addressbook_fields[i], adr->string );

		Menu_AddItem( &s_addressbook_menu, &s_addressbook_fields[i] );
	}
}

const char *AddressBook_MenuKey( int key )
{
	if ( key == K_ESCAPE )
	{
		int index;
		char buffer[20];

		for ( index = 0; index < NUM_ADDRESSBOOK_ENTRIES; index++ )
		{
			Com_sprintf( buffer, sizeof( buffer ), "adr%d", index );
			Cvar_Set( buffer, s_addressbook_fields[index].buffer );
		}
	}
	return Default_MenuKey( &s_addressbook_menu, key );
}

void AddressBook_MenuDraw(void)
{
	M_Banner( "m_banner_addressbook" );
	Menu_Draw( &s_addressbook_menu );
}

void M_Menu_AddressBook_f(void)
{
	AddressBook_MenuInit();
	M_PushMenu( AddressBook_MenuDraw, AddressBook_MenuKey );
}

/*
=============================================================================

PLAYER CONFIG MENU

=============================================================================
*/
static menuframework_s	s_player_config_menu;
static menufield_s		s_player_name_field;
static menulist_s		s_player_model_box;
static menuseparator_s	s_player_model_title;

// Kingpin: head / body / legs skin pickers, four extras pickers and the download-skins picker
static menulist_s		s_player_head_skin_list;
static menulist_s		s_playerconfig_body_box;
static menulist_s		s_legs_box;
static menulist_s		s_extra_box_control[4];
static menulist_s		s_player_download_box;
static menuseparator_s	s_player_head_title;
static menuseparator_s	s_player_body_part_line;
static menuseparator_s	s_legs_label_separator;
static menuseparator_s	s_player_extras_titles[4];
static menuseparator_s	s_download_skins_title;
int s_rate_i = 0;								// the loop counter lives in memory
static int s_player_model_sel = 0;
char currentskin[1024];							// "hhh bbb lll" skin numbers (1024 like Quake II's PlayerConfig_MenuInit local)
char currentdirectory[1024];					// model directory of the skin cvar
char currentextras[32];
int kp_extras_sel[4];

#define MAX_DISPLAYNAME 32
#define MAX_PLAYERMODELS 128

// Kingpin's model info: body / legs / head skin counts and name lists, the display name and the directory
// (pmicmpfnc sorts by it), then kp_rest: the skin directories and the extras (PMI_* below)
typedef struct
{
	int		nskins;
	int		nskins_legs;
	int		nskins_head;
	char	**skindisplaynames;
	char	**skindisplaynames_legs;
	char	**skindisplaynames_head;
	char	displayname[16];
	char	directory[MAX_QPATH];
	char	kp_rest[0x368 - 0x68];
} playermodelinfo_s;

static playermodelinfo_s s_pmi[MAX_PLAYERMODELS];
static char *s_pmnames[MAX_PLAYERMODELS];
static int s_numplayermodels;

// Kingpin: the skin chosen per player model: 128 models x { legs, head, body } skin index;
// the player setup menu (ModelCallback loads the selection of s_player_model into the three skin pickers, PlayerConfig_MenuDraw
// stores it back) and PlayerConfig_ClearSkinSelection (called from CL_InitLocal) clears it
static int s_skin_selected_table[0x180];

static int s_head_skin = -1;
static int s_body_skin = -1;
static int s_legs_skin = -1;


void PlayerConfig_ClearSkinSelection( void )
{
	int i;

	for ( i = 0; i < 0x180; i++ )
		s_skin_selected_table[i] = 0;
}

/* PlayerConfig_FreeSkinNames: frees the body, head and legs skin name lists of one model entry and clears them. */
static void PlayerConfig_FreeSkinNames( playermodelinfo_s *pmi )
{
	FreeFileList( pmi->skindisplaynames_head, pmi->nskins_head );
	pmi->skindisplaynames_head = 0;
	pmi->nskins_head = 0;

	FreeFileList( pmi->skindisplaynames, pmi->nskins );
	pmi->skindisplaynames = 0;
	pmi->nskins = 0;

	FreeFileList( pmi->skindisplaynames_legs, pmi->nskins_legs );
	pmi->skindisplaynames_legs = 0;
	pmi->nskins_legs = 0;
}

/* PlayerConfig_FreeAllSkinNames: every entry, including the one a skipped model part-filled past the last model */
static void PlayerConfig_FreeAllSkinNames( void )
{
	int i;

	for ( i = 0; i < MAX_PLAYERMODELS; i++ )
		PlayerConfig_FreeSkinNames( &s_pmi[i] );
}

int PlayerConfig_ScanAndSelect( void )
{
	int k;

	PlayerConfig_ScanDirectories();

	if ( !s_numplayermodels )
		return 0;

	Cvar_SetValue( "hand", 0 );

	CL_CopyString( currentdirectory, skin->string, sizeof( currentdirectory ) );
	if ( strchr( currentdirectory, '/' ) )
	{
		strcpy( currentskin, strchr( currentdirectory, '/' ) + 1 );
		*strchr( currentdirectory, '/' ) = 0;
	}
	else if ( strchr( currentdirectory, '\\' ) )
	{
		strcpy( currentskin, strchr( currentdirectory, '\\' ) + 1 );
		*strchr( currentdirectory, '\\' ) = 0;
	}
	else
	{
		strcpy( currentdirectory, "male_thug" );
		strcpy( currentskin, "001 001 001" );
	}

	qsort( s_pmi, s_numplayermodels, sizeof( s_pmi[0] ), pmicmpfnc );

	memset( s_pmnames, 0, sizeof( s_pmnames ) );
	for ( s_rate_i = 0; s_rate_i < s_numplayermodels; s_rate_i++ )
	{
		s_pmnames[s_rate_i] = s_pmi[s_rate_i].displayname;
		if ( Q_stricmp( s_pmi[s_rate_i].directory, currentdirectory ) == 0 )
		{
			s_player_model_sel = s_rate_i;
			if ( strlen( currentskin ) < 11 )
				break;
			{
				currentskin[7] = 0;
				currentskin[3] = 0;
				for ( k = 0; k < s_pmi[s_rate_i].nskins_head; k++ )
					if ( Q_stricmp( s_pmi[s_rate_i].skindisplaynames_head[k] + 5, currentskin ) == 0 )
					{
						s_head_skin = k;
						break;
					}
				for ( k = 0; k < s_pmi[s_rate_i].nskins; k++ )
					if ( Q_stricmp( s_pmi[s_rate_i].skindisplaynames[k] + 5, currentskin + 4 ) == 0 )
					{
						s_body_skin = k;
						break;
					}
				for ( k = 0; k < s_pmi[s_rate_i].nskins_legs; k++ )
					if ( Q_stricmp( s_pmi[s_rate_i].skindisplaynames_legs[k] + 5, currentskin + 8 ) == 0 )
					{
						s_legs_skin = k;
						break;
					}
				currentskin[7] = ' ';
				currentskin[3] = ' ';
			}
		}
	}
	if ( s_head_skin < 0 )
		s_head_skin = 0;
	if ( s_body_skin < 0 )
		s_body_skin = 0;
	if ( s_legs_skin < 0 )
		s_legs_skin = 0;

	for ( k = 0; k < 4; k++ )
		kp_extras_sel[k] = 0;
	CL_CopyString( currentextras, extras->string, sizeof( currentextras ) );
	for ( s_rate_i = 0; s_rate_i < 4 && currentextras[s_rate_i]; s_rate_i++ )
		kp_extras_sel[s_rate_i] = currentextras[s_rate_i] - '0';
	return 1;
}


/* PlayerConfig_ScanSkins: the sorted names of the skins matching PATTERN ("/body_*.tga") in the folder of the model
   MODELDIR (players/<model>), or in SKINDIR (a folder under the game directory) when that is set. p1.tga and p2.tga are
   skipped, folder and extension are stripped. Returns NULL when no file matches; otherwise *COUNT names. The caller
   owns the list. FS_ListFiles counts its end marker, hence nfiles - 1 files. */
static char **PlayerConfig_ScanSkins( const char *modeldir, const char *skindir, const char *pattern, int *count )
{
	char scratch[1024];
	char **filenames;
	char **skinnames;
	char *name, *slash, *bslash, *c, *src;
	int nfiles, nskins = 0, k, j, pos;

	strcpy( scratch, modeldir );
	if ( *skindir )
	{
		src = strstr( scratch, "players/" );
		strcpy( src, skindir );
	}
	strcat( scratch, pattern );
	filenames = FS_ListFiles( scratch, &nfiles, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM );
	if ( !filenames )
		return NULL;

	skinnames = calloc( nfiles + 1, sizeof( char * ) );
	for ( k = 0; k < nfiles - 1; k++ )
	{
		if ( strstr( filenames[k], "p1.tga" ) || strstr( filenames[k], "p2.tga" ) )
			continue;
		slash = strrchr( filenames[k], '/' );
		bslash = strrchr( filenames[k], '\\' );
		c = slash > bslash ? slash : bslash;
		strcpy( scratch, c + 1 );
		if ( strrchr( scratch, '.' ) )
			*strrchr( scratch, '.' ) = 0;
		name = strdup( scratch );
		// sorted insert
		for ( pos = 0; pos < nskins; pos++ )
			if ( strcmp( skinnames[pos], name ) > 0 )
				break;
		for ( j = nskins; j > pos; j-- )
			skinnames[j] = skinnames[j - 1];
		skinnames[pos] = name;
		nskins++;
	}
	FreeFileList( filenames, nfiles );
	*count = nskins;
	return skinnames;
}

/* PlayerConfig_ScanDirectories: Kingpin's player model scan. Per players/<model> directory:
   skinfolder.txt names the directories of the body / head / legs skins ("body:dir" lines, else one directory for all),
   extras.txt lists up to four extras groups ("1".."9" selects a group and its title, "+" adds an entry), then body.mdx has to exist
   and the sorted lists of body_*.tga / head_*.tga / legs_*.tga skins (p1.tga and p2.tga skipped) are collected.
   playermodelinfo_s.kp_rest holds the body, head and legs skin directories, the extras (4 groups of 8 names: the first
   entry "N/A", then "none" for a selected group) and the 4 extras group titles ("(unused)"). */
#define PMI_BODYDIR( p )	( ( p )->kp_rest )
#define PMI_DIRLEN	0x40		// the room of each of the three skin folder names
#define PMI_HEADDIR( p )	( ( p )->kp_rest + PMI_DIRLEN )
#define PMI_LEGSDIR( p )	( ( p )->kp_rest + 2 * PMI_DIRLEN )
#define PMI_EXTRAS( p, e, n )	( ( p )->kp_rest + 0xC0 + ( e ) * 0x80 + ( n ) * 0x10 )
#define PMI_EXTRATITLE( p, e )	( ( p )->kp_rest + 0x2C0 + ( e ) * 0x10 )

static qboolean PlayerConfig_ScanDirectories( void )
{
	char findname[1024];
	char scratch[1024];
	char skinfolder[3][64];
	char junk[16];
	int ndirs = 0, npms;
	char **dirnames;
	char **skinnames;
	char *path = NULL;
	char *body_dir, *head_dir, *legs_dir;
	char *a, *b, *c;
	int i, k = 0, m, nskins;	// k is also the skinfolder loop counter and the extras group (0 before the first)
	char ch;
	FILE *f;
	FILE *fp;		/* fp, m and n: the extras file, the init and '+' counters */
	int n;

	PlayerConfig_FreeAllSkinNames();
	s_numplayermodels = 0;

	/*
	** get a list of directories
	*/
	do 
	{
		path = FS_NextPath( path );
		Com_sprintf( findname, sizeof(findname), "%s/players/*.*", path );

		if ( ( dirnames = FS_ListFiles( findname, &ndirs, SFF_SUBDIR, 0 ) ) != 0 )
			break;
	} while ( path );

	if ( !dirnames )
		return false;

	/*
	** go through the subdirectories
	*/
	npms = ndirs;
	if ( npms > MAX_PLAYERMODELS )
		npms = MAX_PLAYERMODELS;

	for ( i = 0; i < npms; i++ )
	{
		if ( dirnames[i] == 0 )
			continue;

		// verify the existence of tris.md2
		// skinfolder.txt: where the body / head / legs skins of this model live
		strcpy( scratch, dirnames[i] );
		strcat( scratch, "/skinfolder.txt" );
		f = FS_fopen( scratch, "r" );
		memset( skinfolder, 0, sizeof( skinfolder ) );
		body_dir = head_dir = legs_dir = skinfolder[0];
		if ( f )
		{
			(void)!fscanf( f, "%63s\n%63s\n%63s", skinfolder[0], skinfolder[1], skinfolder[2] );
			fclose( f );
			if ( skinfolder[0][0] )
			{
				if ( !strstr( skinfolder[0], "body:" ) && !strstr( skinfolder[0], "legs:" ) && !strstr( skinfolder[0], "head:" ) )
				{
					body_dir = head_dir = legs_dir = skinfolder[0];
				}
				else
				{
					// Kingpin: this loop counter is the extras group variable below (it ends at 3),
					// so a '+' line before any digit line adds to group 3 here and to a stale group otherwise
					for ( k = 0; k < 3; k++ )
					{
						if ( strstr( skinfolder[k], "body:" ) )
							body_dir = skinfolder[k] + 5;
						else if ( strstr( skinfolder[k], "head:" ) )
							head_dir = skinfolder[k] + 5;
						else if ( strstr( skinfolder[k], "legs:" ) )
							legs_dir = skinfolder[k] + 5;
					}
				}
			}
		}

		// extras.txt
		strcpy( scratch, dirnames[i] );
		strcat( scratch, "/extras.txt" );
		fp = FS_fopen( scratch, "r" );
		memset( PMI_EXTRAS( &s_pmi[s_numplayermodels], 0, 0 ), 0, 0x200 );
		for ( m = 0; m < 4; m++ )
		{
			strcpy( PMI_EXTRATITLE( &s_pmi[s_numplayermodels], m ), "(unused)" );
			strcpy( PMI_EXTRAS( &s_pmi[s_numplayermodels], m, 0 ), "N/A" );
		}
		if ( fp )
		{
			while ( fscanf( fp, "%c", &ch ) == 1 )
			{
				if ( ch >= '1' && ch <= '9' )
				{
					k = ch - '1';
					// the four groups have room for their titles; a title of a group past them is read and dropped
					(void)!fscanf( fp, " %15s\n", k < 4 ? PMI_EXTRATITLE( &s_pmi[s_numplayermodels], k ) : junk );
					if ( k < 4 )
						strcpy( PMI_EXTRAS( &s_pmi[s_numplayermodels], k, 0 ), "none" );
				}
				else if ( ch == '+' )
				{
					for ( n = 0; n < 8 && k < 4; n++ )
						if ( !*PMI_EXTRAS( &s_pmi[s_numplayermodels], k, n ) )
							break;
					(void)!fscanf( fp, "%15s\n", n == 8 || k > 3 ? junk : PMI_EXTRAS( &s_pmi[s_numplayermodels], k, n ) );
				}
			}
			fclose( fp );
		}

		// verify the existence of body.mdx
		strcpy( scratch, dirnames[i] );
		strcat( scratch, "/body.mdx" );
		FS_CasePath( scratch );
		if ( !Sys_FindFirst( scratch, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM ) )
		{
			free( dirnames[i] );
			dirnames[i] = 0;
			Sys_FindClose();
			continue;
		}
		Sys_FindClose();

		// a model needs at least one body, head and legs skin (a model skipped part-way leaves its lists in this entry)
		PlayerConfig_FreeSkinNames( &s_pmi[s_numplayermodels] );
		skinnames = PlayerConfig_ScanSkins( dirnames[i], body_dir, "/body_*.tga", &nskins );
		if ( !skinnames )
		{
			free( dirnames[i] );
			dirnames[i] = 0;
			continue;
		}
		s_pmi[s_numplayermodels].nskins = nskins;
		s_pmi[s_numplayermodels].skindisplaynames = skinnames;

		skinnames = PlayerConfig_ScanSkins( dirnames[i], head_dir, "/head_*.tga", &nskins );
		if ( !skinnames )
		{
			free( dirnames[i] );
			dirnames[i] = 0;
			continue;
		}
		s_pmi[s_numplayermodels].nskins_head = nskins;
		s_pmi[s_numplayermodels].skindisplaynames_head = skinnames;

		skinnames = PlayerConfig_ScanSkins( dirnames[i], legs_dir, "/legs_*.tga", &nskins );
		if ( !skinnames )
		{
			free( dirnames[i] );
			dirnames[i] = 0;
			continue;
		}
		s_pmi[s_numplayermodels].nskins_legs = nskins;
		s_pmi[s_numplayermodels].skindisplaynames_legs = skinnames;

		// make short name for the model
		a = strrchr( dirnames[i], '/' );
		b = strrchr( dirnames[i], '\\' );

		if ( a > b )
			c = a;
		else
			c = b;

		// the folders the skins are looked in (the model's own when there are no skin folders): a model whose folder
		// names do not fit their fields is left out, not cut
		{
			const char	*own = strstr( dirnames[i], "players" );
			const char	*dirs[3] = { own, own, own };
			int			k, fits = (int)strlen( c + 1 ) < (int)sizeof( s_pmi[0].directory );

			if ( *body_dir )
			{
				dirs[0] = body_dir;
				dirs[1] = head_dir;
				dirs[2] = legs_dir;
			}
			for ( k = 0; k < 3; k++ )
				fits = fits && dirs[k] && strlen( dirs[k] ) < PMI_DIRLEN;
			if ( !fits )
			{
				free( dirnames[i] );
				dirnames[i] = 0;
				continue;
			}

			strncpy( s_pmi[s_numplayermodels].displayname, c + 1, 15 );
			snprintf( s_pmi[s_numplayermodels].directory, sizeof( s_pmi[s_numplayermodels].directory ), "%s", c + 1 );
			snprintf( PMI_BODYDIR( &s_pmi[s_numplayermodels] ), PMI_DIRLEN, "%s", dirs[0] );
			snprintf( PMI_HEADDIR( &s_pmi[s_numplayermodels] ), PMI_DIRLEN, "%s", dirs[1] );
			snprintf( PMI_LEGSDIR( &s_pmi[s_numplayermodels] ), PMI_DIRLEN, "%s", dirs[2] );
		}

		s_numplayermodels++;
		continue;
	}
	if ( dirnames )
		FreeFileList( dirnames, ndirs );
	return true;
}

static void FreeFileList( char **list, int n )
{
	int i;

	for ( i = 0; i < n; i++ )
	{
		if ( list[i] )
		{
			free( list[i] );
			list[i] = 0;
		}
	}
	free( list );
}

static int pmicmpfnc( const void *_a, const void *_b )
{
	const playermodelinfo_s *a = ( const playermodelinfo_s * ) _a;
	const playermodelinfo_s *b = ( const playermodelinfo_s * ) _b;

	/*
	** sort by male, female, then alphabetical
	*/
	if ( strcmp( a->directory, "male" ) == 0 )
		return -1;
	else if ( strcmp( b->directory, "male" ) == 0 )
		return 1;

	if ( strcmp( a->directory, "female" ) == 0 )
		return -1;
	else if ( strcmp( b->directory, "female" ) == 0 )
		return 1;

	return strcmp( a->directory, b->directory );
}


/* PlayerConfig_ScanAndSelect (runs the directory scan, then selects the model/skin named by the skin cvar), ModelCallback / RateCallback /
   PlayerConfig_DownloadCallback: the box callbacks, PlayerConfig_FillExtrasLists: fills the extras name table s_accessory_items for the selected
   model (Quake II names where the behaviour matches: RateCallback is the same code). */
int PlayerConfig_ScanAndSelect( void );
/* Forward declarations of the callbacks defined after PlayerConfig_MenuInit. */
void ModelCallback( void * );
void PlayerConfig_DownloadCallback( void * );
void PlayerConfig_FillExtrasLists( void );

qboolean PlayerConfig_MenuInit( void )
{
	int j;

	static const char *yesno_names[] = {
		"no",
		"yes", 0 };

	if ( !PlayerConfig_ScanAndSelect() )
		return false;

	s_player_config_menu.x = M_VW() / 2; 
	s_player_config_menu.y = M_VH() / 2;
	s_player_config_menu.nitems = 0;
	s_player_config_menu.xoffset = -70;
	s_player_config_menu.yoffset = -20;

	s_player_name_field.generic.type = MTYPE_FIELD;
	s_player_name_field.generic.name = "name";
	s_player_name_field.generic.callback = 0;
	s_player_name_field.generic.x		= 0;
	s_player_name_field.generic.y		= 0;
	s_player_name_field.length	= 20;
	s_player_name_field.visible_length = 20;
	Field_SetText( &s_player_name_field, name->string );

	s_player_model_title.generic.type = MTYPE_SEPARATOR;
	s_player_model_title.generic.name = "model";
	s_player_model_title.generic.x    = -16;
	s_player_model_title.generic.y	 = 60;

	s_player_model_box.generic.x	= -86;
	s_player_model_box.generic.type = MTYPE_SPINCONTROL;
	s_player_model_box.generic.y	= 70;
	s_player_model_box.generic.callback = ModelCallback;
	s_player_model_box.generic.cursor_offset = -8;
	s_player_model_box.curvalue = s_player_model_sel;
	s_player_model_box.itemnames = ( const char ** ) s_pmnames;

	s_player_head_title.generic.type = MTYPE_SEPARATOR;
	s_player_head_title.generic.name = "head skin";
	s_player_head_title.generic.x    = -16;
	s_player_head_title.generic.y	 = 90;

	s_player_head_skin_list.generic.type = MTYPE_SPINCONTROL;
	s_player_head_skin_list.generic.x	= -86;
	s_player_head_skin_list.generic.y	= 100;
	s_player_head_skin_list.generic.name	= 0;
	s_player_head_skin_list.generic.callback = 0;
	s_player_head_skin_list.generic.cursor_offset = -8;
	s_player_head_skin_list.curvalue = s_head_skin;
	s_player_head_skin_list.itemnames = (const char **)s_pmi[s_player_model_sel].skindisplaynames_head;

	s_player_body_part_line.generic.type = MTYPE_SEPARATOR;
	s_player_body_part_line.generic.name = "body skin";
	s_player_body_part_line.generic.x    = -16;
	s_player_body_part_line.generic.y	 = 110;

	s_playerconfig_body_box.generic.type = MTYPE_SPINCONTROL;
	s_playerconfig_body_box.generic.x	= -86;
	s_playerconfig_body_box.generic.y	= 120;
	s_playerconfig_body_box.generic.name	= 0;
	s_playerconfig_body_box.generic.callback = 0;
	s_playerconfig_body_box.generic.cursor_offset = -8;
	s_playerconfig_body_box.curvalue = s_body_skin;
	s_playerconfig_body_box.itemnames = (const char **)s_pmi[s_player_model_sel].skindisplaynames;

	s_legs_label_separator.generic.type = MTYPE_SEPARATOR;
	s_legs_label_separator.generic.name = "legs skin";
	s_legs_label_separator.generic.x    = -16;
	s_legs_label_separator.generic.y	 = 130;

	s_legs_box.generic.type = MTYPE_SPINCONTROL;
	s_legs_box.generic.x	= -86;
	s_legs_box.generic.y	= 140;
	s_legs_box.generic.name	= 0;
	s_legs_box.generic.callback = 0;
	s_legs_box.generic.cursor_offset = -8;
	s_legs_box.curvalue = s_legs_skin;
	s_legs_box.itemnames = (const char **)s_pmi[s_player_model_sel].skindisplaynames_legs;

	for ( j = 0; j < 4; j++ )
	{
		s_player_extras_titles[j].generic.type = MTYPE_SEPARATOR;
		s_player_extras_titles[j].generic.name = "extras";
		s_player_extras_titles[j].generic.x    = -16;
		s_player_extras_titles[j].generic.y	 = 165 + j * 20;

		s_extra_box_control[j].generic.type = MTYPE_SPINCONTROL;
		s_extra_box_control[j].generic.x	= -86;
		s_extra_box_control[j].generic.y	= 175 + j * 20;
		s_extra_box_control[j].generic.name	= 0;
		s_extra_box_control[j].generic.callback = 0;
		s_extra_box_control[j].generic.cursor_offset = -8;
		s_extra_box_control[j].curvalue = kp_extras_sel[j];
	}
	PlayerConfig_FillExtrasLists();

	// J2: "connect speed" (rate) is not in the menu any more, as the community patch (the cvar stays, console only)
	s_download_skins_title.generic.type = MTYPE_SEPARATOR;
	s_download_skins_title.generic.name	= "download skins";
	s_download_skins_title.generic.x	= -16;
	s_download_skins_title.generic.y	 = 275;
	s_player_download_box.generic.type = MTYPE_SPINCONTROL;
	s_player_download_box.generic.x	= -86;
	s_player_download_box.generic.y	= 285;
	s_player_download_box.generic.name	= NULL;
	s_player_download_box.generic.cursor_offset = -8;
	s_player_download_box.generic.callback = PlayerConfig_DownloadCallback;
	s_player_download_box.curvalue = Cvar_VariableValue( "allow_download_players" );
	s_player_download_box.itemnames = yesno_names;

	Menu_AddItem( &s_player_config_menu, &s_player_name_field );
	Menu_AddItem( &s_player_config_menu, &s_player_model_title );
	Menu_AddItem( &s_player_config_menu, &s_player_model_box );
	if ( s_player_head_skin_list.itemnames )
	{
		Menu_AddItem( &s_player_config_menu, &s_player_head_title );
		Menu_AddItem( &s_player_config_menu, &s_player_head_skin_list );
	}
	if ( s_playerconfig_body_box.itemnames )
	{
		Menu_AddItem( &s_player_config_menu, &s_player_body_part_line );
	Menu_AddItem( &s_player_config_menu, &s_playerconfig_body_box );
	}
	if ( s_legs_box.itemnames )
	{
		Menu_AddItem( &s_player_config_menu, &s_legs_label_separator );
		Menu_AddItem( &s_player_config_menu, &s_legs_box );
	}
	for ( j = 0; j < 4; j++ )
	{
		Menu_AddItem( &s_player_config_menu, &s_player_extras_titles[j] );
		Menu_AddItem( &s_player_config_menu, &s_extra_box_control[j] );
	}
	Menu_AddItem( &s_player_config_menu, &s_download_skins_title );
	Menu_AddItem( &s_player_config_menu, &s_player_download_box );

	Menu_Center( &s_player_config_menu );

	return true;
}

void PlayerConfig_MenuDraw( void );

const char *PlayerConfig_MenuKey (int key);

void PlayerConfig_DownloadCallback( void *self )
{
	Cvar_SetValue( "allow_download_players", s_player_download_box.curvalue );
}

// Kingpin player setup preview state
static int s_modelyaw;							// set to 180 at the end of PlayerConfig_MenuDraw
static float xoff;							// 20.0 at the end of PlayerConfig_MenuDraw
static int s_anim_start = 0;							// first frame of the running sequence
static int s_anim_end = 31;							// last frame of the running sequence
static int s_anim_table[4][2] = { { 0, 31 }, { 37, 46 }, { 47, 62 }, { 63, 77 } };	// idle loop, then three random sequences

int	m_mainmenu_active;
static char	*s_accessory_items[4 * 9];		// 4 groups x (8 names and the NULL that ends the list)

void PlayerConfig_FillExtrasLists( void )
{
	int g, n;

	for ( g = 0; g < 4; g++ )
	{
		memset( &s_accessory_items[g * 9], 0, 9 * sizeof( char * ) );
		for ( n = 0; n < 8; n++ )
		{
			if ( !*PMI_EXTRAS( (&s_pmi[s_player_model_box.curvalue]), g, n ) )
				break;
			s_accessory_items[g * 9 + n] = PMI_EXTRAS( (&s_pmi[s_player_model_box.curvalue]), g, n );
		}
		s_extra_box_control[g].itemnames = ( const char ** ) &s_accessory_items[g * 9];
		// the current value comes from a cvar: outside the group's names it is none
		if ( s_extra_box_control[g].curvalue < 0 || s_extra_box_control[g].curvalue > 7 ||
			!*PMI_EXTRAS( (&s_pmi[s_player_model_box.curvalue]), g, s_extra_box_control[g].curvalue ) )
			s_extra_box_control[g].curvalue = 0;
		s_player_extras_titles[g].generic.name = PMI_EXTRATITLE( (&s_pmi[s_player_model_box.curvalue]), g );
	}
}

/* ModelCallback: loads the remembered skin choice of the selected model into the body / legs / head pickers
   (curvalue and itemnames), then refreshes the extras lists. */
void ModelCallback( void *unused )
{
	s_playerconfig_body_box.curvalue = s_skin_selected_table[s_player_model_box.curvalue * 3 + 2];
	s_playerconfig_body_box.itemnames = (const char **)s_pmi[s_player_model_box.curvalue].skindisplaynames;
	s_legs_box.curvalue = s_skin_selected_table[s_player_model_box.curvalue * 3];
	s_legs_box.itemnames = (const char **)s_pmi[s_player_model_box.curvalue].skindisplaynames_legs;
	s_player_head_skin_list.curvalue = s_skin_selected_table[s_player_model_box.curvalue * 3 + 1];
	s_player_head_skin_list.itemnames = (const char **)s_pmi[s_player_model_box.curvalue].skindisplaynames_head;
	PlayerConfig_FillExtrasLists();
}

/* PlayerConfig_MenuDraw: stores the three skin choices of the selected model, then draws the preview:
   legs, body, head, shotgun and the selected extras as MDX parts (entities 0..7), looped through the sequence table
   with three directional lights each. Name from the Quake II counterpart; the body is Kingpin's own. */
void PlayerConfig_MenuDraw( void )
{
	refdef_t refdef;
	entity_t	ents[8];
	char		buf[64];
	float		sx, sy;
	float		backlerp;
	float		angles[3];
	float		v[3];
	int			i, j, n, t;
	char		c;
	static int	lasttime;	// realtime of the last animation step
	static int	oldframe;
	static int	frame;

	s_skin_selected_table[s_player_model_box.curvalue * 3 + 1] = s_player_head_skin_list.curvalue;
	s_skin_selected_table[s_player_model_box.curvalue * 3 + 2] = s_playerconfig_body_box.curvalue;
	s_skin_selected_table[s_player_model_box.curvalue * 3] = s_legs_box.curvalue;

	memset( &refdef, 0, sizeof( refdef ) );
	sx = M_VW() * 0.0015625f;
	sy = M_VH() * 0.0020833334f;
	// the viewport is in real pixels, the layout in menu (virtual) units
	// width from sy too (keeps the 220:350 aspect, so the model is not cropped on a wide screen), same centre
	refdef.x = (int)( ( M_VW() / 8 + M_VW() / 2 + ( sx - sy ) * 110 ) * SCR_MenuScale() );
	refdef.y = (int)( ( M_VH() / 5 ) * SCR_MenuScale() );
	refdef.width = (int)( sy * 220 * SCR_MenuScale() );
	refdef.height = (int)( sy * 350 * SCR_MenuScale() );
	refdef.fov_x = 40;
	refdef.fov_y = CalcFov( refdef.fov_x, (float)refdef.width, (float)refdef.height );
	refdef.time = cls.realtime*0.001;

	// step the preview animation every 200 ms
	if ( !lasttime )
	{
		frame = s_anim_start + 1;
		oldframe = s_anim_start;
	}
	else if ( cls.realtime / 200 != lasttime / 200 )
	{
		oldframe = frame;
		frame++;
		if ( frame > s_anim_end )
		{
			if ( !s_anim_start && Q_rand() % 100 < 20 )
			{
				i = Q_rand() % 3;
				s_anim_start = s_anim_table[++i][0];
				s_anim_end = s_anim_table[i][1];
			}
			else
			{
				s_anim_start = s_anim_table[0][0];
				s_anim_end = s_anim_table[0][1];
			}
			frame = s_anim_start;
		}
	}
	t = cls.realtime / 200;
	lasttime = cls.realtime;
	backlerp = 1.0 - ( cls.realtime * 0.005 - (float)t );
	memset( ents, 0, sizeof( ents ) );

	/* head: head<N>.mdx for a skin number above 4, else head.mdx */
	c = s_pmi[s_player_model_box.curvalue].skindisplaynames_head[s_player_head_skin_list.curvalue][5];
	if ( c >= '5' )
	{
		Com_sprintf( buf, sizeof( buf ), "players/%s/head%i.mdx", s_pmi[s_player_model_box.curvalue].directory, c - '4' );
		ents[2].model = re.RegisterModel( buf );
	}
	if ( !ents[2].model )
	{
		Com_sprintf( buf, sizeof( buf ), "players/%s/head.mdx", s_pmi[s_player_model_box.curvalue].directory );
		ents[2].model = re.RegisterModel( buf );
	}
	Com_sprintf( buf, sizeof( buf ), "%s/%s.tga", PMI_HEADDIR( &s_pmi[s_player_model_box.curvalue] ), s_pmi[s_player_model_box.curvalue].skindisplaynames_head[s_player_head_skin_list.curvalue] );
	ents[2].skin = re.RegisterSkin( buf );
	ents[2].flags = RF_DIMLIGHT;
	ents[2].origin[0] = 120;
	ents[2].origin[1] = 0;
	ents[2].origin[2] = -15;
	VectorCopy( ents[2].origin, ents[2].oldorigin );
	ents[2].frame = 0;
	ents[2].oldframe = 0;
	ents[2].backlerp = 0.0;
	ents[2].angles[1] = s_modelyaw;

	/* body */
	Com_sprintf( buf, sizeof( buf ), "players/%s/body.mdx", s_pmi[s_player_model_box.curvalue].directory );
	ents[1].model = re.RegisterModel( buf );
	Com_sprintf( buf, sizeof( buf ), "%s/%s.tga", PMI_BODYDIR( &s_pmi[s_player_model_box.curvalue] ), s_pmi[s_player_model_box.curvalue].skindisplaynames[s_playerconfig_body_box.curvalue] );
	ents[1].skin = re.RegisterSkin( buf );
	ents[1].flags = RF_DIMLIGHT;
	ents[1].origin[0] = 120;
	ents[1].origin[1] = 0;
	ents[1].origin[2] = -15;
	VectorCopy( ents[1].origin, ents[1].oldorigin );
	ents[1].frame = 0;
	ents[1].oldframe = 0;
	ents[1].backlerp = 0.0;
	ents[1].angles[1] = s_modelyaw;

	/* legs */
	Com_sprintf( buf, sizeof( buf ), "players/%s/legs.mdx", s_pmi[s_player_model_box.curvalue].directory );
	ents[0].model = re.RegisterModel( buf );
	Com_sprintf( buf, sizeof( buf ), "%s/%s.tga", PMI_LEGSDIR( &s_pmi[s_player_model_box.curvalue] ), s_pmi[s_player_model_box.curvalue].skindisplaynames_legs[s_legs_box.curvalue] );
	ents[0].skin = re.RegisterSkin( buf );
	ents[0].flags = RF_DIMLIGHT;
	ents[0].origin[0] = 120;
	ents[0].origin[1] = 0;
	ents[0].origin[2] = -15;
	VectorCopy( ents[0].origin, ents[0].oldorigin );
	ents[0].frame = 0;
	ents[0].oldframe = 0;
	ents[0].backlerp = 0.0;
	ents[0].angles[1] = s_modelyaw;

	/* shotgun (no skin of its own) */
	Com_sprintf( buf, sizeof( buf ), "players/%s/w_shotgun.mdx", s_pmi[s_player_model_box.curvalue].directory );
	ents[3].model = re.RegisterModel( buf );
	ents[3].skinnum = 0;
	ents[3].flags = RF_DIMLIGHT;
	ents[3].origin[0] = 120;
	ents[3].origin[1] = 0;
	ents[3].origin[2] = -15;
	VectorCopy( ents[3].origin, ents[3].oldorigin );
	ents[3].frame = 0;
	ents[3].oldframe = 0;
	ents[3].backlerp = 0.0;
	ents[3].angles[1] = s_modelyaw;

	/* the selected extras */
	n = 4;
	for ( j = 0; j < 4; j++ )
	{
		if ( s_extra_box_control[j].curvalue >= 1 && s_extra_box_control[j].curvalue <= 7 )
		{
			Com_sprintf( buf, sizeof( buf ), "players/%s/%s.mdx", s_pmi[s_player_model_box.curvalue].directory, s_accessory_items[s_extra_box_control[j].curvalue + j * 9] );
			ents[n].model = re.RegisterModel( buf );
			ents[n].skinnum = 0;
			ents[n].flags = RF_DIMLIGHT;
			ents[n].origin[0] = 120;
			ents[n].origin[1] = 0;
			ents[n].origin[2] = -15;
			VectorCopy( ents[n].origin, ents[n].oldorigin );
			ents[n].frame = 0;
			ents[n].oldframe = 0;
			ents[n].backlerp = 0.0;
			ents[n].angles[1] = s_modelyaw;
			n++;
		}
	}
	s_modelyaw = 180;

	for ( i = 0; i < n; i++ )
	{
		ents[i].origin[0] -= fabs( xoff );
		ents[i].origin[2] -= xoff * 1.5;
		ents[i].origin[0] -= 10;
		ents[i].origin[2] += 10;
		VectorCopy( ents[i].origin, ents[i].oldorigin );
		ents[i].renderfx2 |= RF2_NOSHADOW | RF2_DIR_LIGHTS;
		ents[i].model_lighting.num_dir_lights = 3;

		angles[0] = ( cls.realtime / 50 ) % 360 - 180;
		angles[1] = ( cls.realtime / 100 ) % 360 - 180;
		angles[2] = 0;
		AngleVectors( angles, v, 0, 0 );
		v[0] = -( fabs( v[0] ) * fabs( v[0] ) ) - 0.3;
		v[1] = -( fabs( v[1] ) * fabs( v[1] ) ) - 0.3;
		v[2] = -( fabs( v[2] ) * fabs( v[2] ) ) - 0.3;
		ents[i].model_lighting.light_colors[0][0] = 1.0 - v[0] * 0.8;
		ents[i].model_lighting.light_colors[0][1] = 1.0 - v[1] * 0.8;
		ents[i].model_lighting.light_colors[0][2] = 1.0 - v[2] * 0.8;

		angles[0] = 0;
		angles[1] = ( cls.realtime / 20 ) % 360 - 180;
		angles[2] = 0;
		AngleVectors( angles, v, 0, 0 );
		v[0] = -( fabs( v[0] ) * fabs( v[0] ) ) - 0.3;
		VectorMA( ents[i].origin, 80, v, v );
		v[2] = -10;		// -10 into v[2] as well as into the light origin, as the original
		VectorCopy( v, ents[i].model_lighting.light_orgs[0] );
		ents[i].model_lighting.light_intensities[0] = 300;
		ents[i].model_lighting.light_colors[1][0] = 1;
		ents[i].model_lighting.light_colors[1][1] = 1;
		ents[i].model_lighting.light_colors[1][2] = 1;
		ents[i].model_lighting.light_orgs[1][0] = 60;
		ents[i].model_lighting.light_orgs[1][1] = 60;
		ents[i].model_lighting.light_orgs[1][2] = 0;
		ents[i].model_lighting.light_intensities[1] = 200;
		ents[i].model_lighting.light_colors[2][0] = 1;
		ents[i].model_lighting.light_colors[2][1] = 1;
		ents[i].model_lighting.light_colors[2][2] = 1;
		ents[i].model_lighting.light_orgs[2][0] = -60;
		ents[i].model_lighting.light_orgs[2][1] = 60;
		ents[i].model_lighting.light_orgs[2][2] = 0;
		ents[i].model_lighting.light_intensities[2] = 200;
		ents[i].frame = frame;
		ents[i].oldframe = oldframe;
		ents[i].backlerp = backlerp;
	}

	xoff = 20;
	refdef.viewangles[0] = 20;

		refdef.areabits = 0;
		refdef.num_entities = n;
		refdef.entities = ents;
		refdef.lightstyles = 0;
		refdef.rdflags = RDF_NOWORLDMODELALPHA;

		Menu_Draw( &s_player_config_menu );
		refdef.height += 4;

		re.RenderFrame( &refdef );
}

static int cl_player_yaw;		/* rotation angle, 0..360 */
static int cl_lastscan_time;		/* realtime of the last player model scan */

/* Draws the player model (legs, body, head: three MDX parts) of the player setup menu into the inventory screen; name as in
   the original game. In a server game with deathmatch 0 only (single player), picks the "thug" actor when a server is
   running locally. */
void CL_DrawInventoryPlayerModel( void )
{
	refdef_t	refdef;
	entity_t	ents[3];
	char		buf[64];
	float		sy;
	int			i;

	sy = viddef.height * 0.0020833334f;

	if ( !Com_ServerState() || deathmatch->value != 0 )
		return;

	if ( !cl_lastscan_time || cls.realtime < cl_lastscan_time || cl_lastscan_time < cls.realtime - 1000 )
	{
		if ( !PlayerConfig_ScanAndSelect() )
		{
			Com_Printf( "Unable to load player models\n" );
			return;
		}
	}
	cl_lastscan_time = cls.realtime;

	memset( &refdef, 0, sizeof( refdef ) );
	refdef.x = 0;
	refdef.y = 0;
	refdef.width = (int)( sy * 320 * SCR_Active2DScale() );	// real pixels (viddef is the HUD's virtual screen here)
	refdef.height = (int)( sy * 470 * SCR_Active2DScale() );
	refdef.fov_x = 40;
	refdef.fov_y = CalcFov( refdef.fov_x, (float)refdef.width, (float)refdef.height );
	refdef.time = cls.realtime * 0.001;

	memset( ents, 0, sizeof( ents ) );

	/* head */
	if ( !Com_ServerState() )
	{
		Com_sprintf( buf, sizeof( buf ), "players/%s/head.mdx", s_pmi[s_player_model_box.curvalue].directory );
		ents[2].model = re.RegisterModel( buf );
		Com_sprintf( buf, sizeof( buf ), "%s/%s.tga", PMI_HEADDIR( &s_pmi[s_player_model_box.curvalue] ), s_pmi[s_player_model_box.curvalue].skindisplaynames_head[s_player_head_skin_list.curvalue] );
	}
	else
	{
		Com_sprintf( buf, sizeof( buf ), "models/actors/%s/head.mdx", "thug" );
		ents[2].model = re.RegisterModel( buf );
		Com_sprintf( buf, sizeof( buf ), "models/actors/%s/%s.tga", "thug", "head_009" );
	}
	ents[2].skin = re.RegisterSkin( buf );
	ents[2].angles[1] = cl_player_yaw;
	ents[2].flags = RF_DIMLIGHT;
	ents[2].origin[0] = 100;
	ents[2].origin[1] = 0;
	ents[2].origin[2] = -10;
	ents[2].oldorigin[0] = 100;
	ents[2].oldorigin[1] = 0;
	ents[2].oldorigin[2] = -10;
	ents[2].frame = 0;
	ents[2].oldframe = 0;
	ents[2].backlerp = 0;

	/* body */
	if ( !Com_ServerState() )
	{
		Com_sprintf( buf, sizeof( buf ), "players/%s/body.mdx", s_pmi[s_player_model_box.curvalue].directory );
		ents[1].model = re.RegisterModel( buf );
		Com_sprintf( buf, sizeof( buf ), "%s/%s.tga", (char *)s_pmi[s_player_model_box.curvalue].kp_rest, s_pmi[s_player_model_box.curvalue].skindisplaynames[s_playerconfig_body_box.curvalue] );
	}
	else
	{
		Com_sprintf( buf, sizeof( buf ), "models/actors/%s/body.mdx", "thug" );
		ents[1].model = re.RegisterModel( buf );
		Com_sprintf( buf, sizeof( buf ), "models/actors/%s/%s.tga", "thug", "body_019" );
	}
	ents[1].skin = re.RegisterSkin( buf );
	ents[1].angles[1] = cl_player_yaw;
	ents[1].flags = RF_DIMLIGHT;
	ents[1].origin[0] = 100;
	ents[1].origin[1] = 0;
	ents[1].origin[2] = -10;
	ents[1].oldorigin[0] = 100;
	ents[1].oldorigin[1] = 0;
	ents[1].oldorigin[2] = -10;
	ents[1].frame = 0;
	ents[1].oldframe = 0;
	ents[1].backlerp = 0;

	/* legs */
	if ( !Com_ServerState() )
	{
		Com_sprintf( buf, sizeof( buf ), "players/%s/legs.mdx", s_pmi[s_player_model_box.curvalue].directory );
		ents[0].model = re.RegisterModel( buf );
		Com_sprintf( buf, sizeof( buf ), "%s/%s.tga", (char *)s_pmi[s_player_model_box.curvalue].kp_rest + 0x80, s_pmi[s_player_model_box.curvalue].skindisplaynames_legs[s_legs_box.curvalue] );
	}
	else
	{
		Com_sprintf( buf, sizeof( buf ), "models/actors/%s/legs.mdx", "thug" );
		ents[0].model = re.RegisterModel( buf );
		Com_sprintf( buf, sizeof( buf ), "models/actors/%s/%s.tga", "thug", "legs_017" );
	}
	ents[0].skin = re.RegisterSkin( buf );
	ents[0].angles[1] = cl_player_yaw;
	ents[0].flags = RF_DIMLIGHT;
	ents[0].origin[0] = 100;
	ents[0].origin[1] = 0;
	ents[0].origin[2] = -10;
	ents[0].oldorigin[0] = 100;
	ents[0].oldorigin[1] = 0;
	ents[0].oldorigin[2] = -10;
	ents[0].frame = 0;
	ents[0].oldframe = 0;
	ents[0].backlerp = 0;

	cl_player_yaw++;
	if ( cl_player_yaw > 360 )
		cl_player_yaw -= 360;

	for ( i = 0; i < 3; i++ )
	{
		ents[i].renderfx2 |= RF2_NOSHADOW | RF2_DIR_LIGHTS;
		ents[i].model_lighting.num_dir_lights = 2;
		ents[i].model_lighting.light_colors[0][0] = 1;
		ents[i].model_lighting.light_colors[0][1] = 1;
		ents[i].model_lighting.light_colors[0][2] = 1;
		ents[i].model_lighting.light_orgs[0][0] = 110;
		ents[i].model_lighting.light_orgs[0][1] = 80;
		ents[i].model_lighting.light_orgs[0][2] = -10;
		ents[i].model_lighting.light_intensities[0] = 512;
		ents[i].model_lighting.light_colors[1][0] = 1;
		ents[i].model_lighting.light_colors[1][1] = 1;
		ents[i].model_lighting.light_colors[1][2] = 1;
		ents[i].model_lighting.light_orgs[1][0] = 0;
		ents[i].model_lighting.light_orgs[1][1] = 80;
		ents[i].model_lighting.light_orgs[1][2] = 0;
		ents[i].model_lighting.light_intensities[1] = 256;
	}

	refdef.areabits = 0;
	refdef.num_entities = 3;
	refdef.entities = ents;
	refdef.lightstyles = 0;
	refdef.rdflags = RDF_NOWORLDMODELALPHA;
	refdef.height += 4;
	re.RenderFrame( &refdef );
}

/* PlayerConfig_MenuKey: on escape stores name, "<model>/<head> <body> <legs>" skin and the extras digits, then frees the three
   skin name lists of every model */
const char *PlayerConfig_MenuKey (int key)
{
	int i;

	if ( key == K_ESCAPE )
	{
		char scratch[1024];

		Cvar_Set( "name", s_player_name_field.buffer );

		Com_sprintf( scratch, sizeof( scratch ), "%s/%s %s %s", 
			s_pmi[s_player_model_box.curvalue].directory, 
			s_pmi[s_player_model_box.curvalue].skindisplaynames_head[s_player_head_skin_list.curvalue] + 5,
			s_pmi[s_player_model_box.curvalue].skindisplaynames[s_playerconfig_body_box.curvalue] + 5,
			s_pmi[s_player_model_box.curvalue].skindisplaynames_legs[s_legs_box.curvalue] + 5 );

		Cvar_Set( "skin", scratch );

		scratch[0] = 0;
		for ( i = 0; i < 4; i++ )
		{
			scratch[i] = s_extra_box_control[i].curvalue + '0';
			scratch[i + 1] = 0;
		}
		Cvar_Set( "extras", scratch );

		PlayerConfig_FreeAllSkinNames();
	}
	return Default_MenuKey( &s_player_config_menu, key );
}


void M_Menu_PlayerConfig_f (void)
{
	if (!PlayerConfig_MenuInit())
	{
		Menu_SetStatusBar( &s_multiplayer_menu, "No valid player models found" );
		return;
	}
	Menu_SetStatusBar( &s_multiplayer_menu, NULL );
	M_PushMenu( PlayerConfig_MenuDraw, PlayerConfig_MenuKey );
}


/*
=======================================================================

QUIT MENU

=======================================================================
*/

const char *M_Quit_Key (int key)
{
	switch (key)
	{
	case K_ESCAPE:
	case 'n':
	case 'N':
		M_PopMenu ();
		break;

	case 'Y':
	case 'y':
		cls.key_dest = key_console;
		CL_Quit_f ();
		break;

	default:
		break;
	}

	return NULL;

}


void M_Quit_Draw (void)
{
	int		w, h;

	re.DrawFillRGBAlpha (0, 0, M_VW(), M_VH(), 0, 0, 0, 1.0f);
	re.DrawGetPicSize (&w, &h, "/pics/quit.tga");
	re.DrawPic ( (M_VW()-w)/2, (M_VH()-h)/2, "/pics/quit.tga");
}


void M_Menu_Quit_f (void)
{
	M_PushMenu (M_Quit_Draw, M_Quit_Key);
}



//=============================================================================
/* Menu Subsystem */


/*
=================
M_Init
=================
*/
void M_Init (void)
{
	Cmd_AddCommand ("menu_main", M_Menu_Main_f);
	Cmd_AddCommand ("menu_game", M_Menu_Game_f);
		Cmd_AddCommand ("menu_loadgame", M_Menu_LoadGame_f);
		Cmd_AddCommand ("menu_savegame", M_Menu_SaveGame_f);
		Cmd_AddCommand ("menu_joinserver", M_Menu_JoinServer_f);
			Cmd_AddCommand ("menu_addressbook", M_Menu_AddressBook_f);
		Cmd_AddCommand ("menu_startserver", M_Menu_StartServer_f);
			Cmd_AddCommand ("menu_dmoptions", M_Menu_DMOptions_f);
		Cmd_AddCommand ("menu_playerconfig", M_Menu_PlayerConfig_f);
			Cmd_AddCommand ("menu_credits", M_Menu_Credits_f );
	Cmd_AddCommand ("menu_multiplayer", M_Menu_Multiplayer_f );
	Cmd_AddCommand ("menu_video", M_Menu_Video_f);
	Cmd_AddCommand ("menu_options", M_Menu_Options_f);
		Cmd_AddCommand ("menu_keys", M_Menu_Keys_f);
	Cmd_AddCommand ("menu_quit", M_Menu_Quit_f);
}


// text in the console font, 8 pixels a character
static void M_DrawText (int x, int y, const char *text)
{
	int		i;

	for (i = 0; text[i]; i++)
		re.DrawChar (x + i * 8, y, text[i]);
}

/*
=================
M_DrawVersion

As the community patch, which prints its own version there: the build's release at the bottom left of every menu
screen, in the console font: "v" and the release (Com_ReleaseText), e.g. "v1.22.0-rc.1". The version cvar stays "1.21 ..."
(servers and server browsers read it).
=================
*/
static void M_DrawVersion (void)
{
	char	text[64];		// "v", the release and a downstream's suffix of up to 24 characters

	Com_sprintf (text, sizeof(text), "v%s", Com_ReleaseText ());
	M_DrawText (2, M_VH () - 10, text);
}

// the text in lines of at most width characters, broken between words, each after the first indented by indent
// spaces, the first line at y and the next 11 lower
static void M_DrawWrapped (const char *text, int width, int indent, int y)
{
	int		start = 0, n, end, line = 0;

	while (text[start])
	{
		char	buf[80];
		int		room = width - (line ? indent : 0);

		// the longest run of whole words that fits
		for (n = 0, end = 0; text[start + n] && n < room; n++)
		{
			if (text[start + n + 1] == ' ' || !text[start + n + 1])
				end = n + 1;
		}
		if (!end)
			end = room;
		memset (buf, ' ', line ? indent : 0);
		memcpy (buf + (line ? indent : 0), text + start, end);
		buf[(line ? indent : 0) + end] = 0;
		M_DrawText (2, y + line * 11, buf);
		start += end;
		while (text[start] == ' ')
			start++;
		line++;
	}
}

/*
=================
M_DrawGamedirNote

Once the game directory has changed, the menus whose settings are saved in config.cfg (options, controls, video and
player setup) say above the version that their changes are not saved. Beside the lines modules add to the controls menu
(their labels reach back to x 258) the same text is wrapped to 30 characters, which end by x 242, and starts higher so
that its lines do not run into the bottom of the screen.
=================
*/
static void M_DrawGamedirNote (void (*draw) (void))
{
	static const char	note[] = "Note: Changes made now will be lost the next time Kingpin is run. Changes should be "
		"made without playing a mod to keep them.";

	if (!fs_gamedir_changed)
		return;
	if (draw != Options_MenuDraw && draw != Keys_MenuDraw && draw != VID_MenuDraw && draw != PlayerConfig_MenuDraw)
		return;

	if (draw == Keys_MenuDraw && s_keys_module_count)
		M_DrawWrapped (note, 30, 0, M_VH () - 71);
	else
		M_DrawWrapped (note, 46, 6, M_VH () - 50);
}

/*
=================
M_LayerDrawing

A menu's screen: the screen behind it dimmed, the menu, the version and the note on changes that are not saved. The
screen layers have set the menus' scale.
=================
*/
static void M_LayerDrawing (void *user, const kpscreen_t *screen)
{
	const menulayer_t	*m = user;

	// a menu opened from the main menu keeps it covering the game's view (V_RenderView) in the next frame, as the
	// menus that draw the main menu's backdrop (M_Main_Draw) do
	if (M_MenuStacked (M_Main_Draw))
		m_mainmenu_active = 1;

	// dim everything behind it down
	if (cl.cinematictime > 0)
		re.DrawFill (0,0,viddef.width, viddef.height, 0);
	else
		re.DrawFadeScreen ();

	m->draw ();
	if (screen->scale > 1.0f)
		re.Set2DScale (screen->scale);	// a menu that draws a model (player setup) ran re.RenderFrame, which sets the 2D scale back to 1
	M_DrawVersion ();
	M_DrawGamedirNote (m->draw);

	// delay playing the enter sound until after the
	// menu has been drawn, to avoid delay while
	// caching images
	if (m_entersound)
	{
		S_StartLocalSound( menu_in_sound );
		m_entersound = false;
	}
}

/*
=================
M_KeyPressed

A key for the menu on top: as shift makes it, and the sound the menu answers with
=================
*/
static int M_KeyPressed (void *user, int key, int repeat)
{
	const menulayer_t	*m = user;
	const char *s;

	if ( ( s = m->key( Key_Shifted (key) ) ) != 0 )
		S_StartLocalSound( ( char * ) s );
	return 1;
}

/*
=================
M_Draw

The layer on top of the menu stack, a menu or a module's
=================
*/
void M_Draw (void)
{
	m_mainmenu_active = 0;		// the menus drawn this frame set it again
	if (!KP_ScreenLayerDepth ())
		return;

	// repaint everything next frame
	SCR_DirtyScreen ();

	KP_ScreenLayersDraw ();
}

/*
=================
M_MenuShown

Whether one of upstream's menus is on top of the menu stack (a module's layer may be instead)
=================
*/
qboolean M_MenuShown (void)
{
	return cls.key_dest == key_menu && M_TopMenu () != NULL;
}

// the menus' names in the input log (kpscreen.h); a menu not listed has none, and the log calls it "menu"
static const struct
{
	void		(*draw) (void);
	const char	*name;
} m_names[] =
{
	{ M_Main_Draw, "main" }, { Game_MenuDraw, "game" }, { LoadGame_MenuDraw, "loadgame" },
	{ SaveGame_MenuDraw, "savegame" }, { M_Credits_MenuDraw, "credits" }, { Multiplayer_MenuDraw, "multiplayer" },
	{ JoinServer_MenuDraw, "joinserver" }, { AddressBook_MenuDraw, "addressbook" },
	{ StartServer_MenuDraw, "startserver" }, { DMOptions_MenuDraw, "dmoptions" },
	{ PlayerConfig_MenuDraw, "playerconfig" }, { Options_MenuDraw, "options" }, { Keys_MenuDraw, "keys" },
	{ VID_MenuDraw, "video" }, { M_Quit_Draw, "quit" },
};

static const char *M_MenuName (void (*draw) (void))
{
	int		i;

	for (i = 0; i < (int)(sizeof(m_names) / sizeof(m_names[0])); i++)
	{
		if (m_names[i].draw == draw)
			return m_names[i].name;
	}
	return NULL;
}
