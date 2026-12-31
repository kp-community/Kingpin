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

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "server.h"
#include "../qcommon/movelevel.h"

// As in Quake II 3.19: svs and sv live here (plus the *Index scratch name).
server_static_t	svs;				// persistant server info
server_t		sv;					// local server
char	index_name[MAX_QPATH];		// 64 bytes (written by the *Index functions)


/*
================
SV_FindIndex

================
*/
int SV_FindIndex (char *name, restable_t t, qboolean create)
{
	int			i, size = SV_TableSize (t);
	char		key[MAX_QPATH];
	const char	*entry;
	
	if (!name || !name[0])
		return 0;

	// a configstring holds MAX_QPATH - 1 characters: a longer name is cut the same way to look it up and to store it
	snprintf (key, sizeof(key), "%s", name);

	for (i=1 ; i<size ; i++)
	{
		entry = SV_TableName (t, i);
		if (!RT_WalkOn (t, i, entry))
			break;
		if (!strcmp (entry, key))
			return i;
	}

	if (!create)
		return 0;

	i = SV_TableFreeIndex (t);
	if (i >= size)
		SV_TableFull (t);

	SV_TableSet (t, i, key);

	return i;
}


/*
================
SV_IndexName

Copies the name the game library passes to a *Index function into index_name, lower case. A name that does not fit is
refused (NULL, which SV_FindIndex turns into index 0).
================
*/
static char *SV_IndexName (char *name)
{
	if (!name)
		return NULL;
	if (strlen (name) >= sizeof(index_name))
	{
		Com_Printf ("WARNING: name too long, no index: %.*s...\n", MAX_QPATH - 1, name);
		return NULL;
	}
	strcpy (index_name, name);
	kp_strlwr (index_name);
	return index_name;
}

int SV_ModelIndex (char *name)
{
	return SV_FindIndex (SV_IndexName (name), RT_MODELS, true);
}

int SV_SoundIndex (char *name)
{
	return SV_FindIndex (SV_IndexName (name), RT_SOUNDS, true);
}

/*
================
SV_DownloadIndex

kpded2's download list (server.h, sv.dlnames): a file a game written for kpded2 names with imageindex while the level loads is offered
to connecting clients in the image configstrings, which every client downloads (SV_WriteConfigstrings; the image names follow at begin,
SV_Begin_f). Not: a type of file the game does not download (FS_DownloadAllowed: programs, scripts), files outside a directory, files in a PAK, assets a module supplies.
================
*/
static void SV_DownloadIndex (const char *name)
{
	fsfrom_t		from;
	int				i;

	if (sv.state != ss_loading || !allow_download->value || !name[0])
		return;
	if (!FS_DownloadAllowed (name) || !strchr (name, '/'))
	{
		Com_Printf ("WARNING: %s will not be offered for download\n", name);
		return;
	}
	if (FS_LoadFileFrom ((char *)name, NULL, &from) > 0 && (from.kind == FS_HIT_PACK || from.kind == FS_HIT_MODULE))
		return;		// every client has the PAKs it needs or downloads them first; a module's asset is never offered
	for (i = 0; i < sv.num_dlnames; i++)
		if (!strcmp (sv.dlnames[i], name))
			return;
	if (sv.num_dlnames == MAX_IMAGES)
	{
		Com_Printf ("WARNING: no room to offer %s for download\n", name);
		return;
	}
	strcpy (sv.dlnames[sv.num_dlnames], name);
	sv.num_dlnames++;
}

int SV_ImageIndex (char *name)
{
	int		i;

	if (svs.game_features && name && name[0])
	{	// a game written for kpded2: imageindex makes an image only of "/pics/..." (every Kingpin image) and offers any file for
		// download
		if (!strchr (name + 1, '/') || !SV_IndexName (name))
			return 0;
		i =!strncmp (index_name, "/pics/", 6) ? SV_FindIndex (index_name, RT_IMAGES, true) : 0;
		SV_DownloadIndex (index_name[0] == '/' ? index_name + 1 : index_name);
		return i;
	}
	return SV_FindIndex (SV_IndexName (name), RT_IMAGES, true);
}

