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
#include <ctype.h>
#ifdef _WIN32
#include <io.h>
#endif
#include "client.h"
#include "../client/qmenu.h"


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

void	(*m_drawfunc) (void);
const char *(*m_keyfunc) (int key);

//=============================================================================
/* Support Routines */

#define	MAX_MENU_DEPTH	8


typedef struct
{
	void	(*draw) (void);
	const char *(*key) (int k);
} menulayer_t;

menulayer_t	m_layers[MAX_MENU_DEPTH];
int		m_menudepth;

void M_Banner( char *name );	/* Kingpin's M_Banner draws nothing (empty body, defined after Multiplayer_MenuDraw) */

/* prototypes for functions defined after their first use */
static void PlayerSetupFunc( void *unused );
void GotoHeatFunc( void );
void WestsideFunc( void );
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
void CaptionsFunc( void );
void BloodTimeFunc( void );
void DirectionalLightingFunc( void );
void OldChatFunc( void );
void FireworksFunc( void );
static void CrosshairFunc( void *unused );
static void JoystickFunc( void *unused );
static void CustomizeControlsFunc( void *unused );
static void AlwaysRunFunc( void *unused );
static void FreeLookFunc( void *unused );
static void MouseSpeedFunc( void *unused );
void AllowAltTabFunc( void );
void HudTalkFunc( void );
void HudGuysFunc( void );
void PropsFunc( void );
static void ControlsSetMenuItemValues( void );
static float ClampCvar( float min, float max, float value );
static void ControlsResetDefaultsFunc( void *unused );
static void InvertMouseFunc( void *unused );
static void LookspringFunc( void *unused );
static void LookstrafeFunc( void *unused );
static void UpdateVolumeFunc( void *unused );
static void UpdateCDVolumeFunc( void *unused );
static void ConsoleFunc( void *unused );
static void UpdateSoundQualityFunc( void *unused );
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

void M_PushMenu ( void (*draw) (void), const char *(*key) (int k) )
{
	int		i;

	if (Cvar_VariableValue ("maxclients") == 1 
		&& Com_ServerState ())
		Cvar_Set ("paused", "1");

	// if this menu is already present, drop back to that level
	// to avoid stacking menus by hotkeys
	for (i=0 ; i<m_menudepth ; i++)
		if (m_layers[i].draw == draw &&
			m_layers[i].key == key)
		{
			m_menudepth = i;
		}

	if (i == m_menudepth)
	{
		if (m_menudepth >= MAX_MENU_DEPTH)
			Com_Error (ERR_FATAL, "M_PushMenu: MAX_MENU_DEPTH");
		m_layers[m_menudepth].draw = m_drawfunc;
		m_layers[m_menudepth].key = m_keyfunc;
		m_menudepth++;
	}

	m_drawfunc = draw;
	m_keyfunc = key;

	m_entersound = true;

	cls.key_dest = key_menu;
}

/* Quake II 3.19 code, kept as it is. */
void M_ForceMenuOff (void)
{

	m_mainmenu_active = 0;
	m_drawfunc = 0;
	m_keyfunc = 0;
	cls.key_dest = key_game;
	m_menudepth = 0;
	Key_ClearStates ();
	Cvar_Set ("paused", "0");
}

