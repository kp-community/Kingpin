/*
Copyright (C) 2026 The Community Kingpin contributors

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

// sv_gamehost.c -- a 32-bit game library played by the 64-bit engine: the engine's end of the game host (sv_gamehost.h)

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "sv_gamehost.h"

extern qboolean	portalopen[MAX_MAP_AREAPORTALS];	// cmodel.c

// a cvar the game has asked for, as the host last saw it
typedef struct
{
	cvar_t		*var;
	char		*string;
	char		*latched_string;
	int			flags;
	qboolean	modified;
	float		value;
} ghcvar_t;

#define	MAX_HOSTED_CVARS	1024

static qboolean	gh_newframe;		// no call yet in this frame of the main loop

static struct
{
	qboolean		loaded;
	qboolean		lost;			// the host is gone
	qboolean		waiting;		// the host is inside a call, waiting for a reply
	game_import_t	import;
	game_export_t	export;
	ghmsg_t			out, in;

	edict_t			edicts[MAX_EDICTS];
	gclient_t		clients[MAX_EDICTS];	// the edict's client structure, where it has one
	edict_t			host_edicts[MAX_EDICTS];	// the edicts and the clients as the host has them
	gclient_t		host_clients[MAX_EDICTS];

	int				numcvars;
	ghcvar_t		cvars[MAX_HOSTED_CVARS];
} gh;

/*
========================================================================

WHAT THE ENGINE CHANGED, FOR THE HOST

========================================================================
*/

// what the engine writes in an edict and its client
static void GH_PutWrites (void)
{
	edict_t		*ent, *host;
	gclient_t	*client, *hostclient;
	int			i;

	for (i=0 ; i<gh.export.num_edicts ; i++)
	{
		ent = &gh.edicts[i];
		host = &gh.host_edicts[i];
		client = &gh.clients[i];
		hostclient = &gh.host_clients[i];
		if (ent->s.number == host->s.number && ent->s.event == host->s.event
			&& VectorCompare (ent->s.old_origin, host->s.old_origin) && ent->inuse == host->inuse
			&& client->ping == hostclient->ping)
			continue;
		host->s.number = ent->s.number;
		host->s.event = ent->s.event;
		VectorCopy (ent->s.old_origin, host->s.old_origin);
		host->inuse = ent->inuse;
		hostclient->ping = client->ping;

		GH_PutInt (&gh.out, i);
		GH_PutInt (&gh.out, ent->s.number);
		GH_PutInt (&gh.out, ent->s.event);
		GH_PutData (&gh.out, ent->s.old_origin, sizeof(ent->s.old_origin));
		GH_PutInt (&gh.out, ent->inuse);
		GH_PutInt (&gh.out, client->ping);
	}
	GH_PutInt (&gh.out, -1);
}

// warns once for each word in which the engine's copy differs from the host's
static void GH_CheckCopy (int n, const char *type, const void *engine, const void *host, int size, byte *warned)
{
	const byte	*e = engine, *h = host;
	int			i;

	if (!memcmp (engine, host, size))
		return;
	for (i=0 ; i<size ; i+=sizeof(int))
	{
		if (!memcmp (e + i, h + i, sizeof(int)) || warned[i])
			continue;
		warned[i] = true;
		KPLOG (LA_SERVER, LL_WARN, "gamehost.unsent", "edict=%i struct=%s offset=%i", n, type, i);
	}
}

// what the engine wrote in edicts first to last - 1 and does not send to the host
static void GH_CheckWrites (int first, int last)
{
	static byte	warned_edict[sizeof(edict_t)];
	static byte	warned_client[sizeof(gclient_t)];
	int			i;

	for (i=first ; i<last && i<gh.export.num_edicts ; i++)
	{
		GH_CheckCopy (i, "edict_t", &gh.edicts[i], &gh.host_edicts[i], sizeof(edict_t), warned_edict);
		GH_CheckCopy (i, "gclient_t", &gh.clients[i], &gh.host_clients[i], sizeof(gclient_t), warned_client);
	}
}

