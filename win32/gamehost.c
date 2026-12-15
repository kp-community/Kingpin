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

// gamehost.c -- kpgamehost.exe, the 32-bit program in which the 64-bit engine runs a 32-bit game library
//
// See server/sv_gamehost.h. Compiled with the engine's collision, world, player movement and zone code, which answer
// the game directly; the engine functions those files call are here, most of them as messages to the engine.

#include "../server/sv_gamehost.h"
#include <windows.h>
#include <float.h>
#include <setjmp.h>
#include <stddef.h>

extern qboolean	portalopen[MAX_MAP_AREAPORTALS];	// cmodel.c
void	FloodAreaConnections (void);

game_export_t	*ge;				// the game library's own
server_t		sv;					// the map's models, the state and the object bounds only

static HANDLE	pipe_in, pipe_out;
static ghmsg_t	out, in;
static jmp_buf	host_abort;			// back to the main loop, out of the game
static HINSTANCE	game_library;

static int			host_maxclients;

// the edicts and the clients as the engine has them
static edict_t		sent_edicts[MAX_EDICTS];
static gclient_t	sent_clients[MAX_EDICTS];

// the cvars the game asked for, by the engine's numbers
typedef struct
{
	cvar_t		*var;
	qboolean	modified;			// as the engine has them
	float		value;
} hostcvar_t;

static hostcvar_t	*host_cvars;
static int			num_host_cvars;

// the engine's command arguments, fetched when the game first asks for them in a call
static qboolean	args_valid;
static int		args_count;
static char		args_argv[MAX_STRING_TOKENS][MAX_STRING_CHARS];
static char		args_args[MAX_STRING_CHARS];

static void Host_RunCall (void);

/*
========================================================================

THE PIPES

========================================================================
*/

qboolean GH_Write (const void *data, int length)
{
	DWORD	written;

	return WriteFile (pipe_out, data, length, &written, NULL) && written == (DWORD)length;
}

qboolean GH_Read (void *data, int length)
{
	DWORD	count;

	for ( ; length > 0 ; length -= count, data = (byte *)data + count)
		if (!ReadFile (pipe_in, data, length, &count, NULL) || !count)
			return false;
	return true;
}

// the engine closed its end or is gone: so is the game
static void Host_Quit (void)
{
	ExitProcess (0);
}

static ghkind_t Host_Receive (void)
{
	ghkind_t	kind;

	if (!GH_Receive (&in, &kind))
		Host_Quit ();
	return kind;
}

static void Host_Send (ghkind_t kind)
{
	if (!GH_Send (&out, kind))
		Host_Quit ();
	GH_Clear (&out);
}

static void Host_SendError (ghkind_t kind, int code, const char *text)
{
	GH_PutInt (&out, GH_OP_END);
	GH_PutInt (&out, code);
	GH_PutString (&out, text);
	Host_Send (kind);
}

/*
========================================================================

EDICTS

========================================================================
*/

static int Host_EdictNum (const edict_t *ent)
{
	return ent ? NUM_FOR_EDICT (ent) : -1;
}

static void Host_PutEdict (int n)
{
	edict_t		*ent = EDICT_NUM (n);
	edict_t		*sent = &sent_edicts[n];
	size_t		links = offsetof (edict_t, num_clusters);

	// the area links, between the two parts compared, are the host's own
	if (!memcmp (ent, sent, offsetof (edict_t, area))
		&& !memcmp ((byte *)ent + links, (byte *)sent + links, sizeof(edict_t) - links)
		&& (!ent->client || !memcmp ((byte *)ent->client, (byte *)&sent_clients[n], sizeof(gclient_t))))
		return;
	memcpy (sent, ent, sizeof(*sent));
	if (ent->client)
		memcpy (&sent_clients[n], ent->client, sizeof(gclient_t));

	GH_PutInt (&out, GH_OP_EDICT);
	GH_PutInt (&out, n);
	GH_PutInt (&out, Host_EdictNum (ent->owner));
	GH_PutInt (&out, ent->client != NULL);
	GH_PutEdict (&out, ent);
	if (ent->client)
		GH_PutClient (&out, ent->client);
}

