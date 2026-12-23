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
// server.h


//define	PARANOID			// speed sapping error checking

#include "../qcommon/qcommon.h"
#include "../game/game.h"

//=============================================================================

#define	MAX_MASTERS	8				// max recipients for heartbeat packets

typedef enum {
	ss_dead,			// no map loaded
	ss_loading,			// spawning level edicts
	ss_game,			// actively running
	ss_cinematic,
	ss_demo,
	ss_pic
} server_state_t;
// some qc commands are only valid before the server has finished
// initializing (precache commands, static sounds / objects, etc)

#define	SV_BASE_MSEC	100		// a frame of the original server, 10 a second: every client's interval until it asks for
								// more, and a demo's unless it says otherwise
#define	SV_FPS_MAX		100		// sv_fps runs at 10, 20, 40, 50 or 100 (a multiple of 10 that divides 1000)
#define	SV_FAST_RATE	15000	// a client whose rate is below this is sent 10 frames a second (kpded2)

/* Quake II 3.19's server_t, with Kingpin's object-bounds cache at the end */
typedef struct
{
	server_state_t	state;			// precache commands are only valid during load

	qboolean	attractloop;		// running cinematics and demos for the local system only
	qboolean	loadgame;			// client begins should reuse existing entity

	unsigned	time;				// always sv.framenum * svs.frame_msec in a game
	int			framenum;

	char		name[MAX_QPATH];			// map name, or cinematic name
	struct cmodel_s		*models[MAX_MODELS];

	char		configstrings[MAX_CONFIGSTRINGS][MAX_QPATH];
	entity_state_t	baselines[MAX_EDICTS];

	// the multicast buffer is used to send a message to a set of clients
	// it is only used to marshall data until SV_Multicast is called
	sizebuf_t	multicast;
	byte		multicast_buf[MAX_MSGLEN];

	// demo server information
	FILE		*demofile;
	qboolean	timedemo;		// don't time sync

	// Kingpin addition: PF_GetObjectBounds keeps its MDX object-bounds cache here (256 names, 256 x 8 indexes, a count);
	// SV_SpawnServer clears it with the rest of sv.
	char		objectbounds_names[256][MAX_QPATH];
	int			objectbounds_index[256][8];
	int			num_objectbounds_cached;			// PF_ClearObjectBoundsCached zeroes it
	qboolean	objectbounds_refused[256];			// the file is missing or damaged; the part is left as it is

	// kpded2's download list (SV_ImageIndex, only for a game that set g_features): files the game named with imageindex, sent to a
	// connecting client in place of the image names so that it downloads them; the image names follow at "begin" (SV_Begin_f)
	char		dlnames[MAX_IMAGES][MAX_QPATH];
	int			num_dlnames;

	qboolean	skins_full[MAX_MODELS];			// SV_SkinIndex refused a skin of this model
} server_t;

#define EDICT_NUM(n) ((edict_t *)((byte *)ge->edicts + ge->edict_size*(n)))
#define NUM_FOR_EDICT(e) ( ((byte *)(e)-(byte *)ge->edicts ) / ge->edict_size)


typedef enum
{
	cs_free,		// can be reused for a new connection
	cs_zombie,		// client has been disconnected, but don't reuse
					// connection for a couple seconds
	cs_connected,	// has been assigned to a client_t, but not in game yet
	cs_spawned		// client is fully in game
} sv_clientstate_t;

#define	RESEND_WAIT_MAX			1000	// ms of silence before an unacknowledged reliable datagram is sent again
#define	SPAWN_RESEND_MARGIN		100		// ms the client may take to answer after the round trip: a connecting client runs a frame every 100 ms

// the spawn data a client that sent new is sent (SV_PushSpawn)
typedef enum
{
	spawn_none,
	spawn_configstrings,
	spawn_baselines,
	spawn_images,		// the image names that follow kpded2's download list, sent to a client that sent begin
	spawn_begin			// the last datagram of them is written: it ends in cmd begin
} spawn_stage_t;

/* as Quake II 3.19, with entities_made */
typedef struct
{
	int					areabytes;
	byte				*areabits;		// portalarea visibility bits: this frame's slot in the block SV_SizeFrameBuffers makes, set when the frame is built (NULL until then)
	player_state_t		ps;
	int					num_entities;
	int					first_entity;		// into the circular sv_packet_entities[]
	unsigned			entities_made;		// svs.entities_made when this frame was built (SV_DeltaBaseHeld)
	int					senttime;			// for ping calculations
} client_frame_t;

