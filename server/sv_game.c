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
#include <limits.h>

#include "server.h"
#include "../game/kp_object_bounds.h"
#include "../qcommon/movelevel.h"
#include "../qcommon/msg_tent.h"

game_export_t	*ge;


void PF_ClearObjectBoundsCached (void)
{
  sv.num_objectbounds = 0;
}

void *SV_LevelRealloc (void *block, size_t bytes)
{
	return realloc (block, bytes);
}

// the cache's entry for a file, or, for one it does not hold yet, the next free entry after the others (the cache grows by
// doubling). NULL when the memory cannot be had
static sv_objectbounds_t *SV_ObjectBoundsSlot (const char *name)
{
	sv_objectbounds_t	*cache;
	int					i, max;

	for (i = 0; i < sv.num_objectbounds; i++)
		if (!strcmp (name, sv.objectbounds[i].name))
			return &sv.objectbounds[i];
	if (sv.num_objectbounds >= sv.max_objectbounds)
	{
		if (sv.max_objectbounds > INT_MAX / 2)
			return NULL;
		max = sv.max_objectbounds ? sv.max_objectbounds * 2 : 256;
		cache = SV_LevelRealloc (sv.objectbounds, (size_t)max * sizeof(*cache));
		if (!cache)
			return NULL;
		memset (cache + sv.max_objectbounds, 0, (size_t)(max - sv.max_objectbounds) * sizeof(*cache));
		sv.objectbounds = cache;
		sv.max_objectbounds = max;
	}
	return &sv.objectbounds[sv.num_objectbounds];
}

/*
================
SV_MDXObjectCount

Reads the MDX header of a file of len bytes into hdr and returns how many sub-objects PF_GetObjectBounds copies the
boxes of (the first MAX_MODELPART_OBJECTS), or -1 when the file does not hold the header or those boxes.
================
*/
static int SV_MDXObjectCount (const byte *buf, int len, dmdx_t *hdr)
{
	int		i, n;

	if (len < (int)sizeof(dmdx_t))
		return -1;
	for (i = 0; i < (int)(sizeof(dmdx_t) / 4); i++)
		((int *)hdr)[i] = LittleLong (((const int *)buf)[i]);

	n = hdr->num_subobjects < MAX_MODELPART_OBJECTS ? hdr->num_subobjects : MAX_MODELPART_OBJECTS;
	if (n < 0 || (n > 0 && (hdr->num_frames < 0 || hdr->ofs_bboxframes < 0
		|| hdr->ofs_bboxframes + (int64_t)n * hdr->num_frames * (int)sizeof(dmdxbbox_t) > len)))
		return -1;
	return n;
}