static void Host_PutNumEdicts (void)
{
	if (ge->max_edicts > MAX_EDICTS)
		Com_Error (ERR_DROP, "The game has %i edicts, more than %i", ge->max_edicts, MAX_EDICTS);
	GH_PutInt (&out, GH_OP_NUMEDICTS);
	GH_PutInt (&out, ge->num_edicts);
	GH_PutInt (&out, ge->max_edicts);
}

static void Host_PutAllEdicts (void)
{
	int		i;

	if (!ge || !ge->edicts)
		return;
	Host_PutNumEdicts ();
	for (i=0 ; i<ge->num_edicts ; i++)
		Host_PutEdict (i);
}

// before an operation the engine sends to the clients by where they are
static void Host_PutClientEdicts (void)
{
	int		i;

	if (!ge->edicts)
		return;
	for (i=1 ; i<=host_maxclients && i<ge->num_edicts ; i++)
		Host_PutEdict (i);
}

// what the engine wrote in its copies since the last call
static void Host_ReadWrites (void)
{
	edict_t	*ent, *sent;
	int		n;

	while ((n = GH_GetInt (&in)) >= 0)
	{
		ent = EDICT_NUM (n);
		sent = &sent_edicts[n];
		ent->s.number = sent->s.number = GH_GetInt (&in);
		ent->s.event = sent->s.event = GH_GetInt (&in);
		memcpy (ent->s.old_origin, GH_GetData (&in, sizeof(vec3_t)), sizeof(vec3_t));
		VectorCopy (ent->s.old_origin, sent->s.old_origin);
		ent->inuse = sent->inuse = GH_GetInt (&in);
		sent_clients[n].ping = GH_GetInt (&in);
		if (ent->client)
			ent->client->ping = sent_clients[n].ping;
	}
}

/*
========================================================================

CVARS

========================================================================
*/

static void Host_SetString (char **string, const char *value)
{
	if (*string && value && !strcmp (*string, value))
		return;			// the game may hold the pointer
	if (*string)
		Z_Free (*string);
	*string = NULL;
	if (value)
	{
		*string = Z_Malloc (strlen (value) + 1);
		strcpy (*string, value);
	}
}

static void Host_ReadCvars (void)
{
	hostcvar_t	*c;
	int			n;

	while ((n = GH_GetInt (&in)) >= 0)
	{
		if (n >= num_host_cvars)
		{
			hostcvar_t	*grown = realloc (host_cvars, (n + 1) * sizeof(*host_cvars));

			if (!grown)
				Com_Error (ERR_FATAL, "Host_ReadCvars: out of memory");
			host_cvars = grown;
			for ( ; num_host_cvars <= n ; num_host_cvars++)
				host_cvars[num_host_cvars].var = Z_Malloc (sizeof(cvar_t));
		}
		c = &host_cvars[n];
		Host_SetString (&c->var->name, GH_GetString (&in));
		Host_SetString (&c->var->string, GH_GetString (&in));
		Host_SetString (&c->var->latched_string, GH_GetString (&in));
		c->var->flags = GH_GetInt (&in);
		c->var->modified = c->modified = GH_GetInt (&in);
		c->var->value = c->value = GH_GetFloat (&in);
	}
}

// what the game wrote in its cvars
static void Host_PutCvarWrites (void)
{
	hostcvar_t	*c;
	int			i;

	for (i=0, c=host_cvars ; i<num_host_cvars ; i++, c++)
	{
		if (c->var->modified == c->modified && c->var->value == c->value)
			continue;
		c->modified = c->var->modified;
		c->value = c->var->value;
		GH_PutInt (&out, GH_OP_CVAR);
		GH_PutInt (&out, i);
		GH_PutInt (&out, c->modified);
		GH_PutFloat (&out, c->value);
	}
}

