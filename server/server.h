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
#include "../qcommon/msg_kpnp.h"
#include "../qcommon/partlayout.h"
#include "../qcommon/hudset.h"
#include "../qcommon/kplight.h"
#include "../qcommon/movewatch.h"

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
#define	MAX_OBJECTBOUNDS	0x800	// the blocks PF_GetObjectBounds puts in the game's bounds array (Kingpin 1.21's limit)

// one model file of PF_GetObjectBounds' cache: its name, the indexes it gave the game, and whether it was refused
typedef struct
{
	char		name[MAX_QPATH];
	int			index[8];
	qboolean	refused;			// the file is missing or damaged; the part is left as it is
} sv_objectbounds_t;

/* Quake II 3.19's server_t, with Kingpin's object-bounds cache at the end */
typedef struct
{
	server_state_t	state;			// precache commands are only valid during load

	qboolean	attractloop;		// running cinematics and demos for the local system only
	qboolean	loadgame;			// client begins should reuse existing entity

	unsigned	time;				// always sv.framenum * svs.frame_msec in a game
	int			framenum;

	char		name[MAX_QPATH];			// map name, or cinematic name
	int			lev;						// counts the levels this process has spawned, from 1 (the sv_lev cvar); not
											// KPNP's LEVEL serial
	struct cmodel_s		**models;		// the collision model of each model index with one (the map's and the brush models'); num_models
											// entries, allocated by SV_SpawnServer and freed by SV_LevelFree
	int			num_models;

	char		configstrings[MAX_CONFIGSTRINGS][MAX_QPATH];
	entity_state_t	baselines[MAX_EDICTS];

	// the multicast buffer is used to send a message to a set of clients
	// it is only used to marshall data until SV_Multicast is called
	sizebuf_t	multicast;
	byte		multicast_buf[MAX_MSGLEN];
	// the game's write calls into multicast, for GAMEDATA (a call writes at least a byte, so the buffer's size bounds the
	// log)
	msglog_t	multicast_log;
	msgitem_t	multicast_items[MAX_MSGLEN];

	// demo server information
	FILE		*demofile;
	qboolean	timedemo;		// don't time sync

	// Kingpin addition: PF_GetObjectBounds keeps its MDX object-bounds cache here (max_objectbounds files, allocated at
	// its first use and freed by SV_LevelFree) and the frame count of each block it gave the game; SV_SpawnServer
	// clears them with the rest of sv.
	sv_objectbounds_t	*objectbounds;
	int			num_objectbounds;					// PF_ClearObjectBoundsCached zeroes it
	int			max_objectbounds;
	int			objectbounds_frames[MAX_OBJECTBOUNDS];	// the boxes in the block at each index of the game's array (FrameCount)

	// kpded2's download list (SV_ImageIndex, only for a game that set g_features): files the game named with imageindex, sent to a
	// connecting client in place of the image names so that it downloads them; the image names follow at "begin" (SV_Begin_f)
	char		dlnames[MAX_IMAGES][MAX_QPATH];
	int			num_dlnames;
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
	pmwide_t			pmw;				// the player's position and velocity in 32 bits (the PVS origin and the KPNP row's)
	int					num_entities;
	int					first_entity;		// into the circular sv_packet_entities[]
	unsigned			entities_made;		// svs.entities_made when this frame was built (SV_DeltaBaseHeld)
	int					senttime;			// for ping calculations
} client_frame_t;

#define	LATENCY_COUNTS	16
#define	RATE_MESSAGES	10

