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
// client.h -- primary header for client

//define	PARANOID			// speed sapping error checking

#ifndef CLIENT_CLIENT_H
#define CLIENT_CLIENT_H

#include <math.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>

#include "../qcommon/qcommon.h"
#include "../ref_gl/ref.h"
#include "kpframe.h"
#include "kppose.h"
#include "kpscreen.h"
#include "../qcommon/kpassets.h"

#include "vid.h"
#include "screen.h"
#include "sound.h"
#include "input.h"
#include "keys.h"
#include "console.h"
#include "cdaudio.h"
#include "cl_world.h"

//=============================================================================

typedef struct
{
	qboolean		valid;			// cleared if delta parsing was invalid
	int				serverframe;
	int				servertime;		// server time the message is valid for (in msec)
	int				deltaframe;
	int				areabytes;
	byte			*areabits;		// areabytes bytes of the newest frame's area bits; NULL: none, every area visible. The
									// copies in cl.frames[] do not keep their own.
	player_state_t	playerstate;
	pmwide_t		pmw;			// the player's position and velocity in 32 bits: the one source of both (a protocol
									// 32 frame's widened from playerstate's)
	int				num_entities;
	int				parse_entities;	// non-masked index into cl_parse_entities array
	int				movevalues[PM_NUM_VALUES];	// the player's movement values: the KPNP row's, or a local protocol 32
												// frame's (movelevel)
	int				movestate[PM_STATE_WORDS];	// the player's movement state words: the KPNP row's, or a local protocol
												// 32 frame's (movelevel)
} frame_t;

// a change of a model's frame being blended (cl_ents.c, CL_FrameBlend)
typedef struct
{
	int			from;				// the frame before the change
	int			time;				// the server time of the change (of the last reset when msec is 0)
	int			msec;				// the time the change is blended over (CLA_StepMsec); 0: none
} frameblend_t;

typedef struct
{
	entity_state_t	baseline;		// delta from this if not from a previous frame
	entity_state_t	current;
	entity_state_t	prev;			// will always be valid, but might just be a copy of current

	int			serverframe;		// if not current, this ent isn't in the frame

	int			trailcount;			// for diminishing grenade trails
	vec3_t		lerp_origin;		// for trails (variable hz)

	int			fly_stoptime;

	// Kingpin additions, after Quake II's fields: a "last effect" record used by an entity effect function, and 12
	// bytes the original game left unused, which hold the frame blend.
	int			kp_last_effect_frame;	// compared with serverframe
	vec3_t		kp_last_effect_pos;		// distance-checked against 12.0 units
	frameblend_t	blend;
} centity_t;

#if KP_MSVC_X86
_Static_assert (offsetof (centity_t, trailcount) == 0x9F4, "centity_trailcount_offset");
_Static_assert (sizeof (centity_t) == 0xA24, "centity_size");
#endif

#define MAX_CLIENTWEAPONMODELS		16		// Kingpin 1.21: 16 (Quake II 3.19: 20)
#define DEFAULT_PLAYER_SKINS		"018 016 010"	// the head, body and legs skin numbers of the default player
/* Kingpin clientinfo_t: CL_LoadClientinfo fills name, icon / iconname, model[] / skin[] (CL_LoadClientModelParts /
   CL_LoadClientSkins) and clears weaponmodel[]. There is no 'cinfo' copy in Kingpin. */
typedef struct
{
	char	name[MAX_QPATH];
	struct image_s	*icon;				// re.RegisterPic(iconname)
	char	iconname[MAX_QPATH];
	struct model_s	*model[MAX_MODEL_PARTS];
	struct image_s	*skin[MAX_MODEL_PARTS];
	struct model_s	*weaponmodel[MAX_CLIENTWEAPONMODELS];
} clientinfo_t;
/* the Q2 weaponmodel[] list is gone: Kingpin weapons are MDX model parts (player_state_t.model_parts) */

extern char cl_weaponmodels[MAX_CLIENTWEAPONMODELS][MAX_QPATH];
extern int num_cl_weaponmodels;

#include "cl_predcore.h"
#include "cl_dircore.h"
#include "../qcommon/movecode.h"

// the movement a level names (KP-RFC 0003, Section 7.1): how wide the player's position is, and which move the client
// predicts it with (movelevel.h chooses the step): CL_MOVE_CLASSIC, kp.pmove with no identity, kp.movecode and every
// protocol 32 level (16 bits); CL_MOVE_WIDE, kp.pmove.wide with KP_DRAFT_MOVE_WIDE_1's identity, and kp.movecode.wide
// (the move on 32-bit positions); CL_MOVE_NONE, any other (the client does not predict)
typedef enum {CL_MOVE_CLASSIC, CL_MOVE_WIDE, CL_MOVE_NONE} cl_move_t;

// where the crosshair goes while a movement module's chase camera draws (cl_modview.c, CL_ModuleAimMark)
typedef struct
{
	qboolean	marked;		// the view is a module's chase camera, off the aim line: the crosshair is at mark, or nowhere
	qboolean	visible;	// with marked: the aim point is in front of the view and inside it
	float		mark[2];	// with visible: the aim point on the screen, pixels
	vec3_t		forward;	// with marked: the aim's direction
} claim_t;

// the client's own player's predicted status-bar stat this frame (kpmovecode.h's KPM_PRESENT_STAT; cl_present.c)
typedef struct
{
	qboolean	on;							// the layout reads image + level for the stat this frame
	int			level;
	int			rule[KPM_STAT_VALUES];		// the raw movement values it was made from (a change drops the hold)
} clpredstat_t;