#define	LATENCY_COUNTS	16
#define	RATE_MESSAGES	10

/* Quake II 3.19's client_t; Kingpin adds client_version before surpressCount and one int before lastmessage */
typedef struct client_s
{
	sv_clientstate_t	state;

	char			userinfo[MAX_INFO_STRING];		// name, etc

	int				lastframe;			// for delta compression
	usercmd_t		lastcmd;			// for filling in big drops

	int				commandMsec;		// every seconds this is reset, if user
										// commands exhaust it, assume time cheating

	int				frame_latency[LATENCY_COUNTS];
	int				ping;

	int				message_size[RATE_MESSAGES];	// used to rate drop packets
	int				rate;
	int				client_version;		// userinfo "ver" (Kingpin addition), at least 100; SV_UserinfoChanged

	int				surpressCount;		// number of messages rate suppressed (SV_RateDrop increments it when over rate;
										// SV_WriteFrameToClient writes it as a byte and clears it)
	edict_t			*edict;				// EDICT_NUM(clientnum+1)
	char			name[32];			// extracted from userinfo, high bits masked
	int				messagelevel;		// for filtering printed messages

	// The datagram is written to by sound calls, prints, temp ents, etc.
	// It can be harmlessly overflowed.
	sizebuf_t		datagram;
	byte			datagram_buf[MAX_MSGLEN];

	client_frame_t	frames[UPDATE_BACKUP];	// updates can be delta'd from here

	byte			*download;			// file being downloaded
	int				downloadsize;		// total bytes (can't use EOF because of paks)
	int				downloadcount;		// bytes sent

	int				downloadid;	// Kingpin: the id the client gave this download, sent back with every chunk
	int				lastmessage;		// sv.framenum when packet was last received
	int				lastconnect;

	int				challenge;			// challenge of this user, randomly generated

	netchan_t		netchan;

	qboolean		compress;			// connect word "cmp=1" (kpded2): the spawn data may go in an svc_cpacket
	qboolean		snapfix;			// connect word "snp" (kpded2): positions are rounded to the nearest eighth, as this client predicts

	spawn_stage_t	spawn_stage;		// what SV_PushSpawn sends next
	int				spawn_next;			// the next configstring or baseline it sends
	int				spawn_sent;			// curtime when the datagram of spawn data now unacknowledged went out; 0: not timed
	int				spawn_rtt;			// milliseconds from a datagram of spawn data to its acknowledgement, smoothed; 0: not known
	qboolean		varfps;				// connect word "fps", or userinfo ver 121p11 or later (kpded2): it follows "\x7Fp fps" / "upd"
	qboolean		rate_told;			// "\x7Fp fps" (or the note for a client without varfps) went out on this connection
	qboolean		base_lost_told;		// SV_DeltaBaseHeld's console line was printed for this connection
	int				framediv;			// server frames per frame it is sent: its rate is the server's / framediv (at least 1)
	int				oldacks;			// changes of its acknowledged frame in a row to one older than the window (SV_AckFrame)
	byte			events[MAX_EDICTS];	// the greatest event of each entity in the server frames since its last frame (SV_KeepEvents)
} client_t;

// a client can leave the server in one of four ways:
// dropping properly by quiting or disconnecting
// timing out if no valid messages are received for timeout.value seconds
// getting kicked off by the server operator
// a program error, like an overflowed reliable buffer

//=============================================================================

// MAX_CHALLENGES is made large to prevent a denial
// of service attack that could cycle all of them
// out before legitimate users connected
#define	MAX_CHALLENGES	1024

typedef struct
{
	netadr_t	adr;
	int			challenge;
	int			time;
} challenge_t;