// a KPNP client's connection (sv_kpnp.c); all zero for a protocol 32 client
typedef struct
{
	uint32_t		id;				// the connection's identifier; 0: a protocol 32 client
	int				answered;		// curtime of the first accepting answer of the identifier: its HELLO is due within
									// a time, which an answer repeated for a lost one does not restart
	qboolean		hello;			// the client's HELLO has arrived (the library's CONNECTED)
	qboolean		wide;			// its HELLO offered NETKPNP_EXT_MOVE_WIDE: it can play a wide level
	hudroom_t		hudroom;		// the room its HELLO offered for KP_DRAFT_HUD_1 (game/kp_hud.h); zero: it draws no
									// elements
	qboolean		level_due;		// its level did not fit the connection yet: queued again after the next poll
	uint32_t		max_entities;	// entity numbers the client can hold: its view is cut below this
	uint64_t		input_applied;	// the number of the newest command taken from the client
	qboolean		entered;		// the client has entered the current level (the library's ENTER)
	qboolean		overflowed;		// a reliable unit could not be queued: the client is dropped at the next send
	msgk_level_log_t	level;		// its level's sign-on, for the kpnp.level event
	msgk_counts_t	counts;			// what it carried, for the kpnp.closed event
	double			send_s;			// seconds spent sending to it (SV_SendClientMessages: its snapshot, datagrams and the
									// library's events; not the tick, which is all connections'), for kpnp.closed
	unsigned		file_entry;		// the entry of the level's file list whose file is in the slot's download buffer, or whose failure waits (fail_due)
	qboolean		file_loaded;	// the buffer holds that file
	qboolean		fail_due;		// a failure of the entry's transfer did not fit: told again after the next poll
	uint64_t		rate_stated;	// the rate it states, bytes a second (its HELLO, then its PARAMs)
	uint64_t		snap_own;		// the snapshot interval it asks for, microseconds (its "snap_usec")
	uint32_t		snap_want;		// the interval sv_maxrate gives it, in ticks (0: none yet, the library follows its own)
	uint32_t		snap_set;		// the interval the library was given (snap_want, until a PARAM finds room)
	uint32_t		snap_most;		// the longest snap_want, for kpnp.closed
	int				window_frame;	// the server frame its second of sends began (SVK_CapWindow)
	uint64_t		window_bytes;	// its bytes sent then
	uint64_t		window_snaps;	// its snapshots sent then
} client_kpnp_t;

// what a protocol 32 client's connection carried, for its client.closed event (sv_send.c); the datagrams and their bytes
// are its netchan's
typedef struct
{
	unsigned		frames_sent;	// frames written (SV_SendClientDatagram)
	uint64_t		frame_bytes;	// their bytes as written, the datagram of sounds, prints and effects included (before
									// the channel's header and any reliable data: bytes_sent is the wire's)
	int				frame_bytes_max;
	unsigned		rate_suppressed;	// frames not sent for its rate (SV_RateDrop)
	unsigned		units_left_out;	// unreliable units not sent: no room beside the frame or in the datagram buffer
	double			send_s;			// seconds spent sending to it (SV_SendClientMessages)
} client_p32_t;

#define	MAX_DATAGRAM_UNITS		64		// the most units of a datagram that can be left out one by one; later ones join the last

#define	SV_VERSION_NEW_FORMATS	122		// the first client_version that loads the new model formats (Kingpin 1.21 sends 121)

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
	int				client_version;		// userinfo "ver" (Kingpin addition), at least 100; SV_UserinfoChanged; 1.22 sends 122

	int				surpressCount;		// number of messages rate suppressed (SV_RateDrop increments it when over rate;
										// SV_WriteFrameToClient writes it as a byte and clears it)
	edict_t			*edict;				// EDICT_NUM(clientnum+1)
	char			name[32];			// extracted from userinfo, high bits masked
	int				messagelevel;		// for filtering printed messages

	// the unreliable units (sounds, prints, temporary entities) waiting for the client's next frame. Each is sent with
	// that frame if there is room for it beside the frame, and is left out if not (SV_SendClientDatagram)
	sizebuf_t		datagram;
	byte			datagram_buf[MAX_MSGLEN];
	short			datagram_ends[MAX_DATAGRAM_UNITS];	// where each unit in it ends
	int				num_datagram_units;	// how many units it holds

	client_frame_t	frames[UPDATE_BACKUP];	// updates can be delta'd from here

	byte			*download;			// file being downloaded
	int				downloadsize;		// total bytes (can't use EOF because of paks)
	int				downloadcount;		// bytes sent

	int				downloadid;	// Kingpin: the id the client gave this download, sent back with every chunk
	int				lastmessage;		// sv.framenum when packet was last received
	int				lastconnect;
	unsigned		connection;			// the connection holding the slot: SVC_DirectConnect's count when it was made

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

	client_kpnp_t		kpnp;				// a KPNP client's connection; its netchan is never sent
	qboolean		awaiting_reconnect;	// its KPNP connection was restarted (SVK_Restart): nothing is sent to the slot
										// or read from it until its client connects again or the slot times out
	client_p32_t		p32;				// what a protocol 32 client's connection carried
	int				movevalues[PM_NUM_VALUES];	// the player's movement values (KP_DRAFT_MOVE_1): zero with the slot
	pmstate_t		movestate;			// the player's movement state record (KP_DRAFT_MOVE_1): zero with the slot
										// and at each level's start
	movewatch_t		movewatch;			// the movement watch's state for the player (movewatch.h): zero with the slot,
										// cleared but for its totals at each level's start
	kplimit_t		mark_limit;			// rate limit of the player's mark lines (MARK_LOG_MSEC)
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
	unsigned	connections;				// the connections made since the server started (client_t.connection)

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
#define SV_CLIENT_FPS(cl)	(1000 / SV_CLIENT_MSEC (cl))		// the frames a second it is sent
#define SV_SERVER_FPS		(1000 / svs.frame_msec)				// the game's frames a second
#define SV_CLIENT_DUE(cl)	(sv.framenum % (cl)->framediv == 0)	// it is sent a frame in this server frame