//
// the client_state_t structure is wiped completely at every
// server map change
//
// Kingpin: as Quake II's, but for clientinfo_t and the vec3 at the end.
typedef struct
{
	int			timeoutcount;

	int			timedemo_frames;
	int			timedemo_start;

	qboolean	refresh_prepped;	// false if on new level or new ref dll
	qboolean	sound_prepped;		// ambient sounds can start
	qboolean	map_registering;	// CL_PrepRefresh is between re.BeginRegistration and re.EndRegistration
	qboolean	map_check;			// the asset sources changed: the map's file is to be checked against the server's checksum before it is registered again
	qboolean	force_refdef;		// vid has changed, so we can't use a paused refdef

	int			parse_entities;		// index (not anded off) into cl_parse_entities[]

	usercmd_t	cmd;
	usercmd_t	cmds[CMD_BACKUP];	// each mesage will send several old cmds
	int			cmd_time[CMD_BACKUP];	// time sent, for calculating pings

	prediction_t	pred;				// written by CL_PredictMovement; CL_CheckPredictionError sets the error and corrects the ring
	struct
	{
		int					mode;		// the movement type the run's last step left (cl.pred.state.mode)
		movecode_local_t	local;		// that step's local words (Movelevel_ClientLocalWords); counts 0: none
	} predlocal;						// the last prediction run's, written by CL_PredictMovement
	clpredstat_t	predstat;			// the frame's predicted stat, written by CL_PredictMovement

	frame_t		frame;				// received from server
	cl_move_t	movement;			// the movement the level names (CL_MOVE_CLASSIC, 0, as the state is wiped)
	int			surpressCount;		// number of messages rate supressed
	frame_t		frames[UPDATE_BACKUP];

	// the client maintains its own idea of view angles, which are
	// sent to the server each frame.  It is cleared to 0 upon entering each level.
	// the server sends a delta each frame which is added to the locally
	// tracked view angles to account for standing on rotating objects,
	// and teleport direction changes
	vec3_t		viewangles;

	int			time;			// this is the time value that the client
								// is rendering at.  always <= cls.realtime
	float		lerpfrac;		// between oldframe and frame
	frameblend_t	gunblend;	// the view weapon's change of frame being blended (CL_AddViewWeapon)

	refdef_t	refdef;

	vec3_t		v_forward, v_right, v_up;	// set when refdef.angles is set
	claim_t		aim;		// the frame's aim, set by the scene when it rebuilds the view (cl_modview.c); read by
							// the crosshair

	//
	// transient data from server
	//
	char		layout[1024];		// general 2D overlay
	int			inventory[MAX_ITEMS];

	//
	// non-gameserver infornamtion
	// FIXME: move this cinematic stuff into the cin_t structure
	FILE		*cinematic_file;
	int			cinematictime;		// cls.realtime for first cinematic frame
	int			cinematicframe;
	char		cinematicpalette[768];
	qboolean	cinematicpalette_active;

	//
	// server state information
	//
	qboolean	attractloop;		// running the attract loop, any key will menu
	int			servercount;	// server identification for prespawns
	char		gamedir[MAX_QPATH];
	int			playernum;

	char		configstrings[MAX_CONFIGSTRINGS][MAX_QPATH];

	//
	// locally derived information from server state
	//
	// the tables' entries: blocks made once at client start (cl_tables.c), never NULL and never below protocol 32's sizes;
	// CL_ClearState sets them back to those sizes and zeroes them, a KPNP level's declaration may grow them before the
	// level loads. num_* are the entries of each: the classic ones (MAX_MODELS, MAX_SOUNDS, MAX_IMAGES) until then
	struct model_s	**model_draw;			// num_models of each
	qboolean		*model_missing;			// the renderer could not load model_draw[i]: not asked again until it is refilled
	struct cmodel_s	**model_clip;

	struct sfx_s	**sound_precache;		// num_sounds
	struct image_s	**image_precache;		// num_images
	int				num_models, num_sounds, num_images, num_modelskins;

	clientinfo_t	clientinfo[MAX_CLIENTS];
	clientinfo_t	baseclientinfo;
} client_state_t;

extern	client_state_t	cl;

/*
==================================================================

the client_static_t structure is persistant through an arbitrary number
of server connections

==================================================================
*/

typedef enum {
	ca_uninitialized,
	ca_disconnected, 	// not talking to a server
	ca_connecting,		// sending request packets to the server
	ca_connected,		// netchan_t established, waiting for svc_serverdata
	ca_active			// game views should be displayed
} connstate_t;

typedef enum {
	dl_none,
	dl_model,
	dl_sound,
	dl_skin,
	dl_single
} dltype_t;		// download type

typedef enum {key_game, key_console, key_message, key_menu} keydest_t;

/* Kingpin: Quake II's client_static_t with 7 download fields after downloadpercent */
typedef struct
{
	connstate_t	state;
	keydest_t	key_dest;

	int			framecount;
	int			realtime;			// always increasing, no clamping, etc
	float		frametime;			// seconds since last frame

// screen rendering information
	float		disable_screen;		// showing loading plaque between levels
									// or changing rendering dlls
									// if time gets > 30 seconds ahead, break it
	int			disable_servercount;	// when we receive a frame and cl.servercount
									// > cls.disable_servercount, clear disable_screen

// connection information
	char		servername[MAX_OSPATH];	// name of server from original connect
	float		connect_time;		// for connection retransmits

	int			quakePort;			// a 16 bit value that allows quake servers
									// to work around address translating routers
	netchan_t	netchan;
	int			frames_received;	// valid frames taken in on this connection (CL_FrameArrived; either protocol), for
									// the client.disconnect event
	int			serverProtocol;		// in case we are doing some kind of version hack

	int			challenge;			// from the server to use for connecting

	FILE		*download;			// file transfer from server
	char		downloadtempname[MAX_OSPATH];
	char		downloadname[MAX_OSPATH];
	int			downloadnumber;
	dltype_t	downloadtype;
	int			downloadpercent;

	// Kingpin addition: 7 fields between downloadpercent and demorecording, used by CL_CheckOrDownloadFile,
	// CL_Download_f, the download progress code and Con_DrawConsole -- extra download state (progress/size/timing).  Fields: dl_nblocks = number of 1 KB blocks (negative while resuming: minus the blocks already on disk), dl_got = malloc'd byte per block (non-zero once received), dl_reqtime = malloc'd int per block (realtime of the last nextdl2 request), dl_data = malloc'd whole-file buffer, dl_written = last block flushed to disk (-1 none), dl_recvd = blocks received, dl_start = realtime at the request (download5 id).
	int			dl_nblocks;
	char		*dl_got;
	int			*dl_reqtime;
	char		*dl_data;
	int			dl_written;
	int			dl_recvd;
	int			dl_start;

// demo recording info must be here, so it isn't cleared on level change
	qboolean	demorecording;
	qboolean	demowaiting;	// don't record until a non-delta message is received
	FILE		*demofile;

	// kpded2's update rate and snap rounding ("\x7Fp fps / upd / snp", cl_xdl.h). Kept for the connection: the server's rate for this
	// client survives map changes, cl does not. CL_ResetServerRate sets the 10 Hz values at every new connection.
	int			sv_fps;				// the server's frames a second ("\x7Fp fps"); 0 = not announced (a 10 Hz server)
	int			update_fps;			// snapshots a second sent to this client ("\x7Fp upd"); 10 until told
	int			frame_msec;			// milliseconds between two snapshots (XDL_UpdateMsec); 100 until told
	qboolean	snapfix;			// "\x7Fp snp": prediction rounds the position to the nearest eighth, as the server does

	int			epoch;				// the frame events' epoch: CL_ClearState and a demo going back change it
} client_static_t;