static qboolean GH_SameString (const char *a, const char *b)
{
	return a && b ? !strcmp (a, b) : a == b;
}

static void GH_KeepString (char **copy, char *s)
{
	if (GH_SameString (*copy, s))
		return;
	if (*copy)
		Z_Free (*copy);
	*copy = s ? CopyString (s) : NULL;
}

static void GH_PutCvars (void)
{
	ghcvar_t	*c;
	cvar_t		*var;
	int			i;

	for (i=0, c=gh.cvars ; i<gh.numcvars ; i++, c++)
	{
		var = c->var;
		if (c->string && !strcmp (c->string, var->string) && GH_SameString (c->latched_string, var->latched_string)
			&& c->flags == var->flags && c->modified == var->modified && c->value == var->value)
			continue;
		GH_KeepString (&c->string, var->string);
		GH_KeepString (&c->latched_string, var->latched_string);
		c->flags = var->flags;
		c->modified = var->modified;
		c->value = var->value;

		GH_PutInt (&gh.out, i);
		GH_PutString (&gh.out, var->name);
		GH_PutString (&gh.out, var->string);
		GH_PutString (&gh.out, var->latched_string);
		GH_PutInt (&gh.out, var->flags);
		GH_PutInt (&gh.out, var->modified);
		GH_PutFloat (&gh.out, var->value);
	}
	GH_PutInt (&gh.out, -1);
}

// the number the host knows the cvar by, -1 for none
static int GH_CvarNum (cvar_t *var)
{
	int		i;

	if (!var)
		return -1;
	for (i=0 ; i<gh.numcvars ; i++)
		if (gh.cvars[i].var == var)
			return i;
	if (gh.numcvars == MAX_HOSTED_CVARS)
		Com_Error (ERR_DROP, "Game host: more than %i cvars", MAX_HOSTED_CVARS);
	gh.cvars[gh.numcvars++].var = var;
	return i;
}

/*
========================================================================

THE HOST'S MESSAGES

========================================================================
*/

static int GH_GetEdictNum (void)
{
	int		n = GH_GetInt (&gh.in);

	if (n < -1 || n >= MAX_EDICTS)
		Com_Error (ERR_FATAL, "Game host: bad edict number %i", n);
	return n;
}

static edict_t *GH_GetEdictPointer (void)
{
	int		n = GH_GetEdictNum ();

	return n < 0 ? NULL : &gh.edicts[n];
}

static void GH_ReadNumEdicts (void)
{
	gh.export.num_edicts = GH_GetInt (&gh.in);
	gh.export.max_edicts = GH_GetInt (&gh.in);
	if (gh.export.max_edicts < 0 || gh.export.max_edicts > MAX_EDICTS
		|| gh.export.num_edicts < 0 || gh.export.num_edicts > gh.export.max_edicts)
		Com_Error (ERR_FATAL, "Game host: %i of %i edicts", gh.export.num_edicts, gh.export.max_edicts);
}

static void GH_ReadEdict (void)
{
	int		n = GH_GetEdictNum ();
	edict_t	*ent;

	if (n < 0)
		Com_Error (ERR_FATAL, "Game host: damaged message");
	ent = &gh.edicts[n];
	ent->owner = GH_GetEdictPointer ();
	ent->client = GH_GetInt (&gh.in) ? &gh.clients[n] : NULL;
	GH_GetEdict (&gh.in, ent);
	if (ent->client)
		GH_GetClient (&gh.in, ent->client);
	gh.host_edicts[n] = *ent;
	gh.host_clients[n] = gh.clients[n];
}

static void GH_ReadCvar (void)
{
	int			n = GH_GetInt (&gh.in);
	ghcvar_t	*c;

	if (n < 0 || n >= gh.numcvars)
		Com_Error (ERR_FATAL, "Game host: bad cvar number %i", n);
	c = &gh.cvars[n];
	c->modified = c->var->modified = GH_GetInt (&gh.in);
	c->value = c->var->value = GH_GetFloat (&gh.in);
}