// the game features this server has (game/game.h), offered in sv_features
#define SV_FEATURES		(GMF_CLIENTPOV | GMF_WANT_ALL_DISCONNECTS | GMF_CLIENTTEAM | GMF_CLIENTNOENTS | GMF_VARIABLE_FPS)

// a client's game-feature fields (game/game.h): straight after ping in the game's gclient_s; used only under their bits
#define SV_GCLIENT_EXT(ent)	((gclient_features_t *)((byte *)(ent)->client + offsetof (gclient_t, ping) + sizeof (int)))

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
extern	cvar_t		*sv_movement;			// the movement module's file, loaded with the game library (SV_InitGameProgs)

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
void SV_ClosedLevelText (char *text, int size);	// why a level that is not open refuses protocol 32 clients (and KPNP clients that do not run its movement module), no line feed
qboolean SV_MovementModule (void);		// the game runs a movement module (sv_movement): its levels are not open to protocol 32 clients
void SV_SetLevelOpen (qboolean open);	// whether the level that starts is open to protocol 32 clients (SV_SpawnServer)
qboolean SV_LevelOpen (void);			// whether the level that runs is open to protocol 32 clients (SV_SetLevelOpen)
// whether the level that starts uses wide movement and whether it has wide tables (SV_SpawnServer, before
// SV_SetLevelOpen): a local protocol 32 player in the game is reconnected, to come back over KPNP
void SV_SetLevelWide (qboolean movement, qboolean tables);
qboolean SV_LevelWide (void);			// whether the level that runs uses wide movement (SV_SetLevelWide)
const char *SV_BeyondWhy (void);		// "uses wide movement" or "uses wide tables": why a level beyond protocol 32 is one
// the level that runs uses wide movement or has wide tables: a level beyond protocol 32 (KP-RFC 0003)
qboolean SV_LevelBeyondP32 (void);
void SV_LevelFree (void);				// frees what the level that ran holds (sv.models, the object bounds cache); before sv is cleared

// sv_gamespy.c: GameSpy reporting (public dedicated servers)
qboolean SV_GameSpyInit (int queryport, char *ip);
void SV_GameSpyFrame (void);
void SV_GameSpyShutdown (void);
extern	cvar_t	*public_server;			// sv_main.c
char *SV_BrowserInfo (void);			// sv_main.c: the server info for browsers (status replies, GameSpy rules)

extern char	index_name[MAX_QPATH];	// scratch copy of the name SV_ModelIndex/SoundIndex/ImageIndex lower-case
// the index of name in table t, from 1: the first entry with that name, else with create the next free one, which is set to
// it; 0 for an empty name, and for a name that is not there without create
int SV_FindIndex (char *name, restable_t t, qboolean create);
int SV_ModelIndex (char *name);
int SV_SkinIndex (int modelindex, char *name);	// Kingpin addition: the model's entry of the model skins holds its skin names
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
void SV_LogClosed (client_t *cl, const char *via);	// a protocol 32 client's client.closed event (via: drop, shutdown)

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
// gi.sound's ranges (SV_StartSound), which KP_DRAFT_SOUND_1's Start keeps (sv_sound.c)
#define SV_SOUND_ATTENUATION_MAX	4
#define SV_SOUND_TIMEOFS_MIN		(-3.5)
#define SV_SOUND_TIMEOFS_MAX		0.255
// sends a sound that has passed its checks, for gi.sound and KP_DRAFT_SOUND_1's Start alike: Kingpin's voice pitch,
// then the protocol 32 message and the KPNP event to the clients that hear it. channel may carry CHAN_NO_PHS_ADD
// and CHAN_RELIABLE; without MSGK_SOUND_POSITIONED the sound is at its entity
void SV_SendSound (edict_t *entity, int channel, const msgk_sound_t *sound);
// whether SV_SendSound can send a sound this frame without overflowing the multicast or reliable buffers
qboolean SV_SoundFits (qboolean reliable);
// the one way a message for one client is added to what it is sent: protocol 32's reliable message or datagram, or the
// KPNP connection; sound is the sound a svc_sound unit starts, or NULL
void SV_ClientUnit (client_t *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound);
void SV_SendConfigstring (int index, const char *val);	// a configstring set during the game, to every client
void SV_ClientPrintf (client_t *cl, int level, char *fmt, ...) KP_PRINTF (3, 4);
void SV_BroadcastPrintf (int level, char *fmt, ...) KP_PRINTF (2, 3);
void SV_BroadcastCommand (char *fmt, ...) KP_PRINTF (1, 2);

