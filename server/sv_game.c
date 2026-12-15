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
// sv_game.c -- interface to the game dll

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "server.h"

game_export_t	*ge;


void PF_StopRender (void)
{
  scr_stoprender = 1;
}


/*
===============
PF_Unicast

Sends the contents of the mutlicast buffer to a single client
===============
*/
void PF_Unicast (edict_t *ent, qboolean reliable)
{
	int		p;
	client_t	*client;

	if (!ent)
		return;

	p = NUM_FOR_EDICT(ent);
	if (p < 1 || p > maxclients->value)
		return;

	client = svs.clients + (p-1);

	// Kingpin: a layout message that would overflow the reliable buffer is dropped
	if (reliable && sv.multicast.data[0] == svc_layout
		&& client->netchan.message.cursize + sv.multicast.cursize > client->netchan.message.maxsize - 100)
	{
		SZ_Clear (&sv.multicast);
		return;
	}

	if (reliable)
		SZ_Write (&client->netchan.message, sv.multicast.data, sv.multicast.cursize);
	else
		SZ_Write (&client->datagram, sv.multicast.data, sv.multicast.cursize);

	SZ_Clear (&sv.multicast);
}


/*
===============
PF_dprintf

Debug print to server console
===============
*/
void PF_dprintf (char *fmt, ...)
{
	char		msg[1024];
	va_list		argptr;
	
	va_start (argptr,fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr);
	va_end (argptr);

	// the game's debug prints are the server's area. On a dedicated server they are what the admin reads
	// (info); in a game the player hosts ("0 entities inhibited", "X connected") they are debug detail. Warnings stay warnings.
	{
		int	level = Com_PrintLevel (msg);

		if (level == LL_INFO && !(dedicated && dedicated->value))
			level = LL_DEBUG;
		Com_PrintText (LA_SERVER, level, 0, msg);
	}
}


/*
===============
PF_cprintf

Print to a single client
===============
*/
void PF_cprintf (edict_t *ent, int level, char *fmt, ...)
{
	char		msg[1024];
	va_list		argptr;
	int			n;

	if (ent)
	{
		n = NUM_FOR_EDICT(ent);
		if (n < 1 || n > maxclients->value)
			Com_Error (ERR_DROP, "cprintf to a non-client");
	}

	va_start (argptr,fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr);
	va_end (argptr);

	if (ent)
		SV_ClientPrintf (svs.clients+(n-1), level, "%s", msg);
	else
		Com_PrintText (LA_SERVER, Com_PrintLevel (msg), 0, msg);
}


/*
===============
PF_centerprintf

centerprint to a single client
===============
*/
void PF_centerprintf (edict_t *ent, char *fmt, ...)
{
	char		msg[1024];
	va_list		argptr;
	int			n;
	
	n = NUM_FOR_EDICT(ent);
	if (n < 1 || n > maxclients->value)
		return;	// Com_Error (ERR_DROP, "centerprintf to a non-client");

	va_start (argptr,fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr);
	va_end (argptr);

	MSG_WriteByte (&sv.multicast,svc_centerprint);
	MSG_WriteString (&sv.multicast,msg);
	PF_Unicast (ent, true);
}


/*
===============
PF_error

Abort the server with a game error
===============
*/
void PF_error (char *fmt, ...)
{
	char		msg[1024];
	va_list		argptr;
	
	va_start (argptr,fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr);
	va_end (argptr);

	Com_Error (ERR_DROP, "Game Error: %s", msg);
}


/*
===============
PF_Configstring

===============
*/
void PF_Configstring (int index, char *val)
{
	int		max;
	int		len;

	if (index < 0 || index >= MAX_CONFIGSTRINGS)
		Com_Error (ERR_DROP, "configstring: bad index %i\n", index);

	if (!val)
		val = "";
	len = (int)strlen (val);

	// a string fits its own slot; the status bar may run on through the slots up to the air acceleration setting
	max = MAX_QPATH;
	if (index == CS_STATUSBAR)
	{
		max = (CS_AIRACCEL - CS_STATUSBAR) * MAX_QPATH;
		if (len > SV_MAX_CONFIGSTRING)
		{
			Com_Printf ("WARNING: configstring %i of %i characters not set: a message holds at most %i\n", index, len,
				SV_MAX_CONFIGSTRING);
			return;
		}
	}

	if (len >= max)
	{
		Com_Printf ("WARNING: configstring %i cut to %i characters\n", index, max - 1);
		memcpy (sv.configstrings[index], val, max - 1);
		sv.configstrings[index][max - 1] = 0;
		val = sv.configstrings[index];
	}
	else
		strcpy (sv.configstrings[index], val);

	if (sv.state != ss_loading)
	{	// send the update to everyone
		SZ_Clear (&sv.multicast);
		MSG_WriteChar (&sv.multicast, svc_configstring);
		MSG_WriteShort (&sv.multicast, index);
		MSG_WriteString (&sv.multicast, val);

		SV_Multicast (vec3_origin, MULTICAST_ALL_R);
	}
}