/* as Quake II 3.19 */
typedef struct
{
	qboolean	initialized;				// sv_init has completed
	int			realtime;					// always increasing, no clamping, etc

	char		mapcmd[MAX_TOKEN_CHARS];	// ie: *intro.cin+base 

	int			spawncount;					// incremented each server start
											// used to check late spawns

	client_t	*clients;					// [maxclients->value];
	int			num_client_entities;		// maxclients->value*UPDATE_BACKUP*64, times the frame rate / 10
	int			next_client_entities;		// next client_entity to use, wrapped below num_client_entities
	entity_state_t	*client_entities;		// [num_client_entities]
	unsigned	entities_made;				// entity states put in client_entities since the server started (unsigned: differences survive a wrap)

	int			last_heartbeat;

	challenge_t	challenges[MAX_CHALLENGES];	// to prevent invalid IPs from connecting

	// serverrecord values
	FILE		*demofile;
	sizebuf_t	demo_multicast;
	byte		demo_multicast_buf[MAX_MSGLEN];

	int			game_features;			// kpded2's game-feature extensions the game DLL asked for (g_features AND SV_FEATURES)
	int			frame_msec;				// a game frame: 1000 / the rate SV_InitGame chose (SV_BASE_MSEC until it chooses, and without a game)
} server_static_t;

#define SV_CLIENT_FRAME(cl)	(sv.framenum / (cl)->framediv)		// the number of the frame a client is sent now: counted at its rate
#define SV_CLIENT_MSEC(cl)	((cl)->framediv * svs.frame_msec)	// ms between the frames it is sent
#define SV_CLIENT_DUE(cl)	(sv.framenum % (cl)->framediv == 0)	// it is sent a frame in this server frame

/*
kpded2's game-feature extensions: a game DLL reads sv_features (the bits a server has) and sets g_features (cvar_forceset, in its Init) to
the bits it uses. The numbers are kpded2's. A game that sets a bit keeps the fields of the bits it sets, at kpded2's offsets, in gclient_s
directly after ping; game/game.h is the interface of the original game DLL and does not list them, so the server reaches them through this
view, and only under the bit.
*/
#define GMF_CLIENTPOV				1		// gclient_s.pov: the client index whose eyes this client looks through; that player's model is hidden from it
#define GMF_WANT_ALL_DISCONNECTS	8		// ClientDisconnect also for clients that never entered the game (or were between levels)
#define GMF_CLIENTTEAM				0x100	// gclient_s.team: the player's team, in the server browser's player list
#define GMF_CLIENTNOENTS			0x200	// gclient_s.noents: send this client no entities (and no positioned sounds or effects)
#define GMF_VARIABLE_FPS			0x800	// the game follows sv_fps; gclient_s.framerate: the frames a second this client is sent (written by the server)
#define SV_FEATURES		(GMF_CLIENTPOV | GMF_WANT_ALL_DISCONNECTS | GMF_CLIENTTEAM | GMF_CLIENTNOENTS | GMF_VARIABLE_FPS)

typedef struct
{
	struct gclient_s	base;
	int				pov;				// GMF_CLIENTPOV: client index, -1 none
	int				team;				// GMF_CLIENTTEAM
	qboolean		noents;				// GMF_CLIENTNOENTS
	int				framerate;			// GMF_VARIABLE_FPS (written by the server)
} sv_gclient_ext_t;
#define SV_GCLIENT_EXT(ent)	((sv_gclient_ext_t *)(ent)->client)

//=============================================================================

extern	netadr_t	net_from;
extern	sizebuf_t	net_message;

extern	netadr_t	master_adr[MAX_MASTERS];	// address of the master server

extern	server_static_t	svs;				// persistant server info
extern	server_t		sv;					// local server

extern	cvar_t		*sv_paused;
extern	cvar_t		*sv_timedemo;
extern	cvar_t		*maxclients;
extern	cvar_t		*sv_noreload;			// don't reload level state when reentering
extern	cvar_t		*sv_airaccelerate;		// don't reload level state when reentering
											// development tool
extern	cvar_t		*sv_enforcetime;

// Kingpin additions (created in SV_Init)
extern	cvar_t		*g_vehicle_test;
extern	cvar_t		*net_origin_offset;
extern	cvar_t		*voice_test;
extern	cvar_t		*sv_features;			// kpded2's game-feature extensions: what this server has (read only)
extern	cvar_t		*g_features;			// set by the game DLL: what it uses
extern	cvar_t		*g_idle;				// set to 1 by the game DLL: suspend the game while the server is empty
extern	cvar_t		*sv_compress;			// 1: the spawn data of a client that sent "cmp=1" is compressed
extern	cvar_t		*sv_snap_nearest;		// 1: positions of clients that sent "snp" are rounded to the nearest eighth
extern	cvar_t		*sv_uptime;				// 1: the server's uptime in the server browser replies
extern	cvar_t		*sv_fps;				// the game's frame rate (SV_InitGame)