//
// sv_user.c
//
void SV_Nextserver (void);
void SV_ExecuteClientMessage (client_t *cl);
void SV_ClientThink (client_t *cl, usercmd_t *cmd);	// runs one of the client's commands, within its time budget
void SV_WatchWho (client_t *cl, movewatch_player_t *who);	// fills who with cl's player, for the movement watch
void SV_ClientEdict (client_t *cl);			// a client of the game level gets its player entity
void SV_ClientBegin (client_t *cl);			// the client is spawned: the game's ClientBegin
void SV_SetUserinfo (client_t *cl, const char *s, size_t len);	// the client's userinfo: s, at most len bytes of it
void SV_PushSpawn (client_t *cl);
int  SV_ResendWait (const client_t *cl);		// milliseconds without a datagram after which an unacknowledged reliable datagram is sent again
void SV_SetUpdateRate (client_t *cl, int want);	// the highest rate the server offers up to want (10 below SV_FAST_RATE)

// sv_deflate.c
int SV_Deflate (const byte *in, int inlen, byte *out, int outmax);

// sv_files.c: what the server offers for download, by both protocols, and a level's file list for KPNP clients
typedef struct
{
	char		path[MAX_QPATH];
	int			length;
	fs_hash_t	hash;
	qboolean	needed;		// the level cannot be played without it: the map
	qboolean	in_band;	// the server sends it (SV_FileListed)
} sv_file_t;

qboolean SV_FileSendable (const char *name);	// a file the server sends when asked: a type the game downloads, the allow_download settings, not a map in a pak, not a module's asset
qboolean SV_FileForVersion (const char *name, int version);	// a file a client of that version (userinfo ver, client_version) can use: a new model format or a file beside one (.glb, .md3, .frames, .eject) only for SV_VERSION_NEW_FORMATS or later; Kingpin 1.21 stores such a file and cannot load it
qboolean SV_FileListed (const char *name);		// a sendable file the server lists: one of its own loose files
// a level's names for its file list: entry i of table t at names[t][i], i below size[t] ("" for none); the map is model 1
typedef struct
{
	const char	*const *names[RT_NUM];
	int			size[RT_NUM];
	const char	*sky;
} svf_level_t;

// the level's file list from its names and the game's download list (dl, ndl names), at most max entries
// whose bodies in the list take at most body_max bytes; *left_out counts the names left out. Returns the entries made.
int SV_FilesBuild (const svf_level_t *level, const char (*dl)[MAX_QPATH], int ndl, sv_file_t *out, int max,
	size_t body_max, int *left_out);
const sv_file_t *SV_FileOf (unsigned entry);	// an entry of the list SV_FilesBuild made last, or NULL
void SV_FilesClear (void);					// forgets that list: SV_FileOf then has no entry