// runs the queued operations of the message
static void GH_RunOperations (void)
{
	ghmsg_t	*in = &gh.in;
	edict_t	*ent;
	vec3_t	org;
	float	*v, volume, attenuation, timeofs;
	int		op, i, j;

	while ((op = GH_GetInt (in)) != GH_OP_END)
	{
		switch (op)
		{
		case GH_OP_NUMEDICTS:
			GH_ReadNumEdicts ();
			break;
		case GH_OP_EDICT:
			GH_ReadEdict ();
			break;
		case GH_OP_CVAR:
			GH_ReadCvar ();
			break;

		case GH_OP_PRINTF:
			i = GH_GetInt (in);
			Com_PrintfArea (i, "%s", GH_GetString (in));
			break;
		case GH_OP_DPRINTF:
			i = GH_GetInt (in);
			Com_DPrintfArea (i, "%s", GH_GetString (in));
			break;
		case GH_OP_GAME_BPRINTF:
			i = GH_GetInt (in);
			gh.import.bprintf (i, "%s", GH_GetString (in));
			break;
		case GH_OP_GAME_DPRINTF:
			gh.import.dprintf ("%s", GH_GetString (in));
			break;
		case GH_OP_GAME_CPRINTF:
			ent = GH_GetEdictPointer ();
			i = GH_GetInt (in);
			gh.import.cprintf (ent, i, "%s", GH_GetString (in));
			break;
		case GH_OP_GAME_CENTERPRINTF:
			ent = GH_GetEdictPointer ();
			gh.import.centerprintf (ent, "%s", GH_GetString (in));
			break;

		case GH_OP_SOUND:
		case GH_OP_POSITIONED_SOUND:
			v = GH_GetVector (in, org);
			ent = GH_GetEdictPointer ();
			i = GH_GetInt (in);
			j = GH_GetInt (in);
			volume = GH_GetFloat (in);
			attenuation = GH_GetFloat (in);
			timeofs = GH_GetFloat (in);
			if (op == GH_OP_SOUND)
				gh.import.sound (ent, i, j, volume, attenuation, timeofs);
			else
				gh.import.positioned_sound (v, ent, i, j, volume, attenuation, timeofs);
			break;

		case GH_OP_CONFIGSTRING:
			i = GH_GetInt (in);
			gh.import.configstring (i, GH_GetString (in));
			break;
		case GH_OP_AREAPORTAL:
			i = GH_GetInt (in);
			gh.import.SetAreaPortalState (i, GH_GetInt (in));
			break;

		case GH_OP_MULTICAST:
			v = GH_GetVector (in, org);
			gh.import.multicast (v, GH_GetInt (in));
			break;
		case GH_OP_UNICAST:
			ent = GH_GetEdictPointer ();
			gh.import.unicast (ent, GH_GetInt (in));
			break;
		case GH_OP_WRITECHAR:
			gh.import.WriteChar (GH_GetInt (in));
			break;
		case GH_OP_WRITEBYTE:
			gh.import.WriteByte (GH_GetInt (in));
			break;
		case GH_OP_WRITESHORT:
			gh.import.WriteShort (GH_GetInt (in));
			break;
		case GH_OP_WRITELONG:
			gh.import.WriteLong (GH_GetInt (in));
			break;
		case GH_OP_WRITEFLOAT:
			gh.import.WriteFloat (GH_GetFloat (in));
			break;
		case GH_OP_WRITESTRING:
			gh.import.WriteString (GH_GetString (in));
			break;
		case GH_OP_WRITEPOSITION:
			gh.import.WritePosition (GH_GetVector (in, org));
			break;
		case GH_OP_WRITEDIR:
			gh.import.WriteDir (GH_GetVector (in, org));
			break;
		case GH_OP_WRITEANGLE:
			gh.import.WriteAngle (GH_GetFloat (in));
			break;

		case GH_OP_STOPRENDER:
			gh.import.StopRender ();
			break;
		case GH_OP_ADDCOMMANDSTRING:
			gh.import.AddCommandString (GH_GetString (in));
			break;
		case GH_OP_DEBUGGRAPH:
			volume = GH_GetFloat (in);
			gh.import.DebugGraph (volume, GH_GetInt (in));
			break;

		default:
			Com_Error (ERR_FATAL, "Game host: bad operation %i", op);
		}
	}
}