/*
========================================================================

REQUESTS

Host_BeginRequest, the arguments, Host_RunRequest; then "in" is at the answer.

========================================================================
*/

static void Host_BeginRequest (ghrequest_t request)
{
	Host_PutCvarWrites ();
	GH_PutInt (&out, GH_OP_END);
	GH_PutInt (&out, request);
}

static void Host_RunRequest (void)
{
	ghkind_t	kind;

	Host_Send (GH_REQUEST);
	while ((kind = Host_Receive ()) != GH_REPLY)
	{
		if (kind == GH_ABORT)
			longjmp (host_abort, 1);
		Host_RunCall ();		// the engine calls the game to answer (SaveCurrentGame)
	}
	Host_ReadCvars ();
}

static int Host_StringRequest (ghrequest_t request, char *s)
{
	Host_BeginRequest (request);
	GH_PutString (&out, s);
	Host_RunRequest ();
	return GH_GetInt (&in);
}

static cvar_t *Host_GetCvar (void)
{
	int		n = GH_GetInt (&in);

	return n < 0 ? NULL : host_cvars[n].var;
}

/*
========================================================================

THE ENGINE FUNCTIONS THE SHARED FILES CALL

========================================================================
*/

void Com_Error (int code, char *fmt, ...)
{
	va_list		argptr;
	char		msg[4096];

	va_start (argptr, fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr);
	va_end (argptr);
	Host_SendError (GH_ERROR, code, msg);
	longjmp (host_abort, 1);
}

// queues a print of at most size - 1 characters, the room the engine's print function has
static void Host_PutPrint (int size, char *fmt, va_list argptr)
{
	char	msg[4096];

	vsnprintf (msg, size, fmt, argptr);
	GH_PutString (&out, msg);
}

static void Host_Print (ghop_t op, int area, char *fmt, va_list argptr)
{
	GH_PutInt (&out, op);
	GH_PutInt (&out, area);
	Host_PutPrint (4096, fmt, argptr);
}

void Com_Printf (char *fmt, ...)
{
	va_list		argptr;

	va_start (argptr, fmt);
	Host_Print (GH_OP_PRINTF, LA_CORE, fmt, argptr);
	va_end (argptr);
}

void Com_DPrintf (char *fmt, ...)
{
	va_list		argptr;

	va_start (argptr, fmt);
	Host_Print (GH_OP_DPRINTF, LA_CORE, fmt, argptr);
	va_end (argptr);
}

// what the two are in a file that defines KPLOG_AREA
void Com_PrintfArea (int area, char *fmt, ...)
{
	va_list		argptr;

	va_start (argptr, fmt);
	Host_Print (GH_OP_PRINTF, area, fmt, argptr);
	va_end (argptr);
}

void Com_DPrintfArea (int area, char *fmt, ...)
{
	va_list		argptr;

	va_start (argptr, fmt);
	Host_Print (GH_OP_DPRINTF, area, fmt, argptr);
	va_end (argptr);
}

cvar_t *Cvar_Get (char *var_name, char *var_value, int flags)
{
	Host_BeginRequest (GH_CVAR);
	GH_PutString (&out, var_name);
	GH_PutString (&out, var_value);
	GH_PutInt (&out, flags);
	Host_RunRequest ();
	return Host_GetCvar ();
}

float Cvar_VariableValue (char *var_name)
{
	cvar_t	*var = Cvar_Get (var_name, NULL, 0);	// NULL: not created

	return var ? var->value : 0;
}

int FS_LoadFile (char *path, void **buffer)
{
	int		length;

	Host_BeginRequest (GH_LOADFILE);
	GH_PutString (&out, path);
	Host_RunRequest ();
	length = GH_GetInt (&in);
	*buffer = NULL;
	if (length < 0)
		return -1;
	*buffer = Z_Malloc (length + 1);
	memcpy (*buffer, GH_GetData (&in, length), length);
	return length;
}