// sv_kpnp.c: KPNP, the Kingpin Network Protocol (KP-RFC 0003); sv_kpnp_null.c in a build without libkpnp
void SV_KpnpInit (void);
// a new game: makes the server object when the game has a local client, or when other machines may join over KPNP
// (SV_KpnpOn: sv_kpnp 1 and maxclients above 1)
void SV_KpnpStart (qboolean local);
void SV_KpnpShutdown (qboolean reconnect);		// closes every KPNP connection and frees the server object
// a game level has spawned: declares it (the game folder, empty for the base game; the map; its title; the length of a
// server frame), and sends it to the connected KPNP clients
void SV_KpnpLevel (const char *game, const char *map, const char *title, int frame_msec);
void SV_KpnpInfo (char *info);					// adds the key "kpnp" to the server information
// the connect request in net_message, for slot cl, which held old before the request: the text after "client_connect"
// ("" for protocol 32), or NULL when the request is answered already (refused, a full server)
const char *SV_KpnpConnect (client_t *cl, const client_kpnp_t *old);
// a connect request on a level that is not open, before the slot search (SV_RefuseOnClosedLevel): SV_DOOR_P32 when KPNP
// is off, has no level or could not answer, and for an address the object does not admit (another machine's, when the
// object serves only the local client): the engine refuses it as protocol 32; SV_DOOR_KPNP when the request carries an
// argument beginning kpnp= (SV_KpnpConnect answers it); SV_DOOR_ANSWERED when libkpnp refused it and its answer, if
// any, is sent. text: the refusal's sentence (SV_ClosedLevelText)
typedef enum { SV_DOOR_P32, SV_DOOR_KPNP, SV_DOOR_ANSWERED } sv_door_t;
sv_door_t SV_KpnpClosedDoor (const char *text);
// KPNP clients from other machines can join (the object was made with sv_kpnp 1); the local client can over any object
qboolean SV_KpnpOn (void);
int SV_KpnpPing (const client_t *cl);			// a KPNP client's ping: its connection's round trip in milliseconds, 0 for none yet
void SV_KpnpCancel (client_t *cl);				// the game refused a client SV_KpnpConnect accepted
qboolean SV_KpnpDatagram (void);				// net_message: true when it was KPNP's
void SV_KpnpFrame (void);						// polls the connections, sends what is due
qboolean SV_KpnpDrop (client_t *cl);			// SV_DropClient: closes a KPNP client's connection; false for protocol 32
void SV_KpnpKicked (client_t *cl);				// before a kick's drop: closes as "removed by the server", with the kick's text
int SV_KpnpSleep (int msec);					// at most msec, less when a connection has something due sooner
void SV_KpnpTick (void);						// before the frame's messages are sent: the world as KPNP clients see it
void SV_KpnpSend (client_t *cl);				// a KPNP client's messages of the frame
void SV_KpnpMaxRate (float max);				// sv_maxrate changed: above 0, each remote KPNP client's cap
// a unit for a KPNP client (SV_ClientUnit): never drops the client, which a game call may be sending to
void SV_KpnpUnit (client_t *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound);
void SV_KpnpConfigstring (int index);			// configstring index changed during the game
void SV_KpnpTableEntry (restable_t t, int index);	// an entry of table t set during the game, past the configuration strings
// binding number binding changed: the KPNP clients of a level declared with KP_hud_binding get its entry
void SV_KpnpHudBinding (int binding);
// whether the running level was declared with KP_hud_binding: 1 yes, 0 no (or the server has no KPNP), -1 the level is
// not declared yet
int SV_KpnpHudTableDeclared (void);
// a wide level can be served now: a build with libkpnp, and not a dedicated server without KPNP for other machines
// (sv_kpnp 0, or its object failed)
qboolean SV_KpnpServesWide (void);
// a wide level starts: makes the server object for the local client if there is none, whatever sv_kpnp and maxclients
// say (ERR_DROP when it cannot: the level does not start; this is server code, never inside an extension call); a
// listen server with sv_kpnp 0 prints that only the host can join
void SV_KpnpWideLevel (void);
// the bytes the level's declarations would take in a client's stream 0 queue if light number light's KP_lights entry
// were length bytes (0: none) and every other table stayed as it is now: each table's definition and entries, and the
// level message and the classes at their largest. The level's baselines and file list are not counted. 0 without KPNP
int64_t SV_KpnpLevelBytes (int light, int length);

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
int SV_BuildClientView (client_t *client, client_frame_t *frame, int limit, int *numbers);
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
// whether the loaded module has looked the extension up: until it has, the extension changes nothing it sees
qboolean SV_ExtensionRequested (const char *name);
void SV_GameExtensionsShutdown (void);	// from here the module's lookups give NULL and extensions can register
// the edict of an entity number an extension's call names: from 1 to the library's num_edicts - 1, below MAX_EDICTS,
// in use; NULL otherwise, and while no game is running
edict_t *SV_LibraryEntity (int32_t entity);

//
// sv_move.c: player movement for game libraries, the extension KP_DRAFT_MOVE_1 (game/kp_move.h)
//
void SV_MoveRegister (void);	// offers the extension; at start-up