static void GH_SendToHost (ghkind_t kind)
{
	if (GH_Send (&gh.out, kind))
		return;
	gh.lost = true;
	Com_Error (ERR_DROP, "The game host has stopped");
}

static void GH_LoadFile (char *name)
{
	void	*data;
	int		length = FS_LoadFile (name, &data);

	GH_PutInt (&gh.out, data ? length : -1);
	if (!data)
		return;
	GH_PutData (&gh.out, data, length);
	FS_FreeFile (data);
}

static void GH_AnswerRequest (void)
{
	ghmsg_t	*in = &gh.in, *out = &gh.out;
	char	*name, *value;
	int		request = GH_GetInt (in);
	int		i, result = 0;

	switch (request)
	{
	case GH_MODELINDEX:
		result = gh.import.modelindex (GH_GetString (in));
		break;
	case GH_SOUNDINDEX:
		result = gh.import.soundindex (GH_GetString (in));
		break;
	case GH_IMAGEINDEX:
		result = gh.import.imageindex (GH_GetString (in));
		break;
	case GH_SKININDEX:
		i = GH_GetInt (in);
		result = gh.import.skinindex (i, GH_GetString (in));
		break;
	case GH_CVAR:
		name = GH_GetString (in);
		value = GH_GetString (in);
		result = GH_CvarNum (gh.import.cvar (name, value, GH_GetInt (in)));
		break;
	case GH_CVAR_SET:
		name = GH_GetString (in);
		result = GH_CvarNum (gh.import.cvar_set (name, GH_GetString (in)));
		break;
	case GH_CVAR_FORCESET:
		name = GH_GetString (in);
		result = GH_CvarNum (gh.import.cvar_forceset (name, GH_GetString (in)));
		break;
	case GH_SAVECURRENTGAME:
		gh.import.SaveCurrentGame ();		// calls back into the game
		break;
	case GH_ARGS:
	case GH_LOADFILE:
		break;
	default:
		Com_Error (ERR_FATAL, "Game host: bad request %i", request);
	}

	GH_Clear (out);
	GH_PutCvars ();
	switch (request)
	{
	case GH_ARGS:
		GH_PutInt (out, gh.import.argc ());
		for (i=0 ; i<gh.import.argc () ; i++)
			GH_PutString (out, gh.import.argv (i));
		GH_PutString (out, gh.import.args ());
		break;
	case GH_LOADFILE:
		GH_LoadFile (GH_GetString (in));
		break;
	default:
		GH_PutInt (out, result);
	}
	GH_SendToHost (GH_REPLY);
}

/*
========================================================================

CALLS INTO THE GAME

GH_BeginCall, the arguments, GH_RunCall; then gh.in is at the results.

========================================================================
*/

static void GH_BeginCall (ghcall_t call)
{
	if (gh.lost)
		Com_Error (ERR_DROP, "The game host has stopped");
	GH_Clear (&gh.out);
	GH_PutCvars ();
	GH_PutWrites ();
	if (call == GH_SPAWNENTITIES || call == GH_WRITELEVEL || call == GH_READLEVEL)
		GH_CheckWrites (0, gh.export.num_edicts);
	else
		GH_CheckWrites (1, (int)maxclients->value + 1);
	GH_PutInt (&gh.out, gh_newframe);
	gh_newframe = false;
	GH_PutInt (&gh.out, sv.state);
	GH_PutInt (&gh.out, call);
}