// sends the model's skin list to every client after a skin of len bytes was added to it: protocol 32's configuration
// string with the new skin's length after it, and KPNP's entry
static void SV_SendSkins (int modelindex, int len)
{
	SZ_Clear (&sv.multicast);
	MSG_WriteChar (&sv.multicast, svc_configstring);
	MSG_WriteShort (&sv.multicast, CS_MODELSKINS+modelindex);
	MSG_WriteString (&sv.multicast, sv.configstrings[CS_MODELSKINS+modelindex]);
	MSG_WriteByte (&sv.multicast, len);
	SV_Multicast (vec3_origin, MULTICAST_ALL_R);
	SV_KpnpConfigstring (CS_MODELSKINS+modelindex);
}

int SV_SkinIndex (int modelindex, char *name)
{
	char	skins[MAX_QPATH];
	int		i, len, slen;

	// the models' entries but the reserved one, which a level with wide tables never has
	if (!SV_TableHolds (RT_MODELS, modelindex))
		Com_Error (ERR_DROP, "SV_SkinIndex: bad modelindex %i", modelindex);
	if (!name || !name[0])
		return 0;

	kp_strlwr (name);
	len = strlen (name);
	snprintf (skins, sizeof(skins), "%s", SV_TableName (RT_MODELSKINS, modelindex));
	slen = strlen (skins);

	for (i=0 ; i<slen ; i+=len)
		if (!strncmp (skins+i, name, len))
			return i;

	if (slen + len >= MAX_QPATH)
	{
		if (SV_TableFirstWarning (modelindex))
			Com_Printf ("WARNING: no room for skin %s of %s\n", name, SV_TableName (RT_MODELS, modelindex));
		return 0;
	}

	strcat (skins, name);

	if (modelindex >= MAX_MODELS)
		SV_TableSet (RT_MODELSKINS, modelindex, skins);
	else
	{	// protocol 32's configuration string, sent with the new skin's length
		strcpy (sv.configstrings[CS_MODELSKINS+modelindex], skins);
		if (sv.state != ss_loading)
			SV_SendSkins (modelindex, len);
	}

	return i;
}


/*
================
SV_CreateBaseline

Entity baselines are used to compress the update messages
to the clients -- only the fields that differ from the
baseline will be transmitted
================
*/
void SV_CreateBaseline (void)
{
	edict_t			*svent;
	int				entnum;	

	for (entnum = 1; entnum < ge->num_edicts ; entnum++)
	{
		svent = EDICT_NUM(entnum);
		if (!svent->inuse)
			continue;
		if (!svent->s.modelindex && !svent->s.sound && !svent->s.effects)
			continue;
		svent->s.number = entnum;

		//
		// take current state as baseline
		//
		VectorCopy (svent->s.origin, svent->s.old_origin);
		sv.baselines[entnum] = svent->s;
	}
}


/*
=================
SV_CheckForSavegame

Returns how many times it called the game library's RunFrame
=================
*/
static int SV_CheckForSavegame (void)
{
	char		name[MAX_OSPATH];
	FILE		*f;
	int			i;

	if (sv_noreload->value)
		return 0;

	if (Cvar_VariableValue ("deathmatch"))
		return 0;

	Com_sprintf (name, sizeof(name), "%s/save/current/%s.sav", FS_Gamedir(), sv.name);
	f = FS_fopen (name, "rb");
	if (!f)
		return 0;		// no savegame

	fclose (f);

	SV_ClearWorld ();
	SV_EntityDirectionsClear ();
	SV_PartLayoutNumbersClear ();	// the layouts SpawnEntities defined stay
	SV_EntityLightNumbersClear ();	// the lights SpawnEntities defined stay

	// get configstrings and areaportals
	SV_ReadLevelFile ();

	if (!sv.loadgame)
	{	// coming back to a level after being in a different
		// level, so run it for ten seconds
		for (i=0 ; i<10000/svs.frame_msec ; i++)
			ge->RunFrame ();
		return i;
	}
	return 0;
}