//
// sv_movewide.c: the wide levels of KP_DRAFT_MOVE_1 (its wide calls are declared in sv_move.h). Each client slot keeps
// the last wide position and velocity the game library gave it, for the connection that held the slot then
// (client_t.connection): a slot given to another connection reads as none.
//
// a level starts; WideDeclareLevel is allowed until SV_MoveWideSpawned. can_serve: a wide level can be served now,
// else WideDeclareLevel answers UNAVAILABLE
void SV_MoveWideBegin (qboolean can_serve);
void SV_MoveWideSpawned (void);				// SpawnEntities has returned
qboolean SV_MoveWideLevel (void);			// the game library declared wide movement for this level
// client's wide position and velocity, false when the game library has given none for the slot's connection this
// level (the caller then widens the player state's own)
qboolean SV_MoveWidePos (int client, pmwide_t *out);
void SV_MoveWideShutdown (void);			// the game is shut down: the slots are freed
//
// sv_widetables.c: wide resource tables, the extension KP_DRAFT_TABLES_1 (game/kp_tables.h): the level's model,
// sound, image and model skin tables, the configuration strings' ranges and past them on a level whose game declared
// wide tables
//
void SV_WideTablesRegister (void);						// at start-up (SV_Init): offers the extension
// a level starts, before its brush models are numbered: frees what the last level held and makes the model table large
// enough for the map's brush_models, past a classic table when they do not fit one. can_serve: a level with wide tables
// can be served (a game, and KPNP can serve it). False when there is no memory for the tables (the server ends the level)
qboolean SV_WideTablesBegin (qboolean can_serve, int brush_models);
void SV_WideTablesSpawned (void);						// SpawnEntities has returned: SizesDeclare is refused from here
qboolean SV_WideTablesLevel (void);						// the game declared wide tables for this level
qboolean SV_WideTablesAsked (void);						// the loaded module has looked the extension up
// whether the level's KPNP tables fit the protocol's default budget (KPNP_TABLE_ENTRIES, KPNP_TABLE_BYTES): the
// resource tables at sizes (NULL: as they are now), every table value set now, extra_entries and extra_bytes more for
// the entity extension's tables, and KP_hud_binding's share (SV_HudTableReserve)
qboolean SV_TablesFit (const int sizes[RT_NUM], int64_t extra_entries, int64_t extra_bytes);
// the C library's realloc, for the level's tables and the object bounds cache (sv_game.c; a unit test's own makes it fail)
void *SV_LevelRealloc (void *block, size_t bytes);
int SV_TableSize (restable_t t);						// how many entries table t has
// true when index is an entry of table t: from 0 to below its size, and not model index 255 (RT_PLAYER_MODEL) on a level
// with wide tables or with brush models past a classic table, which never holds that index
qboolean SV_TableHolds (restable_t t, int index);
// the name of entry index of table t; "" for an index SV_TableHolds refuses
const char *SV_TableName (restable_t t, int index);
// the next index a new name takes in table t: the first empty one from 1 (on a level with wide tables not model index
// 255); the table's size when it is full
int SV_TableFreeIndex (restable_t t);
// sets an entry (in the classic range, the configuration string) and sends it to every client unless the level is
// loading. false, with nothing changed, for an index SV_TableHolds refuses or a value of MAX_QPATH bytes or more
qboolean SV_TableSet (restable_t t, int index, const char *value);
// table t is full: the level ends (ERR_DROP) and the error gives the reason. A map whose brush models fill a classic
// model table gets a reason of its own when the game declared nothing or its declaration was refused with UNAVAILABLE
void SV_TableFull (restable_t t);
void SV_WideTablesWrite (FILE *f);						// the save trailer of a level with wide tables (nothing otherwise)
// reads the trailer, growing the tables to the file's sizes as a second SizesDeclare would; false (the save is refused)
// when it cannot, when the file has a trailer and the level has no wide tables, or when the save has a model at index 255
// and the level has wide tables
qboolean SV_WideTablesRead (FILE *f);
void SV_WideTablesShutdown (void);						// the game is shut down: everything is freed

// game_import_t slots Kingpin added (filled in SV_InitGameProgs)
void PF_GetObjectBounds (char *mdx_filename, model_part_t *model_part);
void PF_ClearObjectBoundsCached (void);
void SV_ObjectBoundsRegister (void);	// offers KP_DRAFT_OBJECT_BOUNDS_1 (game/kp_object_bounds.h); at start-up
void SV_CollisionRegister (void);	// offers KP_DRAFT_COLLISION_1 (sv_collision.c, game/kp_collision.h); at start-up
void SV_SoundRegister (void);		// offers KP_DRAFT_SOUND_1 (sv_sound.c, game/kp_sound.h); at start-up
qboolean SV_SoundUsed (void);		// the library has looked KP_DRAFT_SOUND_1 up: a level declares its KPNP fields
void SV_HudRegister (void);			// offers KP_DRAFT_HUD_1 (sv_hud.c, game/kp_hud.h); at start-up
qboolean SV_HudUsed (void);			// the library has looked KP_DRAFT_HUD_1 up: a level declares the HUD classes
// the level's binding number binding (Bind): true with a copy in *record when it holds one, else false
qboolean SV_HudBinding (int binding, kp_hud_binding_t *record);
// KP_hud_binding's entries for the level being declared: KP_HUD_BINDINGS when the library looked KP_DRAFT_HUD_1 up and
// the level's tables have room for them (SV_TablesFit), else 0
int SV_HudBindingEntries (void);
// KP_hud_binding's share of the level's table budget: its entries and the most bytes their values take. 0 and 0
// until the library has looked KP_DRAFT_HUD_1 up
void SV_HudTableReserve (int64_t *entries, int64_t *bytes);
// slot client's HUD set (sv_kpnphud.c), or NULL with *status KP_HUD_BAD_CLIENT (no connection the server accepted in
// the slot) or KP_HUD_NOT_SHOWN (a client that draws no elements, or a level that did not declare the HUD classes)
hudset_t *SV_ClientHudSet (int client, int *status);