void FS_FreeFile (void *buffer)
{
	Z_Free (buffer);
}

// for CM_ReadPortalState, which the host does not use: GH_READLEVEL carries the portals
void FS_Read (void *buffer, int len, FILE *f)
{
	Com_Error (ERR_FATAL, "FS_Read in the game host");
}

int SV_ModelIndex (char *name)
{
	return Host_StringRequest (GH_MODELINDEX, name);
}

/*
========================================================================

THE GAME'S IMPORTS

Those not here are the engine's own functions: see Host_LoadGame.

========================================================================
*/

static void Host_bprintf (int printlevel, char *fmt, ...)
{
	va_list		argptr;

	GH_PutInt (&out, GH_OP_GAME_BPRINTF);
	GH_PutInt (&out, printlevel);
	va_start (argptr, fmt);
	Host_PutPrint (2048, fmt, argptr);
	va_end (argptr);
}

static void Host_dprintf (char *fmt, ...)
{
	va_list		argptr;

	GH_PutInt (&out, GH_OP_GAME_DPRINTF);
	va_start (argptr, fmt);
	Host_PutPrint (1024, fmt, argptr);
	va_end (argptr);
}

static void Host_cprintf (edict_t *ent, int printlevel, char *fmt, ...)
{
	va_list		argptr;

	GH_PutInt (&out, GH_OP_GAME_CPRINTF);
	GH_PutInt (&out, Host_EdictNum (ent));
	GH_PutInt (&out, printlevel);
	va_start (argptr, fmt);
	Host_PutPrint (1024, fmt, argptr);
	va_end (argptr);
}

static void Host_centerprintf (edict_t *ent, char *fmt, ...)
{
	va_list		argptr;

	GH_PutInt (&out, GH_OP_GAME_CENTERPRINTF);
	GH_PutInt (&out, Host_EdictNum (ent));
	va_start (argptr, fmt);
	Host_PutPrint (1024, fmt, argptr);
	va_end (argptr);
}

static void Host_error (char *fmt, ...)
{
	va_list		argptr;
	char		msg[1024];

	va_start (argptr, fmt);
	vsnprintf (msg, sizeof(msg), fmt, argptr);
	va_end (argptr);
	Com_Error (ERR_DROP, "Game Error: %s", msg);
}

static void Host_PutSound (ghop_t op, vec3_t origin, edict_t *ent, int channel, int soundindex, float volume,
	float attenuation, float timeofs)
{
	Host_PutClientEdicts ();
	if (ent)
		Host_PutEdict (NUM_FOR_EDICT (ent));
	GH_PutInt (&out, op);
	GH_PutVector (&out, origin);
	GH_PutInt (&out, Host_EdictNum (ent));
	GH_PutInt (&out, channel);
	GH_PutInt (&out, soundindex);
	GH_PutFloat (&out, volume);
	GH_PutFloat (&out, attenuation);
	GH_PutFloat (&out, timeofs);
}

static void Host_sound (edict_t *ent, int channel, int soundindex, float volume, float attenuation, float timeofs)
{
	Host_PutSound (GH_OP_SOUND, NULL, ent, channel, soundindex, volume, attenuation, timeofs);
}

static void Host_positioned_sound (vec3_t origin, edict_t *ent, int channel, int soundindex, float volume,
	float attenuation, float timeofs)
{
	Host_PutSound (GH_OP_POSITIONED_SOUND, origin, ent, channel, soundindex, volume, attenuation, timeofs);
}

static void Host_multicast (vec3_t origin, multicast_t to)
{
	Host_PutClientEdicts ();
	GH_PutInt (&out, GH_OP_MULTICAST);
	GH_PutVector (&out, origin);
	GH_PutInt (&out, to);
}

static void Host_unicast (edict_t *ent, qboolean reliable)
{
	GH_PutInt (&out, GH_OP_UNICAST);
	GH_PutInt (&out, Host_EdictNum (ent));
	GH_PutInt (&out, reliable);
}