/*
================
SV_SpawnServer

Change the server to a new map, taking all connected
clients along with it.

================
*/
/*
================
SV_CheckGamePaths 

The game DLL (its NavLib and MapCycleNext, the original and SDK builds alike) builds file names as basedir + "/" + game directory + "/navdata/" + map + ".nav"
and basedir + "/" + game directory + "/teammaps.lst" (or g_mapcycle_file) with strcpy / strcat into 64-byte stack buffers. A longer basedir
overwrote the stack and crashed the server at map load (reproduced: a dedicated server with a 109-character basedir, an access violation in the
game DLL's strcat called from its navigation file code). The engine cannot change the game DLL, so it refuses the map with one message instead.
================
*/
static void SV_CheckGamePaths (const char *map)
{
	static char		*vars[2] = { "basedir", "cddir" };
	const char		*game = Cvar_VariableString ("game"), *cycle = Cvar_VariableString ("g_mapcycle_file");
	int				i, g = game[0] ? (int)strlen (game) : 4, m = (int)strlen (map), tail;

	// the longest name built under basedir "/" gamedir: "/navdata/" MAP ".nav" (13 + map), "/teammaps.lst" (13), "/" g_mapcycle_file
	tail = m + 13;
	if (tail < 13)
		tail = 13;
	if (cycle[0] && (int)strlen (cycle) + 1 > tail)
		tail = (int)strlen (cycle) + 1;
	for (i = 0; i < 2; i++)
	{
		const char	*b = Cvar_VariableString (vars[i]);

		if (!b[0])
			continue;
		if ((int)strlen (b) + 1 + g + tail > 63)
			Com_Error (ERR_DROP, "%s is too long for the game DLL: \"%s\" has %i characters. The game builds %s/%s/navdata/%s.nav (and other file names) "
				"in 64-character buffers, so with this game directory and map %s may have at most %i characters. Start the server from the game folder "
				"without +set %s, or move the game to a shorter folder.", vars[i], b, (int)strlen (b), vars[i], game[0] ? game : "main", map, vars[i],
				63 - 1 - g - tail, vars[i]);
	}
}

sv_loadinfo_t	sv_loadinfo;		// the server half of a map load (qcommon.h)

/*
==================
SV_LoadInfoBegin

Starts the server half of a map load
==================
*/
static void SV_LoadInfoBegin (const char *server, server_state_t serverstate, qboolean loadgame)
{
	static const char	*kinds[] = { "dead", "loading", "game", "cinematic", "demo", "pic" };

	// the server half of the map load, for the client's one map.load event (sv_loadinfo, qcommon.h); the
	// phases are debug progress markers (the crash report's ring shows how far a load got)
	memset (&sv_loadinfo, 0, sizeof(sv_loadinfo));
	Com_sprintf (sv_loadinfo.map, sizeof(sv_loadinfo.map), "%s", server);
	sv_loadinfo.kind = (unsigned)serverstate < 6 ? kinds[serverstate] : "?";
	sv_loadinfo.savegame = loadgame ? 1 : 0;
	sv_loadinfo.t_begin = KPLog_Time ();
	sv_loadinfo.warn0 = KPLog_Count (LL_WARN);
	sv_loadinfo.err0 = KPLog_Count (LL_ERROR);
	KPLOG (LA_MAP, LL_DEBUG, "map.begin", "map=%s kind=%s", KPLog_Q (server), sv_loadinfo.kind);
}