// the bytes of a game library's growing record (KP-RFC 0002, Section 4.2) the server reads: as far as both its size and
// the server's own record reach, cut back to a whole member (each member added after a record's first size is 4 bytes)
static inline size_t SV_RecordBytes (int32_t size, size_t own)
{
	const size_t	n = (size_t)size < own ? (size_t)size : own;

	return n - n % sizeof(int32_t);
}

// slot client's movement values while it holds a connection the server accepted (cs_connected or later), else NULL
// (sv_user.c)
int *SV_ClientMoveValues (int client);
// slot client's movement state record under SV_ClientMoveValues' rule, else NULL (sv_user.c)
pmstate_t *SV_ClientMoveState (int client);
// sv_entity.c: a game library's entities (game/kp_entity.h)
void SV_EntityRegister (void);			// offers KP_DRAFT_ENTITY_1; at start-up
qboolean SV_EntityUsed (void);			// the loaded game library has looked the extension up
// the game is shut down: every store is cleared, LayoutDefine's and LightDefine's windows closed
void SV_EntityShutdown (void);
// after the library's frame: each entity not in use (or at or past num_edicts) loses its direction, shape, layout and
// light numbers
void SV_EntityFrameEnd (void);
// sv_entdir.c: an entity's direction (the direction calls of game/kp_entity.h)
// no entity has a direction: a level starts (before the library's SpawnEntities) or its saved entities are read
void SV_EntityDirectionsClear (void);
void SV_EntityDirectionDrop (int number);	// entity number (1 to MAX_EDICTS - 1) has no direction
// entity number's direction, [PITCH] and [YAW] from -180 to 180; false, with angles 0, for none or a number outside
// 0 to MAX_EDICTS - 1
qboolean SV_EntityDirection (int number, float angles[2]);
// sv_entnumbers.c: the numbers entities carry for one of the extension's numbered stores (part layouts, lights): each
// entity's number, the level they are kept for, and whether that level's SpawnEntities is running
typedef struct
{
	byte		entity[MAX_EDICTS];
	int			level;				// sv.lev
	qboolean	spawning;
} sventnumbers_t;
void SV_EntNumbersBegin (sventnumbers_t *n);		// none set, this level, the window open
void SV_EntNumbersShutdown (sventnumbers_t *n);	// none set, no level, the window closed
qboolean SV_EntNumbersThisLevel (const sventnumbers_t *n);
// LayoutSet and LightSet: BAD_ENTITY, then bad_number for a number outside 0 to max, else stored
int32_t SV_EntNumberSet (sventnumbers_t *n, int32_t entity, int32_t number, int max, int32_t bad_number);
// entity number's number: 0 for none, a number outside 0 to MAX_EDICTS - 1, or another level
int SV_EntNumber (const sventnumbers_t *n, int number);
// sv_partlayout.c: the level's part layouts and each entity's layout number (the layout calls of game/kp_entity.h)
// a level starts with no layout and no entity's number; LayoutDefine is allowed until SV_PartLayoutSpawned or
// SV_PartLayoutShutdown
void SV_PartLayoutBegin (void);
void SV_PartLayoutSpawned (void);		// SpawnEntities has returned: LayoutDefine answers BAD_TIME
void SV_PartLayoutShutdown (void);		// the game is shut down: layouts and numbers cleared, LayoutDefine closed
void SV_PartLayoutNumbersClear (void);	// the level's saved entities are read: no entity has a number; layouts stay
void SV_EntityPartLayoutDrop (int number);	// entity number (1 to MAX_EDICTS - 1) has no layout number
// the three below answer for the running level only: none once the next level's server is set up, before its Begin
// layout's groups and their count; NULL, with count 0, for a layout not defined, empty, or outside 1 to 255
const partgroup_t *SV_PartLayout (int layout, int *count);
int SV_PartLayoutEntries (void);		// KP_part_layouts' entries: the highest layout defined plus one; 0 for none
int64_t SV_PartLayoutTableBytes (void);	// the bytes of KP_part_layouts' values as they stand
// entity number's layout number: 0 for none or a number outside 0 to MAX_EDICTS - 1
int SV_EntityPartLayout (int number);
// sv_entlight.c: the level's light numbers and each entity's light number (the light calls of game/kp_entity.h)
// a level starts with no light and no entity's number; LightDefine is allowed until SV_EntityLightSpawned or
// SV_EntityLightShutdown
void SV_EntityLightBegin (void);
void SV_EntityLightSpawned (void);		// SpawnEntities has returned: LightDefine answers BAD_TIME
void SV_EntityLightShutdown (void);		// the game is shut down: lights and numbers cleared, LightDefine closed
void SV_EntityLightNumbersClear (void);	// the level's saved entities are read: no entity has a number; lights stay
void SV_EntityLightDrop (int number);	// entity number (1 to MAX_EDICTS - 1) has no light number
// each query below answers none (NULL or 0) outside the running level
// light number light's lights and their count; NULL, with count 0, for a number not defined, empty, or outside 1 to 255
const kplight_t *SV_EntityLights (int light, int *count);
int SV_EntityLightEntries (void);		// KP_lights' entries: the highest light number defined plus one; 0 for none
int SV_EntityLightLongest (void);		// the length of KP_lights' longest entry, in bytes; 0 for none
int SV_EntityLightLength (int light);	// light number light's KP_lights entry, in bytes; 0 for none
int64_t SV_EntityLightTableBytes (void);	// the bytes of KP_lights' values as they stand
// entity number's light number: 0 for none or a number outside 0 to MAX_EDICTS - 1
int SV_EntityLight (int number);
// sv_collision.c: KP_DRAFT_COLLISION_1, whose result record the shape calls (sv_entshape.c) fill as well
struct kp_trace_draft1_s;
// a trace as the collision extensions' result, into out as SV_CollisionClear left it: entity the number to name when it
// hit or started inside (-1: none)
void SV_CollisionResult (struct kp_trace_draft1_s *out, const trace_t *trace, const vec3_t start, int entity);
// a clear trace as the collision extensions' result: nothing hit, the sweep ended at end, entity -1
void SV_CollisionClear (struct kp_trace_draft1_s *out, const vec3_t end);
// sv_gamefile.c: the file service of game libraries (game/kp_file.h)
void SV_GameFileRegister (void);		// offers KP_DRAFT_FILE_1; at start-up
void SV_GameFileRelease (void);		// releases the buffers a library still holds, once its Shutdown has returned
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
struct cmodel_s *SV_InlineModel (const edict_t *ent);	// the map's inline model the model index names, or NULL
qboolean SV_HullForEntity (edict_t *ent, int *headnode);
// the clip tree gi.trace uses for a SOLID_BSP entity (its inline model) or any other (its box); false, and one warning
// for the entity on this map, for a SOLID_BSP entity whose model index names no inline model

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