static void Host_configstring (int num, char *string)
{
	GH_PutInt (&out, GH_OP_CONFIGSTRING);
	GH_PutInt (&out, num);
	GH_PutString (&out, string);
}

static void Host_SetAreaPortalState (int portalnum, qboolean open)
{
	CM_SetAreaPortalState (portalnum, open);
	GH_PutInt (&out, GH_OP_AREAPORTAL);
	GH_PutInt (&out, portalnum);
	GH_PutInt (&out, open);
}

static void Host_PutIntOp (ghop_t op, int i)
{
	GH_PutInt (&out, op);
	GH_PutInt (&out, i);
}

static void Host_PutFloatOp (ghop_t op, float f)
{
	GH_PutInt (&out, op);
	GH_PutFloat (&out, f);
}

static void Host_PutVectorOp (ghop_t op, vec3_t v)
{
	GH_PutInt (&out, op);
	GH_PutVector (&out, v);
}

static void Host_PutStringOp (ghop_t op, char *s)
{
	GH_PutInt (&out, op);
	GH_PutString (&out, s);
}

static void Host_WriteChar (int c) {Host_PutIntOp (GH_OP_WRITECHAR, c);}
static void Host_WriteByte (int c) {Host_PutIntOp (GH_OP_WRITEBYTE, c);}
static void Host_WriteShort (int c) {Host_PutIntOp (GH_OP_WRITESHORT, c);}
static void Host_WriteLong (int c) {Host_PutIntOp (GH_OP_WRITELONG, c);}
static void Host_WriteFloat (float f) {Host_PutFloatOp (GH_OP_WRITEFLOAT, f);}
static void Host_WriteString (char *s) {Host_PutStringOp (GH_OP_WRITESTRING, s);}
static void Host_WritePosition (vec3_t pos) {Host_PutVectorOp (GH_OP_WRITEPOSITION, pos);}
static void Host_WriteDir (vec3_t dir) {Host_PutVectorOp (GH_OP_WRITEDIR, dir);}
static void Host_WriteAngle (float f) {Host_PutFloatOp (GH_OP_WRITEANGLE, f);}
static void Host_AddCommandString (char *text) {Host_PutStringOp (GH_OP_ADDCOMMANDSTRING, text);}

static void Host_StopRender (void)
{
	GH_PutInt (&out, GH_OP_STOPRENDER);
}

static void Host_DebugGraph (float value, int color)
{
	Host_PutFloatOp (GH_OP_DEBUGGRAPH, value);
	GH_PutInt (&out, color);
}

static int Host_soundindex (char *name)
{
	return Host_StringRequest (GH_SOUNDINDEX, name);
}

static int Host_imageindex (char *name)
{
	return Host_StringRequest (GH_IMAGEINDEX, name);
}

static int Host_skinindex (int modelindex, char *name)
{
	kp_strlwr (name);			// SV_SkinIndex does it to the game's own string
	Host_BeginRequest (GH_SKININDEX);
	GH_PutInt (&out, modelindex);
	GH_PutString (&out, name);
	Host_RunRequest ();
	return GH_GetInt (&in);
}

static cvar_t *Host_SetCvar (ghrequest_t request, char *var_name, char *value)
{
	Host_BeginRequest (request);
	GH_PutString (&out, var_name);
	GH_PutString (&out, value);
	Host_RunRequest ();
	return Host_GetCvar ();
}

static cvar_t *Host_cvar_set (char *var_name, char *value)
{
	return Host_SetCvar (GH_CVAR_SET, var_name, value);
}

static cvar_t *Host_cvar_forceset (char *var_name, char *value)
{
	return Host_SetCvar (GH_CVAR_FORCESET, var_name, value);
}