extern client_static_t	cls;

#define CL_FRAME_SCALE	(1.0 / cls.frame_msec)

//=============================================================================

//
// cvars
//
extern	cvar_t	*cl_stereo_separation;
extern	cvar_t	*cl_stereo;

extern	cvar_t	*cl_gun;
extern	cvar_t	*cl_gunalpha;
extern	cvar_t	*cl_add_blend;
extern	cvar_t	*cl_add_lights;
extern	cvar_t	*cl_add_particles;
extern	cvar_t	*cl_add_entities;
extern	cvar_t	*cl_predict;
extern	cvar_t	*cl_movecode;
extern	cvar_t	*cl_footsteps;
extern	cvar_t	*cl_noskins;
extern	cvar_t	*cl_autoskins;

extern	cvar_t	*cl_upspeed;
extern	cvar_t	*cl_forwardspeed;
extern	cvar_t	*cl_sidespeed;

extern	cvar_t	*cl_yawspeed;
extern	cvar_t	*cl_pitchspeed;

extern	cvar_t	*cl_run;

extern	cvar_t	*cl_anglespeedkey;

extern	cvar_t	*cl_shownet;
extern	cvar_t	*cl_showmiss;
extern	cvar_t	*cl_showclamp;

extern	cvar_t	*lookspring;
extern	cvar_t	*lookstrafe;
extern	cvar_t	*sensitivity;

extern	cvar_t	*m_pitch;
extern	cvar_t	*m_yaw;
extern	cvar_t	*m_forward;
extern	cvar_t	*m_side;

extern	cvar_t	*in_script;

extern	cvar_t	*freelook;

extern	cvar_t	*cl_lightlevel;	// FIXME HACK

extern	cvar_t	*cl_paused;
extern	cvar_t	*cl_timedemo;

extern	cvar_t	*cl_vwep;

extern	cvar_t	*cl_rearviewmirror;	// Kingpin: V_Init, Cvar_Get("cl_rearviewmirror")

extern	cvar_t	*hand;
extern	cvar_t	*name, *skin, *extras;		// the player's userinfo
extern	cvar_t	*cam_zofs, *cam_speed, *cam_dist;	// the chase camera
#define CAM_DIST_DEFAULT	45		// cam_dist's default: a module's camera moves by the difference from it
#define CAM_ZOFS_DEFAULT	30		// cam_zofs's default: the same for its height
extern	cvar_t	*cam_motion;		// 0 to 1: a module camera's own roll, look, shake and field of view
// 0: a module camera keeps to its course; 1: it turns to the aim as its mode declares and returns to the course
// after aim_hold; 2 (the default): it stays on the aim
extern	cvar_t	*cam_aim;
extern	vec3_t	cam_hull_mins, cam_hull_maxs;	// the chase camera's box, traced from the eye
extern	cvar_t	*hudtalk, *hudguys;
extern	cvar_t	*r_sfx_pause, *r_lightflares;
extern	cvar_t	*cl_fireworks, *cl_bloodtime;
extern	cvar_t	*cl_captions, *cl_oldchat;
extern	cvar_t	*cl_parental_lock, *cl_parental_override;
extern	cvar_t	*cl_gunanyfov;			// cl_view.c

typedef struct
{
	int		key;				// so entities can reuse same entry
	vec3_t	color;
	vec3_t	origin;
	float	radius;
	float	die;				// stop lighting after this time
	float	decay;				// drop this each second
	float	minlight;			// don't add when contributing less
} cdlight_t;

extern	centity_t	cl_entities[MAX_EDICTS];

typedef struct
{
	entdir_t	current, prev;	// the entity's direction in its last frame and the one before (prev: current again when
								// the entity was not lerped, as centity_t's prev)
} centdir_t;
extern	centdir_t	cl_entdirs[MAX_EDICTS];	// kept by CL_EntityLink; protocol 32 frames carry none
// each entity's part layout number (game/kp_part_layout.h) in its last frame, 0 none: kept by CL_EntityLink (a change
// takes effect at once); protocol 32 frames carry none
extern	byte		cl_entlayouts[MAX_EDICTS];

// what a KPNP row gives an entity beside its state
typedef struct
{
	entdir_t		dir;		// its direction (dir.set false: none)
	cmentshape_t	shape;		// the shape it collides as (kind CM_ENTSHAPE_NONE: none)
	int				layout;		// its part layout number, 0 none
} entsides_t;

// Kingpin client globals (CL_ClearState resets the first three)
extern	int			cl_num_lightflares;	// lightflares[] fill count, from CS_LIGHTFLARES strings ("%i %i %f %f %f %f", in cl_lightflare_pool)
extern	int			cl_num_juniors;		// entries parsed from CS_JUNIORS strings ("%f %f %f %f %f %f %i %i")

// a light flare (cl_lightflare_pool, from the CS_LIGHTFLARES strings; cl_cin.c defines the pool)
typedef struct
{
	byte	flags;		// the string's first number; then V_RenderView's state for it: bit 0 occluded last frame, bit 1 fixed size
	char	type;		// FLARE_* (cl_view.c), signed
	vec3_t	pos;
	float	size;
} kp_lightflare_t;
extern	kp_lightflare_t	cl_lightflare_pool[MAX_LIGHTFLARES];

// a light the server gives the models (cl_junior_pool, from the CS_JUNIORS strings; cl_cin.c defines the pool)
typedef struct
{
	vec3_t	org;
	vec3_t	color;
	float	intensity;
	byte	style;
} kp_junior_t;
extern	kp_junior_t	cl_junior_pool[MAX_JUNIOR_STRINGS];

// the clock (cl_main.c: CL_Frame sets these; cl_ents.c, cl_pred.c and cl_view.c read them)
extern	float		cl_time_frac;		// milliseconds to add to cl.time for the exact time of this frame (see CL_Frame); 0 = cl.time is all there is
extern	float		cl_move_frac;		// the same for the predicted movement: not reset when cl.time is clamped to a snapshot (the commands' time runs on)
extern	int			cl_clock_smooth;	// this frame the clock is run this way (no clamps to the snapshot)
extern	int			cl_clock_new;		// a snapshot came in this frame
extern	float		cl_clock_err;		// ms the clock is ahead of the newest snapshot's interval start, less what has been taken out since
extern	int			cl_lag_clamp;		// cl.time was clamped to the snapshot this frame (-1 low, 1 high)
extern	int			cl_async_on;		// this frame took the cl_async path
extern	int			cl_pending_msec;	// the time the pending command covers; 0 = none
extern	float		cl_pred_ms;			// ms the prediction newly covers in this frame; 0: it did not run
extern	entity_t	*cl_player_entity_ptr;	// entity_t built for the local player in CL_AddPacketEntities (view code reads it)