extern	client_t	*sv_client;
extern	edict_t		*sv_player;
extern	char		sv_demopath[MAX_OSPATH];

//===========================================================

//
// sv_main.c
//
void SV_FinalMessage (char *message, qboolean reconnect);
void SV_DropClient (client_t *drop);
void SV_FreeDownload (client_t *cl);
int SV_Rand (void);
void SV_StepClientRand (void);
void SV_ClosedLevelText (char *text, int size);	// why a level that is not open refuses protocol 32 clients, no line feed
void SV_SetLevelOpen (qboolean open);	// whether the level that starts is open to protocol 32 clients (SV_SpawnServer)

// sv_gamespy.c: GameSpy reporting (public dedicated servers)
qboolean SV_GameSpyInit (int queryport, char *ip);
void SV_GameSpyFrame (void);
void SV_GameSpyShutdown (void);
void SV_GameSpyBasic (char *out);		// sv_main.c: the key/value text of the GameSpy query sections
void SV_GameSpyInfo (char *out);
void SV_GameSpyRules (char *out);
void SV_GameSpyPlayers (char *out);
extern	cvar_t	*public_server;			// sv_main.c

extern char	index_name[MAX_QPATH];	// scratch copy of the name SV_ModelIndex/SoundIndex/ImageIndex lower-case
int SV_FindIndex (char *name, int start, int max, qboolean create);
int SV_ModelIndex (char *name);
int SV_SkinIndex (int modelindex, char *name);	// Kingpin addition: sv.configstrings[CS_MODELSKINS+modelindex] holds the model's skin names
void SV_CreateBaseline (void);
int SV_SoundIndex (char *name);
int SV_ImageIndex (char *name);

void SV_WriteClientdataToMessage (client_t *client, sizebuf_t *msg);

void SV_ExecuteUserCommand (char *s);
void SV_InitOperatorCommands (void);

void SV_SendServerinfo (client_t *client);
void SV_UserinfoChanged (client_t *cl);


void Master_Heartbeat (void);
void Master_Packet (void);

//
// sv_init.c
//
void SV_InitGame (qboolean nogame);
void SV_Map (qboolean attractloop, char *levelstring, qboolean loadgame);


//
// sv_phys.c
//
void SV_PrepWorldFrame (void);

//
// sv_send.c
//
typedef enum {RD_NONE, RD_CLIENT, RD_PACKET} redirect_t;
#define	SV_OUTPUTBUF_LENGTH	(MAX_MSGLEN - 16)

// the room the command that ends a datagram of spawn data takes: its svc_stufftext and its longest text
#define	SPAWN_CLOSE			(1 + (int)sizeof("precache -2147483648\n"))
// the longest configstring that fits an empty reliable message beside that command, with svc_configstring, a 2-byte
// index and the NUL
#define	SV_MAX_CONFIGSTRING	(MAX_MSGLEN - 16 - SPAWN_CLOSE - 4)

extern	char	sv_outputbuf[SV_OUTPUTBUF_LENGTH];

void SV_FlushRedirect (int sv_redirected, char *outputbuf);

void SV_DemoCompleted (void);

// sv_demo.c
void SV_DemoInit (void);
void SV_DemoBegin (int length);
void SV_DemoEnd (void);
qboolean SV_DemoHold (void);
void SV_DemoCount (void);
int SV_DemoFramesDue (void);
qboolean SV_DemoWait (void);

// sv_antilag.c: lag compensation for instant-hit shots (sv_antilag)
void SV_AntilagInit (void);				// SV_Init
void SV_AntilagClear (void);			// SV_ClearWorld: a new level or a loadgame
void SV_AntilagRecord (void);			// after each game frame
void SV_AntilagAck (edict_t *player, int acked, int interval);	// a move: its acknowledged frame's time (-1 none) and the ms between that client's frames
void SV_AntilagThink (edict_t *player, int msec);	// before each command runs
qboolean SV_AntilagBegin (edict_t *shooter, const vec3_t start, const vec3_t mins, const vec3_t maxs, int contentmask);	// true: players moved
void SV_AntilagEnd (trace_t *trace);	// after a trace Begin returned true for