/*
==================
SV_MulticastInit

The multicast buffer, with the log of the write calls into it, which GAMEDATA sends
==================
*/
static void SV_MulticastInit (void)
{
	SZ_Init (&sv.multicast, sv.multicast_buf, sizeof(sv.multicast_buf));
	sv.multicast_log.item = sv.multicast_items;
	sv.multicast_log.max = sizeof(sv.multicast_items) / sizeof(sv.multicast_items[0]);
	sv.multicast.log = &sv.multicast_log;
}

/*
==================
SV_SpawnEntities

Numbers the level (sv_lev, which the game may read), starts its wide movement, directions, part layouts and lights, and
has the game spawn its entities from the map's text without the kp_light entities, which are the client's; meanwhile
the game may declare the level wide and define its part layouts and lights. A wide level can be served only for a game,
when KPNP can serve it
==================
*/
static void SV_SpawnEntities (char *spawnpoint, server_state_t serverstate)
{
	static int	levels;		// the levels this process started

	sv.lev = ++levels;
	Cvar_FullSet ("sv_lev", va ("%d", sv.lev), CVAR_NOSET);
	SV_MoveWideBegin (serverstate == ss_game && SV_KpnpServesWide ());
	SV_EntityDirectionsClear ();
	SV_PartLayoutBegin ();
	SV_EntityLightBegin ();
	ge->SpawnEntities (sv.name, SV_EntityLightGameText (CM_EntityString ()), spawnpoint);
	SV_MoveWideSpawned ();
	SV_WideTablesSpawned ();
	SV_PartLayoutSpawned ();
	SV_EntityLightSpawned ();
}

// a map whose brush models do not fit a classic model table needs the game's declaration of wide tables: a game that
// registered no model is told so here, one that did at its first model
static void SV_CheckBrushModels (void)
{
	if (SV_TableSize (RT_MODELS) > MAX_MODELS && !SV_WideTablesLevel ())
		SV_TableFull (RT_MODELS);
}

/*
==================
SV_DecideLevel

Once the entities are spawned: whether the level is open to protocol 32 clients (a game's only when its map fits the
original game's limits, the game runs no movement module and the level has neither wide movement nor wide tables), and
whether it is beyond protocol 32
==================
*/
static void SV_DecideLevel (server_state_t serverstate)
{
	qboolean	wide = SV_MoveWideLevel (), tables = SV_WideTablesLevel ();

	SV_CheckBrushModels ();
	SV_SetLevelWide (wide, tables);	// reconnects the local protocol 32 player; SV_BeyondWhy answers from here
	if (wide || tables)
		SV_KpnpWideLevel ();		// the server object for the local client
	// then the remote protocol 32 players are dropped from a level that is not open
	SV_SetLevelOpen (serverstate != ss_game || (CM_FitsOriginal () && !SV_MovementModule () && !wide && !tables));
}

// logs move.level for the level just started; game_frames: the game library's RunFrame calls before server frame 1
static void SV_LevelStarted (int game_frames)
{
	mllevel_t	level;

	level.lev = sv.lev;
	level.map = sv.name;
	level.fps = SV_SERVER_FPS;
	level.game_frame_offset = game_frames;
	Movelevel_ServerLevel (&level);
}

// resets a client slot for a new level: its player reconnects, and its movement state, movement watch and mark limit
// start again
static void SV_SlotLevelStart (client_t *cl)
{
	if (cl->state > cs_connected)
		cl->state = cs_connected;
	cl->lastframe = -1;
	cl->spawn_stage = spawn_none;
	cl->spawn_sent = 0;
	memset (&cl->movestate, 0, sizeof(cl->movestate));
	Movewatch_Level (&cl->movewatch);
	memset (&cl->mark_limit, 0, sizeof(cl->mark_limit));
}

/*
================
SV_LevelFree

Frees what the level that ran holds: the collision models by model index and the object bounds cache. Before sv is cleared
================
*/
void SV_LevelFree (void)
{
	free (sv.models);
	sv.models = NULL;
	sv.num_models = 0;
	free (sv.objectbounds);
	sv.objectbounds = NULL;
	sv.num_objectbounds = sv.max_objectbounds = 0;
}