extern	int			precache_check;		// download/precache state machine (CL_RequestNextDownload, CL_Precache_f)
extern	int			precache_spawncount;	// spawncount sent with "precache <n>"
extern	cdlight_t	cl_dlights[MAX_DLIGHTS];

// the cl_parse_entities must be large enough to hold UPDATE_BACKUP frames of
// entities, so that when a delta compressed message arives from the server
// it can be un-deltad from the original 
#define	MAX_PARSE_ENTITIES	2048		// 1024 in the original game; 2048 as the community patch (v11): busy servers overran 1024 ("Delta parse_entities too old")
extern	entity_state_t	cl_parse_entities[MAX_PARSE_ENTITIES];
extern	cmentshape_t	cl_parse_shapes[MAX_PARSE_ENTITIES];	// each parse entity's shape (kind NONE: its packed box)

//=============================================================================

extern	netadr_t	net_from;
extern	sizebuf_t	net_message;

void DrawString (int x, int y, char *s);
void DrawAltString (int x, int y, char *s);	// toggle high bit
qboolean	CL_CheckOrDownloadFile (char *filename);

void CL_AddNetgraph (void);

//ROGUE
typedef struct cl_sustain
{
	int			id;
	int			type;
	int			endtime;
	int			nextthink;
	int			thinkinterval;
	vec3_t		org;
	vec3_t		dir;
	int			color;
	int			count;
	int			magnitude;
	void		(*think)(struct cl_sustain *self);
} cl_sustain_t;

#define MAX_SUSTAINS		32
void CL_ParticleSteamEffect2(cl_sustain_t *self);

void CL_TeleporterParticles (entity_state_t *ent);
void CL_ParticleEffect (vec3_t org, vec3_t dir, int color, int count);
void CL_ParticleEffect2 (vec3_t org, vec3_t dir, int color, int count);

// RAFAEL
void CL_ParticleEffect3 (vec3_t org, vec3_t dir, int color, int count);
void CL_SmokePuff (vec3_t org, vec3_t vel);	// one particle of wheel smoke at org moving at vel; none when the pool is empty


//=================================================

// ========
// PGM
typedef struct particle_s
{
	struct particle_s	*next;

	float		time;

	vec3_t		org;
	vec3_t		vel;
	vec3_t		accel;
	float		color;
	float		colorvel;
	float		alpha;
	float		alphavel;
	int			type;		// Kingpin (CL_AddParticles tests it >= 50 and passes it to V_AddParticle)
	float		life;		// Kingpin (counted down in seconds when type >= 50)
} cparticle_t;

// Second Kingpin particle list (head active_weather_particles, walked by CL_AddParticles2): the same prefix up to
// type, then top z and floor z: drops that fall from top to floorz and respawn.
typedef struct particle2_s
{
	struct particle2_s	*next;
	float		time;
	vec3_t		org;
	vec3_t		vel;
	vec3_t		accel;
	float		color;
	float		colorvel;
	float		alpha;
	float		alphavel;
	int			type;
	float		top;
	float		floorz;
} cparticle2_t;


#define	PARTICLE_GRAVITY	40
#define BLASTER_PARTICLE_COLOR		0xe0
// PMM
#define INSTANT_PARTICLE	-10000.0
// PGM
// ========

void CL_ClearEffects (void);
void CL_ClearParticles (void);
void CL_ClearDlights (void);
void CL_ClearTEnts (void);
void CL_CasingsClear (void);	// cl_casings.c
void CL_CasingsRemove (void);	// cl_casings.c
void CL_FlamesClear (void);		// cl_ents.c
void CL_ViewEaseClear (void);	// cl_ents.c
void CL_BlasterTrail (vec3_t start, vec3_t end);
void CL_QuadTrail (vec3_t start, vec3_t end);
void CL_RailTrail (vec3_t start, vec3_t end);
void CL_BubbleTrail (vec3_t start, vec3_t end);
void CL_FlagTrail (vec3_t start, vec3_t end, float color);

// RAFAEL
void CL_IonripperTrail (vec3_t start, vec3_t end);

// ========
// PGM
void CL_BlasterParticles2 (vec3_t org, vec3_t dir, unsigned int color);
void CL_BlasterTrail2 (vec3_t start, vec3_t end);
void CL_DebugTrail (vec3_t start, vec3_t end);
void CL_SmokeTrail (vec3_t start, vec3_t end, int colorStart, int colorRun, int spacing);
void CL_Flashlight (int ent, vec3_t pos);
void CL_ForceWall (vec3_t start, vec3_t end, int color);
void CL_FlameEffects (centity_t *ent, vec3_t origin);
void CL_GenericParticleEffect (vec3_t org, vec3_t dir, int color, int count, int numcolors, int dirspread, float alphavel);
void CL_BubbleTrail2 (vec3_t start, vec3_t end, int dist);
void CL_FlameThrowerTrail (centity_t *cent, vec3_t org);
void CL_GrenadeTrailSprite (vec3_t org);
void CL_Heatbeam (vec3_t start, vec3_t end);
void CL_ParticleSteamEffect (vec3_t org, vec3_t dir, int color, int count, int magnitude);
void CL_TrackerTrail (vec3_t start, vec3_t end, int particleColor);
void CL_Tracker_Explode(vec3_t origin);
void CL_TagTrail (vec3_t start, vec3_t end, float color);
void CL_ColorFlash (vec3_t pos, int ent, int intensity, float r, float g, float b);
void CL_Tracker_Shell(vec3_t origin);
void CL_MonsterPlasma_Shell(vec3_t origin);
void CL_ColorExplosionParticles (vec3_t org, int color, int run);
void CL_ParticleSmokeEffect (vec3_t org, vec3_t dir, int color, int count, int magnitude);
void CL_Widowbeamout (cl_sustain_t *self);
void CL_Nukeblast (cl_sustain_t *self);
void CL_WidowSplash (vec3_t org);
// PGM
// ========

int CL_ParseEntityBits (unsigned *bits);
void CL_ParseDelta (entity_state_t *from, entity_state_t *to, int number, int bits);
void CL_LiftGrenadeFromSolid (entity_state_t *from, entity_state_t *to);
void CL_ParseFrame (void);