//============================================================

// the server's world for a movement module's shaped traces (pmshapefn_t): the map and the solid entities as gi.trace
// sees them, with mover's entity (client slot mover, from 0) as the pass entity; mover -1 clips no entity box but still
// the brush models
trace_t SV_MoveShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover);

extern const cmshape_t	sv_point;	// a shape of no size, for a position test against an entity's own shape

// each entity's own shape (the shape calls of game/kp_entity.h): the store (sv_shapes.c) and what collides with it
// (sv_world.c)
void SV_EntityShapesClear (void);		// no entity has a shape (SV_ClearWorld: a level starts, a game is loaded)
void SV_EntityShapeDrop (int number);	// entity number (0 to MAX_EDICTS - 1) has no shape
// stores a record the caller has checked (kind NONE: the entity has no shape); the entity is not linked again
void SV_SetEntityShape (int number, const cmentshape_t *shape);
// entity number's stored record; kind NONE when it has none or number is outside 0 to MAX_EDICTS - 1
const cmentshape_t *SV_EntityShapeRecord (int number);
// what ent collides as when hit: its shape when it has one, is SOLID_BBOX or SOLID_TRIGGER and its angles are finite;
// NULL for its box or model
const cmentshape_t *SV_EntityShape (const edict_t *ent);
// the hull ent is touched as: a SOLID_TRIGGER entity's inline model when its model index names one, else its box;
// any other entity's SV_HullForEntity hull. False when it has none
qboolean SV_TouchHullForEntity (edict_t *ent, int *headnode);
qboolean SV_EntitiesTouch (edict_t *ent, edict_t *other);	// ent's volume and other's overlap now
trace_t SV_SweepEntity (edict_t *ent, const vec3_t end, int contentmask);	// ent's volume swept, gi.trace's rules