void M_PopMenu (void)
{
	S_StartLocalSound( menu_out_sound );
	if (m_menudepth < 1)
		Com_Error (ERR_FATAL, "M_PopMenu: depth < 1");
	m_menudepth--;

	m_drawfunc = m_layers[m_menudepth].draw;
	m_keyfunc = m_layers[m_menudepth].key;

	if (!m_menudepth)
	{
		M_ForceMenuOff ();
		m_mainmenu_active = 0;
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
	re.DrawChar ( cx + ((viddef.width - 320)>>1), cy + ((viddef.height - 240)>>1), num);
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
static int main_menu_hover_time = 0;	/* unused */
static int main_menu_fade_time = 0;	/* unused */
static int main_menu_last_item = 0;	/* unused */
extern char *main_menu_amb_sound;	/* "misc/menuamb.wav" */

void M_Main_Draw (void)
{
	int		w, h;
	float	sx, sy;
	int		i, now;
	char	buf[80];
	int		jitter = 0;
	int		tick = 0;
	char	*suffix[12] = { "", "", "", "", "", "2", "2", "2", "2", "2", "3", "3" };

	sx = viddef.width * 0.0015625f;
	sy = viddef.height * 0.0020833334f;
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
	if ((rand () & 31) == 22)
		jitter = 1;

	re.DrawStretchPic (0, 0, viddef.width, viddef.height, "/pics/backround.tga");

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
			strcat (buf, suffix[main_menu_items[i].frame]);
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
	strcat (buf, suffix[main_menu_items[m_main_cursor].frame]);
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




__declspec(dllimport) unsigned int __stdcall WinExec( const char *cmd, unsigned int show );





__declspec(dllimport) unsigned int __stdcall WinExec( const char *cmd, unsigned int show );


__declspec(dllimport) unsigned short __stdcall GetSystemDefaultLangID( void );

static menuaction_s		s_net_heat_action_btn;
static menuaction_s		s_get_skins_action;

/* Multiplayer_MenuInit: Kingpin adds "play on heat.net" (only when the system language's sub-language is the default
   one, SUBLANGID == 1) and an "get new skins" action (WestsideFunc) that is set up but never added to the menu. */
void Multiplayer_MenuInit( void )
{
	int		sublang;
	int		y;

	sublang = (unsigned short)GetSystemDefaultLangID() >> 10;
	s_multiplayer_menu.x = viddef.width * 0.50 - 64;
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

	y = 30;
	if ( sublang == 1 )
	{
		y = 40;
		s_net_heat_action_btn.generic.type	= MTYPE_ACTION;
		s_net_heat_action_btn.generic.flags  = QMF_LEFT_JUSTIFY;
		s_net_heat_action_btn.generic.x		= 0;
		s_net_heat_action_btn.generic.y		= y;
		s_net_heat_action_btn.generic.name	= " play on heat.net";
		s_net_heat_action_btn.generic.callback = GotoHeatFunc;
	}

	y += 15;
	s_get_skins_action.generic.type	= MTYPE_ACTION;
	s_get_skins_action.generic.flags  = QMF_LEFT_JUSTIFY;
	s_get_skins_action.generic.x		= 0;
	s_get_skins_action.generic.y		= y;
	s_get_skins_action.generic.name	= " get new skins";
	s_get_skins_action.generic.callback = WestsideFunc;

	Menu_AddItem( &s_multiplayer_menu, ( void * ) &s_join_network_server_action );
	Menu_AddItem( &s_multiplayer_menu, ( void * ) &s_start_network_server_action );
	Menu_AddItem( &s_multiplayer_menu, ( void * ) &s_player_setup_action );
	if ( sublang == 1 )
		Menu_AddItem( &s_multiplayer_menu, ( void * ) &s_net_heat_action_btn );

	Menu_SetStatusBar( &s_multiplayer_menu, NULL );

	Menu_Center( &s_multiplayer_menu );
}

/* PlayerSetupFunc: opens the player setup menu. */
static void PlayerSetupFunc( void *unused )
{
	M_Menu_PlayerConfig_f();
}

void GotoHeatFunc( void )
{
	WinExec( ".\\heat\\gotoheat.exe 5185", 1 );
	CL_Quit_f();
}

void WestsideFunc( void )
{
	WinExec( "explorer.exe http://www.planetkingpin.com/westside", 1 );
	CL_Quit_f();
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
char *bindnames[][2] =
{
{"+attack", "attack"},
{"weapnext", "next weapon"},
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
{"key1", "Positive / Follow"},
{"key2", "Give Special Orders"},
{"key3", "Negative /   Hold"},
{ 0, 0 }
};

int				keys_cursor;
static int		bind_grab;

static menuframework_s	s_keys_menu;
static menuaction_s		s_keys_attack_action;
static menuaction_s		s_keys_change_weapon_action;
static menuaction_s		s_keys_walk_forward_action;
static menuaction_s		s_keys_backpedal_action;
static menuaction_s		s_keys_turn_left_action;
static menuaction_s		s_keys_turn_right_action;
static menuaction_s		s_keys_run_action;
static menuaction_s		s_keys_step_left_action;
static menuaction_s		s_keys_step_right_action;
static menuaction_s		s_keys_sidestep_action;
static menuaction_s		s_keys_look_up_action;
static menuaction_s		s_keys_look_down_action;
static menuaction_s		s_keys_center_view_action;
static menuaction_s		s_keys_mouse_look_action;
static menuaction_s		s_keys_keyboard_look_action;
static menuaction_s		s_keys_move_up_action;
static menuaction_s		s_keys_move_down_action;
static menuaction_s		s_keys_inventory_action;
static menuaction_s		s_keys_inv_use_action;
static menuaction_s		s_keys_inv_drop_action;
static menuaction_s		s_keys_inv_prev_action;
static menuaction_s		s_keys_inv_next_action;

static menuaction_s		s_keys_help_computer_action;
static menuaction_s		s_keys_activate_action;
static menuaction_s		s_keys_holster_action;
static menuaction_s		s_keys_flashlight_action;
static menuaction_s		s_keys_hud_action;
static menuaction_s		s_keys_reload_action;
static menuseparator_s	s_keys_blankline;
static menuaction_s		s_keys_positive_action;
static menuaction_s		s_keys_neutral_action;
static menuaction_s		s_keys_negative_action;






static void Keys_MenuInit( void )
{
	int y = 0;
	int i = 0;

	s_keys_menu.x = viddef.width * 0.50;
	s_keys_menu.nitems = 0;
	s_keys_menu.cursordraw = KeyCursorDrawFunc;
	s_keys_menu.xoffset = 10;
	s_keys_menu.yoffset = -30;

	s_keys_attack_action.generic.type	= MTYPE_ACTION;
	s_keys_attack_action.generic.flags  = QMF_GRAYED;
	s_keys_attack_action.generic.x		= 0;
	s_keys_attack_action.generic.y		= y;
	s_keys_attack_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_attack_action.generic.localdata[0] = i;
	s_keys_attack_action.generic.name	= bindnames[s_keys_attack_action.generic.localdata[0]][1];

	s_keys_change_weapon_action.generic.type	= MTYPE_ACTION;
	s_keys_change_weapon_action.generic.flags  = QMF_GRAYED;
	s_keys_change_weapon_action.generic.x		= 0;
	s_keys_change_weapon_action.generic.y		= y += 9;
	s_keys_change_weapon_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_change_weapon_action.generic.localdata[0] = ++i;
	s_keys_change_weapon_action.generic.name	= bindnames[s_keys_change_weapon_action.generic.localdata[0]][1];

	s_keys_walk_forward_action.generic.type	= MTYPE_ACTION;
	s_keys_walk_forward_action.generic.flags  = QMF_GRAYED;
	s_keys_walk_forward_action.generic.x		= 0;
	s_keys_walk_forward_action.generic.y		= y += 9;
	s_keys_walk_forward_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_walk_forward_action.generic.localdata[0] = ++i;
	s_keys_walk_forward_action.generic.name	= bindnames[s_keys_walk_forward_action.generic.localdata[0]][1];

	s_keys_backpedal_action.generic.type	= MTYPE_ACTION;
	s_keys_backpedal_action.generic.flags  = QMF_GRAYED;
	s_keys_backpedal_action.generic.x		= 0;
	s_keys_backpedal_action.generic.y		= y += 9;
	s_keys_backpedal_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_backpedal_action.generic.localdata[0] = ++i;
	s_keys_backpedal_action.generic.name	= bindnames[s_keys_backpedal_action.generic.localdata[0]][1];

	s_keys_turn_left_action.generic.type	= MTYPE_ACTION;
	s_keys_turn_left_action.generic.flags  = QMF_GRAYED;
	s_keys_turn_left_action.generic.x		= 0;
	s_keys_turn_left_action.generic.y		= y += 9;
	s_keys_turn_left_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_turn_left_action.generic.localdata[0] = ++i;
	s_keys_turn_left_action.generic.name	= bindnames[s_keys_turn_left_action.generic.localdata[0]][1];

	s_keys_turn_right_action.generic.type	= MTYPE_ACTION;
	s_keys_turn_right_action.generic.flags  = QMF_GRAYED;
	s_keys_turn_right_action.generic.x		= 0;
	s_keys_turn_right_action.generic.y		= y += 9;
	s_keys_turn_right_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_turn_right_action.generic.localdata[0] = ++i;
	s_keys_turn_right_action.generic.name	= bindnames[s_keys_turn_right_action.generic.localdata[0]][1];

	s_keys_run_action.generic.type	= MTYPE_ACTION;
	s_keys_run_action.generic.flags  = QMF_GRAYED;
	s_keys_run_action.generic.x		= 0;
	s_keys_run_action.generic.y		= y += 9;
	s_keys_run_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_run_action.generic.localdata[0] = ++i;
	s_keys_run_action.generic.name	= bindnames[s_keys_run_action.generic.localdata[0]][1];

	s_keys_step_left_action.generic.type	= MTYPE_ACTION;
	s_keys_step_left_action.generic.flags  = QMF_GRAYED;
	s_keys_step_left_action.generic.x		= 0;
	s_keys_step_left_action.generic.y		= y += 9;
	s_keys_step_left_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_step_left_action.generic.localdata[0] = ++i;
	s_keys_step_left_action.generic.name	= bindnames[s_keys_step_left_action.generic.localdata[0]][1];

	s_keys_step_right_action.generic.type	= MTYPE_ACTION;
	s_keys_step_right_action.generic.flags  = QMF_GRAYED;
	s_keys_step_right_action.generic.x		= 0;
	s_keys_step_right_action.generic.y		= y += 9;
	s_keys_step_right_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_step_right_action.generic.localdata[0] = ++i;
	s_keys_step_right_action.generic.name	= bindnames[s_keys_step_right_action.generic.localdata[0]][1];

	s_keys_sidestep_action.generic.type	= MTYPE_ACTION;
	s_keys_sidestep_action.generic.flags  = QMF_GRAYED;
	s_keys_sidestep_action.generic.x		= 0;
	s_keys_sidestep_action.generic.y		= y += 9;
	s_keys_sidestep_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_sidestep_action.generic.localdata[0] = ++i;
	s_keys_sidestep_action.generic.name	= bindnames[s_keys_sidestep_action.generic.localdata[0]][1];

	s_keys_look_up_action.generic.type	= MTYPE_ACTION;
	s_keys_look_up_action.generic.flags  = QMF_GRAYED;
	s_keys_look_up_action.generic.x		= 0;
	s_keys_look_up_action.generic.y		= y += 9;
	s_keys_look_up_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_look_up_action.generic.localdata[0] = ++i;
	s_keys_look_up_action.generic.name	= bindnames[s_keys_look_up_action.generic.localdata[0]][1];

	s_keys_look_down_action.generic.type	= MTYPE_ACTION;
	s_keys_look_down_action.generic.flags  = QMF_GRAYED;
	s_keys_look_down_action.generic.x		= 0;
	s_keys_look_down_action.generic.y		= y += 9;
	s_keys_look_down_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_look_down_action.generic.localdata[0] = ++i;
	s_keys_look_down_action.generic.name	= bindnames[s_keys_look_down_action.generic.localdata[0]][1];

	s_keys_center_view_action.generic.type	= MTYPE_ACTION;
	s_keys_center_view_action.generic.flags  = QMF_GRAYED;
	s_keys_center_view_action.generic.x		= 0;
	s_keys_center_view_action.generic.y		= y += 9;
	s_keys_center_view_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_center_view_action.generic.localdata[0] = ++i;
	s_keys_center_view_action.generic.name	= bindnames[s_keys_center_view_action.generic.localdata[0]][1];

	s_keys_mouse_look_action.generic.type	= MTYPE_ACTION;
	s_keys_mouse_look_action.generic.flags  = QMF_GRAYED;
	s_keys_mouse_look_action.generic.x		= 0;
	s_keys_mouse_look_action.generic.y		= y += 9;
	s_keys_mouse_look_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_mouse_look_action.generic.localdata[0] = ++i;
	s_keys_mouse_look_action.generic.name	= bindnames[s_keys_mouse_look_action.generic.localdata[0]][1];

	s_keys_keyboard_look_action.generic.type	= MTYPE_ACTION;
	s_keys_keyboard_look_action.generic.flags  = QMF_GRAYED;
	s_keys_keyboard_look_action.generic.x		= 0;
	s_keys_keyboard_look_action.generic.y		= y += 9;
	s_keys_keyboard_look_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_keyboard_look_action.generic.localdata[0] = ++i;
	s_keys_keyboard_look_action.generic.name	= bindnames[s_keys_keyboard_look_action.generic.localdata[0]][1];

	s_keys_move_up_action.generic.type	= MTYPE_ACTION;
	s_keys_move_up_action.generic.flags  = QMF_GRAYED;
	s_keys_move_up_action.generic.x		= 0;
	s_keys_move_up_action.generic.y		= y += 9;
	s_keys_move_up_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_move_up_action.generic.localdata[0] = ++i;
	s_keys_move_up_action.generic.name	= bindnames[s_keys_move_up_action.generic.localdata[0]][1];

	s_keys_move_down_action.generic.type	= MTYPE_ACTION;
	s_keys_move_down_action.generic.flags  = QMF_GRAYED;
	s_keys_move_down_action.generic.x		= 0;
	s_keys_move_down_action.generic.y		= y += 9;
	s_keys_move_down_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_move_down_action.generic.localdata[0] = ++i;
	s_keys_move_down_action.generic.name	= bindnames[s_keys_move_down_action.generic.localdata[0]][1];

	s_keys_inventory_action.generic.type	= MTYPE_ACTION;
	s_keys_inventory_action.generic.flags  = QMF_GRAYED;
	s_keys_inventory_action.generic.x		= 0;
	s_keys_inventory_action.generic.y		= y += 9;
	s_keys_inventory_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_inventory_action.generic.localdata[0] = ++i;
	s_keys_inventory_action.generic.name	= bindnames[s_keys_inventory_action.generic.localdata[0]][1];

	s_keys_inv_use_action.generic.type	= MTYPE_ACTION;
	s_keys_inv_use_action.generic.flags  = QMF_GRAYED;
	s_keys_inv_use_action.generic.x		= 0;
	s_keys_inv_use_action.generic.y		= y += 9;
	s_keys_inv_use_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_inv_use_action.generic.localdata[0] = ++i;
	s_keys_inv_use_action.generic.name	= bindnames[s_keys_inv_use_action.generic.localdata[0]][1];

	s_keys_inv_drop_action.generic.type	= MTYPE_ACTION;
	s_keys_inv_drop_action.generic.flags  = QMF_GRAYED;
	s_keys_inv_drop_action.generic.x		= 0;
	s_keys_inv_drop_action.generic.y		= y += 9;
	s_keys_inv_drop_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_inv_drop_action.generic.localdata[0] = ++i;
	s_keys_inv_drop_action.generic.name	= bindnames[s_keys_inv_drop_action.generic.localdata[0]][1];

	s_keys_inv_prev_action.generic.type	= MTYPE_ACTION;
	s_keys_inv_prev_action.generic.flags  = QMF_GRAYED;
	s_keys_inv_prev_action.generic.x		= 0;
	s_keys_inv_prev_action.generic.y		= y += 9;
	s_keys_inv_prev_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_inv_prev_action.generic.localdata[0] = ++i;
	s_keys_inv_prev_action.generic.name	= bindnames[s_keys_inv_prev_action.generic.localdata[0]][1];

	s_keys_inv_next_action.generic.type	= MTYPE_ACTION;
	s_keys_inv_next_action.generic.flags  = QMF_GRAYED;
	s_keys_inv_next_action.generic.x		= 0;
	s_keys_inv_next_action.generic.y		= y += 9;
	s_keys_inv_next_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_inv_next_action.generic.localdata[0] = ++i;
	s_keys_inv_next_action.generic.name	= bindnames[s_keys_inv_next_action.generic.localdata[0]][1];

	s_keys_help_computer_action.generic.type	= MTYPE_ACTION;
	s_keys_help_computer_action.generic.flags  = QMF_GRAYED;
	s_keys_help_computer_action.generic.x		= 0;
	s_keys_help_computer_action.generic.y		= y += 9;
	s_keys_help_computer_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_help_computer_action.generic.localdata[0] = ++i;
	s_keys_help_computer_action.generic.name	= bindnames[s_keys_help_computer_action.generic.localdata[0]][1];

	s_keys_activate_action.generic.type	= MTYPE_ACTION;
	s_keys_activate_action.generic.flags  = QMF_GRAYED;
	s_keys_activate_action.generic.x		= 0;
	s_keys_activate_action.generic.y		= y += 9;
	s_keys_activate_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_activate_action.generic.localdata[0] = ++i;
	s_keys_activate_action.generic.name	= bindnames[s_keys_activate_action.generic.localdata[0]][1];

	s_keys_holster_action.generic.type	= MTYPE_ACTION;
	s_keys_holster_action.generic.flags  = QMF_GRAYED;
	s_keys_holster_action.generic.x		= 0;
	s_keys_holster_action.generic.y		= y += 9;
	s_keys_holster_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_holster_action.generic.localdata[0] = ++i;
	s_keys_holster_action.generic.name	= bindnames[s_keys_holster_action.generic.localdata[0]][1];

	s_keys_flashlight_action.generic.type	= MTYPE_ACTION;
	s_keys_flashlight_action.generic.flags  = QMF_GRAYED;
	s_keys_flashlight_action.generic.x		= 0;
	s_keys_flashlight_action.generic.y		= y += 9;
	s_keys_flashlight_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_flashlight_action.generic.localdata[0] = ++i;
	s_keys_flashlight_action.generic.name	= bindnames[s_keys_flashlight_action.generic.localdata[0]][1];

	s_keys_hud_action.generic.type	= MTYPE_ACTION;
	s_keys_hud_action.generic.flags  = QMF_GRAYED;
	s_keys_hud_action.generic.x		= 0;
	s_keys_hud_action.generic.y		= y += 9;
	s_keys_hud_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_hud_action.generic.localdata[0] = ++i;
	s_keys_hud_action.generic.name	= bindnames[s_keys_hud_action.generic.localdata[0]][1];

	s_keys_reload_action.generic.type	= MTYPE_ACTION;
	s_keys_reload_action.generic.flags  = QMF_GRAYED;
	s_keys_reload_action.generic.x		= 0;
	s_keys_reload_action.generic.y		= y += 9;
	s_keys_reload_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_reload_action.generic.localdata[0] = ++i;
	s_keys_reload_action.generic.name	= bindnames[s_keys_reload_action.generic.localdata[0]][1];

	s_keys_blankline.generic.type	= MTYPE_SEPARATOR;
	y += 9;

	s_keys_positive_action.generic.type	= MTYPE_ACTION;
	s_keys_positive_action.generic.flags  = QMF_GRAYED;
	s_keys_positive_action.generic.x		= 0;
	s_keys_positive_action.generic.y		= y += 9;
	s_keys_positive_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_positive_action.generic.localdata[0] = ++i;
	s_keys_positive_action.generic.name	= bindnames[s_keys_positive_action.generic.localdata[0]][1];

	s_keys_neutral_action.generic.type	= MTYPE_ACTION;
	s_keys_neutral_action.generic.flags  = QMF_GRAYED;
	s_keys_neutral_action.generic.x		= 0;
	s_keys_neutral_action.generic.y		= y += 9;
	s_keys_neutral_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_neutral_action.generic.localdata[0] = ++i;
	s_keys_neutral_action.generic.name	= bindnames[s_keys_neutral_action.generic.localdata[0]][1];

	s_keys_negative_action.generic.type	= MTYPE_ACTION;
	s_keys_negative_action.generic.flags  = QMF_GRAYED;
	s_keys_negative_action.generic.x		= 0;
	s_keys_negative_action.generic.y		= y += 9;
	s_keys_negative_action.generic.ownerdraw = DrawKeyBindingFunc;
	s_keys_negative_action.generic.localdata[0] = ++i;
	s_keys_negative_action.generic.name	= bindnames[s_keys_negative_action.generic.localdata[0]][1];

	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_attack_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_change_weapon_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_walk_forward_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_backpedal_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_turn_left_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_turn_right_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_run_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_step_left_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_step_right_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_sidestep_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_look_up_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_look_down_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_center_view_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_mouse_look_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_keyboard_look_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_move_up_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_move_down_action );

	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_inventory_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_inv_use_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_inv_drop_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_inv_prev_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_inv_next_action );

	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_help_computer_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_activate_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_holster_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_flashlight_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_hud_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_reload_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_blankline );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_positive_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_neutral_action );
	Menu_AddItem( &s_keys_menu, ( void * ) &s_keys_negative_action );
	
	Menu_SetStatusBar( &s_keys_menu, "enter to change, backspace to clear" );
	Menu_Center( &s_keys_menu );
}

