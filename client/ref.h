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

#include "../qcommon/qcommon.h"

#define	MAX_DLIGHTS		32
#define	MAX_ENTITIES	128
#define	MAX_PARTICLES	4096
#define	MAX_LIGHTSTYLES	256

#define	API_VERSION		3		// refexport_t.api_version: ref_gl.dll 1.21 stores 3

#define POWERSUIT_SCALE		4.0F

#define SHELL_RED_COLOR		0xF2
#define SHELL_GREEN_COLOR	0xD0
#define SHELL_BLUE_COLOR	0xF3

#define SHELL_RG_COLOR		0xDC
//#define SHELL_RB_COLOR		0x86
#define SHELL_RB_COLOR		0x68
#define SHELL_BG_COLOR		0x78

//ROGUE
#define SHELL_DOUBLE_COLOR	0xDF // 223
#define	SHELL_HALF_DAM_COLOR	0x90
#define SHELL_CYAN_COLOR	0x72
//ROGUE

#define SHELL_WHITE_COLOR	0xD7

// Kingpin 1.21 entity_t is 0xEC (236) bytes; the renderer depends on it. Offsets 0x00..0x47 are Quake II's;
// the Kingpin extension 0x48..0xEB:
//   0x48 renderfx2          RF2_* flags (CL_AddPacketEntities, CL_AddViewWeapon ORs in RF2_DIR_LIGHTS); the renderer tests them
//   0x4C invisible_objects  model_part_t.invisible_objects: the MDX sub-object mask (a byte)
//   0x4D skinnum[8]         model_part_t.skinnum[0..7]
//   0x55 has_parts          1 when the entity is built from a model_part_t; the renderer tests it before the shadow test
//   0x58 model_lighting_t   entity_state_t.model_lighting (140 bytes, ends at 0xE4)
//   0xE4 scale              entity_state_t.scale (float, 0 = 1)
//   0xE8 drawn              renderer scratch: set when the entity was drawn in the first (opaque) pass; the second pass draws the rest
typedef struct entity_s
{
	struct model_s		*model;			// opaque type outside refresh
	float				angles[3];

	/*
	** most recent data
	*/
	float				origin[3];		// also used as RF_BEAM's "from"
	int					frame;			// also used as RF_BEAM's diameter

	/*
	** previous data for lerping
	*/
	float				oldorigin[3];	// also used as RF_BEAM's "to"
	int					oldframe;

	/*
	** misc
	*/
	float	backlerp;				// 0.0 = current, 1.0 = old
	int		skinnum;				// also used as RF_BEAM's palette index

	int		lightstyle;				// for flashing entities
	float	alpha;					// ignore if RF_TRANSLUCENT isn't set

	struct image_s	*skin;			// NULL for inline skin
	int		flags;					// 0x44

	int				renderfx2;				// 0x48 RF2_* (game/q_shared.h)
	byte			invisible_objects;		// 0x4C bit flags of MDX sub-objects NOT to draw
	byte			skinnum_parts[8];		// 0x4D per-object skins of the model part
	byte			has_parts;				// 0x55 1 when built from a model_part_t
	byte			kp_pad56[2];			// 0x56 padding (alignment of model_lighting_t)
	model_lighting_t	model_lighting;		// 0x58 directional model lights (140 bytes)
	float			scale;					// 0xE4 0.0 .. 2.0 (entity_state_t.scale)
	int				drawn;					// 0xE8 renderer scratch: already drawn in the opaque pass
} entity_t;

#define ENTITY_FLAGS  68
// Kingpin 1.21 dlight_t is 0x2C (44) bytes: origin, color and intensity are Quake II's; the renderer reads only those.
// The trailing 16 bytes are Kingpin additions that nothing reads (V_AddLight stores 0 at +0x1C).
typedef struct
{
	vec3_t	origin;
	vec3_t	color;
	float	intensity;
	float	kp_ext[4];				// 0x1C..0x2B, unknown
} dlight_t;

// Kingpin 1.21 particle_t is 0x1C (28) bytes, not Quake II's 0x14: origin, color, alpha as Quake II, then two Kingpin
// fields: kp_type is tested == 0 before a particle is drawn; kp_extra is written but not read by the renderer.
typedef struct
{
	vec3_t	origin;
	int		color;			// 0x0C
	float	alpha;			// 0x10
	int		kp_type;		// 0x14 0 = draw as a normal particle
	int		kp_extra;		// 0x18 written by the client, not read by the renderer
} particle_t;