static void GH_RunCall (void)
{
	qboolean	outer = gh.waiting;		// this call is made while the host waits for a reply (SaveCurrentGame)
	ghkind_t	kind;
	int			code;

	GH_SendToHost (GH_CALL);
	while (1)
	{
		if (!GH_Receive (&gh.in, &kind))
		{
			gh.lost = true;
			Com_Error (ERR_DROP, "The game host has stopped");
		}
		// set before the operations run: one of them may end in Com_Error, which does not come back here
		gh.waiting = kind == GH_REQUEST || (kind == GH_RETURN && outer);
		gh.lost = kind == GH_CRASH;

		GH_RunOperations ();
		if (kind == GH_RETURN)
			return;
		if (kind == GH_REQUEST)
			GH_AnswerRequest ();
		else
		{
			code = GH_GetInt (&gh.in) == ERR_FATAL ? ERR_FATAL : ERR_DROP;
			Com_Error (code, "%s", GH_GetString (&gh.in));
		}
	}
}

static void GH_SimpleCall (ghcall_t call)
{
	GH_BeginCall (call);
	GH_RunCall ();
}

static void GH_EdictCall (ghcall_t call, edict_t *ent)
{
	GH_BeginCall (call);
	GH_PutInt (&gh.out, ent - gh.edicts);
	GH_RunCall ();
}

static void GH_FileCall (ghcall_t call, char *filename)
{
	GH_BeginCall (call);
	GH_PutString (&gh.out, filename);
	GH_RunCall ();
}

static void GH_Init (void)
{
	GH_BeginCall (GH_INIT);
	GH_PutInt (&gh.out, Cvar_VariableValue ("maxclients"));
	GH_RunCall ();
}

static void GH_Shutdown (void)
{
	if (gh.lost)
		return;
	if (gh.waiting)
	{	// an error ended the engine's side of a call
		gh.waiting = false;
		GH_Clear (&gh.out);
		GH_SendToHost (GH_ABORT);
	}
	GH_SimpleCall (GH_SHUTDOWN);
}

static void GH_SpawnEntities (char *mapname, char *entstring, char *spawnpoint)
{
	// the host loads the same map and takes the entity string from it
	GH_BeginCall (GH_SPAWNENTITIES);
	GH_PutString (&gh.out, sv.configstrings[CS_MODELS+1]);
	GH_PutString (&gh.out, mapname);
	GH_PutString (&gh.out, spawnpoint);
	GH_RunCall ();
}

static void GH_WriteGame (char *filename, qboolean autosave)
{
	GH_BeginCall (GH_WRITEGAME);
	GH_PutString (&gh.out, filename);
	GH_PutInt (&gh.out, autosave);
	GH_RunCall ();
}

static void GH_ReadGame (char *filename)
{
	GH_FileCall (GH_READGAME, filename);
}

static void GH_WriteLevel (char *filename)
{
	GH_FileCall (GH_WRITELEVEL, filename);
}

static void GH_ReadLevel (char *filename)
{
	// SV_ReadLevelFile has just read the area portals
	GH_BeginCall (GH_READLEVEL);
	GH_PutString (&gh.out, filename);
	GH_PutData (&gh.out, portalopen, sizeof(portalopen));
	GH_RunCall ();
}

static void GH_UserinfoCall (ghcall_t call, edict_t *ent, char *userinfo)
{
	GH_BeginCall (call);
	GH_PutInt (&gh.out, ent - gh.edicts);
	GH_PutString (&gh.out, userinfo);
	GH_RunCall ();
	Com_sprintf (userinfo, MAX_INFO_STRING, "%s", GH_GetString (&gh.in));
}

static qboolean GH_ClientConnect (edict_t *ent, char *userinfo)
{
	GH_UserinfoCall (GH_CLIENTCONNECT, ent, userinfo);
	return GH_GetInt (&gh.in);
}