static void KeyCursorDrawFunc( menuframework_s *menu )
{
	if ( bind_grab )
		re.DrawChar( viddef.width / 5 + menu->x, menu->y + menu->cursor * 9, '=' );
	else
		re.DrawChar( viddef.width / 5 + menu->x, menu->y + menu->cursor * 9, 12 + ( ( int ) ( Sys_Milliseconds() / 250 ) & 1 ) );
}

static void DrawKeyBindingFunc( void *self )
{
	int keys[2];
	menuaction_s *a = ( menuaction_s * ) self;

	M_FindKeysForCommand( bindnames[a->generic.localdata[0]][0], keys);
		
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
	int		l;
	char	*b;

	twokeys[0] = twokeys[1] = -1;
	l = strlen(command);
	count = 0;

	for (j=0 ; j<256 ; j++)
	{
		b = keybindings[j];
		if (!b)
			continue;
		if (!strncmp (b, command, l) )
		{
			twokeys[count] = j;
			count++;
			if (count == 2)
				break;
		}
	}
}

static void Keys_MenuDraw (void)
{
	Menu_AdjustCursor( &s_keys_menu, 1 );
	Menu_Draw( &s_keys_menu );
}

static const char *Keys_MenuKey( int key )
{
	menuaction_s *item = ( menuaction_s * ) Menu_ItemAtCursor( &s_keys_menu );

	if ( bind_grab )
	{	
		if ( key != K_ESCAPE && key != '`' )
		{
			char cmd[1024];

			Com_sprintf (cmd, sizeof(cmd), "bind \"%s\" \"%s\"\n", Key_KeynumToString(key), bindnames[item->generic.localdata[0]][0]);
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
		KeyBindingFunc( item );
		return menu_in_sound;
	case K_BACKSPACE:		// delete bindings
	case K_DEL:				// delete bindings
	case K_KP_DEL:
		M_UnbindCommand( bindnames[item->generic.localdata[0]][0] );
		return menu_out_sound;
	default:
		return Default_MenuKey( &s_keys_menu, key );
	}
}

static void M_UnbindCommand (char *command)
{
	int		j;
	int		l;
	char	*b;

	l = strlen(command);

	for (j=0 ; j<256 ; j++)
	{
		b = keybindings[j];
		if (!b)
			continue;
		if (!strncmp (b, command, l) )
			Key_SetBinding (j, "");
	}
}

static void KeyBindingFunc( void *self )
{
	menuaction_s *a = ( menuaction_s * ) self;
	int keys[2];

	M_FindKeysForCommand( bindnames[a->generic.localdata[0]][0], keys );

	if (keys[1] != -1)
		M_UnbindCommand( bindnames[a->generic.localdata[0]][0]);

	bind_grab = true;

	Menu_SetStatusBar( &s_keys_menu, "press a key or button for this action" );
}


// Kingpin option items
static menulist_s	s_options_old_chat_box;
static int m_popup_state;	/* unused */
static menulist_s	s_alt_tab_list;
static menulist_s	s_options_hudtalk_box;
static menulist_s	s_options_hudguys_box;
static menulist_s	s_options_props_box;
static menuslider_s	s_firework_scale;
static menuslider_s	s_options_decaltime_bar;



/*
=======================================================================

CONTROLS MENU

=======================================================================
*/
static cvar_t *win_allowalttab;		// (the menu's own copy; vid_dll.c has a global of the same name)
extern cvar_t *in_joystick;

static menuframework_s	s_options_menu;
static menuaction_s		s_options_defaults_action;
static menuaction_s		s_options_customize_options_action;
static menuslider_s		s_options_sensitivity_slider;
static menulist_s		s_options_freelook_box;
static menulist_s		s_options_alwaysrun_box;
static menulist_s		s_options_invertmouse_box;
static menulist_s		s_options_lookspring_box;
static menulist_s		s_options_lookstrafe_box;
static menulist_s		s_options_crosshair_box;
static menuslider_s		s_options_sfxvolume_slider;
static menulist_s		s_options_joystick_box;
static menulist_s		s_options_cdvolume_box;
static menulist_s		s_options_quality_list;
static menulist_s		s_options_compatibility_list;
static menulist_s		s_options_console_action;
static menulist_s		s_options_cl_captions_box;		// "captions"
static menulist_s		s_options_directional_lighting_box;	// "directional lighting"











static void NoAltTabFunc( void *unused )
{ }















void Options_MenuInit( void )
{
	extern cvar_t *cl_parental_lock, *cl_physical_memory, *win_allowalttab;
	int y;

	static const char *cd_music_items[] =
	{
		"disabled",
		"enabled",
		0
	};
	static const char *quality_items[] =
	{
		"low", "high", 0
	};

	static const char *compatibility_items[] =
	{
		"max compatibility", "max performance", 0
	};

	static const char *yesno_names[] =
	{
		"no",
		"yes",
		0
	};

	static const char *crosshair_names[] =
	{
		"none",
		"cross",
		"dot",
		"angle",
		0
	};

	win_allowalttab = Cvar_Get( "win_allowalttab", "0", CVAR_ARCHIVE );

	/*
	** configure controls menu and menu items
	*/
	s_options_menu.x = viddef.width / 2;
	y = 0;
	s_options_menu.y = viddef.height / 2 - 58;
	s_options_menu.nitems = 0;
	s_options_menu.xoffset = 30;
	s_options_menu.yoffset = -15;

	s_options_sfxvolume_slider.generic.type	= MTYPE_SLIDER;
	s_options_sfxvolume_slider.generic.x	= 0;
	s_options_sfxvolume_slider.generic.y	= 0;
	s_options_sfxvolume_slider.generic.name	= "effects volume";
	s_options_sfxvolume_slider.generic.callback	= UpdateVolumeFunc;
	s_options_sfxvolume_slider.minvalue		= 0;
	s_options_sfxvolume_slider.maxvalue		= 10;
	s_options_sfxvolume_slider.curvalue		= Cvar_VariableValue( "s_volume" ) * 10;

	// the CD music item is hidden by the parental lock
	if ( !cl_parental_lock->value )
	{
		y += 10;
		s_options_cdvolume_box.generic.type	= MTYPE_SPINCONTROL;
	s_options_cdvolume_box.generic.x		= 0;
	s_options_cdvolume_box.generic.y		= y;
	s_options_cdvolume_box.generic.name	= "CD music";
	s_options_cdvolume_box.generic.callback	= UpdateCDVolumeFunc;
	s_options_cdvolume_box.itemnames		= cd_music_items;
	s_options_cdvolume_box.curvalue 		= !Cvar_VariableValue("cd_nocd");
	}

	// the sound quality item needs more than 64 MB of physical memory
	if ( cl_physical_memory->value > 64 )
	{
		y += 10;
		s_options_quality_list.generic.type	= MTYPE_SPINCONTROL;
	s_options_quality_list.generic.x		= 0;
	s_options_quality_list.generic.y		= y;
	s_options_quality_list.generic.name		= "sound quality";
	s_options_quality_list.generic.callback = UpdateSoundQualityFunc;
	s_options_quality_list.itemnames		= quality_items;
	s_options_quality_list.curvalue			= !Cvar_VariableValue( "s_loadas8bit" );
	}

	y += 10;
	s_options_compatibility_list.generic.type	= MTYPE_SPINCONTROL;
	s_options_compatibility_list.generic.x		= 0;
	s_options_compatibility_list.generic.y		= y;
	s_options_compatibility_list.generic.name	= "sound compatibility";
	s_options_compatibility_list.generic.callback = UpdateSoundQualityFunc;
	s_options_compatibility_list.itemnames		= compatibility_items;
	s_options_compatibility_list.curvalue		= Cvar_VariableValue( "s_primary" );

	y += 20;
	s_options_sensitivity_slider.generic.y		= y;
	y += 10;
	s_options_alwaysrun_box.generic.y	= y;
	y += 10;
	s_options_invertmouse_box.generic.y	= y;
	y += 10;
	s_options_lookspring_box.generic.y	= y;
	y += 10;
	s_options_lookstrafe_box.generic.y	= y;
	y += 10;
	s_options_freelook_box.generic.y	= y;
	y += 10;
	s_options_joystick_box.generic.y	= y;
	y += 20;
	s_options_crosshair_box.generic.y	= y;
	y += 10;
	s_options_hudtalk_box.generic.y		= y;
	y += 10;

	s_options_sensitivity_slider.generic.type	= MTYPE_SLIDER;
	s_options_sensitivity_slider.generic.x		= 0;
	s_options_sensitivity_slider.generic.name	= "mouse speed";
	s_options_sensitivity_slider.generic.callback = MouseSpeedFunc;
	s_options_sensitivity_slider.minvalue		= 2;
	s_options_sensitivity_slider.maxvalue		= 22;

	s_options_alwaysrun_box.generic.type = MTYPE_SPINCONTROL;
	s_options_alwaysrun_box.generic.x	= 0;
	s_options_alwaysrun_box.generic.name	= "always run";
	s_options_alwaysrun_box.generic.callback = AlwaysRunFunc;
	s_options_alwaysrun_box.itemnames = yesno_names;

	s_options_invertmouse_box.generic.type = MTYPE_SPINCONTROL;
	s_options_invertmouse_box.generic.x	= 0;
	s_options_invertmouse_box.generic.name	= "invert mouse";
	s_options_invertmouse_box.generic.callback = InvertMouseFunc;
	s_options_invertmouse_box.itemnames = yesno_names;

	s_options_lookspring_box.generic.type = MTYPE_SPINCONTROL;
	s_options_lookspring_box.generic.x	= 0;
	s_options_lookspring_box.generic.name	= "lookspring";
	s_options_lookspring_box.generic.callback = LookspringFunc;
	s_options_lookspring_box.itemnames = yesno_names;

	s_options_lookstrafe_box.generic.type = MTYPE_SPINCONTROL;
	s_options_lookstrafe_box.generic.x	= 0;
	s_options_lookstrafe_box.generic.name	= "lookstrafe";
	s_options_lookstrafe_box.generic.callback = LookstrafeFunc;
	s_options_lookstrafe_box.itemnames = yesno_names;

	s_options_freelook_box.generic.type = MTYPE_SPINCONTROL;
	s_options_freelook_box.generic.x	= 0;
	s_options_freelook_box.generic.name	= "free look";
	s_options_freelook_box.generic.callback = FreeLookFunc;
	s_options_freelook_box.itemnames = yesno_names;

	s_options_joystick_box.generic.type = MTYPE_SPINCONTROL;
	s_options_joystick_box.generic.x	= 0;
	s_options_joystick_box.generic.name	= "use joystick";
	s_options_joystick_box.generic.callback = JoystickFunc;
	s_options_joystick_box.itemnames = yesno_names;

	s_options_crosshair_box.generic.type = MTYPE_SPINCONTROL;
	s_options_crosshair_box.generic.x	= 0;
	s_options_crosshair_box.generic.name	= "crosshair";
	s_options_crosshair_box.generic.callback = CrosshairFunc;
	s_options_crosshair_box.itemnames = crosshair_names;

	s_options_hudtalk_box.generic.type = MTYPE_SPINCONTROL;
	s_options_hudtalk_box.generic.x	= 0;
	s_options_hudtalk_box.generic.name	= "talk icons";
	s_options_hudtalk_box.generic.callback = HudTalkFunc;
	s_options_hudtalk_box.itemnames = yesno_names;

	s_options_hudguys_box.generic.type = MTYPE_SPINCONTROL;
	s_options_hudguys_box.generic.x	= 0;
	s_options_hudguys_box.generic.y		= y;
	s_options_hudguys_box.generic.name	= "hire icons";
	y += 10;
	s_options_cl_captions_box.generic.y	= y;
	y += 20;
	s_firework_scale.generic.y	= y;
	y += 10;
	s_options_directional_lighting_box.generic.y	= y;
	y += 10;
	s_options_old_chat_box.generic.y		= y;
	y += 10;
	s_options_hudguys_box.generic.callback = HudGuysFunc;
	s_options_hudguys_box.itemnames = yesno_names;

	s_options_cl_captions_box.generic.type = MTYPE_SPINCONTROL;
	s_options_cl_captions_box.generic.x	= 0;
	s_options_cl_captions_box.generic.name	= "captions";
	s_options_cl_captions_box.generic.callback = CaptionsFunc;
	s_options_cl_captions_box.itemnames = yesno_names;

	s_firework_scale.generic.type	= MTYPE_SLIDER;
	s_firework_scale.generic.x	= 0;
	s_firework_scale.generic.name	= "fireworks";
	s_firework_scale.generic.callback = FireworksFunc;
	s_firework_scale.minvalue		= 0;
	s_firework_scale.maxvalue		= 3;

	s_options_directional_lighting_box.generic.type = MTYPE_SPINCONTROL;
	s_options_directional_lighting_box.generic.x	= 0;
	s_options_directional_lighting_box.generic.name	= "directional lighting";
	s_options_directional_lighting_box.generic.callback = DirectionalLightingFunc;
	s_options_directional_lighting_box.itemnames = yesno_names;

	s_options_old_chat_box.generic.type = MTYPE_SPINCONTROL;
	s_options_old_chat_box.generic.x	= 0;
	s_options_old_chat_box.generic.name	= "old chat display";
	s_options_old_chat_box.generic.callback = OldChatFunc;
	s_options_old_chat_box.itemnames = yesno_names;

	s_options_decaltime_bar.generic.type	= MTYPE_SLIDER;
	s_options_decaltime_bar.generic.x	= 0;
	s_options_decaltime_bar.generic.y	= y;
	s_options_decaltime_bar.generic.name	= "blood time";
	s_options_decaltime_bar.generic.callback = BloodTimeFunc;
	s_options_decaltime_bar.minvalue		= 0;
	s_options_decaltime_bar.maxvalue		= 10;
	s_options_decaltime_bar.curvalue		= Cvar_VariableValue( "cl_bloodtime" );

	y += 10;
	s_options_props_box.generic.y		= y;
	y += 20;
	s_alt_tab_list.generic.y	= y;
	y += 20;
	s_options_customize_options_action.generic.y = y;

	s_options_props_box.generic.type = MTYPE_SPINCONTROL;
	s_options_props_box.generic.x	= 0;
	s_options_props_box.generic.name	= "props";
	s_options_props_box.generic.callback = PropsFunc;
	s_options_props_box.itemnames = yesno_names;

	s_alt_tab_list.generic.type = MTYPE_SPINCONTROL;
	s_alt_tab_list.generic.x	= 0;
	s_alt_tab_list.generic.name	= "allow alt-tab";
	s_alt_tab_list.generic.callback = AllowAltTabFunc;
	s_alt_tab_list.itemnames = yesno_names;

	s_options_customize_options_action.generic.type	= MTYPE_ACTION;
	s_options_customize_options_action.generic.x		= 0;
	s_options_customize_options_action.generic.name	= "customize controls";
	s_options_customize_options_action.generic.callback = CustomizeControlsFunc;

	s_options_defaults_action.generic.type	= MTYPE_ACTION;
	s_options_defaults_action.generic.x		= 0;
	y += 10;
	s_options_defaults_action.generic.y		= y;
	s_options_defaults_action.generic.name	= "reset defaults";
	s_options_defaults_action.generic.callback = ControlsResetDefaultsFunc;

	// the console is only offered with developer set
	if ( developer->value )
	{
		y += 10;

	s_options_console_action.generic.type	= MTYPE_ACTION;
	s_options_console_action.generic.x		= 0;
	s_options_console_action.generic.y		= y;
	s_options_console_action.generic.name	= "go to console";
	s_options_console_action.generic.callback = ConsoleFunc;
	}

	ControlsSetMenuItemValues();

	Menu_AddItem( &s_options_menu, ( void * ) &s_options_sfxvolume_slider );
	if ( !cl_parental_lock->value )
		Menu_AddItem( &s_options_menu, ( void * ) &s_options_cdvolume_box );
	if ( cl_physical_memory->value > 64 )
		Menu_AddItem( &s_options_menu, ( void * ) &s_options_quality_list );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_compatibility_list );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_sensitivity_slider );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_alwaysrun_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_invertmouse_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_lookspring_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_lookstrafe_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_freelook_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_joystick_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_crosshair_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_hudtalk_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_hudguys_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_cl_captions_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_firework_scale );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_directional_lighting_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_old_chat_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_decaltime_bar );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_props_box );
	Menu_AddItem( &s_options_menu, ( void * ) &s_alt_tab_list );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_customize_options_action );
	Menu_AddItem( &s_options_menu, ( void * ) &s_options_defaults_action );
	if ( developer->value )
		Menu_AddItem( &s_options_menu, ( void * ) &s_options_console_action );

	Menu_Center( &s_options_menu );
}