// Element of refdef_t's third list (lightpaint sources, 0x24 bytes): V_AddLightPaint never writes dword 0; the renderer
// (R_MarkLightpaintSurfaces) reads the origin at +4 and the radius at +0x10.
typedef struct
{
	int		kp_unused0;		// 0x00 never written by V_AddLightPaint
	vec3_t	origin;			// 0x04
	float	radius;			// 0x10 compared with the plane distance in R_MarkLightpaintSurfaces
	float	kp_param[4];	// 0x14..0x23 V_AddLightPaint args 3..6 (meaning unknown)
} lightpaint_t;

typedef struct
{
	float		rgb[3];			// 0.0 - 2.0
	float		white;			// highest of rgb
} lightstyle_t;

// Kingpin 1.21 refdef_t is 0x80 (128) bytes (the renderer copies it whole). Offsets 0x00..0x67 are Quake II's. Three extra
// (count, pointer) pairs follow; V_RenderView fills them from its static arrays:
//   0x68/0x6C: particle_t entries, cap 6000 (V_AddParticle2; drawn by the renderer's weather pass)
//   0x70/0x74: dlight_t-shaped entries, cap 64: V_RenderView creates them for visible light flares
//              (origin = trace hit, colour (1,1,1), intensity 64.0f); used for specular lighting
//   0x78/0x7C: lightpaint_t entries, cap 32 (V_AddLightPaint); the renderer's R_MarkLightpaintSurfaces
// gun_fov_y follows at 0x80, past what the original renderer copies.
typedef struct
{
	int			x, y, width, height;// in virtual screen coordinates
	float		fov_x, fov_y;
	float		vieworg[3];
	float		viewangles[3];
	float		blend[4];			// rgba 0-1 full screen blend
	float		time;				// time is uesed to auto animate
	int			rdflags;			// RDF_UNDERWATER, etc

	byte		*areabits;			// if not NULL, only areas with set bits will be drawn

	lightstyle_t	*lightstyles;	// [MAX_LIGHTSTYLES]

	int			num_entities;
	entity_t	*entities;

	int			num_dlights;
	dlight_t	*dlights;

	int			num_particles;
	particle_t	*particles;

	int			num_weather_particles;	// 0x68
	particle_t	*weather_particles;		// 0x6C [6000]
	int			num_flare_dlights;		// 0x70
	dlight_t	*flare_dlights;			// 0x74 [64]
	int			num_lightpaints;		// 0x78
	lightpaint_t	*lightpaints;		// 0x7C [32]
} refdef_t;