/*
================
SV_InlineModels

The level's tables and the collision models by model index: the world at index 1 and each brush model "*i" after it, at
index i + 1; a map whose brush models do not fit a classic model table has "*254" and the ones after it one index higher,
as model index 255 is the original game's player model. The brush models are held in the model table before the game's
SpawnEntities runs.
================
*/
static void SV_InlineModels (server_state_t serverstate, struct cmodel_s *world)
{
	char	name[MAX_QPATH];
	int		brush = CM_NumInlineModels () - 1, i, index;

	if (brush < 0)
		brush = 0;

	if (!SV_WideTablesBegin (serverstate == ss_game && SV_KpnpServesWide (), brush))
		Com_Error (ERR_DROP, "SV_SpawnServer: out of memory for the level's tables");
	if (brush > RT_LAST_CLASSIC_BRUSH && !SV_WideTablesAsked ())
		SV_TableFull (RT_MODELS);	// a module that never looked the extension up is not given such a map
	// one entry past the last brush model's index, and one more on a map of 254 brush models or more, for index 256:
	// "*254" is there, or moves there when the game declares wide tables
	sv.num_models = brush + 2 + (brush >= RT_LAST_CLASSIC_BRUSH);
	sv.models = calloc ((size_t)sv.num_models, sizeof(*sv.models));
	if (!sv.models)
		Com_Error (ERR_DROP, "SV_SpawnServer: out of memory for %i models", sv.num_models);
	sv.models[1] = world;
	for (i = 1; i <= brush; i++)
	{
		index = RT_BrushIndex (brush, i);
		Com_sprintf (name, sizeof(name), "*%i", i);
		SV_TableSet (RT_MODELS, index, name);
		sv.models[index] = CM_InlineModel (name);
	}
}