/* the "captions" option callback */
void CaptionsFunc( void )
{
	Cvar_SetValue( "cl_captions", s_options_cl_captions_box.curvalue );
}

/* the "blood time" slider callback */
void BloodTimeFunc( void )
{
	Cvar_SetValue( "cl_bloodtime", s_options_decaltime_bar.curvalue );
}

/* the "directional lighting" option callback */
void DirectionalLightingFunc( void )
{
	Cvar_SetValue( "r_directional_lighting", s_options_directional_lighting_box.curvalue );
}

void OldChatFunc( void )
{
	Cvar_SetValue( "cl_oldchat", s_options_old_chat_box.curvalue );
}

/* the "fireworks" option callback; reads its menu item's curvalue. */
void FireworksFunc( void )
{
	Cvar_SetValue( "cl_fireworks", s_firework_scale.curvalue );
}

static void CrosshairFunc( void *unused )
{
	Cvar_SetValue( "crosshair", s_options_crosshair_box.curvalue );
}

static void JoystickFunc( void *unused )
{
	Cvar_SetValue( "in_joystick", s_options_joystick_box.curvalue );
}

static void CustomizeControlsFunc( void *unused )
{
	M_Menu_Keys_f();
}

static void AlwaysRunFunc( void *unused )
{
	Cvar_SetValue( "cl_run", s_options_alwaysrun_box.curvalue );
}