static void Host_FetchArgs (void)
{
	int		i;

	if (args_valid)
		return;
	Host_BeginRequest (GH_ARGS);
	Host_RunRequest ();
	args_count = GH_GetInt (&in);
	if (args_count > MAX_STRING_TOKENS)
		Com_Error (ERR_FATAL, "Game host: damaged message");
	for (i=0 ; i<args_count ; i++)
		Com_sprintf (args_argv[i], sizeof(args_argv[i]), "%s", GH_GetString (&in));
	Com_sprintf (args_args, sizeof(args_args), "%s", GH_GetString (&in));
	args_valid = true;
}

static int Host_argc (void)
{
	Host_FetchArgs ();
	return args_count;
}

static char *Host_argv (int n)
{
	Host_FetchArgs ();
	return (unsigned)n < (unsigned)args_count ? args_argv[n] : "";
}

static char *Host_args (void)
{
	Host_FetchArgs ();
	return args_args;
}

static void Host_SaveCurrentGame (void)
{
	Host_PutAllEdicts ();
	Host_BeginRequest (GH_SAVECURRENTGAME);
	Host_RunRequest ();
}

/*
========================================================================

THE ENGINE'S CALLS

========================================================================
*/

// the results follow
static void Host_BeginReturn (void)
{
	Host_PutCvarWrites ();
	Host_PutAllEdicts ();
	GH_PutInt (&out, GH_OP_END);
}

/*
=================
Host_LoadGame

Returns why not, or NULL
=================
*/
static const char *Host_LoadGame (void)
{
	static char		error[128];
	game_import_t	import;
	game_export_t	*(*GetGameAPI) (game_import_t *);

	if (GH_GetInt (&in) != GH_VERSION || GH_GetInt (&in) != GH_StateSize ())
		return "the game host (kpgamehost.exe) is of another version than the engine";

	game_library = LoadLibraryA (GH_GetString (&in));
	if (!game_library)
	{
		_snprintf (error, sizeof(error), "the library does not load (error %lu)", GetLastError ());
		return error;
	}
	GetGameAPI = (void *)GetProcAddress (game_library, "GetGameAPI");
	if (!GetGameAPI)
		return "the library has no GetGameAPI";

	import.bprintf = Host_bprintf;
	import.dprintf = Host_dprintf;
	import.cprintf = Host_cprintf;
	import.centerprintf = Host_centerprintf;
	import.sound = Host_sound;
	import.positioned_sound = Host_positioned_sound;
	import.configstring = Host_configstring;
	import.error = Host_error;

	import.modelindex = SV_ModelIndex;
	import.soundindex = Host_soundindex;
	import.imageindex = Host_imageindex;
	import.skinindex = Host_skinindex;
	import.setmodel = PF_setmodel;

	import.trace = SV_Trace;
	import.pointcontents = SV_PointContents;
	import.inPVS = PF_inPVS;
	import.inPHS = PF_inPHS;
	import.SetAreaPortalState = Host_SetAreaPortalState;
	import.AreasConnected = CM_AreasConnected;
	import.linkentity = SV_LinkEdict;
	import.unlinkentity = SV_UnlinkEdict;
	import.BoxEdicts = SV_AreaEdicts;
	import.Pmove = Pmove;

	import.multicast = Host_multicast;
	import.unicast = Host_unicast;
	import.WriteChar = Host_WriteChar;
	import.WriteByte = Host_WriteByte;
	import.WriteShort = Host_WriteShort;
	import.WriteLong = Host_WriteLong;
	import.WriteFloat = Host_WriteFloat;
	import.WriteString = Host_WriteString;
	import.WritePosition = Host_WritePosition;
	import.WriteDir = Host_WriteDir;
	import.WriteAngle = Host_WriteAngle;

	import.TagMalloc = Z_TagMalloc;
	import.TagFree = Z_Free;
	import.FreeTags = Z_FreeTags;

	import.ClearObjectBoundsCached = PF_ClearObjectBoundsCached;
	import.StopRender = Host_StopRender;

	import.cvar = Cvar_Get;
	import.cvar_set = Host_cvar_set;
	import.cvar_forceset = Host_cvar_forceset;

	import.argc = Host_argc;
	import.argv = Host_argv;
	import.args = Host_args;
	import.AddCommandString = Host_AddCommandString;

	import.DebugGraph = Host_DebugGraph;
	import.GetObjectBounds = PF_GetObjectBounds;
	import.SaveCurrentGame = Host_SaveCurrentGame;

	ge = GetGameAPI (&import);
	return ge ? NULL : "GetGameAPI failed";
}