void SV_SpawnServer (char *server, char *spawnpoint, server_state_t serverstate, qboolean attractloop, qboolean loadgame)
{
	unsigned	checksum;
	int			airaccel, game_frames;
	double		t1;
	struct cmodel_s	*world;

	SV_LoadInfoBegin (server, serverstate, loadgame);

	if (serverstate == ss_game)
		SV_CheckGamePaths (server);
	if (attractloop)
		Cvar_Set ("paused", "0");

	Com_Printf ("------- Server Initialization -------\n");

	Com_DPrintf ("SpawnServer: %s\n",server);
	if (sv.demofile)
		fclose (sv.demofile);

	svs.spawncount++;		// any partially connected client will be
							// restarted
	sv.state = ss_dead;
	Com_SetServerState (sv.state);

	// wipe the entire per-level structure
	SV_LevelFree ();
	memset (&sv, 0, sizeof(sv));
	SV_DemoEnd ();
	svs.realtime = 0;
	sv.loadgame = loadgame;
	sv.attractloop = attractloop;

	// save name for levels that don't set message
	strcpy (sv.configstrings[CS_NAME], server);
	SV_MulticastInit ();

	strcpy (sv.name, server);

	// leave slots at start for clients only
	{
	int i;

	// leave slots at start for clients only
	for (i=0 ; i<maxclients->value ; i++)
		SV_SlotLevelStart (&svs.clients[i]);

	sv.time = 1000;
	
	strcpy (sv.name, server);
	strcpy (sv.configstrings[CS_NAME], server);

	if (serverstate != ss_game)
	{
		world = CM_LoadMap ("", false, &checksum);	// no real map
	}
	else
	{
		Com_sprintf (sv.configstrings[CS_MODELS+1],sizeof(sv.configstrings[CS_MODELS+1]),
			"maps/%s.bsp", server);
		world = CM_LoadMap (sv.configstrings[CS_MODELS+1], false, &checksum);
	}
	SV_InlineModels (serverstate, world);
	Com_sprintf (sv.configstrings[CS_MAPCHECKSUM],sizeof(sv.configstrings[CS_MAPCHECKSUM]),
		"%i", checksum);
	SV_SizeFrameBuffers ();

	airaccel = 121;

	Com_sprintf (sv.configstrings[CS_AIRACCEL], sizeof(sv.configstrings[CS_AIRACCEL]),
		"%i", airaccel);

	//
	// clear physics interaction links
	//
	SV_ClearWorld ();
	
	}
	t1 = KPLog_Time ();
	sv_loadinfo.collision_ms = (int)((t1 - sv_loadinfo.t_begin) * 1000.0 + 0.5);
	sv_loadinfo.brush_models = CM_NumInlineModels ();
	KPLOG (LA_MAP, LL_DEBUG, "map.collision", "ms=%d", sv_loadinfo.collision_ms);

	//
	// spawn the rest of the entities on the map
	//	

	// precache and static commands can be issued during
	// map initialization
	sv.state = ss_loading;
	Com_SetServerState (sv.state);

	// load and spawn all other entities
	SV_SpawnEntities (spawnpoint, serverstate);

	// run two frames to allow everything to settle
	ge->RunFrame ();
	ge->RunFrame ();
	game_frames = 2;

	// all precaches are complete
	sv.state = serverstate;
	Com_SetServerState (sv.state);

	SV_DecideLevel (serverstate);

	// create a baseline for more efficient communications
	SV_CreateBaseline ();

	// check for a savegame
	game_frames += SV_CheckForSavegame ();
	SV_LevelStarted (game_frames);

	// set serverinfo variable
	Cvar_FullSet ("mapname", sv.name, CVAR_SERVERINFO | CVAR_NOSET);

	sv_loadinfo.t_end = KPLog_Time ();
	sv_loadinfo.entities_ms = (int)((sv_loadinfo.t_end - t1) * 1000.0 + 0.5);
	sv_loadinfo.edicts = ge->num_edicts;
	sv_loadinfo.valid = 1;
	KPLOG (LA_MAP, LL_DEBUG, "map.entities", "ms=%d", sv_loadinfo.entities_ms);

	// the level for KPNP clients
	if (serverstate == ss_game)
		SV_KpnpLevel (Cvar_VariableString ("game"), sv.name, sv.configstrings[CS_NAME], SV_DemoFrameMsec ());

	Com_Printf ("-------------------------------------\n");
}

#define	SV_RING_MAX_BYTES	(256 * 1024 * 1024)		// the most the entity states of the clients' frames may take

// the entity states svs.client_entities holds at fps frames a second: UPDATE_BACKUP frames of 64 a client, times fps / 10
static int64_t SV_RingEntries (int fps)
{
	return (int64_t)maxclients->value * UPDATE_BACKUP * 64 * (fps / 10);
}

/*
==============
SV_CheckFrameRate

Checks sv_fps before the game library reads it and again after its Init: a rate this server does not run at, or one
whose entity states (svs.client_entities, sized by SV_InitGame for the rate the game runs at) would take more than
SV_RING_MAX_BYTES, is set to 10
==============
*/
static void SV_CheckFrameRate (void)
{
	int		fps;
	int64_t	bytes;

	svs.frame_msec = SV_BASE_MSEC;
	fps = 0;
	if (sv_fps->value >= 10 && sv_fps->value <= SV_FPS_MAX && sv_fps->value == (int)sv_fps->value)
		fps = (int)sv_fps->value;
	if (!fps || fps % 10 || 1000 % fps)
	{
		Com_Printf ("sv_fps %s is not a rate this server runs at (10, 20, 40, 50 or 100): it runs at 10\n", sv_fps->string);
		Cvar_ForceSet ("sv_fps", "10");
		return;
	}
	bytes = SV_RingEntries (fps) * (int)sizeof(entity_state_t);
	if (bytes > SV_RING_MAX_BYTES)
	{
		Com_Printf ("sv_fps %i needs %i MB for the frames of %i clients: it runs at 10\n",
			fps, (int)(bytes / (1024 * 1024)), (int)maxclients->value);
		Cvar_ForceSet ("sv_fps", "10");
	}
}