static void FreeLookFunc( void *unused )
{
	Cvar_SetValue( "freelook", s_options_freelook_box.curvalue );
}

static void MouseSpeedFunc( void *unused )
{
	Cvar_SetValue( "sensitivity", s_options_sensitivity_slider.curvalue / 2.0F );
}

void AllowAltTabFunc( void )
{
	Cvar_SetValue( "win_allowalttab", s_alt_tab_list.curvalue );
}

void HudTalkFunc( void )
{
	Cvar_SetValue( "hudtalk", s_options_hudtalk_box.curvalue );
}

void HudGuysFunc( void )
{
	Cvar_SetValue( "hudguys", s_options_hudguys_box.curvalue );
}

void PropsFunc( void )
{
	Cvar_SetValue( "props", s_options_props_box.curvalue );
	if ( s_options_props_box.curvalue )
		Cbuf_AddText( "cmd hideprops\n" );
	else
		Cbuf_AddText( "cmd showprops\n" );
}

static void ControlsSetMenuItemValues( void )
{
	extern cvar_t *cl_physical_memory, *cl_bloodtime, *cl_captions, *cl_oldchat, *hudtalk, *hudguys, *props;
	extern cvar_t *directional_lighting, *win_allowalttab;

	s_options_sfxvolume_slider.curvalue		= Cvar_VariableValue( "s_volume" ) * 10;
	s_options_cdvolume_box.curvalue 		= !Cvar_VariableValue("cd_nocd");
	if ( cl_physical_memory->value > 64 )
		s_options_quality_list.curvalue			= !Cvar_VariableValue( "s_loadas8bit" );
	s_options_sensitivity_slider.curvalue	= ( sensitivity->value ) * 2;

	s_firework_scale.curvalue = Cvar_VariableValue( "cl_fireworks" );
	if ( s_firework_scale.curvalue > 3 )
		s_firework_scale.curvalue = 3;

	Cvar_SetValue( "cl_run", ClampCvar( 0, 1, cl_run->value ) );
	s_options_alwaysrun_box.curvalue		= cl_run->value;

	s_options_invertmouse_box.curvalue		= m_pitch->value < 0;

	Cvar_SetValue( "lookspring", ClampCvar( 0, 1, lookspring->value ) );
	s_options_lookspring_box.curvalue		= lookspring->value;

	Cvar_SetValue( "lookstrafe", ClampCvar( 0, 1, lookstrafe->value ) );
	s_options_lookstrafe_box.curvalue		= lookstrafe->value;

	Cvar_SetValue( "freelook", ClampCvar( 0, 1, freelook->value ) );
	s_options_freelook_box.curvalue			= freelook->value;

	Cvar_SetValue( "crosshair", ClampCvar( 0, 3, crosshair->value ) );
	s_options_crosshair_box.curvalue		= crosshair->value;

	Cvar_SetValue( "hudtalk", ClampCvar( 0, 1, hudtalk->value ) );
	s_options_hudtalk_box.curvalue = hudtalk->value;

	Cvar_SetValue( "hudguys", ClampCvar( 0, 1, hudguys->value ) );
	s_options_hudguys_box.curvalue = hudguys->value;

	Cvar_SetValue( "props", ClampCvar( 0, 1, props->value ) );
	s_options_props_box.curvalue = props->value;

	Cvar_SetValue( "r_directional_lighting", ClampCvar( 0, 1, directional_lighting->value ) );
	s_options_directional_lighting_box.curvalue = directional_lighting->value;

	Cvar_SetValue( "cl_oldchat", ClampCvar( 0, 1, cl_oldchat->value ) );
	s_options_old_chat_box.curvalue = cl_oldchat->value;

	s_options_decaltime_bar.curvalue = cl_bloodtime->value;

	Cvar_SetValue( "cl_captions", ClampCvar( 0, 1, cl_captions->value ) );
	s_options_cl_captions_box.curvalue = cl_captions->value;

	Cvar_SetValue( "in_joystick", ClampCvar( 0, 1, in_joystick->value ) );
	s_options_joystick_box.curvalue		= in_joystick->value;

	s_alt_tab_list.curvalue = win_allowalttab->value;
}

static float ClampCvar( float min, float max, float value )
{
	if ( value < min ) return min;
	if ( value > max ) return max;
	return value;
}

static void ControlsResetDefaultsFunc( void *unused )
{
	Cbuf_AddText ("exec default.cfg\n");
	Cbuf_Execute();

	ControlsSetMenuItemValues();
}