static void Host_CopyString (char *dest, int size)
{
	char	*s = GH_GetString (&in);

	Com_sprintf (dest, size, "%s", s ? s : "");
}

// the world part of SV_SpawnServer
static void Host_SpawnEntities (void)
{
	char		bspname[MAX_QPATH], spawnpoint[MAX_TOKEN_CHARS];
	unsigned	checksum;
	int			i;

	i = sv.state;
	memset (&sv, 0, sizeof(sv));
	sv.state = i;
	Host_CopyString (bspname, sizeof(bspname));
	Host_CopyString (sv.name, sizeof(sv.name));
	Host_CopyString (spawnpoint, sizeof(spawnpoint));

	sv.models[1] = CM_LoadMap (bspname, false, &checksum);
	SV_ClearWorld ();
	for (i=1 ; i<CM_NumInlineModels () ; i++)
		sv.models[i+1] = CM_InlineModel (va ("*%i", i));

	ge->SpawnEntities (sv.name, CM_EntityString (), spawnpoint);
}

static void Host_ReadLevel (char *filename)
{
	// the world part of SV_CheckForSavegame and SV_ReadLevelFile
	SV_ClearWorld ();
	memcpy (portalopen, GH_GetData (&in, sizeof(portalopen)), sizeof(portalopen));
	FloodAreaConnections ();
	ge->ReadLevel (filename);
}

static void Host_RunCall (void)
{
	char		string[MAX_INFO_STRING + MAX_OSPATH];	// a file name or a userinfo string
	usercmd_t	cmd;
	edict_t		*ent;
	const char	*error;
	int			call, result;

	args_valid = false;
	Host_ReadCvars ();
	Host_ReadWrites ();
	// The 32-bit engine sets the x87 precision at the start of each frame, not for each call: the original game library
	// sets it to 53 bits as it loads, and spawns the first map's entities with that.
	if (GH_GetInt (&in))
		_controlfp (_PC_24, _MCW_PC);
	sv.state = GH_GetInt (&in);
	call = GH_GetInt (&in);

	switch (call)
	{
	case GH_LOAD:
		error = Host_LoadGame ();
		Host_BeginReturn ();
		GH_PutString (&out, error);
		GH_PutInt (&out, error ? 0 : ge->apiversion);
		Host_Send (GH_RETURN);
		return;
	case GH_INIT:
		host_maxclients = GH_GetInt (&in);
		ge->Init ();
		break;
	case GH_SHUTDOWN:
		ge->Shutdown ();
		ge = NULL;			// its edicts are freed: none to send
		break;
	case GH_SPAWNENTITIES:
		Host_SpawnEntities ();
		break;

	case GH_WRITEGAME:
		Host_CopyString (string, sizeof(string));
		ge->WriteGame (string, GH_GetInt (&in));
		break;
	case GH_READGAME:
		Host_CopyString (string, sizeof(string));
		ge->ReadGame (string);
		break;
	case GH_WRITELEVEL:
		Host_CopyString (string, sizeof(string));
		ge->WriteLevel (string);
		break;
	case GH_READLEVEL:
		Host_CopyString (string, sizeof(string));
		Host_ReadLevel (string);
		break;

	case GH_CLIENTCONNECT:
	case GH_CLIENTUSERINFOCHANGED:
		ent = EDICT_NUM (GH_GetInt (&in));
		Host_CopyString (string, sizeof(string));
		result = 0;
		if (call == GH_CLIENTCONNECT)
			result = ge->ClientConnect (ent, string);
		else
			ge->ClientUserinfoChanged (ent, string);
		Host_BeginReturn ();
		GH_PutString (&out, string);
		GH_PutInt (&out, result);
		Host_Send (GH_RETURN);
		return;
	case GH_CLIENTBEGIN:
		ge->ClientBegin (EDICT_NUM (GH_GetInt (&in)));
		break;
	case GH_CLIENTDISCONNECT:
		ge->ClientDisconnect (EDICT_NUM (GH_GetInt (&in)));
		break;
	case GH_CLIENTCOMMAND:
		ge->ClientCommand (EDICT_NUM (GH_GetInt (&in)));
		break;
	case GH_CLIENTTHINK:
		ent = EDICT_NUM (GH_GetInt (&in));
		memcpy (&cmd, GH_GetData (&in, sizeof(cmd)), sizeof(cmd));
		pm_snap_nearest = GH_GetInt (&in);
		ge->ClientThink (ent, &cmd);
		pm_snap_nearest = false;
		// A player's command returns no edicts (there are many a second, from every player, and comparing every edict
		// after each is most of the host's work). The engine uses the edicts to build the frames, after RunFrame returns
		// them; what the game changed here goes with the next call that returns edicts, and the clients' edicts go before
		// any sound or multicast (Host_PutClientEdicts).
		Host_PutCvarWrites ();
		GH_PutInt (&out, GH_OP_END);
		Host_Send (GH_RETURN);
		return;

	case GH_RUNFRAME:
		ge->RunFrame ();
		break;
	case GH_SERVERCOMMAND:
		ge->ServerCommand ();
		break;
	default:
		Com_Error (ERR_FATAL, "Game host: bad call %i", call);
	}
	Host_BeginReturn ();
	Host_Send (GH_RETURN);
}