void CL_ParseTEnt (void);
void CL_ParseConfigString (void);
struct image_s *CL_RegisterConfigImage (char *name);	// registers an image configstring if it starts with '/'
void CL_ParseConfigStringPointer (void);	// Kingpin: svc_configstring_pointer
void CL_ParsePushDownload (void);		// Kingpin: svc_pushdownload: chunked download
void CL_ParseMuzzleFlash (void);
void CL_ParseMuzzleFlash2 (void);
void CL_ParseMuzzleFlash3 (void);		// Kingpin: svc_muzzleflash3
void SmokeAndFlash(vec3_t origin);

void CL_SetLightstyle (int i);

void CL_RunParticles (void);
void CL_RunDLights (void);
void CL_RunLightStyles (void);

void CL_AddEntities (void);
// where the scene draws the entity this frame, as CL_AddPacketEntities places it: the current origin with
// RF_FRAMELERP or RF_BEAM in renderfx, else the previous and current origins blended by cl_lerp_move
void	CL_EntityDrawnOrigin (const centity_t *cent, int renderfx, vec3_t origin);
void CL_AddDLights (void);
void CL_AddTEnts (void);
void CL_AddLightStyles (void);

//=================================================

void CL_PrepRefresh (void);
void CL_CheckMapFile (void);						// the map's file in the asset sources against the server's checksum
void CL_RegisterSounds (void);

// the client's steps of a map load before CL_PrepRefresh, for the map.load event (cl_parse.c fills, cl_view.c
// uses once): the handshake (server data, then the configstrings and baselines, one round trip per batch) and the sound
// registration
typedef struct
{
	double	t_serverdata;	// KPLog_Time when the server data arrived (the handshake's start)
	int		trips;			// configstring / baseline batches since then; -1 over KPNP, which has none
	double	t0;				// KPLog_Time at the sound registration's start
	int		count, ms;
	int		valid;
} cl_soundload_t;
extern cl_soundload_t	cl_soundload;
extern int				cl_log_reconnect;	// cl_main.c: a map change's reconnect is under way (its events are debug)

void CL_Quit_f (void);

void IN_Accumulate (void);

void CL_ParseLayout (void);


//
// cl_anim.c: the animation layer (see ranim.h)
//
void CL_AnimInit (void);
void CL_AnimClear (void);
void CL_AnimBeginScene (void);			// the animation requests of the last scene go with its entities
void CL_AnimSend (void);				// the animation requests that go with the entities (also when the last refdef is re-rendered)
void CL_AnimObserveFrame (void);		// the animation tracker watches the frame stream
void CL_AnimEventsFrame (void);			// the view weapon's predicted events
int CL_AnimEntityHandle (const entity_state_t *s1);
int CL_EntityIdentity (const entity_state_t *s1);	// what tells one figure from another: a change breaks its lerp and resets its trackers
int CL_AnimPartHandle (int handle, struct model_s *model);
int CL_AnimViewWeaponHandle (void);		// the animation layer's request of the view weapon
const ranim_req_t *CL_AnimReqOf (int handle);
const ranim_def_t *CL_AnimViewWeaponDef (void);

//
// cl_casings.c
//
void CL_CasingsInit (void);
void CL_CasingsLoad (void);				// the X.eject files of the map's weapons, with the map
void CL_CasingEvent (const char *eject_name, int t_ms);
void CL_CasingsGun (const float *origin, const float *angles, int anim_handle, const pmwide_t *w, const pmwide_t *oldw);
extern	int		ej_hide_active;			// a model index to skip (0: none)
int CL_CasingHidden (int modelindex);

//
// cl_main
//
// Source-stable (DOWNSTREAM.md): a module reads re and calls a slot only within re.size and when not NULL (every
// slot is NULL with no renderer loaded); it never writes to it or keeps a slot across a renderer load.
extern	refexport_t	re;		// interface to refresh .dll

void CL_Init (void);

void CL_FixUpGender(void);
void CL_Disconnect (void);
void CL_Disconnect_f (void);
void CL_GetChallengePacket (void);
void CL_PingServers_f (void);
void CL_RefreshServerPings (void);

#define CL_SEARCH_INTERVAL	60000		// ms: the master server is asked, and the Join Server list cleared, at most this often
void CL_Snd_Restart_f (void);
void CL_RequestNextDownload (void);
void CL_DownloadClearNewModels (void);	// CL_Disconnect: the player models downloaded in this connection are forgotten
void CL_LagPresent (double t0);			// around the renderer's end of frame (the buffer swap) for the frame trace: t0 is the time before it

//
// cl_input
//
typedef struct kbutton_s
{
	int			down[2];		// key nums holding it down
	unsigned	downtime;		// msec timestamp
	unsigned	msec;			// msec down this frame
	int			state;
} kbutton_t;

extern	kbutton_t	in_mlook, in_klook;
extern 	kbutton_t 	in_strafe;
extern 	kbutton_t 	in_speed;

extern	cvar_t	*cl_physical_memory;	// defined in cl_main.c (CL_CheckSystem)

extern	cvar_t	*rate;	// cl_main.c
#define	CL_RATE_DEFAULT	"25000"	// rate's default: the original's was 4000; 25000 as the community patch (the menu's "T1/LAN")
void CL_CopyString (char *dst, const char *src, int size);	// cl_main.c: strncpy (dst, src, size - 1), terminated at size - 1
float CalcFov (float fov_x, float width, float height);	// cl_view.c
float V_DemoFov (float recorded);	// cl_view.c, cl_demofov
void DrawStringScoreboard (int x, int y, char *s, const float *color);	// console.c
void Con_DrawText (int x, int y, const char *s, int len, int advance, float scale, const float *color, qboolean capitals);
extern const float	con_colors[12][3];		// console.c: the community patch's text colours
#define CON_COLOR_TEXT		(con_colors[0])
#define CON_COLOR_ALT		(con_colors[1])
#define CON_COLOR_YELLOW	(con_colors[2])