static void InvertMouseFunc( void *unused )
{
	Cvar_SetValue( "m_pitch", -m_pitch->value );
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

static void UpdateVolumeFunc( void *unused )
{
	Cvar_SetValue( "s_volume", s_options_sfxvolume_slider.curvalue * 0.1f );
}

static void UpdateCDVolumeFunc( void *unused )
{
	Cvar_SetValue( "cd_nocd", !s_options_cdvolume_box.curvalue );
}

static void ConsoleFunc( void *unused )
{
	/*
	** the proper way to do this is probably to have ToggleConsole_f accept a parameter
	*/
	extern void Key_ClearTyping( void );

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

static void UpdateSoundQualityFunc( void *unused )
{
	if ( s_options_quality_list.curvalue )
	{
		Cvar_SetValue( "s_khz", 22 );
		Cvar_SetValue( "s_loadas8bit", false );
	}
	else
	{
		Cvar_SetValue( "s_khz", 11 );
		Cvar_SetValue( "s_loadas8bit", true );
	}
	
	Cvar_SetValue( "s_primary", s_options_compatibility_list.curvalue );

	M_Print( 180, 192,  "Restarting the sound system. This" );
	M_Print( 180, 200, "could take up to a minute, so" );
	M_Print( 180, 208, "please be patient." );

	// the text box won't show up unless we do a buffer swap
	re.EndFrame();

	CL_Snd_Restart_f();
}

void Options_MenuDraw (void)
{
	M_Banner( "m_banner_options" );
	Menu_AdjustCursor( &s_options_menu, 1 );
	Menu_Draw( &s_options_menu );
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
static char *creditsIndex[256];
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

	re.DrawStretchPic( 0, 0, viddef.width, viddef.height, "/pics/credits.tga" );

	/*
	** draw the credits
	*/
	for ( i = 0, y = viddef.height - ( ( cls.realtime - credits_start_time ) / 40.0F ); credits[i] && y < viddef.height; y += 10, i++ )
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

			x = ( viddef.width - strlen( credits[i] ) * 8 - stringoffset * 8 ) / 2 + ( j + stringoffset ) * 8;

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

extern int Developer_searchpath (int who);

void M_Menu_Credits_f( void );

/*
=============================================================================

GAME MENU

=============================================================================
*/

static int		m_game_cursor;

static menuframework_s	s_game_menu;
static menuaction_s		s_novice_game_action;
static int m_saved_last;	/* unused */
static menuaction_s		s_easy_game_action;
static menuaction_s		s_medium_game_action;
static menuaction_s		s_hard_game_action;
static menuaction_s		s_real_game_action;
static menuaction_s		s_load_game_action;
static int m_mode_old;	/* unused */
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
	/* The five skill level names, NULL terminated. Unused: the code below uses the same literals directly. */
	static const char *skill_names[] = {"novice", "easy", "medium", "hard", "real", 0};

	s_game_menu.x = viddef.width * 0.50;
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
		f = fopen (name, "rb");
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

	s_loadgame_menu.x = viddef.width / 2 - 120;
	s_loadgame_menu.y = viddef.height / 2 - 58;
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
	int y;
	menuaction_s *a;

	s_savegame_menu.x = viddef.width / 2 - 120;
	s_savegame_menu.y = viddef.height / 2 - 58;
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
#define MAX_LOCAL_SERVERS 8

static menuframework_s	s_joinserver_menu;
static menuseparator_s	s_joinserver_server_title;
static menuaction_s		s_joinserver_search_action;
static menuaction_s		s_joinserver_address_book_action;
static menuaction_s		s_joinserver_server_actions[MAX_LOCAL_SERVERS];

int		m_num_servers;
#define	NO_SERVER_STRING	"<no server>"

// user readable information
static char local_server_names[MAX_LOCAL_SERVERS][80];

// network address
static netadr_t local_server_netadr[MAX_LOCAL_SERVERS];

void M_AddToServerList (netadr_t adr, char *info)
{
	int		i;

	if (m_num_servers == MAX_LOCAL_SERVERS)
		return;
	while ( *info == ' ' )
		info++;

	// ignore if duplicated
	for (i=0 ; i<m_num_servers ; i++)
		if (!strcmp(info, local_server_names[i]))
			return;

	local_server_netadr[m_num_servers] = adr;
	strncpy (local_server_names[m_num_servers], info, sizeof(local_server_names[0])-1);
	m_num_servers++;
}


void JoinServerFunc( void *self )
{
	char	buffer[128];
	int		index;

	index = ( menuaction_s * ) self - s_joinserver_server_actions;

	if ( Q_stricmp( local_server_names[index], NO_SERVER_STRING ) == 0 )
		return;

	if (index >= m_num_servers)
		return;

	Com_sprintf (buffer, sizeof(buffer), "connect %s\n", NET_AdrToString (local_server_netadr[index]));
	Cbuf_AddText (buffer);
	M_ForceMenuOff ();
}

void AddressBookFunc( void *self )
{
	M_Menu_AddressBook_f();
}

void SearchLocalGames( void )
{
	int		i;

	m_num_servers = 0;
	for (i=0 ; i<MAX_LOCAL_SERVERS ; i++)
		strcpy (local_server_names[i], NO_SERVER_STRING);

	M_Print( 180, 192,  "Searching for local servers, this" );
	M_Print( 180, 200, "could take up to a minute, so" );
	M_Print( 180, 208, "please be patient." );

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
	int i;

	s_joinserver_menu.x = viddef.width * 0.50 - 120;
	s_joinserver_menu.nitems = 0;
	s_joinserver_menu.xoffset = 70;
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
	s_joinserver_server_title.generic.name = "connect to...";
	s_joinserver_server_title.generic.x    = 80;
	s_joinserver_server_title.generic.y	   = 30;

	for ( i = 0; i < MAX_LOCAL_SERVERS; i++ )
	{
		s_joinserver_server_actions[i].generic.type	= MTYPE_ACTION;
		strcpy (local_server_names[i], NO_SERVER_STRING);
		s_joinserver_server_actions[i].generic.name	= local_server_names[i];
		s_joinserver_server_actions[i].generic.flags	= QMF_LEFT_JUSTIFY;
		s_joinserver_server_actions[i].generic.x		= 0;
		s_joinserver_server_actions[i].generic.y		= 40 + i*10;
		s_joinserver_server_actions[i].generic.callback = JoinServerFunc;
		s_joinserver_server_actions[i].generic.statusbar = "press ENTER to connect";
	}

	Menu_AddItem( &s_joinserver_menu, &s_joinserver_address_book_action );
	Menu_AddItem( &s_joinserver_menu, &s_joinserver_server_title );
	Menu_AddItem( &s_joinserver_menu, &s_joinserver_search_action );

	for ( i = 0; i < 8; i++ )
		Menu_AddItem( &s_joinserver_menu, &s_joinserver_server_actions[i] );

	Menu_Center( &s_joinserver_menu );

	SearchLocalGames();
}

void JoinServer_MenuDraw(void)
{
	M_Banner( "m_banner_join_server" );
	Menu_Draw( &s_joinserver_menu );
}


const char *JoinServer_MenuKey( int key )
{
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



/* StartServer_LoadMapList: the maps.lst loader that Quake II has inline at the top of StartServer_MenuInit; Kingpin
   moved it out, frees the previous list and reads maps.lst or (rules box = 1) teammaps.lst. */
void StartServer_LoadMapList( void )
{
	char *listnames[2] = { "maps", "teammaps" };
	char mapsname[1024];
	char *buffer;
	char *s;
	int length;
	int i;
	int k;		/* the scan loop's counter */
	int found;
	FILE *fp;

	if ( mapnames )
	{
		for ( i = 0; i < nummaps; i++ )
			free( mapnames[i] );
		free( mapnames );
	}
	mapnames = 0;
	nummaps = 0;

	Com_sprintf( mapsname, sizeof( mapsname ), "%s/%s.lst", FS_Gamedir(), listnames[s_rules_box.curvalue] );
	if ( ( fp = fopen( mapsname, "rb" ) ) == 0 )
	{
		if ( ( length = FS_LoadFile( va( "%s.lst", listnames[s_rules_box.curvalue] ), ( void ** ) &buffer ) ) == -1 )
			Com_Error( ERR_DROP, va( "couldn't find %s.lst\n", listnames[s_rules_box.curvalue] ) );
	}
	else
	{
		length = filelength( fileno( fp  ) );
		buffer = malloc( length );
		fread( buffer, length, 1, fp );
	}

	s = buffer;

	k = 0;
	found = 0;
	while ( k < length )
	{
		if ( s[k] >= 'a' && s[k] <= 'z' )
			found = 1;
		if ( s[k] >= 'A' && s[k] <= 'A' )
			found = 1;
		if ( ( s[k] == '\r' || k == length - 1 ) && found )
		{
			nummaps++;
			found = 0;
		}
		k++;
	}

	if ( nummaps == 0 )
		Com_Error( ERR_DROP, va( "no maps in %s.lst\n", listnames[s_rules_box.curvalue] ) );

	mapnames = malloc( sizeof( char * ) * ( nummaps + 1 ) );
	memset( mapnames, 0, sizeof( char * ) * ( nummaps + 1 ) );

	s = buffer;

	for ( i = 0; i < nummaps; i++ )
	{
		char  shortname[MAX_TOKEN_CHARS];
		char  longname[MAX_TOKEN_CHARS];
		char  scratch[200];
		int		j, l;

		strcpy( shortname, COM_Parse( &s ) );
		l = strlen(shortname);
		for (j=0 ; j<l ; j++)
			shortname[j] = toupper(shortname[j]);
		strcpy( longname, COM_Parse( &s ) );
		Com_sprintf( scratch, sizeof( scratch ), "%s\n%s", longname, shortname );

		mapnames[i] = malloc( strlen( scratch ) + 1 );
		strcpy( mapnames[i], scratch );
	}
	mapnames[nummaps] = 0;

	if ( fp != 0 )
	{
		fp = 0;
		free( buffer );
	}
	else
	{
		FS_FreeFile( buffer );
	}
}

/* RulesChangeFunc: Kingpin's rules box only reloads the map list (maps.lst / teammaps.lst) and restarts the map spinner,
   and sets the statusbars of the maxclients field and the dmoptions action. */
void RulesChangeFunc ( void *self )
	{
		s_maxclients_field.generic.statusbar = NULL;
		s_startserver_dmoptions_action.generic.statusbar = NULL;
	StartServer_LoadMapList();
	s_startmap_list.curvalue = NULL;
	s_startmap_list.itemnames = mapnames;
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
	s_startserver_menu.x = viddef.width * 0.50;
	s_startserver_menu.nitems = 0;

	s_startmap_list.generic.type = MTYPE_SPINCONTROL;
	s_startmap_list.generic.x	= 0;
	s_startmap_list.generic.y	= 0;
	s_startmap_list.generic.name	= "initial map";
	s_startmap_list.itemnames = mapnames;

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
	strcpy( s_timelimit_field.buffer, Cvar_VariableString("timelimit") );

	s_fraglimit_field.generic.type = MTYPE_FIELD;
	s_fraglimit_field.generic.name = "frag limit";
	s_fraglimit_field.generic.flags = QMF_NUMBERSONLY;
	s_fraglimit_field.generic.x	= 0;
	s_fraglimit_field.generic.y	= 54;
	s_fraglimit_field.generic.statusbar = "0 = no limit";
	s_fraglimit_field.length = 3;
	s_fraglimit_field.visible_length = 3;
	strcpy( s_fraglimit_field.buffer, Cvar_VariableString("fraglimit") );

	s_cashlimit_field.generic.type = MTYPE_FIELD;
	s_cashlimit_field.generic.name = "cash limit";
	s_cashlimit_field.generic.flags = QMF_NUMBERSONLY;
	s_cashlimit_field.generic.x	= 0;
	s_cashlimit_field.generic.y	= 72;
	s_cashlimit_field.generic.statusbar = "0 = no limit";
	s_cashlimit_field.length = 5;
	s_cashlimit_field.visible_length = 5;
	strcpy( s_cashlimit_field.buffer, Cvar_VariableString( "cashlimit" ) );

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
		strcpy( s_maxclients_field.buffer, "8" );
	else 
		strcpy( s_maxclients_field.buffer, Cvar_VariableString("maxclients") );

	s_hostname_field.generic.type = MTYPE_FIELD;
	s_hostname_field.generic.name = "hostname";
	s_hostname_field.generic.flags = 0;
	s_hostname_field.generic.x	= 0;
	s_hostname_field.generic.y	= 108;
	s_hostname_field.generic.statusbar = 0;
	s_hostname_field.length = 12;
	s_hostname_field.visible_length = 12;
	strcpy( s_hostname_field.buffer, Cvar_VariableString("hostname") );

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
	{
		if ( mapnames )
		{
			int i;

			for ( i = 0; i < nummaps; i++ )
				free( mapnames[i] );
			free( mapnames );
		}
		mapnames = 0;
		nummaps = 0;
	}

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

	s_dmoptions_menu.x = viddef.width * 0.50;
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
	s_force_respawn_box.curvalue = ( dmflags & 128 ) != 0;

	s_teamplay_box.generic.type = MTYPE_SPINCONTROL;
	s_teamplay_box.generic.x	= 0;
	s_teamplay_box.generic.y	= 70;
	s_teamplay_box.generic.name	= "teamplay by model & skin";
	s_teamplay_box.generic.callback = DMFlagCallback;
	s_teamplay_box.itemnames = yes_no_names;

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
	s_fixed_fov_box.curvalue = ( dmflags & 32768 ) != 0;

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
	s_autoteams_box.curvalue = ( dmflags & 2 ) != 0;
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
   plus the auto assign teams box, which toggles bit 2 */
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
			flags |= 128;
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
		bit = 2;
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

	s_addressbook_menu.x = viddef.width / 2 - 142;
	s_addressbook_menu.y = viddef.height / 2 - 58;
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
		s_addressbook_fields[i].cursor			= 0;
		s_addressbook_fields[i].length			= 60;
		s_addressbook_fields[i].visible_length	= 30;

		strcpy( s_addressbook_fields[i].buffer, adr->string );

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
static menulist_s		s_player_rate_box;
static menulist_s		s_player_handedness_box;	// unreferenced, as in Quake II 3.19
static menuseparator_s	s_player_hand_title;	/* unused */
static int menu_cursor_prev;	/* unused */
static menuseparator_s	s_player_model_title;
static menuseparator_s	s_player_rate_title;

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

// Kingpin's model info (0x368 bytes each): body / legs / head skin counts and name lists, then a 16 byte
// display name and the directory (0x28, pmicmpfnc); the rest (0x68..0x368) is skin / attachment data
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

static int rate_tbl[] = { 2500, 3200, 4000, 5000, 10000, 25000, 0 };
/* seven names and a NULL (rate_tbl above is the rate of the first six), as the original game */
static const char *rate_names[] = { "28.8 Modem", "33.6 Modem", "56 Modem", "64k ISDN",
	"128k ISDN/Cable", "T1/LAN", "User defined", 0 };
static int s_head_skin = -1;
static int s_body_skin = -1;
static int s_legs_skin = -1;


void PlayerConfig_ClearSkinSelection( void *unused )
{
	int i;

	for ( i = 0; i < 0x180; i++ )
		s_skin_selected_table[i] = 0;
}

int PlayerConfig_ScanAndSelect( void )
{
	extern cvar_t *skin;
	extern cvar_t *extras;
	char *p;
	int k;

	PlayerConfig_ScanDirectories();

	if ( !s_numplayermodels )
		return 0;

	Cvar_SetValue( "hand", 0 );

	strcpy( currentdirectory, skin->string );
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

	memset( s_pmnames, 0, 0x200 );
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
	strcpy( currentextras, extras->string );
	for ( s_rate_i = 0; s_rate_i < 4 && currentextras[s_rate_i]; s_rate_i++ )
		kp_extras_sel[s_rate_i] = currentextras[s_rate_i] - '0';
	return 1;
}


/* PlayerConfig_ScanDirectories: Kingpin's player model scan. Per players/<model> directory:
   skinfolder.txt names the directories of the body / head / legs skins ("body:dir" lines, else one directory for all),
   extras.txt lists up to four extras groups ("1".."9" selects a group and its title, "+" adds an entry), then body.mdx has to exist
   and the sorted lists of body_*.tga / head_*.tga / legs_*.tga skins (p1.tga and p2.tga skipped) are collected.
   Struct member offsets inside playermodelinfo_s.kp_rest: body skin directory 0, head 0x40, legs 0x80, extras 0xC0 (4 x 8 x 16 chars,
   the first entry "N/A", then "none" for a selected group), extras titles 0x2C0 (4 x 16 chars, "(unused)"). */
#define PMI_BODYDIR( p )	( ( p )->kp_rest )
#define PMI_HEADDIR( p )	( ( p )->kp_rest + 0x40 )
#define PMI_LEGSDIR( p )	( ( p )->kp_rest + 0x80 )
#define PMI_EXTRAS( p, e, n )	( ( p )->kp_rest + 0xC0 + ( e ) * 0x80 + ( n ) * 0x10 )
#define PMI_EXTRATITLE( p, e )	( ( p )->kp_rest + 0x2C0 + ( e ) * 0x10 )

static qboolean PlayerConfig_ScanDirectories( void )
{
	char findname[1024];
	char scratch[1024];
	char skinfolder[3][64];
	char junk[16];
	int ndirs = 0, npms;
	int nfiles;
	int nbody, nhead, nlegs;
	char **dirnames;
	char **filenames;
	char **skinnames;
	char *path = NULL;
	char *body_dir, *head_dir, *legs_dir;
	char *a, *b, *c, *src;
	int i, k, j, m, nskins, pos;	// k is also the skinfolder loop counter and the extras group
	char ch;
	char *name;
	FILE *f;
	FILE *fp;		/* fp, m and n: the extras file, the init and '+' counters */
	int size;
	int n;

	extern char **FS_ListFiles( char *, int *, unsigned, unsigned );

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
		f = fopen( scratch, "r" );
		memset( skinfolder, 0, sizeof( skinfolder ) );
		body_dir = head_dir = legs_dir = skinfolder[0];
		if ( f )
		{
			fscanf( f, "%s\n%s\n%s", skinfolder[0], skinfolder[1], skinfolder[2] );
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
		fp = fopen( scratch, "r" );
		memset( PMI_EXTRAS( &s_pmi[s_numplayermodels], 0, 0 ), 0, 0x200 );
		for ( m = 0; m < 4; m++ )
		{
			strcpy( PMI_EXTRATITLE( &s_pmi[s_numplayermodels], m ), "(unused)" );
			strcpy( PMI_EXTRAS( &s_pmi[s_numplayermodels], m, 0 ), "N/A" );
		}
		if ( fp )
		{
			while ( !feof( fp ) )
			{
				fscanf( fp, "%c", &ch );
				if ( ch >= '1' && ch <= '9' )
				{
					k = ch - '1';
					fscanf( fp, " %s\n", PMI_EXTRATITLE( &s_pmi[s_numplayermodels], k ) );
					strcpy( PMI_EXTRAS( &s_pmi[s_numplayermodels], k, 0 ), "none" );
				}
				else if ( ch == '+' )
				{
					for ( n = 0; n < 8; n++ )
						if ( !*PMI_EXTRAS( &s_pmi[s_numplayermodels], k, n ) )
							break;
					fscanf( fp, "%s\n", n == 8 ? junk : PMI_EXTRAS( &s_pmi[s_numplayermodels], k, n ) );
				}
			}
			fclose( fp );
		}

		// verify the existence of body.mdx
		strcpy( scratch, dirnames[i] );
		strcat( scratch, "/body.mdx" );
		if ( !Sys_FindFirst( scratch, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM ) )
		{
			free( dirnames[i] );
			dirnames[i] = 0;
			Sys_FindClose();
			continue;
		}
		Sys_FindClose();

		// verify the existence of at least one pcx skin
		// body skins
		strcpy( scratch, dirnames[i] );
		if ( *body_dir )
		{
			src = strstr( scratch, "players/" );
			strcpy( src, body_dir );
		}
		strcat( scratch, "/body_*.tga" );
		filenames = FS_ListFiles( scratch, &nfiles, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM );

		if ( !filenames )
		{
			free( dirnames[i] );
			dirnames[i] = 0;
			continue;
		}
		if ( !nfiles )
			continue;

		nskins = 0;
		size = sizeof( char * ) * ( nfiles + 1 );
		skinnames = malloc( size );
		memset( skinnames, 0, size );
		for ( k = 0; k < nfiles -1; k++ )
		{
			if ( !strstr( filenames[k], "p1.tga" ) && !strstr( filenames[k], "p2.tga" ) )
				{
					a = strrchr( filenames[k], '/' );
					b = strrchr( filenames[k], '\\' );

					if ( a > b )
						c = a;
					else
						c = b;

					strcpy( scratch, c + 1 );

					if ( strrchr( scratch, '.' ) )
						*strrchr( scratch, '.' ) = 0;
				name = strdup( scratch );
				// sorted insert
				if ( nskins > 0 )
				{
					for ( pos = 0; pos < nskins; pos++ )
						if ( strcmp( skinnames[pos], name ) > 0 )
							break;
					for ( j = nskins; j > pos; j-- )
						skinnames[j] = skinnames[j - 1];
				}
				else
					pos = 0;
				skinnames[pos] = name;
				nskins++;
				}
			}
		nbody = nskins;
		s_pmi[s_numplayermodels].nskins = nbody;
		s_pmi[s_numplayermodels].skindisplaynames = skinnames;

		// head skins
		strcpy( scratch, dirnames[i] );
		if ( *head_dir )
		{
			src = strstr( scratch, "players/" );
			strcpy( src, head_dir );
		}
		strcat( scratch, "/head_*.tga" );
		filenames = FS_ListFiles( scratch, &nfiles, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM );
		if ( !filenames )
		{
			free( dirnames[i] );
			dirnames[i] = 0;
			continue;
		}
		if ( !nfiles )
			continue;
		nskins = 0;
		size = sizeof( char * ) * ( nfiles + 1 );
		skinnames = malloc( size );
		memset( skinnames, 0, size );
		for ( k = 0; k < nfiles - 1; k++ )
		{
			if ( !strstr( filenames[k], "p1.tga" ) && !strstr( filenames[k], "p2.tga" ) )
			{
				a = strrchr( filenames[k], '/' );
				b = strrchr( filenames[k], '\\' );
				if ( a > b )
					c = a;
				else
					c = b;
				strcpy( scratch, c + 1 );
				if ( strrchr( scratch, '.' ) )
					*strrchr( scratch, '.' ) = 0;
				name = strdup( scratch );
				if ( nskins > 0 )
				{
					for ( pos = 0; pos < nskins; pos++ )
						if ( strcmp( skinnames[pos], name ) > 0 )
							break;
					for ( j = nskins; j > pos; j-- )
						skinnames[j] = skinnames[j - 1];
				}
				else
					pos = 0;
				skinnames[pos] = name;
				nskins++;
			}
		}
		nhead = nskins;
		s_pmi[s_numplayermodels].nskins_head = nhead;
		s_pmi[s_numplayermodels].skindisplaynames_head = skinnames;

		// legs skins
		strcpy( scratch, dirnames[i] );
		if ( *legs_dir )
		{
			src = strstr( scratch, "players/" );
			strcpy( src, legs_dir );
		}
		strcat( scratch, "/legs_*.tga" );
		filenames = FS_ListFiles( scratch, &nfiles, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM );
		if ( !filenames )
		{
			free( dirnames[i] );
			dirnames[i] = 0;
			continue;
		}
		if ( !nfiles )
			continue;
		nskins = 0;
		size = sizeof( char * ) * ( nfiles + 1 );
		skinnames = malloc( size );
		memset( skinnames, 0, size );
		for ( k = 0; k < nfiles - 1; k++ )
		{
			if ( !strstr( filenames[k], "p1.tga" ) && !strstr( filenames[k], "p2.tga" ) )
			{
				a = strrchr( filenames[k], '/' );
				b = strrchr( filenames[k], '\\' );
				if ( a > b )
					c = a;
				else
					c = b;
				strcpy( scratch, c + 1 );
				if ( strrchr( scratch, '.' ) )
					*strrchr( scratch, '.' ) = 0;
				name = strdup( scratch );
				pos = 0;
				if ( nskins > 0 )
				{
					for ( pos = 0; pos < nskins; pos++ )
						if ( strcmp( skinnames[pos], name ) > 0 )
							break;
					for ( j = nskins; j > pos; j-- )
						skinnames[j] = skinnames[j - 1];
				}
				skinnames[pos] = name;
				nskins++;
			}
		}
		nlegs = nskins;
		s_pmi[s_numplayermodels].nskins_legs = nlegs;
		s_pmi[s_numplayermodels].skindisplaynames_legs = skinnames;

		// make short name for the model
		a = strrchr( dirnames[i], '/' );
		b = strrchr( dirnames[i], '\\' );

		if ( a > b )
			c = a;
		else
			c = b;

		strncpy( s_pmi[s_numplayermodels].displayname, c + 1, 15 );
		strcpy( s_pmi[s_numplayermodels].directory, c + 1 );

		if ( *body_dir )
		{
			strcpy( PMI_BODYDIR( &s_pmi[s_numplayermodels] ), body_dir );
			strcpy( PMI_HEADDIR( &s_pmi[s_numplayermodels] ), head_dir );
			strcpy( PMI_LEGSDIR( &s_pmi[s_numplayermodels] ), legs_dir );
		}
		else
		{
			strcpy( PMI_BODYDIR( &s_pmi[s_numplayermodels] ), strstr( dirnames[i], "players" ) );
			strcpy( PMI_HEADDIR( &s_pmi[s_numplayermodels] ), strstr( dirnames[i], "players" ) );
			strcpy( PMI_LEGSDIR( &s_pmi[s_numplayermodels] ), strstr( dirnames[i], "players" ) );
		}

		FreeFileList( filenames, nfiles );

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
void RateCallback( void * );
void PlayerConfig_DownloadCallback( void * );
void PlayerConfig_FillExtrasLists( void );

qboolean PlayerConfig_MenuInit( void )
{
	extern cvar_t *name;
	int j;

	static const char *yesno_names[] = {
		"no",
		"yes", 0 };

	if ( !PlayerConfig_ScanAndSelect() )
		return false;

	s_player_config_menu.x = viddef.width / 2; 
	s_player_config_menu.y = viddef.height / 2;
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
	strcpy( s_player_name_field.buffer, name->string );
	s_player_name_field.cursor = strlen( name->string );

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
	s_player_model_box.itemnames = s_pmnames;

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
		s_extra_box_control[j].itemnames = rate_names;
	}

	for (s_rate_i = 0; s_rate_i < sizeof(rate_tbl) / sizeof(*rate_tbl) - 1; s_rate_i++)
		if (Cvar_VariableValue("rate") == rate_tbl[s_rate_i])
			break;

	s_player_rate_title.generic.type = MTYPE_SEPARATOR;
	s_player_rate_title.generic.name = "connect speed";
	s_player_rate_title.generic.x    = -16;

	s_player_rate_title.generic.y	 = 275;
	s_player_rate_box.generic.type = MTYPE_SPINCONTROL;
	s_player_rate_box.generic.x	= -86;
	s_player_rate_box.generic.y	= 285;
	s_player_rate_box.generic.name	= 0;
	s_player_rate_box.generic.cursor_offset = -8;
	s_player_rate_box.generic.callback = RateCallback;
	s_player_rate_box.curvalue = s_rate_i;
	s_player_rate_box.itemnames = rate_names;
	s_download_skins_title.generic.type = MTYPE_SEPARATOR;
	s_download_skins_title.generic.name	= "download skins";
	s_download_skins_title.generic.x	= -16;
	s_download_skins_title.generic.y	 = 300;
	s_player_download_box.generic.type = MTYPE_SPINCONTROL;
	s_player_download_box.generic.x	= -86;
	s_player_download_box.generic.y	= 310;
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
	Menu_AddItem( &s_player_config_menu, &s_player_rate_title );
	Menu_AddItem( &s_player_config_menu, &s_player_rate_box );
	Menu_AddItem( &s_player_config_menu, &s_download_skins_title );
	Menu_AddItem( &s_player_config_menu, &s_player_download_box );

	Menu_Center( &s_player_config_menu );
	PlayerConfig_FillExtrasLists();

	return true;
}

void PlayerConfig_MenuDraw( void );

const char *PlayerConfig_MenuKey (int key);

static void RateCallback( void *unused )
{
	if (s_player_rate_box.curvalue != sizeof(rate_tbl) / sizeof(*rate_tbl) - 1)
		Cvar_SetValue( "rate", rate_tbl[s_player_rate_box.curvalue] );
}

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
static char	*s_accessory_items[32];		// 4 groups x 8

void PlayerConfig_FillExtrasLists( void )
{
	int g, n;

	for ( g = 0; g < 4; g++ )
	{
		memset( &s_accessory_items[g * 8], 0, 8 * sizeof( char * ) );
		for ( n = 0; n < 8; n++ )
		{
			if ( !*PMI_EXTRAS( (&s_pmi[s_player_model_box.curvalue]), g, n ) )
				break;
			s_accessory_items[g * 8 + n] = PMI_EXTRAS( (&s_pmi[s_player_model_box.curvalue]), g, n );
		}
		s_extra_box_control[g].itemnames = &s_accessory_items[g * 8];
		if ( !*PMI_EXTRAS( (&s_pmi[s_player_model_box.curvalue]), 0, s_extra_box_control[g].curvalue + g * 8 ) )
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
	extern char *s_accessory_items[];	// the extras names, 4 groups x 8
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
	sx = viddef.width * 0.0015625f;
	sy = viddef.height * 0.0020833334f;
	refdef.x = viddef.width / 8 + viddef.width / 2;
	refdef.y = viddef.height / 5;
	refdef.width = (int)( sx * 220 );
	refdef.height = (int)( sy * 350 );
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
			if ( !s_anim_start && rand() % 100 < 20 )
			{
				i = rand() % 3;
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
		if ( s_extra_box_control[j].curvalue >= 1 )
		{
			Com_sprintf( buf, sizeof( buf ), "players/%s/%s.mdx", s_pmi[s_player_model_box.curvalue].directory, s_accessory_items[s_extra_box_control[j].curvalue + j * 8] );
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
	float		sx, sy;
	int			i;

	sx = viddef.width * 0.0015625f;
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
	refdef.width = (int)( sx * 320 );
	refdef.height = (int)( sy * 470 );
	refdef.fov_x = 40;
	refdef.fov_y = CalcFov( refdef.fov_x, (float)refdef.width, (float)refdef.height );
	refdef.time = cls.realtime * 0.001;

	memset( ents, 0, sizeof( ents ) );

	/* head */
	if ( !Com_ServerState() )
	{
		Com_sprintf( buf, sizeof( buf ), "players/%s/head.mdx", s_pmi[s_player_model_box.curvalue].directory );
		ents[2].model = re.RegisterModel( buf );
		Com_sprintf( buf, sizeof( buf ), "%s/%s.tga", (char *)s_pmi[s_player_model_box.curvalue].kp_rest + 0x40, s_pmi[s_player_model_box.curvalue].skindisplaynames_head[s_player_head_skin_list.curvalue] );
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

		for ( i = 0; i < s_numplayermodels; i++ )
		{
			int j;

			for ( j = 0; j < s_pmi[i].nskins_head; j++ )
			{
				if ( s_pmi[i].skindisplaynames_head[j] )
					free( s_pmi[i].skindisplaynames_head[j] );
				s_pmi[i].skindisplaynames_head[j] = 0;
			}
			free( s_pmi[i].skindisplaynames_head );
			s_pmi[i].skindisplaynames_head = 0;
			s_pmi[i].nskins_head = 0;

			for ( j = 0; j < s_pmi[i].nskins; j++ )
			{
				if ( s_pmi[i].skindisplaynames[j] )
					free( s_pmi[i].skindisplaynames[j] );
				s_pmi[i].skindisplaynames[j] = 0;
			}
			free( s_pmi[i].skindisplaynames );
			s_pmi[i].skindisplaynames = 0;
			s_pmi[i].nskins = 0;

			for ( j = 0; j < s_pmi[i].nskins_legs; j++ )
			{
				if ( s_pmi[i].skindisplaynames_legs[j] )
					free( s_pmi[i].skindisplaynames_legs[j] );
				s_pmi[i].skindisplaynames_legs[j] = 0;
			}
			free( s_pmi[i].skindisplaynames_legs );
			s_pmi[i].skindisplaynames_legs = 0;
			s_pmi[i].nskins_legs = 0;
		}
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

GALLERY MENU

=======================================================================
*/
#if 0
void M_Menu_Gallery_f( void )
{
	extern void Gallery_MenuDraw( void );
	extern const char *Gallery_MenuKey( int key );

	M_PushMenu( Gallery_MenuDraw, Gallery_MenuKey );
}
#endif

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

	re.DrawFillRGBAlpha (0, 0, viddef.width, viddef.height, 0, 0, 0, 1.0f);
	re.DrawGetPicSize (&w, &h, "/pics/quit.tga");
	re.DrawPic ( (viddef.width-w)/2, (viddef.height-h)/2, "/pics/quit.tga");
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


/*
=================
M_Draw
=================
*/
void M_Draw (void)
{
	if (cls.key_dest != key_menu)
		return;

	// repaint everything next frame
	SCR_DirtyScreen ();

	// dim everything behind it down
	if (cl.cinematictime > 0)
		re.DrawFill (0,0,viddef.width, viddef.height, 0);
	else
		re.DrawFadeScreen ();

	m_drawfunc ();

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
M_Keydown
=================
*/
void M_Keydown (int key)
{
	const char *s;

	if (m_keyfunc)
		if ( ( s = m_keyfunc( key ) ) != 0 )
			S_StartLocalSound( ( char * ) s );
}