//
// these are the functions exported by the refresh module
//
// Kingpin 1.21 refexport_t: 33 dwords. ref_gl.dll 1.21 fills slots 0..31 and never slot 32.
// Quake II 3.19 has 22 slots (api_version + 21 functions); the Kingpin additions are
// slots 8, 9, 12, 15, 17, 19, 20, 21, 24, 31 (plus the unset slot 32).
typedef struct
{
	// if api_version is different, the dll cannot be used
	int		api_version;											// slot 0

	// called when the library is loaded
	qboolean	(*Init) ( void *hinstance, void *wndproc );			// 1  R_Init

	// called before the library is unloaded
	void	(*Shutdown) (void);										// 2  R_Shutdown

	void	(*BeginRegistration) (char *map);						// 3
	struct model_s *(*RegisterModel) (char *name);					// 4
	struct image_s *(*RegisterSkin) (char *name);					// 5  (R_RegisterSkin)
	struct image_s *(*RegisterPic) (char *name);					// 6  (Draw_FindPic)
	void	(*SetSky) (char *name);									// 7  Q2 had (name, rotate, axis); Kingpin takes only the name
	// The renderer calls it R_SetEnvironmentMap, but it stores two fog colours and
	// densities: CL_PrepRefresh passes (CS_DENSITY, CS_FOGVAL, CS_DENSITY2, CS_FOGVAL2).
	void	(*SetEnvironmentMap) (float density, vec3_t fogval, float density2, vec3_t fogval2);	// 8
	void	(*RegisterModelSkin) (struct model_s *model, char *name);	// 9  (R_RegisterModelSkin)
	void	(*EndRegistration) (void);								// 10

	void	(*RenderFrame) (refdef_t *fd);							// 11

	void	(*ClearDepthBuffer) (void);								// 12 R_ClearDepthBuffer: glClear(GL_DEPTH_BUFFER_BIT)

	void	(*DrawGetPicSize) (int *w, int *h, char *name);			// 13 will return 0 0 if not found
	void	(*DrawPic) (int x, int y, char *name);					// 14
	void	(*DrawPicAlpha) (int x, int y, char *name, float alpha);	// 15 Draw_Pic_Alpha
	void	(*DrawStretchPic) (int x, int y, int w, int h, char *name);	// 16
	void	(*DrawStretchPicAlpha) (int x, int y, int w, int h, char *name, float alpha);	// 17
	void	(*DrawChar) (int x, int y, int c);						// 18
	void	(*DrawNewChar) (int x, int y, int c);					// 19 Draw_New_Char
	void	(*DrawCharNote) (int x, int y, int c);					// 20 Draw_Char_Note
	// Draw_Char_Scoreboard: 6 args (x, y, c, ?, 1.0f, 1.0f)
	void	(*DrawCharScoreboard) (int x, int y, int c, int arg4, float arg5, float arg6);	// 21
	void	(*DrawTileClear) (int x, int y, int w, int h, char *name);	// 22
	void	(*DrawFill) (int x, int y, int w, int h, int c);		// 23
	void	(*DrawFillRGBAlpha) (int x, int y, int w, int h, float r, float g, float b, float a);	// 24 Draw_Fill_RGB_Alpha
	void	(*DrawFadeScreen) (void);								// 25

	// Draw images for cinematic rendering (which can have a different palette). Note that calls
	void	(*DrawStretchRaw) (int x, int y, int w, int h, int cols, int rows, byte *data);	// 26

	/*
	** video mode and refresh state management entry points
	*/
	void	(*CinematicSetPalette)( const unsigned char *palette);	// 27 (R_SetPalette) NULL = game palette
	void	(*BeginFrame)( float camera_separation );				// 28
	void	(*EndFrame) (void);										// 29

	void	(*AppActivate)( qboolean activate );					// 30 (GLimp_AppActivate)

	// R_SFX_Sprites_New: 13 arguments (type id first, then two vec3_t pointers); the types of
	// the others are guesses.
	void	(*SFXSpritesNew) (int a1, int a2, vec3_t a3, vec3_t a4, int a5, float a6, float a7, float a8, float a9, float a10, float a11, float a12, float a13);	// 31

	// Slot 32: never filled in by ref_gl.dll 1.21 (an uninitialised value), but CL_ParseTEnt calls it for
	// TE_FOG_BRUSH (54): it reads two MSG_ReadPos vectors (the brush bounds) and calls it with (pos, float): a
	// fog-brush registration entry that the renderer never implemented. The name and prototype are guesses.
	void	(*AddFogBrush) (void *pos, float f);					// 32
} refexport_t;

//
// these are the functions imported by the refresh module
//
// Kingpin 1.21 refimport_t has 17 slots; Quake II 3.19 has 16. Slots 0..15 are Quake II's;
// slot 16 is Com_ServerState.
typedef struct
{
	void	(*Sys_Error) (int err_level, char *str, ...);

	void	(*Cmd_AddCommand) (char *name, void(*cmd)(void));
	void	(*Cmd_RemoveCommand) (char *name);
	int		(*Cmd_Argc) (void);
	char	*(*Cmd_Argv) (int i);
	void	(*Cmd_ExecuteText) (int exec_when, char *text);

	void	(*Con_Printf) (int print_level, char *str, ...);

	// files will be memory mapped read only
	// the returned buffer may be part of a larger pak file,
	// or a discrete file from anywhere in the quake search path
	// a -1 return means the file does not exist
	// NULL can be passed for buf to just determine existance
	int		(*FS_LoadFile) (char *name, void **buf);
	void	(*FS_FreeFile) (void *buf);

	// gamedir will be the current directory that generated
	// files should be stored to, ie: "f:\quake\id1"
	char	*(*FS_Gamedir) (void);

	cvar_t	*(*Cvar_Get) (char *name, char *value, int flags);
	cvar_t	*(*Cvar_Set)( char *name, char *value );
	void	 (*Cvar_SetValue)( char *name, float value );

	qboolean	(*Vid_GetModeInfo)( int *width, int *height, int mode );
	void		(*Vid_MenuInit)( void );
	void		(*Vid_NewWindow)( int width, int height );

	// Com_ServerState (the getter of Com_SetServerState; CL_ParseServerData calls it too). The renderer calls it
	// to suppress the MDX shadow while a server is running.
	int		(*Com_ServerState) (void);
} refimport_t;


// this is the only function actually exported at the linker level
typedef	refexport_t	(*GetRefAPI_t) (refimport_t);
