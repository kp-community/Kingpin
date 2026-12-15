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

// sv_gamehost.h -- the 32-bit game host: a 64-bit engine playing a 32-bit game library
//
// A 64-bit process cannot load gamex86.dll. The 64-bit engine starts kpgamehost.exe (win32/gamehost.c), a small 32-bit
// program that loads the game library, and talks to it over two pipes (server/sv_gamehost.c is the engine's end). One
// host process runs one game: it starts when the game library is loaded and ends when it is unloaded.
//
// - What the game asks of the world (trace, pointcontents, linkentity, BoxEdicts, Pmove, PVS and PHS tests, object
//   bounds, its memory) the host answers itself, with the engine's own code and the same map.
// - The other imports that return nothing (sounds, multicasts, prints, the Write functions...) are queued in call order
//   and run by the engine when the message arrives.
// - Imports that return something (modelindex, cvar, argv...) are requests: the host sends the message and waits.
// - The engine has copies of the edicts and the client structures, the fields declared in game.h. The host sends those
//   that changed: all of them when a call into the game returns (except a player's command, ClientThink), and the
//   clients' and the sound's own before a sound or a multicast, which are sent by where they are. The engine's own
//   writes (s.number, s.event, s.old_origin, inuse, ping) go back with the next call.
// - The host has copies of the cvars the game asked for, brought up to date with every message.
//
// The two sides take turns: after sending, a side waits for the other's message. A message is its kind, its length and
// its contents. The contents of the host's messages are queued operations up to GH_OP_END, then the request, the
// results or the error.

#ifndef SERVER_SV_GAMEHOST_H
#define SERVER_SV_GAMEHOST_H

#include "server.h"

#define	GH_VERSION		3		// change it with the messages: both programs must have the same

typedef enum
{
	GH_CALL,			// engine: call into the game (ghcall_t)
	GH_REPLY,			// engine: the answer to a request
	GH_ABORT,			// engine: an error ended the call the host is waiting in
	GH_RETURN,			// host: the call is done
	GH_REQUEST,			// host: an import that returns something (ghrequest_t)
	GH_ERROR,			// host: an error ended the call; the host is ready for the next one
	GH_CRASH			// host: the same, but the host is gone
} ghkind_t;

typedef enum
{
	GH_LOAD,
	GH_INIT,
	GH_SHUTDOWN,
	GH_SPAWNENTITIES,
	GH_WRITEGAME,
	GH_READGAME,
	GH_WRITELEVEL,
	GH_READLEVEL,
	GH_CLIENTCONNECT,
	GH_CLIENTBEGIN,
	GH_CLIENTUSERINFOCHANGED,
	GH_CLIENTDISCONNECT,
	GH_CLIENTCOMMAND,
	GH_CLIENTTHINK,
	GH_RUNFRAME,
	GH_SERVERCOMMAND
} ghcall_t;

typedef enum
{
	GH_MODELINDEX,
	GH_SOUNDINDEX,
	GH_IMAGEINDEX,
	GH_SKININDEX,
	GH_CVAR,
	GH_CVAR_SET,
	GH_CVAR_FORCESET,
	GH_ARGS,
	GH_LOADFILE,
	GH_SAVECURRENTGAME
} ghrequest_t;

typedef enum
{
	GH_OP_END,
	GH_OP_NUMEDICTS,
	GH_OP_EDICT,
	GH_OP_CVAR,			// the game wrote to the cvar itself
	GH_OP_PRINTF,
	GH_OP_DPRINTF,
	GH_OP_GAME_BPRINTF,
	GH_OP_GAME_DPRINTF,
	GH_OP_GAME_CPRINTF,
	GH_OP_GAME_CENTERPRINTF,
	GH_OP_SOUND,
	GH_OP_POSITIONED_SOUND,
	GH_OP_CONFIGSTRING,
	GH_OP_AREAPORTAL,
	GH_OP_MULTICAST,
	GH_OP_UNICAST,
	GH_OP_WRITECHAR,
	GH_OP_WRITEBYTE,
	GH_OP_WRITESHORT,
	GH_OP_WRITELONG,
	GH_OP_WRITEFLOAT,
	GH_OP_WRITESTRING,
	GH_OP_WRITEPOSITION,
	GH_OP_WRITEDIR,
	GH_OP_WRITEANGLE,
	GH_OP_STOPRENDER,
	GH_OP_ADDCOMMANDSTRING,
	GH_OP_DEBUGGRAPH
} ghop_t;

//
// sv_gamemsg.c: messages, built and read in order. A read past the end is an error (Com_Error).
//
typedef struct
{
	int		kind;
	int		length;
} ghheader_t;

typedef struct
{
	byte	*data;			// a ghheader_t, then the contents
	int		cursize;		// with the header
	int		maxsize;
	int		readcount;
} ghmsg_t;

void	GH_Clear (ghmsg_t *msg);
void	GH_PutData (ghmsg_t *msg, const void *data, int length);
void	GH_PutInt (ghmsg_t *msg, int i);
void	GH_PutFloat (ghmsg_t *msg, float f);
void	GH_PutString (ghmsg_t *msg, const char *s);		// NULL stays NULL
void	GH_PutVector (ghmsg_t *msg, const float *v);	// NULL stays NULL
void	GH_PutEdict (ghmsg_t *msg, const edict_t *ent);	// the fields of game.h without the pointers
void	GH_PutClient (ghmsg_t *msg, const gclient_t *client);
void	*GH_GetData (ghmsg_t *msg, int length);			// points into the message, as do the next two
char	*GH_GetString (ghmsg_t *msg);
float	*GH_GetVector (ghmsg_t *msg, vec3_t v);			// v, or NULL
int		GH_GetInt (ghmsg_t *msg);
float	GH_GetFloat (ghmsg_t *msg);
void	GH_GetEdict (ghmsg_t *msg, edict_t *ent);
void	GH_GetClient (ghmsg_t *msg, gclient_t *client);
int		GH_StateSize (void);							// the bytes of one edict and one client in a message

qboolean	GH_Send (ghmsg_t *msg, ghkind_t kind);		// false: the other side is gone
qboolean	GH_Receive (ghmsg_t *msg, ghkind_t *kind);

// the pipe ends, in each program: win32/sys_gamehost.c in the engine, win32/gamehost.c in the host
qboolean	GH_Write (const void *data, int length);
qboolean	GH_Read (void *data, int length);

//
// the engine's side, with SV_LoadHostedGame, SV_UnloadHostedGame and SV_HostedGameFrame (qcommon.h)
//
qboolean	Sys_StartGameHost (void);					// win32/sys_gamehost.c
void		Sys_StopGameHost (void);

#endif // SERVER_SV_GAMEHOST_H