/*
==============
SV_SetFrameRate

The game's frame rate, once its library is loaded: sv_fps for a game that follows it (GMF_VARIABLE_FPS), else 10.
sv_fps is in the server info while the game runs above 10.
==============
*/
static void SV_SetFrameRate (qboolean nogame)
{
	int		fps;

	SV_CheckFrameRate ();		// the game's Init may have set it
	fps = 10;
	if (!nogame && sv_fps->value != 10)
	{
		if (svs.game_features & GMF_VARIABLE_FPS)
			fps = (int)sv_fps->value;
		else
			Com_Printf ("sv_fps %i: the game does not support it; the server runs at 10\n", (int)sv_fps->value);
	}
	svs.frame_msec = 1000 / fps;
	sv_fps->flags = (sv_fps->flags & ~CVAR_SERVERINFO) | (fps != 10 ? CVAR_SERVERINFO : 0);
}

/*
==============
SV_InitGame

A brand new game has been started; nogame is for a cinematic, a demo or a picture (SV_InitGameProgs)
==============
*/
void SV_InitGame (qboolean nogame)
{
	edict_t	*ent;
	int		i;
	cvar_t	*ip;
	char	idmaster[32];
	cvar_t	*port;

	if (svs.initialized)
	{
		// cause any connected clients to reconnect
		SV_Shutdown ("Server restarted\n", true);
	}
	else
	{
		// make sure the client is down
		CL_Drop ();
		SCR_BeginLoadingPlaque ();
	}

	// get any latched variable changes (maxclients, etc)
	Cvar_GetLatchedVars ();

	svs.initialized = true;

	if (Cvar_VariableValue ("coop") && Cvar_VariableValue ("deathmatch"))
	{
		Com_Printf("Deathmatch and Coop both set, disabling Coop\n");
		Cvar_FullSet ("coop", "0",  CVAR_SERVERINFO | CVAR_LATCH);
	}

	// dedicated servers are can't be single player and are usually DM
	// so unless they explicity set coop, force it to deathmatch
	if (dedicated->value)
	{
		if (!Cvar_VariableValue ("coop"))
			Cvar_FullSet ("deathmatch", "1",  CVAR_SERVERINFO | CVAR_LATCH);
	}

	// init clients
	if (Cvar_VariableValue ("deathmatch"))
	{
		if (maxclients->value <= 1)
			Cvar_FullSet ("maxclients", "8", CVAR_SERVERINFO | CVAR_LATCH);
		else if (maxclients->value > MAX_CLIENTS)
			Cvar_FullSet ("maxclients", va("%i", MAX_CLIENTS), CVAR_SERVERINFO | CVAR_LATCH);
	}
	else if (Cvar_VariableValue ("coop"))
	{
		if (maxclients->value <= 1 || maxclients->value > 4)
			Cvar_FullSet ("maxclients", "4", CVAR_SERVERINFO | CVAR_LATCH);
	}
	else	// non-deathmatch, non-coop is one player
	{
		Cvar_FullSet ("maxclients", "1", CVAR_SERVERINFO | CVAR_LATCH);
	}
	SV_CheckFrameRate ();

	SV_StepClientRand ();
	svs.spawncount = SV_Rand ();
	svs.clients = Z_Malloc (sizeof(client_t)*maxclients->value);

	// init network stuff
	NET_Config ( (maxclients->value > 1) );
	SV_KpnpStart (!dedicated->value && !nogame);

	if (maxclients->value > 1)
	{
		ip = Cvar_Get ("ip", "localhost", CVAR_NOSET);
		port = Cvar_Get ("port", va("%i", 31510), CVAR_NOSET);
		if (public_server->value)
		{
			if (SV_GameSpyInit ((int)port->value - 10, ip->string))
			{

	// heartbeats will always be sent to the id master
	svs.last_heartbeat = -99999;		// send immediately
	Com_sprintf(idmaster, sizeof(idmaster), "master.gamespy.com:%i", PORT_MASTER);
	NET_StringToAdr (idmaster, &master_adr[0]);
			}
		}
	}

	// init game
	SV_InitGameProgs (nogame);
	SV_SetFrameRate (nogame);
	svs.num_client_entities = (int)SV_RingEntries (SV_SERVER_FPS);
	svs.client_entities = Z_Malloc (sizeof(entity_state_t)*svs.num_client_entities);
	for (i=0 ; i<maxclients->value ; i++)
	{
		ent = EDICT_NUM(i+1);
		ent->s.number = i+1;
		svs.clients[i].edict = ent;
		memset (&svs.clients[i].lastcmd, 0, sizeof(svs.clients[i].lastcmd));
	}
}