void SCR_DrawLayoutModel (int x, int y, struct model_s *model, int width, int height);	// cl_scrn.c
int CL_FindFreeDownloadSlot (void);	// cl_parse.c
/* the download loop (cl_parse.c), see cl_dlsched.h */
qboolean CL_DownloadPump (void);
void CL_DownloadSetPending (qboolean on);
void CL_DownloadClearRefreshed (void);
/* fast-downloads (cl_parse.c, protocol in cl_xdl.h): a new connection; the download's progress in KB for the console bar */
void CL_DownloadNewConnection (void);
void CL_DownloadProgressKB (int *have, int *total);
extern	cvar_t	*max_download_rate;
extern	cvar_t	*download_pps;
extern	cvar_t	*net_compress;
/* kpded2's update rate (cl_parse.c, cl_xdl.h) */
extern	cvar_t	*cl_updaterate;
void CL_ResetServerRate (void);		// a new connection or a disconnect: 10 updates a second, no snap rounding
void CL_SetUpdateRate (int fps);	// "\x7Fp upd N"
void CL_RequestUpdateRate (void);	// asks the server for cl_updaterate (only a server that announced its rate)
void CL_CheckUpdateRate (void);		// once a frame: cl_updaterate changed
extern	int		cl_redownload;
extern	char	cl_redl_map[];
extern	float	con_mul;	// console scale factor, Con_CheckResize sets 1.0f, Con_DrawConsole divides by it

void CL_InitInput (void);
void CL_ScriptFrame (void);
void CL_SendCmd (void);
void CL_SendMove (usercmd_t *cmd);

void CL_ClearState (void);
void CL_FrameValues (kpframe_t *f);	// cl_main.c: the values every frame event has

int  CL_ReadFromServer (void);
void CL_WriteToServer (usercmd_t *cmd);
void CL_BaseMove (usercmd_t *cmd);

void IN_CenterView (void);

float CL_KeyState (kbutton_t *key);
void CL_PendingCmd (usercmd_t *cmd, int msec);	// the command as it would be built now, covering msec milliseconds (cl_async); consumes nothing
void CL_AsyncInput (void);				// cl_async: a render frame reads the mouse
qboolean CL_AsyncFirePressed (void);	// the fire button went down since the last command was built
qboolean CL_InputIdle (void);			// nothing to tell the server: no movement, turning, button or impulse
extern	int		in_moveleft_down, in_moveright_down;	// 0/1 copies of the move left / move right button state
void CL_ViewDrag (qboolean down);	// cl_ents.c, from Key_Event: the left mouse button went down / up (turns a demo's view by hand)
qboolean CL_ViewDragging (void);
char *Key_KeynumToString (int keynum);	// source-stable (DOWNSTREAM.md): a key's name; one character is in a static buffer
int Key_StringToKeynum (char *str);		// source-stable (DOWNSTREAM.md): a name's key number, -1 for none

//
// cl_demo.c
//
void CL_WriteDemoMessage (void);
void CL_Stop_f (void);
void CL_Record_f (void);

//
// cl_demoplay.c
//
void CL_DemoWheel (int dir, qboolean shift, qboolean ctrl);	// from Key_Event, while a demo plays
void CL_DemoFrame (void);

//
// cl_parse.c
//
extern	char *svc_strings[256];

void CL_ParseServerMessage (void);
void CL_LoadClientinfo (clientinfo_t *ci, char *s);
void SHOWNET(char *s);
void CL_ParseClientinfo (int player);
void CL_Download_f (void);
void CL_ParseRestore (void);	// net_message back to the received packet after an error left the parse inside an svc_cpacket

// KPNP, the Kingpin Network Protocol (KP-RFC 0003), and what it shares with protocol 32's parse (cl_parse.c, cl_ents.c,
// cl_main.c)
#include "../qcommon/msg_kpnp.h"

// a connect answer: protocol 32, KPNP, or CLK_ENDED: the attempt ended, or the line changes nothing
typedef enum {CLK_P32, CLK_KPNP, CLK_ENDED} clk_answer_t;
// a LEGACY or GAMEDATA unit read, refused (a protocol error: KPNP_CLOSE_PROTOCOL), or ending the connection
typedef enum {LEGACY_OK, LEGACY_BAD, LEGACY_DISCONNECT} legacy_t;

// the KPNP shell (cl_kpnp.c; cl_kpnp_null.c in a build without libkpnp)
void CL_KpnpInit (void);
// the connect word into word (" kpnp=1", its space included, or ""): request_len is the bytes of the request without it,
// its four bytes of all ones and its line feed included
void CL_KpnpWord (int request_len, char *word, int size);
clk_answer_t CL_KpnpAnswer (const char *line, qboolean print);	// a client_connect line, or a print's text, from the server
qboolean CL_KpnpDatagram (void);			// net_message: true when it was KPNP's
void CL_KpnpFrame (void);					// polls the connection and takes its events
qboolean CL_KpnpActive (void);				// a KPNP connection is open or a KPNP demo plays
qboolean CL_KpnpEntered (void);				// a live KPNP connection has sent ENTER for its current level
qboolean CL_KpnpWakeDue (void);				// and the time the library asked to be polled at has come (kpnp_client_wake)
uint32_t CL_KpnpConn (void);				// its identifier, the same on both sides (the log events' conn); 0: none
void CL_KpnpCommand (const usercmd_t *cmd);	// sends a command; outgoing_sequence becomes the next one's number
void CL_KpnpConsole (const char *text);		// a console command to the server
void CL_KpnpUserinfo (const char *info);
void CL_KpnpDisconnect (void);				// closes the connection and the attempt
// the level's part layout number layout (game/kp_part_layout.h) and its group count; NULL, with count 0, for 0, a
// number outside 0 to 255, or one whose entry is empty, refused or not yet arrived (cl_kpnpstate.c; none without
// libkpnp)
const partgroup_t *CL_PartLayout (int layout, int *count);

// a KPNP demo's play, for cl_demoplay.c's queries
typedef struct
{
	qboolean	playing;		// a KPNP demo plays
	qboolean	stopped;		// stopped, or about to step
	float		speed;			// 1 normal, 0 stopped
	float		time_scale;		// by what the main loop's time runs for it (as SV_DemoTimeScale)
	int			snapshots;		// snapshots played since the demo began
	int			msec;			// the demo's time played
	int			percent;		// how far into the file
} cl_kpnpplay_t;

qboolean	CL_KpnpRecord (const char *path);	// records the KPNP connection into path (a .kpnp file); false, with its line, when it cannot start
void		CL_KpnpStopRecord (void);			// ends the KPNP recording: the library's end record, the file closed, its demo.record event
qboolean	CL_KpnpRecording (void);			// a KPNP recording runs
void		CL_KpnpPlayState (cl_kpnpplay_t *out);	// the KPNP demo's play; playing false (and the rest 0, speed 1) when none plays
void		CL_KpnpPlaySetSpeed (float speed);	// 0 to DEMO_SPEED_MAX
void		CL_KpnpPlayStep (void);				// plays to the next snapshot, then stops
void		CL_KpnpPlayBack (void);				// going back or playing again from the start: not available, its line