void __cdecl PF_GetObjectBounds (char *mdx_filename, model_part_t *model_part)
{
	sv_objectbounds_t	*slot;
	byte	*srck;
	void	*buf;
	int		i8;
	byte	*datak;
	void	**bounds;
	int		*numbounds;
	dmdx_t	hdr;
	int		len, nobjects;
	void	*memj;

	slot = SV_ObjectBoundsSlot (mdx_filename);
	if (!slot)
	{
		Com_Printf ("MDX_GetObjectBounds: Out of memory, unable to load object-bounds\n\n");
		return;
	}
	if (slot < sv.objectbounds + sv.num_objectbounds)		// a file the cache holds
	{
		if (slot->refused)
			return;
		memcpy (model_part->object_bounds, slot->index, 0x20);
		model_part->objectbounds_filename = Z_TagMalloc (strlen (mdx_filename) + 1, 0x2fe);
		strcpy (model_part->objectbounds_filename, mdx_filename);
		return;
	}

	if (strlen (mdx_filename) >= MAX_QPATH)
	{
		Com_Printf ("MDX_GetObjectBounds: MDX file name \"%s\" is too long\nUsing simple collision detection.\n\n", mdx_filename);
		return;
	}

	strcpy (slot->name, mdx_filename);
	len = FS_LoadFile (mdx_filename, &buf);
	if (!buf)
	{
		Com_Printf ("MDX_GetObjectBounds: Unable to find MDX file \"%s\"\nUsing simple collision detection.\n\n", mdx_filename);
		slot->refused = true;
		sv.num_objectbounds++;
		return;
	}

	numbounds = ge->GetNumObjectBounds ();
	bounds = ge->GetObjectBoundsPointer ();
	datak = buf;
	nobjects = SV_MDXObjectCount (buf, len, &hdr);
	if (nobjects < 0)
	{
		Com_Printf ("MDX_GetObjectBounds: MDX file \"%s\" is damaged\nUsing simple collision detection.\n\n", mdx_filename);
		FS_FreeFile (buf);
		slot->refused = true;
		sv.num_objectbounds++;
		return;
	}

	for (i8 = 0; i8 < 8; i8++)
		model_part->object_bounds[i8] = 0;

	if (*numbounds < 0 || *numbounds > MAX_OBJECTBOUNDS)
	{
		Com_Printf ("MDX_GetObjectBounds: Out of ObjectBounds items\n\n");
		FS_FreeFile (buf);
		return;
	}

	slot->refused = false;
	memset (slot->index, 0, 0x20);
	// the original game loops over every sub-object, but the cache's index and model_part->object_bounds hold
	// MAX_MODELPART_OBJECTS (8) entries and the game's bounds array MAX_OBJECTBOUNDS; models/props/truck/1st.mdx and
	// last.mdx have 25 sub-objects, which overflowed both. Keep the first 8 (the only ones the 8-bit part masks can
	// address).
	if (hdr.num_subobjects > MAX_MODELPART_OBJECTS)
		Com_DPrintf ("MDX_GetObjectBounds: %s has %i sub-objects, using the first %i\n", mdx_filename, hdr.num_subobjects, MAX_MODELPART_OBJECTS);
	for (i8 = 0; i8 < nobjects && *numbounds < MAX_OBJECTBOUNDS; i8++)
	{
		memj = Z_TagMalloc (hdr.num_frames * (int)sizeof(dmdxbbox_t), 0x2fe);
		srck = datak + hdr.ofs_bboxframes + i8 * hdr.num_frames * sizeof(dmdxbbox_t);
		memcpy (memj, srck, hdr.num_frames * sizeof(dmdxbbox_t));
		bounds[*numbounds] = memj;
		sv.objectbounds_frames[*numbounds] = hdr.num_frames;
		model_part->object_bounds[i8] = *numbounds + 1;
		slot->index[i8] = model_part->object_bounds[i8];
		(*numbounds)++;
	}

	model_part->objectbounds_filename = Z_TagMalloc (strlen (mdx_filename) + 1, 0x2fe);
	strcpy (model_part->objectbounds_filename, mdx_filename);
	sv.num_objectbounds++;
	FS_FreeFile (buf);
}

/*
================
SV_ObjectBoundsFrameCount

FrameCount of KP_DRAFT_OBJECT_BOUNDS_1 (game/kp_object_bounds.h): the boxes in the block PF_GetObjectBounds gave the
game under slot (an object_bounds value, the array index plus one) during this map, or 0
================
*/
static int32_t KP_EXT_CALL SV_ObjectBoundsFrameCount (int32_t slot)
{
	if (slot < 1 || slot > MAX_OBJECTBOUNDS)
		return 0;
	return sv.objectbounds_frames[slot - 1];
}

static const kp_object_bounds_draft1_t	objectbounds_table = { SV_ObjectBoundsFrameCount };

void SV_ObjectBoundsRegister (void)
{
	SV_RegisterExtension (KP_OBJECT_BOUNDS_DRAFT1, &objectbounds_table);
}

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

	SV_ClientUnit (client, &sv.multicast, reliable, NULL);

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
=================
PF_setmodel

Also sets mins and maxs for inline bmodels
=================
*/
void PF_setmodel (edict_t *ent, char *name)
{
	int		i;
	cmodel_t	*mod;

	if (!name)
		Com_Error (ERR_DROP, "PF_setmodel: NULL");

	i = SV_ModelIndex (name);
		
//	ent->model = name;
	ent->s.modelindex = i;

// if it is an inline model, get the size information for it
	if (name[0] == '*')
	{
		mod = CM_InlineModel (name);
		VectorCopy (mod->mins, ent->mins);
		VectorCopy (mod->maxs, ent->maxs);
		SV_LinkEdict (ent);
	}

}

/*
===============
PF_Configstring

===============
*/
// true when index is one of model index 255's two strings and the level has wide tables: they stay empty, and the game is
// warned when it tried to set a value
static qboolean PF_ReservedString (int index, const char *val)
{
	if ((index != CS_MODELS + RT_PLAYER_MODEL && index != CS_MODELSKINS + RT_PLAYER_MODEL)
		|| SV_TableHolds (RT_MODELS, RT_PLAYER_MODEL))
		return false;
	if (val && val[0])
		Com_Printf ("WARNING: configstring %i not set: model index 255 is reserved on a level with wide tables\n", index);
	return true;
}