/*
======================
SV_MapState

The server state a map name asks for: a cinematic, demo or picture by its extension (in any case), else a game
======================
*/
static server_state_t SV_MapState (char *level)
{
	int		l = strlen (level);

	if (l > 4)
	{
		char	*ext = level + l - 4;

		if (!Q_stricmp (ext, ".cin"))
			return ss_cinematic;
		if (!Q_stricmp (ext, ".dm2"))
			return ss_demo;
		if (!Q_stricmp (ext, ".pcx") || !Q_stricmp (ext, ".tga"))
			return ss_pic;
	}
	return ss_game;
}

/*
======================
SV_Map

  the full syntax is:

  map [*]<map>$<startspot>+<nextserver>

command from the console or progs.
Map can also be a.cin, .pcx, or .dm2 file
Nextserver is used to allow a cinematic to play, then proceed to
another level:

	map tram.cin+jail_e3

A cinematic, a demo or a picture runs without the game library, so the game is started again (SV_InitGame) when
the new map is of the other kind than the one the server is running.
======================
*/
void SV_Map (qboolean attractloop, char *levelstring, qboolean loadgame)
{
	char	level[MAX_QPATH];
	char	*ch;
	char	spawnpoint[MAX_QPATH];
	server_state_t	state;

	sv.loadgame = loadgame;
	sv.attractloop = attractloop;

	Com_sprintf (level, sizeof(level), "%s", levelstring);

	// if there is a + in the map, set nextserver to the remainder
	ch = strstr(level, "+");
	if (ch)
	{
		*ch = 0;
			Cvar_Set ("nextserver", va("gamemap \"%s\"", ch+1));
	}
	else
		Cvar_Set ("nextserver", "");

	// if there is a $, use the remainder as a spawnpoint
	ch = strstr(level, "$");
	if (ch)
	{
		*ch = 0;
		strcpy (spawnpoint, ch+1);
	}
	else
		spawnpoint[0] = 0;

	// skip the end-of-unit flag if necessary
	if (level[0] == '*')
		memmove (level, level + 1, strlen (level + 1) + 1);	// the strings overlap

	state = SV_MapState (level);

	if (!sv.loadgame && (sv.state == ss_dead || SV_GameLoaded () != (state == ss_game)))
		SV_InitGame (state != ss_game);

	SCR_BeginLoadingPlaque ();			// for local system
	SV_BroadcastCommand ("changing\n");
	if (state == ss_game)
		SV_SendClientMessages ();
	SV_SpawnServer (level, spawnpoint, state, attractloop, loadgame);
	if (state == ss_game)
		Cbuf_CopyToDefer ();

	SV_BroadcastCommand ("reconnect\n");
}


/*
================
SV_CopyConfigstrings

Copies the configstring table of the server running in this process into dest: what the client playing on it (single
player) takes in place of the configstrings one by one. False when no server runs.
================
*/
qboolean SV_CopyConfigstrings (char dest[MAX_CONFIGSTRINGS][MAX_QPATH])
{
	if (sv.state == ss_dead)
		return false;
	memcpy (dest, sv.configstrings, sizeof(sv.configstrings));
	return true;
}