// demo play, as the client asks about it: a protocol 32 demo on the local server, or a KPNP demo in the client (cl_demoplay.c)
qboolean	CL_DemoPlaying (void);
float		CL_DemoSpeed (void);			// 1 normal, 0 stopped (1 when no demo plays)
qboolean	CL_DemoStopped (void);			// stopped, or about to step
qboolean	CL_DemoGoingBack (void);		// being played again up to an earlier point: nothing runs twice, no sound
int			CL_DemoFrames (void);			// frames played since it began (protocol 32: messages; KPNP: snapshots)
int			CL_DemoSeconds (void);			// seconds of it played
int			CL_DemoPercent (void);			// how far into the file
void		CL_DemoSetFrameMsec (int msec);	// a protocol 32 demo's server plays a message at that interval
void		CL_DemoMark (int sequence);		// a protocol 32 demo's frames begin after that packet

// a unit of protocol 32 messages: a LEGACY unit's bytes (item NULL), or a GAMEDATA unit's body with item the reader of
// its items (MSG_KpnpGameDataItem), which every MSG_Read call then takes its value from; LEGACY_BAD also when the item
// reader or a MSG_Read call refused an item. words: the reader of KP-RFC 0003 9.4's registered words, for a source whose
// stuffed text is not console text (a KPNP demo; false ends the play); NULL: the text runs as protocol 32 runs it
legacy_t CL_ParseLegacy (const byte *data, int len, qboolean (*item) (sizebuf_t *msg, msgitem_t *out),
	qboolean (*words) (const char *text));
// the steps protocol 32's parse and KPNP's share, once the values are read
void CL_ServerData (int servercount, qboolean attractloop, const char *gamedir, int playernum, const char *levelname);
void CL_ServerSound (const msgk_sound_t *s);
// skinlen: for a model's skin list (CS_MODELSKINS) set once the refresh is prepped, the length of the skin added at its
// end; else unused
void CL_ConfigString (int index, const char *s, int skinlen);
// the level's tables (cl_tables.c): an entry's name is its configuration string in the classic range and the table's own
// past it; "" for an index outside the table
const char *CL_TableName (restable_t t, int index);
// the writable name of entry index of table t (its configuration string in the classic range, the table's own past it);
// NULL for an index outside the table
char *CL_TableSlot (restable_t t, int index);
// an entry of table t has been set: checks its name against the game folders (a name that leaves them is blanked) and
// registers it as its table does once the level is loaded (cl_parse.c)
void CL_TableUpdate (restable_t t, int index, int skinlen);
void CL_TablesInit (void);						// at client start (CL_Init): the classic sizes; fatal when it fails
void CL_TablesReset (void);						// in CL_ClearState, after the memset: the classic sizes, zeroed
// a KPNP TABLE of one of the four, before the level loads: false (the table as it was) when the memory cannot be had or the
// level is loaded already
qboolean CL_TablesGrow (restable_t t, int entries);
int CL_TableSize (restable_t t);					// the entries of one of the four now (cl.num_models, ...)
// the level's tables are in use (the refresh or the sounds are prepared): a growth would move blocks registrations
// point into, so none is made
qboolean CL_TablesLoaded (void);
// an entry of a table set (any index; the classic range is the configuration string): stored, checked and registered as
// CL_ConfigString does; skinlen as there
void CL_TableEntry (restable_t t, int index, const char *value, int skinlen);
// registers a skin of a model with the renderer, and its two picture variants ("p1", "p2")
void CL_RegisterModelSkin (struct model_s *model, const char *skin);
void CL_RegisterModelSkins (int index);		// every skin in model index's list (cl_view.c)
// registers model index's name with the renderer and, for an inline model, the collision model (cl_view.c)
void CL_RegisterModelEntry (int index, char *name);
void CL_SetModelLighting (entity_state_t *s, unsigned lightbits);	// from the light bits (MSG_ModelLightingBits)
void CL_FrameClock (void);					// cl.frame's server time, and the client's clock against it
// continued: in the last frame read; sides: the entity's direction, shape and part layout number in it, NULL for none
// of them. The caller checks s->number is below MAX_EDICTS, and sets frame->parse_entities to cl.parse_entities and
// frame->num_entities to 0 before the frame's first entity.
void CL_FrameEntity (frame_t *frame, const entity_state_t *s, const entsides_t *sides, qboolean continued);
void CL_FrameArrived (void);				// cl.frame is complete
void CL_ServerCommand (const char *text);	// a console command to the server
qboolean CL_LoadLevel (unsigned *checksum);	// loads the collision map: false when checksum is not the server's
void CL_DownloadClearMissing (void);	// the files the server said it does not have are forgotten (CL_Disconnect)
void CL_GetSkinFolders (char *dir, char **parts);	// reads <dir>skinfolder.txt; parts[0..2] = body / head / legs folder names
qboolean CL_ReadExtras (const char *dir, char names[512]);	// reads <dir>extras.txt
extern	int		cl_dlranges[16][2], cl_numdlranges;	// the parts of the current server packet that carried download data (a recorded demo leaves them out)

//
// cl_scrn.c (Kingpin additions)
//
void SCR_DrawFieldScaled (int x, int y, int color, int width, int value, float scale);	// SCR_DrawField with a float scale (DrawStretchPicAlpha)
void SCR_ExecuteLayoutString (char *s, int hud);	// second arg is (int)scr_hud->value
void SCR_DrawStats (void);		// layout = cl.configstrings[CS_STATUSBAR] when scr_hud is set
void SCR_DrawLayout (void);		// layout = cl.layout when STAT_LAYOUTS is set
int entitycmpfnc (const entity_t *a, const entity_t *b);	// the order the entities are drawn in (qsort)

//
// cl_view.c
//
extern	int			gun_frame;
extern	struct model_s	*gun_model;