void PF_WriteChar (int c) {MSG_WriteChar (&sv.multicast, c);}
void PF_WriteByte (int c) {MSG_WriteByte (&sv.multicast, c);}
void PF_WriteShort (int c) {MSG_WriteShort (&sv.multicast, c);}
void PF_WriteLong (int c) {MSG_WriteLong (&sv.multicast, c);}
void PF_WriteFloat (float f) {MSG_WriteFloat (&sv.multicast, f);}
void PF_WriteString (char *s) {MSG_WriteString (&sv.multicast, s);}
void PF_WritePos (vec3_t pos) {MSG_WritePos (&sv.multicast, pos);}
void PF_WriteDir (vec3_t dir) {MSG_WriteDir (&sv.multicast, dir);}
void PF_WriteAngle (float f) {MSG_WriteAngle (&sv.multicast, f);}


void PF_StartSound (edict_t *entity, int channel, int sound_num, float volume,
    float attenuation, float timeofs)
{
	if (!entity)
		return;
	SV_StartSound (NULL, entity, channel, sound_num, volume, attenuation, timeofs);
}

//==============================================

/*
===============================================================================

NO GAME

A cinematic, a demo or a picture runs without the game library. The server then uses no_game: a game with no entities
whose slots do nothing. Its edicts are the clients' (with a zeroed client structure each, which is what a status reply
reads of a player). The three Kingpin slots stay empty: only the game's own calls into the server use them.

===============================================================================
*/
static void NoGame_Nothing (void)
{
}

static void NoGame_Shutdown (void)
{
	Z_Free (ge->edicts->client);
	Z_Free (ge->edicts);
}

static void NoGame_SpawnEntities (char *mapname, char *entstring, char *spawnpoint)
{
}

static void NoGame_WriteGame (char *filename, qboolean autosave)
{
}

static void NoGame_File (char *filename)
{
}

static qboolean NoGame_ClientConnect (edict_t *ent, char *userinfo)
{
	return true;
}

static void NoGame_Client (edict_t *ent)
{
}

static void NoGame_ClientUserinfoChanged (edict_t *ent, char *userinfo)
{
}

static void NoGame_ClientThink (edict_t *ent, usercmd_t *cmd)
{
}

static game_export_t	no_game =
{
	.apiversion = GAME_API_VERSION,
	.Init = NoGame_Nothing,
	.Shutdown = NoGame_Shutdown,
	.SpawnEntities = NoGame_SpawnEntities,
	.WriteGame = NoGame_WriteGame,
	.ReadGame = NoGame_File,
	.WriteLevel = NoGame_File,
	.ReadLevel = NoGame_File,
	.ClientConnect = NoGame_ClientConnect,
	.ClientBegin = NoGame_Client,
	.ClientUserinfoChanged = NoGame_ClientUserinfoChanged,
	.ClientDisconnect = NoGame_Client,
	.ClientCommand = NoGame_Client,
	.ClientThink = NoGame_ClientThink,
	.RunFrame = NoGame_Nothing,
	.ServerCommand = NoGame_Nothing,
	.edict_size = sizeof(edict_t)
};

static void SV_InitNoGame (void)
{
	int			i, n = (int)maxclients->value + 1;		// the world, then one edict for each client
	gclient_t	*clients = Z_Malloc (n * sizeof(gclient_t));

	no_game.num_edicts = no_game.max_edicts = n;
	no_game.edicts = Z_Malloc (n * sizeof(edict_t));
	ge = &no_game;
	for (i = 0; i < n; i++)
		EDICT_NUM(i)->client = &clients[i];
}

/*
===============
SV_GameLoaded

True when the game library is running (not the no_game of a cinematic, a demo or a picture).
===============
*/
qboolean SV_GameLoaded (void)
{
	return ge && ge != &no_game;
}