void PF_Configstring (int index, char *val)
{
	int		max;
	int		len;

	if (index < 0 || index >= MAX_CONFIGSTRINGS)
		Com_Error (ERR_DROP, "configstring: bad index %i\n", index);
	if (PF_ReservedString (index, val))
		return;

	if (!val)
		val = "";
	len = (int)strlen (val);

	// a string fits its own slot; the status bar may run on through the slots up to the air acceleration setting
	max = MAX_QPATH;
	if (index == CS_STATUSBAR)
	{
		max = MSG_ConfigstringRoom (CS_STATUSBAR);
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
		SV_SendConfigstring (index, val);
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


/*
=================
PF_inPVS

Also checks portalareas so that doors block sight
=================
*/
qboolean PF_inPVS (vec3_t p1, vec3_t p2)
{
	int		leafnum;
	int		cluster;
	int		area1, area2;
	byte	*mask;

	leafnum = CM_PointLeafnum (p1);
	cluster = CM_LeafCluster (leafnum);
	area1 = CM_LeafArea (leafnum);
	mask = CM_ClusterPVS (cluster);

	leafnum = CM_PointLeafnum (p2);
	cluster = CM_LeafCluster (leafnum);
	area2 = CM_LeafArea (leafnum);
	if ( mask && (cluster == -1 || !(mask[cluster>>3] & (1<<(cluster&7)) ) ) )
		return false;
	if (!CM_AreasConnected (area1, area2))
		return false;		// a door blocks sight
	return true;
}


/*
=================
PF_inPHS

Also checks portalareas so that doors block sound
=================
*/
qboolean PF_inPHS (vec3_t p1, vec3_t p2)
{
	int		leafnum;
	int		cluster;
	int		area1, area2;
	byte	*mask;

	leafnum = CM_PointLeafnum (p1);
	cluster = CM_LeafCluster (leafnum);
	area1 = CM_LeafArea (leafnum);
	mask = CM_ClusterPHS (cluster);

	leafnum = CM_PointLeafnum (p2);
	cluster = CM_LeafCluster (leafnum);
	area2 = CM_LeafArea (leafnum);
	if ( mask && (cluster == -1 || !(mask[cluster>>3] & (1<<(cluster&7)) ) ) )
		return false;		// more than one bounce away
	if (!CM_AreasConnected (area1, area2))
		return false;		// a door blocks hearing

	return true;
}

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
	Movelevel_ServerStop ();
	if (!ge)
		return;
	SV_GameExtensionsShutdown ();
	SV_MoveWideShutdown ();
	SV_WideTablesShutdown ();
	SV_EntityShutdown ();
	ge->Shutdown ();
	SV_GameFileRelease ();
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

Loads and starts the game library for a new map, refusing one that allows more than MAX_EDICTS entities; nogame is for
a cinematic, a demo or a picture, which need no game library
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
	import.Pmove = Movelevel_ServerStart (sv_movement->string, SV_MoveShapeTrace);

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

	// refuse a game that allows more entities than the server's baseline table and the network protocol hold
	if (ge->max_edicts > MAX_EDICTS)
		Com_Error (ERR_DROP, "game allows %i entities, more than the protocol's %i (lower maxentities)",
			ge->max_edicts, MAX_EDICTS);

	// kpded2's game features (game/game.h): the game sets g_features in its Init to the bits it uses
	svs.game_features = (int)g_features->value & SV_FEATURES;
	if (svs.game_features)
		Com_Printf ("Game features:%s%s%s%s%s\n",
			svs.game_features & GMF_CLIENTPOV ? " pov" : "", svs.game_features & GMF_WANT_ALL_DISCONNECTS ? " all-disconnects" : "",
			svs.game_features & GMF_CLIENTTEAM ? " team" : "", svs.game_features & GMF_CLIENTNOENTS ? " no-entities" : "",
			svs.game_features & GMF_VARIABLE_FPS ? " variable-fps" : "");
	if ((int)g_features->value & ~SV_FEATURES)
		Com_Printf ("Game features not supported by this server: %i\n", (int)g_features->value & ~SV_FEATURES);
}