void V_Init (void);
void cam_pos_f (void);			// command "cam_pos", prints view origin / angles
qboolean V_RenderView( float stereo_separation, int eye );	// eye: 0; 1 for the second of a stereo frame; false when no view was drawn
// kind KP_SCENE_*; number the server entity's (KP_SCENE_SERVER) else 0; part the model part 0 to 7 or KP_SCENE_PART_*
void V_AddEntity (entity_t *ent, int kind, int number, int part);
void V_SceneAssembling (void);	// fires the SceneAssembling frame event
void V_HudValues (kpframe_t *f);	// the view just drawn, for the HudDrawing frame events
void V_AddParticle (vec3_t org, int color, float alpha, int type, int param5);	// 5 args in Kingpin
void V_AddParticle2 (vec3_t org, int color, float alpha, int type, int param5);	// same args, second particle array (6000 entries, r_weather_particles)
void CL_UpdateSparks (void);			// Kingpin flame update, called first by CL_AddParticles
#define	MAX_SPARKS	256		// the size of the cl_sparks pool
/* Kingpin spark element (cl_sparks pool) */
typedef struct cspark_s
{
	int		active;
	int		time;
	int		age;			// seconds since the spark started, stored as a float
	float	life;
	float	alpha_start, alpha_end;	// trail particle alpha at the start and the end of the life
	vec3_t	vel;
	vec3_t	dir;
	vec3_t	org;
	float	fade;			// trail fade time
	vec3_t	spin;			// radius, radius change per second, angle
	float	spinspeed;
	vec3_t	right;
	vec3_t	up;
	float	gravity;
	int		ptype;			// trail particle type
	float	size, bounce;
	int		spinflags;
	float	light;			// dlight intensity
	float	spritegrow;
	vec3_t	oldorg;
} cspark_t;
extern cspark_t	cl_sparks[MAX_SPARKS];		// the spark pool (cl_cin.c defines it): filled by CL_SpawnSpark, walked by CL_UpdateSparks, cleared with the particle lists
cspark_t *CL_SpawnSpark (vec3_t pos, vec3_t vel, float a, float b);	// fills the first free element of cl_sparks, returns it or NULL
void CL_AddParticles2 (void);			// Kingpin second particle list pass
void CL_SetEntityModel (entity_t *ent, int modelindex);	// lazy model + skin registration for an entity_t
extern cparticle2_t	*active_weather_particles;	// head of the second particle list
extern model_lighting_t	view_lighting;	// copied into the view weapon by CL_AddViewWeapon
extern int		r_numlightpaints;		// count of that list, cleared by V_ClearScene
extern int		r_numweatherparticles;	// count of V_AddParticle2's array (refdef num_weather_particles), cleared by V_ClearScene
void V_AddLight (vec3_t org, float intensity, float r, float g, float b);
void V_AddLightPaint (vec3_t org, float radius, float p3, float p4, float p5, float p6);	// a lightpaint source for the renderer at org: the radius and four more values
void V_AddLightStyle (int style, float r, float g, float b);

//
// cl_tent.c
//
void CL_RegisterTEntSounds (void);
void CL_RegisterTEntModels (void);
void CL_SmokeAndFlash(vec3_t origin);
extern	struct model_s	*cl_mod_powerscreen, *cl_mod_smoke, *cl_mod_flash, *cl_mod_money;
extern	struct sfx_s	*cl_sfx_falls[9];
extern	struct sfx_s	*cl_sfx_footsteps[9][4];
extern int	cl_rail_color;		// the railgun's colour, three decimal digits (red, green, blue) of 0 to 9 each; svc_muzzleflash3 sets it for one frame
void CL_RailColor (vec3_t color);	// cl_rail_color as 0 to 1 components


//
// cl_pred.c
//
void CL_InitPrediction (void);
void CL_PredictMove (void);
void CL_CheckPredictionError (void);

//
// cl_netstats.c (net.window / net.shot)
//
extern int cl_netstats_early;
void CL_NetStats_Reset (void);
void CL_NetStats_Frame (void);
void CL_NetStats_Received (void);
void CL_NetStats_ServerFrame (int serverframe);
void CL_NetStats_Sent (int lastframe, int buttons);
void CL_NetStats_FirePressed (qboolean from_key);
void CL_NetStats_PredictionMiss (int len);
void CL_NetStats_Idle (int ms);

//
// cl_fx.c
//
cdlight_t *CL_AllocDlight (int key);
void CL_BigTeleportParticles (vec3_t org);
void CL_RocketTrail (vec3_t start, vec3_t end, centity_t *old);
void CL_DiminishingTrail (vec3_t start, vec3_t end, centity_t *old, int flags);
void CL_FlyEffect (centity_t *ent, vec3_t origin);
void CL_BfgParticles (entity_t *ent);
void CL_AddParticles (void);
void CL_BloodImpact (vec3_t org, vec3_t dir, int type, int count);
void CL_BlasterParticles (vec3_t org, vec3_t dir);
void CL_ExplosionParticles (vec3_t org);
void CL_BFGExplosionParticles (vec3_t org);
void CL_MetalSparks (vec3_t org, vec3_t dir, int count);
void CL_ExplosionSparks (vec3_t org, vec3_t dir, int count, float speed, float lifea, float lifeb, float gravity, float spritegrow);
void CL_AddSnowParticle (vec3_t org, float top, float floorz);
void CL_AddRainParticle (vec3_t org, float top, float floorz, int unused);
void MakeNormalVectors (vec3_t forward, vec3_t right, vec3_t up);
void CL_EntityEvent (entity_state_t *ent);
// RAFAEL
void CL_TrapParticles (entity_t *ent);

//
// menus
//
void M_Init (void);
void M_Draw (void);
qboolean M_MenuShown (void);	// one of upstream's menus is on top of the menu stack (not a module's layer)
int M_VW (void);	// menu screen size (virtual, see menusize)
int M_VH (void);
void M_Menu_Main_f (void);
void M_ForceMenuOff (void);
void M_PopMenu (void);
void M_Main_Draw (void);		// the animated menu backdrop, drawn under every menu
void M_Menu_Credits_f (void);
void CL_DrawInventoryPlayerModel (void);	// the player-model preview, drawn last by CL_DrawInventory
void PlayerConfig_ClearSkinSelection (void);	// clears the per-model skin selection (CL_InitLocal)
// non-zero while the Kingpin main menu is drawn (M_Main_Draw sets 1; M_ForceMenuOff / M_PopMenu clear it; V_RenderView
// skips the game view while it is set)
extern int m_mainmenu_active;
void M_AddToServerList (netadr_t adr, char *info, int ping, const char *gametype);	// ping in ms, -1 unknown

//
// cl_inv.c
//
void CL_ParseInventory (void);
void CL_KeyInventory (int key);
void CL_DrawInventory (void);

//
// cl_pred.c
//
qboolean CL_PredictMovement (void);
void CL_WorldView (cl_world_t *w);
trace_t CL_PMTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end);
trace_t CL_PMShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover);
trace_t CL_TraceThroughAlpha (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, int mask, int ignore);
int CL_PMpointcontents (vec3_t point);

#endif // CLIENT_CLIENT_H