/*
===============
SV_ShutdownGameProgs

Called when either the entire server is being killed, or
it is changing to a different game directory.
===============
*/
void SV_ShutdownGameProgs (void)
{
	if (!ge)
		return;
	SV_GameExtensionsShutdown ();	// the module's table is gone from the moment Shutdown is called (KP-RFC 0001, Section 5)
	ge->Shutdown ();
	SV_FileServiceRelease ();		// the buffers the module did not free (also after an ERR_DROP)
	if (ge != &no_game)
		Sys_UnloadGame ();
	ge = NULL;
	svs.game_features = 0;
	Cvar_ForceSet ("g_features", "0");
	Cvar_ForceSet ("g_idle", "0");
}

/*
===============
SV_InitGameProgs

Init the game subsystem for a new map
===============
*/
/*
===============
SV_InitGameProgs

Init the game subsystem for a new map; nogame is for a cinematic, a demo or a picture, which need no game library
===============
*/
void SV_InitGameProgs (qboolean nogame)
{
	game_import_t	import;

	// unload anything we have now
	if (ge)
		SV_ShutdownGameProgs ();

	if (nogame)
	{
		SV_InitNoGame ();
		return;
	}

	// load a new game dll
	import.multicast = SV_Multicast;
	import.unicast = PF_Unicast;
	import.bprintf = SV_BroadcastPrintf;
	import.dprintf = PF_dprintf;
	import.cprintf = PF_cprintf;
	import.centerprintf = PF_centerprintf;
	import.error = PF_error;

	import.linkentity = SV_LinkEdict;
	import.unlinkentity = SV_UnlinkEdict;
	import.BoxEdicts = SV_AreaEdicts;
	import.trace = SV_Trace;
	import.pointcontents = SV_PointContents;
	import.setmodel = PF_setmodel;
	import.inPVS = PF_inPVS;
	import.inPHS = PF_inPHS;
	import.Pmove = Pmove;

	import.modelindex = SV_ModelIndex;
	import.soundindex = SV_SoundIndex;
	import.imageindex = SV_ImageIndex;
	import.skinindex = SV_SkinIndex;

	import.configstring = PF_Configstring;
	import.sound = PF_StartSound;
	import.positioned_sound = SV_StartSound;

	import.WriteChar = PF_WriteChar;
	import.WriteByte = PF_WriteByte;
	import.WriteShort = PF_WriteShort;
	import.WriteLong = PF_WriteLong;
	import.WriteFloat = PF_WriteFloat;
	import.WriteString = PF_WriteString;
	import.WritePosition = PF_WritePos;
	import.WriteDir = PF_WriteDir;
	import.WriteAngle = PF_WriteAngle;

	import.TagMalloc = Z_TagMalloc;
	import.TagFree = Z_Free;
	import.FreeTags = Z_FreeTags;

	import.cvar = Cvar_Get;
	import.cvar_set = Cvar_Set;
	import.cvar_forceset = Cvar_ForceSet;

	import.argc = Cmd_Argc;
	import.argv = Cmd_Argv;
	import.args = Cmd_Args;
	import.AddCommandString = Cbuf_AddText;

	import.DebugGraph = SCR_DebugGraph;
	import.SetAreaPortalState = CM_SetAreaPortalState;
	import.AreasConnected = CM_AreasConnected;

	import.GetObjectBounds = PF_GetObjectBounds;
	import.ClearObjectBoundsCached = PF_ClearObjectBoundsCached;
	import.StopRender = PF_StopRender;
	import.SaveCurrentGame = PF_SaveCurrentGame;

	ge = Sys_GetGameAPI (&import);

	if (!ge)
		Com_Error (ERR_DROP, "failed to load game DLL");
	if (ge->apiversion != GAME_API_VERSION)
		Com_Error (ERR_DROP, "game is version %i, not %i", ge->apiversion,
		GAME_API_VERSION);

	SV_GameExtensionsInit ();

	Cvar_ForceSet ("g_features", "0");
	ge->Init ();

	// kpded2's game-feature extensions (server.h): the game sets g_features in its Init to the bits it uses
	svs.game_features = (int)g_features->value & SV_FEATURES;
	if (svs.game_features)
		Com_Printf ("Game features:%s%s%s%s\n",
			svs.game_features & GMF_CLIENTPOV ? " pov" : "", svs.game_features & GMF_WANT_ALL_DISCONNECTS ? " all-disconnects" : "",
			svs.game_features & GMF_CLIENTTEAM ? " team" : "", svs.game_features & GMF_CLIENTNOENTS ? " no-entities" : "");
	if ((int)g_features->value & ~SV_FEATURES)
		Com_Printf ("Game features not supported by this server: %i\n", (int)g_features->value & ~SV_FEATURES);
}