static void GH_ClientUserinfoChanged (edict_t *ent, char *userinfo)
{
	GH_UserinfoCall (GH_CLIENTUSERINFOCHANGED, ent, userinfo);
}

static void GH_ClientBegin (edict_t *ent)
{
	GH_EdictCall (GH_CLIENTBEGIN, ent);
}

static void GH_ClientDisconnect (edict_t *ent)
{
	GH_EdictCall (GH_CLIENTDISCONNECT, ent);
}

static void GH_ClientCommand (edict_t *ent)
{
	GH_EdictCall (GH_CLIENTCOMMAND, ent);
}

static void GH_ClientThink (edict_t *ent, usercmd_t *cmd)
{
	GH_BeginCall (GH_CLIENTTHINK);
	GH_PutInt (&gh.out, ent - gh.edicts);
	GH_PutData (&gh.out, cmd, sizeof(*cmd));
	GH_PutInt (&gh.out, pm_snap_nearest);	// the game's Pmove runs in the host
	GH_RunCall ();
}

static void GH_RunFrame (void)
{
	GH_SimpleCall (GH_RUNFRAME);
}

static void GH_ServerCommand (void)
{
	GH_SimpleCall (GH_SERVERCOMMAND);
}

/*
========================================================================

LOADING AND UNLOADING

========================================================================
*/

/*
=================
SV_LoadHostedGame

Starts the host and has it load the game library
=================
*/
game_export_t *SV_LoadHostedGame (const char *path, game_import_t *parms)
{
	game_export_t	*export = &gh.export;
	char			*error;

	SV_UnloadHostedGame ();		// one whose loading ended in an error
	if (!Sys_StartGameHost ())
		return NULL;
	gh.loaded = true;
	gh.import = *parms;

	GH_BeginCall (GH_LOAD);
	GH_PutInt (&gh.out, GH_VERSION);
	GH_PutInt (&gh.out, GH_StateSize ());
	GH_PutString (&gh.out, path);
	GH_RunCall ();

	error = GH_GetString (&gh.in);
	if (error)
	{
		Com_Printf ("%s: %s\n", path, error);
		SV_UnloadHostedGame ();
		return NULL;
	}
	Com_Printf ("%s is a 32-bit library: it runs in the game host, which gives it no extensions\n", path);

	export->apiversion = GH_GetInt (&gh.in);
	export->Init = GH_Init;
	export->Shutdown = GH_Shutdown;
	export->SpawnEntities = GH_SpawnEntities;
	export->WriteGame = GH_WriteGame;
	export->ReadGame = GH_ReadGame;
	export->WriteLevel = GH_WriteLevel;
	export->ReadLevel = GH_ReadLevel;
	export->ClientConnect = GH_ClientConnect;
	export->ClientBegin = GH_ClientBegin;
	export->ClientUserinfoChanged = GH_ClientUserinfoChanged;
	export->ClientDisconnect = GH_ClientDisconnect;
	export->ClientCommand = GH_ClientCommand;
	export->ClientThink = GH_ClientThink;
	export->RunFrame = GH_RunFrame;
	export->ServerCommand = GH_ServerCommand;
	// the object bounds functions stay NULL: only PF_GetObjectBounds calls them, and it runs in the host
	export->edicts = gh.edicts;
	export->edict_size = sizeof(edict_t);
	return export;
}

void SV_HostedGameFrame (void)
{
	gh_newframe = true;
}

qboolean SV_UnloadHostedGame (void)
{
	int		i;

	if (!gh.loaded)
		return false;
	Sys_StopGameHost ();
	for (i=0 ; i<gh.numcvars ; i++)
	{
		GH_KeepString (&gh.cvars[i].string, NULL);
		GH_KeepString (&gh.cvars[i].latched_string, NULL);
	}
	free (gh.out.data);
	free (gh.in.data);
	memset (&gh, 0, sizeof(gh));
	return true;
}