void SV_Multicast (vec3_t origin, multicast_t to);
void SV_StartSound (vec3_t origin, edict_t *entity, int channel,
					int soundindex, float volume,
					float attenuation, float timeofs);
void SV_ClientPrintf (client_t *cl, int level, char *fmt, ...) KP_PRINTF (3, 4);
void SV_BroadcastPrintf (int level, char *fmt, ...) KP_PRINTF (2, 3);
void SV_BroadcastCommand (char *fmt, ...) KP_PRINTF (1, 2);

//
// sv_user.c
//
void SV_Nextserver (void);
void SV_ExecuteClientMessage (client_t *cl);
void SV_PushSpawn (client_t *cl);
int  SV_ResendWait (const client_t *cl);		// milliseconds without a datagram after which an unacknowledged reliable datagram is sent again
void SV_SetUpdateRate (client_t *cl, int want);	// the highest rate the server offers up to want (10 below SV_FAST_RATE)

// sv_deflate.c
int SV_Deflate (const byte *in, int inlen, byte *out, int outmax);

//
// sv_ccmds.c
//
void SV_ReadLevelFile (void);
void SV_Status_f (void);
void SV_KickBan_f (void);	// "kickban"

//
// sv_ents.c
//
void SV_WriteFrameToClient (client_t *client, sizebuf_t *msg);
void SV_RecordDemoMessage (void);
void SV_BuildClientFrame (client_t *client);
void SV_SizeFrameBuffers (void);		// sizes the frames' area bits and the merged visibility row from the loaded map
void SV_FreeFrameBuffers (void);		// frees them (SV_Shutdown)
void SV_KeepEvents (void);		// each server frame, before the events are cleared: a client not due keeps them


void SV_Error (char *error, ...) KP_PRINTF (1, 2);

//
// sv_game.c
//
extern	game_export_t	*ge;

void SV_InitGameProgs (qboolean nogame);
qboolean SV_GameLoaded (void);
void SV_ShutdownGameProgs (void);
//
// sv_ext.c: the extension interface for game modules (KP-RFC 0002, game/kp_ext.h)
//
// offers an extension to the modules loaded after this; at start-up
void SV_RegisterExtension (const char *name, const void *table);
void SV_GameExtensionsInit (void);		// SetGameExtensions, after GetGameAPI and before Init
void SV_GameExtensionsShutdown (void);	// from here the module's lookups give NULL and extensions can register
// game_import_t slots Kingpin added (filled in SV_InitGameProgs)
void PF_GetObjectBounds (char *mdx_filename, model_part_t *model_part);
void PF_ClearObjectBoundsCached (void);
void PF_StopRender (void);
void PF_SaveCurrentGame (void);
void SV_InitEdict (edict_t *e);



//============================================================

//
// high level object sorting to reduce interaction tests
//

void SV_ClearWorld (void);
// called after the world model has been loaded, before linking any entities

void SV_UnlinkEdict (edict_t *ent);
// call before removing an entity, and before trying to move one,
// so it doesn't clip against itself

void SV_LinkEdict (edict_t *ent);
// Needs to be called any time an entity changes origin, mins, maxs,
// or solid.  Automatically unlinks if needed.
// sets ent->v.absmin and ent->v.absmax
// sets ent->leafnums[] for pvs determination even if the entity
// is not solid

int SV_AreaEdicts (vec3_t mins, vec3_t maxs, edict_t **list, int maxcount, int areatype);
// fills in a table of edict pointers with edicts that have bounding boxes
// that intersect the given area.  It is possible for a non-axial bmodel
// to be returned that doesn't actually intersect the area on an exact
// test.
// returns the number of pointers filled in
// ??? does this always return the world?

//===================================================================

//
// functions that interact with everything apropriate
//
int SV_PointContents (vec3_t p);
// returns the CONTENTS_* value from the world at the given point.
// Quake 2 extends this to also check entities, to allow moving liquids


trace_t SV_Trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, edict_t *passedict, int contentmask);
// mins and maxs are relative

// if the entire move stays in a solid volume, trace.allsolid will be set,
// trace.startsolid will be set, and trace.fraction will be 0

// if the starting point is in a solid, it will be allowed to move out
// to an open area

// passedict is explicitly excluded from clipping checks (normally NULL)