/*
========================================================================

MAIN

========================================================================
*/

// a crash in the game ends the game, not the engine: say where it was
static LONG WINAPI Host_Crash (EXCEPTION_POINTERS *info)
{
	EXCEPTION_RECORD	*record = info->ExceptionRecord;
	char				module[MAX_PATH] = "?";
	char				msg[MAX_PATH + 128];
	char				*name;
	HMODULE				base = NULL;

	if (GetModuleHandleExA (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		record->ExceptionAddress, &base))
		GetModuleFileNameA (base, module, sizeof(module) - 1);
	name = strrchr (module, '\\');
	_snprintf (msg, sizeof(msg), "The game library crashed: exception %08lx at %s+%x", record->ExceptionCode,
		name ? name + 1 : module, (unsigned)((byte *)record->ExceptionAddress - (byte *)base));
	GH_Clear (&out);
	Host_SendError (GH_CRASH, ERR_DROP, msg);
	ExitProcess (1);
	return EXCEPTION_EXECUTE_HANDLER;
}

int main (void)
{
	HANDLE	nul;

	pipe_in = GetStdHandle (STD_INPUT_HANDLE);
	pipe_out = GetStdHandle (STD_OUTPUT_HANDLE);
	if (GetFileType (pipe_in) != FILE_TYPE_PIPE || GetFileType (pipe_out) != FILE_TYPE_PIPE)
	{
		printf ("The 64-bit engine starts this program, to run 32-bit game libraries.\n");
		return 1;
	}
	// what the game library prints must not reach the pipe
	nul = CreateFileA ("NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	SetStdHandle (STD_INPUT_HANDLE, nul);
	SetStdHandle (STD_OUTPUT_HANDLE, nul);
	SetUnhandledExceptionFilter (Host_Crash);
	Swap_Init ();

	setjmp (host_abort);			// an error comes back here: wait for the next call
	pm_snap_nearest = false;
	GH_Clear (&out);
	while (1)
		if (Host_Receive () == GH_CALL)
			Host_RunCall ();
}
