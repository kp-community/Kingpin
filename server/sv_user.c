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
// sv_user.c -- server code for moving users

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <limits.h>
#include "server.h"
#include "../qcommon/movelevel.h"

edict_t	*sv_player;
char	sv_demopath[MAX_OSPATH];

/*
============================================================

USER STRINGCMD EXECUTION

sv_client and sv_player will be valid.
============================================================
*/

/*
==================
SV_BeginDemoServer
==================
*/
void SV_BeginDemoserver (void)
{
	char		name[MAX_OSPATH];
	int			length;

	if (sv.demofile)
		fclose (sv.demofile);
	if (sv_demopath[0])
	{
		Com_sprintf (name, sizeof(name), "%s", sv_demopath);
		sv.demofile = FS_fopen (name, "rb");
		length = sv.demofile ? FS_filelength (sv.demofile) : 0;
	}
	else
	{
		Com_sprintf (name, sizeof(name), "demos/%s", sv.name);
		length = FS_FOpenFile (name, &sv.demofile, 1);
	}
	if (!sv.demofile)
		Com_Error (ERR_DROP, "Couldn't open %s\n", name);
	SV_DemoBegin (length);
}

/*
================
SV_TellGameRate

A game that follows sv_fps reads in gclient_s.framerate the frames a second this client is sent
================
*/
static void SV_TellGameRate (client_t *cl)
{
	if ((svs.game_features & GMF_VARIABLE_FPS) && cl->edict && cl->edict->client)
		SV_GCLIENT_EXT (cl->edict)->framerate = SV_CLIENT_FPS (cl);
}

/*
================
SV_TellServerRate

Once a connection, when the game runs above 10 frames a second: a client that follows the rate commands is told the
server's rate (it may then ask for more with "\x7Fp upd"), any other gets a note that it is sent 10 updates a second
================
*/
static void SV_TellServerRate (client_t *cl)
{
	if (svs.frame_msec == SV_BASE_MSEC || cl->rate_told)
		return;
	if (cl->varfps)
	{
		MSG_WriteByte (&cl->netchan.message, svc_stufftext);
		MSG_WriteString (&cl->netchan.message, va ("\x7fp fps %i\n", SV_SERVER_FPS));
	}
	else
	{
		SV_ClientPrintf (cl, PRINT_HIGH, "This server runs at %i frames a second: a client that supports it (Community "
			"Kingpin, the community patch) is sent more than 10 updates a second.\n", SV_SERVER_FPS);
	}
	cl->rate_told = true;
}

/*
================
SV_ClientEdict

A client of the game level gets its player entity, the one after the world
for each slot
================
*/
void SV_ClientEdict (client_t *cl)
{
	int			playernum;
	edict_t		*ent;

	playernum = cl - svs.clients;
	ent = EDICT_NUM(playernum+1);
	ent->s.number = playernum+1;
	cl->edict = ent;
	memset (&cl->lastcmd, 0, sizeof(cl->lastcmd));
}

/*
================
SV_New_f

Sends the first message from the server to a connected client.
This will be sent on the initial connection and upon each server load.
================
*/
void SV_New_f (void)
{
	char		*gamedir;
	int			playernum;

	Com_DPrintf ("New() from %s\n", sv_client->name);

	if (sv_client->state != cs_connected)
	{
		Com_Printf ("New not valid -- already spawned\n");
		return;
	}

	// demo servers just dump the file message
	if (sv.state == ss_demo)
	{
		SV_BeginDemoserver ();
		return;
	}

	//
	// serverdata needs to go over for all types of servers
	// to make sure the protocol is right, and to set the gamedir
	//
	gamedir = Cvar_VariableString ("gamedir");

	// send the serverdata
	MSG_WriteByte (&sv_client->netchan.message, svc_serverdata);
	MSG_WriteLong (&sv_client->netchan.message, PROTOCOL_VERSION);
	MSG_WriteLong (&sv_client->netchan.message, svs.spawncount);
	MSG_WriteByte (&sv_client->netchan.message, sv.attractloop);
	MSG_WriteString (&sv_client->netchan.message, gamedir);

	if (sv.state == ss_cinematic || sv.state == ss_pic)
		playernum = -1;
	else
		playernum = sv_client - svs.clients;
	MSG_WriteShort (&sv_client->netchan.message, playernum);

	// send full levelname
	MSG_WriteString (&sv_client->netchan.message, sv.configstrings[CS_NAME]);

	// a client that sent the connect word "snp" (kpded2) is told that its position is rounded to the nearest eighth
	if (sv_client->snapfix)
	{
		MSG_WriteByte (&sv_client->netchan.message, svc_stufftext);
		MSG_WriteString (&sv_client->netchan.message, "\x7fp snp\n");
	}
	SV_TellServerRate (sv_client);

	//
	// game server
	// 
	if (sv.state == ss_game)
	{
		SV_ClientEdict (sv_client);

		sv_client->spawn_stage = spawn_configstrings;
		sv_client->spawn_next = 0;

		// Kingpin: single player hands the client in this process the configstring table by pointer. The message carries
		// 32 bits, so where a pointer is wider the configstrings are sent one by one, as to any other client.
#if UINTPTR_MAX == 0xffffffffu
		if (!deathmatch->value && NET_IsLocalAddress (sv_client->netchan.remote_address))
		{
			MSG_WriteByte (&sv_client->netchan.message, svc_configstring_pointer);
			MSG_WriteLong (&sv_client->netchan.message, (int)sv.configstrings);
			sv_client->spawn_stage = spawn_baselines;
		}
#endif
	}

}

/*
==================
SV_Configstrings_f
==================
*/
void SV_Configstrings_f (void)
{
	int			start;

	Com_DPrintf ("Configstrings() from %s\n", sv_client->name);

	if (sv_client->state != cs_connected)
	{
		Com_Printf ("configstrings not valid -- already spawned\n");
		return;
	}

	// handle the case of a level changing while a client was connecting
	if ( atoi(Cmd_Argv(1)) != svs.spawncount )
	{
		Com_Printf ("SV_Configstrings_f from different level\n");
		SV_New_f ();
		return;
	}

	start = atoi(Cmd_Argv(2));
	if (start < 0 || start > MAX_CONFIGSTRINGS)
	{
		Com_Printf ("SV_Configstrings_f: bad start %i from %s\n", start, sv_client->name);
		return;
	}

	if (sv_client->spawn_stage == spawn_none)
	{
		sv_client->spawn_stage = spawn_configstrings;
		sv_client->spawn_next = start;
	}
}

/*
==================
SV_Baselines_f
==================
*/
void SV_Baselines_f (void)
{
	int		start;

	Com_DPrintf ("Baselines() from %s\n", sv_client->name);

	if (sv_client->state != cs_connected)
	{
		Com_Printf ("baselines not valid -- already spawned\n");
		return;
	}
	
	// handle the case of a level changing while a client was connecting
	if ( atoi(Cmd_Argv(1)) != svs.spawncount )
	{
		Com_Printf ("SV_Baselines_f from different level\n");
		SV_New_f ();
		return;
	}
	
	start = atoi(Cmd_Argv(2));
	if (start < 0 || start > MAX_EDICTS)
	{
		Com_Printf ("SV_Baselines_f: bad start %i from %s\n", start, sv_client->name);
		return;
	}

	if (sv_client->spawn_stage == spawn_none)
	{
		sv_client->spawn_stage = spawn_baselines;
		sv_client->spawn_next = start;
	}
}

/*
==================
SV_WriteSpawnItem

Appends item to dest if dest then holds at most end bytes, or if dest is empty. False when it does not fit.
==================
*/
static qboolean SV_WriteSpawnItem (sizebuf_t *dest, sizebuf_t *item, int end)
{
	if (dest->cursize && dest->cursize + item->cursize > end)
		return false;
	SZ_Write (dest, item->data, item->cursize);
	return true;
}

/*
==================
SV_WriteConfigstring

Appends configstring index with the text s to dest as SV_WriteSpawnItem does. False when it does not fit.
==================
*/
static qboolean SV_WriteConfigstring (sizebuf_t *dest, int index, char *s, int end)
{
	byte		buf[MAX_MSGLEN];
	sizebuf_t	item;

	SZ_Init (&item, buf, sizeof(buf));
	MSG_WriteByte (&item, svc_configstring);
	MSG_WriteShort (&item, index);
	MSG_WriteString (&item, s);
	return SV_WriteSpawnItem (dest, &item, end);
}

/*
==================
SV_WriteConfigstrings

Writes the configstrings from start on into dest while they fit in end bytes, and returns the
next one to write (MAX_CONFIGSTRINGS: all are written). kpded2's download list (SV_DownloadIndex) takes the place of the
image names, which follow at begin (SV_Begin_f).
==================
*/
static int SV_WriteConfigstrings (sizebuf_t *dest, int start, int end)
{
	char		*s;

	while (start < MAX_CONFIGSTRINGS)
	{
		s = sv.configstrings[start];
		if (sv.num_dlnames && start >= CS_IMAGES && start < CS_IMAGES + MAX_IMAGES)
		{
			if (start - CS_IMAGES >= sv.num_dlnames)
			{
				start = CS_IMAGES + MAX_IMAGES;
				continue;
			}
			s = sv.dlnames[start - CS_IMAGES];
		}
		else if (!s[0])
		{
			start++;
			continue;
		}

		if (!SV_WriteConfigstring (dest, start, s, end))
			break;
		start++;
	}
	return start;
}

/*
==================
SV_WriteImageNames

As SV_WriteConfigstrings for the image names that kpded2's download list put off until begin (SV_Begin_f): the image
configstrings from start on, and the empty ones below the length of the list, which the list replaced. Returns the
next one to write (MAX_IMAGES: all are written).
==================
*/
static int SV_WriteImageNames (sizebuf_t *dest, int start, int end)
{
	for ( ; start < MAX_IMAGES; start++)
	{
		if (!sv.configstrings[CS_IMAGES + start][0] && start >= sv.num_dlnames)
			continue;
		if (!SV_WriteConfigstring (dest, CS_IMAGES + start, sv.configstrings[CS_IMAGES + start], end))
			break;
	}
	return start;
}

/*
==================
SV_WriteBaselines

As SV_WriteConfigstrings for the entity baselines.
==================
*/
static int SV_WriteBaselines (sizebuf_t *dest, int start, int end)
{
	byte			buf[MAX_MSGLEN];
	sizebuf_t		item;
	entity_state_t	nullstate;
	entity_state_t	*base;

	SZ_Init (&item, buf, sizeof(buf));
	memset (&nullstate, 0, sizeof(nullstate));
	for ( ; start < MAX_EDICTS; start++)
	{
		base = &sv.baselines[start];
		if (!base->modelindex && !base->sound && !base->effects)
			continue;

		SZ_Clear (&item);
		MSG_WriteByte (&item, svc_spawnbaseline);
		MSG_WriteDeltaEntity (&nullstate, base, &item, true, true, 0, 100);
		if (!SV_WriteSpawnItem (dest, &item, end))
			break;
	}
	return start;
}

// the most spawn data a compressed datagram is tried with (the compressed data must still fit the datagram). The
// community patch's client decompresses at most 8192 bytes from one svc_cpacket
#define SPAWN_RAW_MAX	8000

/*
==================
SV_WriteSpawnData

Writes the next configstrings, then baselines, into dest while they fit in end bytes, and moves the client's cursor. For
a client that sent begin to a server with a download list: the next image names, and spawn_begin after the last.
==================
*/
static void SV_WriteSpawnData (client_t *cl, sizebuf_t *dest, int end)
{
	if (cl->spawn_stage == spawn_images)
	{
		cl->spawn_next = SV_WriteImageNames (dest, cl->spawn_next, end);
		if (cl->spawn_next == MAX_IMAGES)
			cl->spawn_stage = spawn_begin;
	}
	if (cl->spawn_stage == spawn_configstrings)
	{
		cl->spawn_next = SV_WriteConfigstrings (dest, cl->spawn_next, end);
		if (cl->spawn_next == MAX_CONFIGSTRINGS)
		{
			cl->spawn_stage = spawn_baselines;
			cl->spawn_next = 0;
		}
	}
	if (cl->spawn_stage == spawn_baselines)
	{
		cl->spawn_next = SV_WriteBaselines (dest, cl->spawn_next, end);
		if (cl->spawn_next == MAX_EDICTS)
			cl->spawn_stage = spawn_none;
	}
}

/*
==================
SV_WriteCompressedSpawnData

For a client that sent "cmp=1": the spawn data of a datagram as one svc_cpacket, a raw DEFLATE stream of the messages
(client/cl_xdl.h). The data is written for as many bytes as then compress to fit in end; a try that does not fit is
taken back and made smaller. False when nothing could be written that way (the data goes out as it is).
==================
*/
static qboolean SV_WriteCompressedSpawnData (client_t *cl, int end)
{
	byte			raw[SPAWN_RAW_MAX], packed[MAX_MSGLEN];
	sizebuf_t		buf;
	sizebuf_t		*message = &cl->netchan.message;
	spawn_stage_t	stage = cl->spawn_stage;
	int				next = cl->spawn_next;
	int				limit, room, n;

	room = end - message->cursize - 3;
	if (room < 1)
		return false;
	if (room > (int)sizeof(packed))
		room = (int)sizeof(packed);

	for (limit = SPAWN_RAW_MAX; limit >= 256; limit -= limit / 4)
	{
		SZ_Init (&buf, raw, sizeof(raw));
		cl->spawn_stage = stage;
		cl->spawn_next = next;
		SV_WriteSpawnData (cl, &buf, limit);
		n = SV_Deflate (raw, buf.cursize, packed, room);
		if (n >= 0 && n < buf.cursize)
		{
			MSG_WriteByte (message, svc_cpacket);
			MSG_WriteShort (message, n);
			SZ_Write (message, packed, n);
			return true;
		}
	}
	cl->spawn_stage = stage;
	cl->spawn_next = next;
	return false;
}

// the room the command that ends the last datagram of image names takes: its svc_stufftext and its longest text
#define SPAWN_CLOSE_BEGIN	(1 + (int)sizeof("cmd begin -2147483648 -2147483648\n"))

/*
==================
SV_PushSpawn

Sends the spawn data of a connecting client that sent new: whenever its last reliable message has been acknowledged, the
next configstrings, then baselines, that fit in a datagram, ending in cmd spawnack, and after the last of them precache.
A client that sent "cmp=1" gets them compressed (sv_compress). The same for the image names a client that sent begin to a
server with a download list is sent (SV_Begin_f), the last datagram ending in cmd begin instead of precache.
==================
*/
void SV_PushSpawn (client_t *cl)
{
	int		end = cl->netchan.message.maxsize - (cl->spawn_stage == spawn_images ? SPAWN_CLOSE_BEGIN : SPAWN_CLOSE);

	if (cl->state != cs_connected || cl->spawn_stage == spawn_none || !Netchan_CanReliable (&cl->netchan))
		return;

	// the acknowledgement of the last datagram, if it was not sent twice, tells the round trip
	if (cl->spawn_sent && curtime - cl->spawn_sent < RESEND_WAIT_MAX)
		cl->spawn_rtt = cl->spawn_rtt ? (3 * cl->spawn_rtt + curtime - cl->spawn_sent) / 4 : curtime - cl->spawn_sent;

	if (!(cl->compress && sv_compress->value && SV_WriteCompressedSpawnData (cl, end)))
		SV_WriteSpawnData (cl, &cl->netchan.message, end);

	MSG_WriteByte (&cl->netchan.message, svc_stufftext);
	if (cl->spawn_stage == spawn_none)
		MSG_WriteString (&cl->netchan.message, va("precache %i\n", svs.spawncount));
	else if (cl->spawn_stage == spawn_begin)
	{	// the client sends begin again, with the index past the images: ClientBegin then writes to an empty message
		MSG_WriteString (&cl->netchan.message, va("cmd begin %i %i\n", svs.spawncount, MAX_IMAGES));
		cl->spawn_stage = spawn_none;
	}
	else
		MSG_WriteString (&cl->netchan.message, "cmd spawnack\n");
	// the last datagram is not timed, so the next handshake (a new level) does not time its first one from it
	cl->spawn_sent = cl->spawn_stage == spawn_none ? 0 : curtime;
}

/*
==================
SV_ResendWait

How long a connecting client's datagram may stay unacknowledged before the server sends it again: the round trip the
spawn data has shown, and the margin the client takes to answer; at most RESEND_WAIT_MAX, which is also the wait where
the round trip is not known.
==================
*/
int SV_ResendWait (const client_t *cl)
{
	int		wait;

	if (cl->state != cs_connected || cl->spawn_stage == spawn_none || !cl->spawn_rtt)
		return RESEND_WAIT_MAX;
	wait = cl->spawn_rtt + SPAWN_RESEND_MARGIN;
	return wait < RESEND_WAIT_MAX ? wait : RESEND_WAIT_MAX;
}

/*
==================
SV_SpawnAck_f

The answer to the cmd spawnack that ends a datagram of spawn data: nothing to do.
==================
*/
static void SV_SpawnAck_f (void)
{
}

/*
==================
SV_Begin_f
==================
*/
void SV_Begin_f (void)
{
	Com_DPrintf ("Begin() from %s\n", sv_client->name);

	// handle the case of a level changing while a client was connecting
	if ( atoi(Cmd_Argv(1)) != svs.spawncount )
	{
		if (sv.demofile)
			return;
		Com_Printf ("SV_Begin_f from different level\n");
		SV_New_f ();
		return;
	}

	// kpded2's download list took the place of the image names (SV_Configstrings_f): the real ones go out first, in full
	// datagrams (SV_PushSpawn), the last of which has the client send "cmd begin <spawncount> <MAX_IMAGES>" so that
	// ClientBegin writes to an empty message. While the names go out, a begin from the client is ignored.
	if (sv.num_dlnames && sv_client->state == cs_connected)
	{
		int		start = Cmd_Argc () > 2 ? atoi (Cmd_Argv (2)) : 0;

		if (start < 0)
			start = 0;
		if (start < MAX_IMAGES)
		{
			if (sv_client->spawn_stage == spawn_none)
			{
				sv_client->spawn_stage = spawn_images;
				sv_client->spawn_next = start;
			}
			return;
		}
	}

	SV_ClientBegin (sv_client);
}

/*
==================
SV_ClientBegin

The client is spawned into the game
==================
*/
void SV_ClientBegin (client_t *cl)
{
	sv_client = cl;
	sv_player = cl->edict;
	cl->state = cs_spawned;

	// the file of a finished download stays loaded until here, for a chunk the client asks for again
	SV_FreeDownload (cl);

	memset (cl->events, 0, sizeof (cl->events));		// no kept event crosses a level change
	SV_TellGameRate (cl);

	KPLOG (LA_SERVER, LL_DEBUG, "client.begin", "slot=%d lev=%d server_frame=%d protocol=%s", (int)(cl - svs.clients),
		sv.lev, sv.framenum, cl->kpnp.id ? "kpnp" : "32");
	// call the game begin function
	ge->ClientBegin (sv_player);

	Cbuf_InsertFromDefer ();
}

//=============================================================================

// Kingpin chunked download (1K blocks, optional reliable "nextdl2" path)
void SV_NextDownloadChunk_f (void)
{
	int		size;
	int		r;
	char	*s;
	int		chunk;
	sizebuf_t	*msgm;
	int		unreliable;

	if (!sv_client->download)
		return;

	if (!strcmp (Cmd_Argv(0), "nextdl2"))
	{
		s = Cmd_Argv(1);
		if (!s || !*s)
			return;
		chunk = atoi (s);
		if (chunk < 0 || chunk > sv_client->downloadsize / 1024)
			return;		// not a position in the file
		unreliable = 0;
		msgm = &sv_client->netchan.message2;
	}
	else
	{
		chunk = sv_client->downloadcount / 1024;
		unreliable = 1;
		msgm = &sv_client->netchan.message;
	}

	sv_client->downloadcount = chunk * 1024;

	r = sv_client->downloadsize - sv_client->downloadcount;
	if (r > 1024)
		r = 1024;

	MSG_WriteByte (msgm, svc_pushdownload);
	MSG_WriteShort (msgm, r);
	MSG_WriteLong (msgm, sv_client->downloadsize);
	MSG_WriteLong (msgm, sv_client->downloadid);
	MSG_WriteLong (msgm, chunk);

	sv_client->downloadcount += r;
	size = sv_client->downloadsize;
	if (!size)
		size = 1;
	SZ_Write (msgm, sv_client->download + sv_client->downloadcount - r, r);

	if (!unreliable)
	{
		Netchan_Transmit (&sv_client->netchan, sv_client->netchan.message2.cursize, sv_client->netchan.message2_buf);
		SZ_Clear (&sv_client->netchan.message2);
	}
}

/*
==================
SV_LoadDownload

Loads the file of a download request (SV_FileSendable) into sv_client->download. False when there is nothing to send.
==================
*/
static qboolean SV_LoadDownload (char *name)
{
	sv_client->downloadsize = FS_LoadFile (name, (void **)&sv_client->download);
	return sv_client->download != NULL;
}

/*
==================
SV_BeginDownload5_f

Kingpin "download" variant with a third (resume offset in KB) argument; the
second argument is stored in the Kingpin client_t member.
==================
*/
void SV_BeginDownload5_f (void)
{
	char	*name;
	int		offset = 0;
	int		kpval;

	name = Cmd_Argv(1);
	kpval = atoi(Cmd_Argv(2));

	if (Cmd_Argc() > 3)
		offset = atoi(Cmd_Argv(3));		// in KB

	if (!SV_FileSendable (name) || !SV_FileForVersion (name, sv_client->client_version))
	{
		MSG_WriteByte (&sv_client->netchan.message, 24 /* Kingpin svc_download */);
		MSG_WriteShort (&sv_client->netchan.message, -1);
		MSG_WriteByte (&sv_client->netchan.message, 0);
		return;
	}

	SV_FreeDownload (sv_client);

	sv_client->downloadid = kpval;

	if (!SV_LoadDownload (name)
		|| !sv_client->downloadsize
		|| offset < 0 || offset > sv_client->downloadsize / 1024)
	{
		Com_DPrintf ("Couldn't download %s to %s\n", name, sv_client->name);
		SV_FreeDownload (sv_client);

		MSG_WriteByte (&sv_client->netchan.message, 24 /* Kingpin svc_download */);
		MSG_WriteShort (&sv_client->netchan.message, -1);
		MSG_WriteByte (&sv_client->netchan.message, 0);
		return;
	}

	sv_client->downloadcount = offset << 10;
	SV_NextDownloadChunk_f ();
	Com_DPrintf ("Downloading %s to %s\n", name, sv_client->name);
}

//=============================================================================

/*
==================
SV_NextDownload_f
==================
*/
void SV_NextDownload_f (void)
{
	int		r;
	int		percent;
	int		size;

	if (!sv_client->download)
		return;

	r = sv_client->downloadsize - sv_client->downloadcount;
	if (r > 1024)
		r = 1024;

	MSG_WriteByte (&sv_client->netchan.message, svc_download);
	MSG_WriteShort (&sv_client->netchan.message, r);

	sv_client->downloadcount += r;
	size = sv_client->downloadsize;
	if (!size)
		size = 1;
	percent = sv_client->downloadcount*100/size;
	MSG_WriteByte (&sv_client->netchan.message, percent);
	SZ_Write (&sv_client->netchan.message,
		sv_client->download + sv_client->downloadcount - r, r);

	if (sv_client->downloadcount != sv_client->downloadsize)
		return;

	SV_FreeDownload (sv_client);
}

/*
==================
SV_BeginDownload_f
==================
*/
void SV_BeginDownload_f(void)
{
	char	*name;
	int offset = 0;

	name = Cmd_Argv(1);

	if (Cmd_Argc() > 2)
		offset = atoi(Cmd_Argv(2)); // downloaded offset

	if (!SV_FileSendable (name) || !SV_FileForVersion (name, sv_client->client_version))
	{
		MSG_WriteByte (&sv_client->netchan.message, svc_download);
		MSG_WriteShort (&sv_client->netchan.message, -1);
		MSG_WriteByte (&sv_client->netchan.message, 0);
		return;
	}


	SV_FreeDownload (sv_client);

	sv_client->downloadcount = offset;

	if (!SV_LoadDownload (name)
		// the resume offset must be inside the file
		|| offset < 0 || offset > sv_client->downloadsize)
	{
		Com_DPrintf ("Couldn't download %s to %s\n", name, sv_client->name);
		SV_FreeDownload (sv_client);

		MSG_WriteByte (&sv_client->netchan.message, svc_download);
		MSG_WriteShort (&sv_client->netchan.message, -1);
		MSG_WriteByte (&sv_client->netchan.message, 0);
		return;
	}

	SV_NextDownload_f ();
	Com_DPrintf ("Downloading %s to %s\n", name, sv_client->name);
}



//============================================================================


/*
=================
SV_Disconnect_f

The client is going to disconnect, so remove the connection immediately
=================
*/
void SV_Disconnect_f (void)
{
//	SV_EndRedirect ();
	SV_DropClient (sv_client);	
}


/*
==================
SV_ShowServerinfo_f

Dumps the serverinfo info string
==================
*/
void SV_ShowServerinfo_f (void)
{
	Info_Print (Cvar_Serverinfo());
}


void SV_Nextserver (void)
{
	char	*v;

	//ZOID, ss_pic can be nextserver'd in coop mode
	if (sv.state == ss_game || sv.state == ss_pic)
		return;		// can't nextserver while playing a normal game

	svs.spawncount++;	// make sure another doesn't sneak in
	v = Cvar_VariableString ("nextserver");
	if (!v[0])
		Cbuf_AddText ("killserver\n");
	else
	{
		Cbuf_AddText (v);
		Cbuf_AddText ("\n");
	}
	Cvar_Set ("nextserver","");
}

// Kingpin addition: tells the client to upgrade, then refuses the (pushed) download
void SV_UpgradeRequired (void)
{
	MSG_WriteByte (&sv_client->netchan.message, svc_stufftext);
	MSG_WriteString (&sv_client->netchan.message, va("echo You must upgrade before you can download from this server.\n") );
	MSG_WriteByte (&sv_client->netchan.message, svc_pushdownload);
	MSG_WriteShort (&sv_client->netchan.message, -1);
	MSG_WriteByte (&sv_client->netchan.message, 0);
}

/*
==================
SV_Nextserver_f

A cinematic has completed or been aborted by a client, so move
to the next server,
==================
*/
void SV_Nextserver_f (void)
{
	if ( atoi(Cmd_Argv(1)) != svs.spawncount ) {
		return;		// leftover from last server
	}

	SV_Nextserver ();
}

typedef struct
{
	char	*name;
	void	(*func) (void);
	qboolean	signon;		// protocol 32's sign-on and download: nothing over KPNP
} ucmd_t;

static void SV_Null_f (void)
{
}

// "\x7Fp" from a patched client: "upd N" asks for N updates a second (0 or none: the server's rate), only while a game
// runs above 10 frames a second (a demo, a picture or a cinematic runs at 10)
static void SV_Patch_f (void)
{
	if (sv_client->varfps && svs.frame_msec != SV_BASE_MSEC && !strcmp (Cmd_Argv (1), "upd"))
		SV_SetUpdateRate (sv_client, atoi (Cmd_Argv (2)));
}

// "sinfo": the server's frame rate and the client's update rate
static void SV_ServerRates_f (void)
{
	SV_ClientPrintf (sv_client, PRINT_HIGH, "Server: %i frames a second (%i ms)\nYou: %i updates a second (%i ms)\n",
		SV_SERVER_FPS, svs.frame_msec, SV_CLIENT_FPS (sv_client), SV_CLIENT_MSEC (sv_client));
}

/*
==================
SV_SetUpdateRate

Sets a client's update rate to the highest the server offers up to want (10 below SV_FAST_RATE); a KPNP client's
stays the server's
==================
*/
void SV_SetUpdateRate (client_t *cl, int want)
{
	int		fps, r;

	if (cl->kpnp.id)
		return;		// a KPNP client follows its level's tick: every server frame
	fps = SV_SERVER_FPS;
	if (want <= 0 || want > fps)
		want = fps;
	if (cl->rate < SV_FAST_RATE)
		want = 10;

	// a multiple of 10 that divides the server's rate (10 always does)
	r = want < 10 ? 10 : want - want % 10;
	while (r > 10 && fps % r)
		r -= 10;

	cl->framediv = fps / r;
	cl->oldacks = 0;
	SV_TellGameRate (cl);
	if (cl->varfps && cl->state >= cs_connected)
	{
		MSG_WriteByte (&cl->netchan.message, svc_stufftext);
		MSG_WriteString (&cl->netchan.message, va ("\x7fp upd %i\n", r));
	}
}

ucmd_t ucmds[] =
{
	// auto issued
	{"new", SV_New_f, true},
	{"configstrings", SV_Configstrings_f, true},
	{"baselines", SV_Baselines_f, true},
	{"begin", SV_Begin_f, true},
	{"spawnack", SV_SpawnAck_f, true},

	{"nextserver", SV_Nextserver_f},

	{"disconnect", SV_Disconnect_f},

	// issued by hand at client consoles	
	{"info", SV_ShowServerinfo_f},
	{"sinfo", SV_ServerRates_f},

	// Kingpin chunked-download commands first, then the Quake II pair
	{"download5", SV_BeginDownload5_f, true},
	{"nextdl2", SV_NextDownloadChunk_f, true},
	{"download2", SV_UpgradeRequired, true},
	{"download3", SV_UpgradeRequired, true},
	{"download4", SV_UpgradeRequired, true},
	{"download", SV_BeginDownload_f, true},
	{"nextdl", SV_NextDownload_f, true},

	// kpded2's client commands ("\x7Fp" from patched clients: "upd" is handled, "cmp" and the rest ignored; "\x7Fc" / "\x7Fn"
	// cvar answers: nothing to do here); none is handed to the game, which would take them for chat
	{"\x7fp", SV_Patch_f},
	{"\x7f" "c", SV_Null_f},
	{"\x7fn", SV_Null_f},

	{NULL, NULL}
};

// a protocol 32 sign-on or download command from a KPNP client, which signs on through KPNP and downloads nothing:
// counted, not run
static qboolean SV_IgnoredOverKpnp (const ucmd_t *u)
{
	if (!u->signon || !sv_client->kpnp.id)
		return false;
	sv_client->kpnp.counts.signon_ignored++;
	Com_DPrintf ("%s's \"%s\" ignored: KPNP client\n", sv_client->name, u->name);
	return true;
}

// a mark's number: argument 1 when it is all digits and fits an int (*first, where its text starts, is then 2), else 0
// (*first 1)
static int SV_MarkNumber (int *first)
{
	const char	*s = Cmd_Argv (1);
	int			n = 0;

	*first = 1;
	if (!*s)
		return 0;
	for ( ; *s; s++)
	{
		if (*s < '0' || *s > '9' || n > (INT_MAX - (*s - '0')) / 10)
			return 0;
		n = n * 10 + (*s - '0');
	}
	*first = 2;
	return n;
}

// c onto a mark's text (*len characters so far): false when it is left out, as it is not printable ASCII, is '"', or
// the text is full
static qboolean SV_MarkPut (char *text, int *len, int c)
{
	if (c < ' ' || c > '~' || c == '"' || *len >= MARK_TEXT_MAX)
		return false;
	text[(*len)++] = (char)c;
	return true;
}

// a mark's text in text (MARK_TEXT_MAX + 1 bytes): its arguments from first on, joined by spaces; whether a character
// was left out
static qboolean SV_MarkText (int first, char *text)
{
	const char	*s;
	int			i, len = 0;
	qboolean	cut = false;

	for (i = first; i < Cmd_Argc (); i++)
	{
		if (i > first && !SV_MarkPut (text, &len, ' '))
			cut = true;
		for (s = Cmd_Argv (i); *s; s++)
			if (!SV_MarkPut (text, &len, (unsigned char)*s))
				cut = true;
	}
	text[len] = 0;
	return cut;
}

/*
==================
SV_Mark

A player's mark (a note it sends to find its moment in the logs): its event, at most one every MARK_LOG_MSEC of each
slot, and the command made over in one form for the game: mark <n> "<text>"
==================
*/
static void SV_Mark (void)
{
	movewho_t	who;
	char		keys[MOVEWATCH_KEYS], text[MARK_TEXT_MAX + 1];
	int			n, first, skipped;
	qboolean	cut;

	n = SV_MarkNumber (&first);
	cut = SV_MarkText (first, text);
	if (KPLog_Limit (&sv_client->mark_limit, svs.realtime, MARK_LOG_MSEC, &skipped))
	{
		SV_MoveWho (sv_client, &who);
		KPLOG (LA_CORE, LL_INFO, "mark", "%s n=%d text=%s cut=%d pos=%.12g,%.12g,%.12g skipped=%d",
			Movewatch_Keys (&who, keys, sizeof(keys)), n, KPLog_Q (text), cut, sv_player->s.origin[0],
			sv_player->s.origin[1], sv_player->s.origin[2], skipped);
		Movewatch_Trail (&who, "mark");
	}
	Cmd_TokenizeString (va ("mark %d \"%s\"", n, text), false);
}

/*
==================
SV_ExecuteUserCommand
==================
*/
void SV_ExecuteUserCommand (char *s)
{
	ucmd_t	*u;
	
	Cmd_TokenizeString (s, false);
	sv_player = sv_client->edict;

//	SV_BeginRedirect (RD_CLIENT);

	for (u=ucmds ; u->name ; u++)
		if (!strcmp (Cmd_Argv(0), u->name) )
		{
			if (!SV_IgnoredOverKpnp (u))
				u->func ();
			break;
		}

	// the host's own client carries its activate button in this command; another client's press is only the game's
	if (!strcmp (Cmd_Argv(0), "+activate"))
	{
		if (sv_client->netchan.remote_address.type == NA_LOOPBACK)
			KeyDown (&in_activate);
	}
	else if (!strcmp (Cmd_Argv(0), "-activate"))
	{
		if (sv_client->netchan.remote_address.type == NA_LOOPBACK)
			KeyUp (&in_activate);
		return;
	}

	if (!u->name && sv.state == ss_game)
	{
		if (!Q_stricmp (Cmd_Argv (0), "mark"))
			SV_Mark ();
		ge->ClientCommand (sv_player);
	}

//	SV_EndRedirect ();
}

/*
===========================================================================

USER CMD EXECUTION

===========================================================================
*/



/*
==================
SV_AckedTime

The time of the frame a move acknowledges, for lag compensation, or -1 when it is not one the server still holds (or its
time would not fit an int). The frame is numbered at the client's update rate. Only the window is checked, not that
this client was sent that frame: a newer claim only shortens the rewind.
==================
*/
static int SV_AckedTime (const client_t *cl, int lastframe)
{
	int		now, interval;

	now = SV_CLIENT_FRAME (cl);
	interval = SV_CLIENT_MSEC (cl);
	if (lastframe > 0 && lastframe <= now && lastframe > now - UPDATE_BACKUP && lastframe <= INT_MAX / interval)
		return lastframe * interval;
	return -1;
}

#define	STALE_ACKS	20		// changes in a row to a frame older than the window that lower a client's update rate a step

/*
==================
SV_AckFrame

A move's acknowledged frame, numbered at the client's update rate, when it differs from the last one: a ping sample for
a frame the server sent and still holds; a client faster than 10 a second whose acknowledged frame keeps falling behind
the window (its deltas keep failing) is lowered one step. A number above the current frame (the numbering before a
rate change, or a client that made it up) is stored and otherwise ignored.
==================
*/
static void SV_AckFrame (client_t *cl, int lastframe)
{
	int		now;

	if (lastframe == cl->lastframe)
		return;
	cl->lastframe = lastframe;
	if (lastframe <= 0)
		return;

	now = SV_CLIENT_FRAME (cl);
	if (lastframe <= now - UPDATE_BACKUP)
	{
		if (SV_CLIENT_MSEC (cl) < SV_BASE_MSEC && ++cl->oldacks >= STALE_ACKS)
			SV_SetUpdateRate (cl, SV_CLIENT_FPS (cl) - 1);
		return;
	}
	if (lastframe > now)
		return;
	cl->oldacks = 0;
	cl->frame_latency[lastframe & (LATENCY_COUNTS-1)] = svs.realtime - cl->frames[lastframe & UPDATE_MASK].senttime;
}

void SV_ClientThink (client_t *cl, usercmd_t *cmd)

{
	movewho_t	who;

	SV_AntilagThink (cl->edict, cmd->msec);
	cl->commandMsec -= cmd->msec;

	if (cl->commandMsec < 0 && sv_enforcetime->value )
	{
		Com_DPrintf ("commandMsec underflow from %s\n", cl->name);
		return;
	}

	SV_MoveWho (cl, &who);
	Movelevel_ServerPlayer (&who, cl->snapfix, cl->movevalues, &cl->movestate);
	ge->ClientThink (cl->edict, cmd);
	Movelevel_ServerPlayer (NULL, false, NULL, NULL);
}

// an entity's number for the movement watch; -1 for NULL, -2 when ent does not point to the start of one of the game's
// entities
static int SV_WatchEntity (struct edict_s *ent)
{
	uintptr_t	at = (uintptr_t)ent, base = (uintptr_t)ge->edicts, size = (uintptr_t)ge->edict_size;

	if (!ent)
		return -1;
	if (!base || ge->edict_size <= 0 || ge->num_edicts <= 0 || at < base || (at - base) % size
		|| (at - base) / size >= (uintptr_t)ge->num_edicts)
		return -2;
	return (int)((at - base) / size);
}

// an entity's model for the movement watch: "-" none, the model table's name, or "#N" for an index past it
static void SV_WatchModel (int model, char *out, int size)
{
	const char	*name = model > 0 && model < SV_TableSize (RT_MODELS) ? SV_TableName (RT_MODELS, model) : "";

	if (!model)
		name = "-";
	if (name[0])
		snprintf (out, (size_t)size, "%s", name);
	else
		snprintf (out, (size_t)size, "#%d", model);
}

// an entity's description for the movement watch, from the part of edict_t the game shares
static void SV_WatchDescribe (struct edict_s *ent, movewatch_ent_t *out)
{
	memset (out, 0, sizeof(*out));
	out->number = SV_WatchEntity (ent);
	out->owner = -1;
	out->player = -1;
	if (out->number < 0)
	{
		out->model[0] = '-';
		return;
	}
	SV_WatchModel (ent->s.modelindex, out->model, sizeof(out->model));
	out->inuse = ent->inuse;
	out->solid = (int)ent->solid;
	VectorCopy (ent->s.origin, out->origin);
	VectorCopy (ent->absmin, out->absmin);
	VectorCopy (ent->absmax, out->absmax);
	out->owner = SV_WatchEntity (ent->owner);
	out->svflags = ent->svflags;
	out->clipmask = ent->clipmask;
	if (out->number >= 1 && out->number <= maxclients->value)
		out->player = out->number - 1;
}

void SV_MoveWho (client_t *cl, movewho_t *who)
{
	memset (who, 0, sizeof(*who));
	who->record = &cl->movewatch;
	who->slot = (int)(cl - svs.clients);
	who->name = cl->name;
	who->conn = cl->kpnp.id;
	who->map = sv.name;
	who->lev = sv.lev;
	who->frame = sv.framenum;
	who->frame_msec = svs.frame_msec;
	who->entity = SV_WatchEntity;
	who->describe = SV_WatchDescribe;
}

int *SV_ClientMoveValues (int client)
{
	if (client < 0 || client >= maxclients->value || svs.clients[client].state < cs_connected)
		return NULL;
	return svs.clients[client].movevalues;
}

pmstate_t *SV_ClientMoveState (int client)
{
	if (client < 0 || client >= maxclients->value || svs.clients[client].state < cs_connected)
		return NULL;
	return &svs.clients[client].movestate;
}



/*
==================
SV_SetUserinfo

The client's userinfo becomes s, cut to what the slot holds
==================
*/
void SV_SetUserinfo (client_t *cl, const char *s, size_t len)
{
	if (len > sizeof(cl->userinfo) - 1)
		len = sizeof(cl->userinfo) - 1;
	memcpy (cl->userinfo, s, len);
	cl->userinfo[len] = 0;
	SV_UserinfoChanged (cl);
}

#define	MAX_STRINGCMDS	8
/*
===================
SV_ExecuteClientMessage

The current net_message is parsed for the given client
===================
*/
void SV_ExecuteClientMessage (client_t *cl)
{
	int		c;
	char	*s;

	usercmd_t	nullcmd;
	usercmd_t	oldest, oldcmd, newcmd;
	int		net_drop;
	int		stringCmdCount;
	int		checksum, calculatedChecksum;
	int		checksumIndex;
	qboolean	move_issued;
	int		lastframe;

	sv_client = cl;
	sv_player = sv_client->edict;

	// only allow one move command
	move_issued = false;
	stringCmdCount = 0;

	while (1)
	{
		if (net_message.readcount > net_message.cursize)
		{
			Com_Printf ("SV_ReadClientMessage: badread\n");
			SV_DropClient (cl);
			return;
		}	

		c = MSG_ReadByte (&net_message);
		if (c == -1)
			break;
				
		switch (c)
		{
		default:
			Com_Printf ("SV_ReadClientMessage: unknown command char\n");
			SV_DropClient (cl);
			return;
						
		case clc_nop:
			break;

		case clc_userinfo:
			s = MSG_ReadString (&net_message);
			SV_SetUserinfo (cl, s, strlen (s));
			break;

		case clc_move:
			if (move_issued)
				return;		// someone is trying to cheat...

			move_issued = true;
			checksumIndex = net_message.readcount;
			checksum = MSG_ReadByte (&net_message);
			lastframe = MSG_ReadLong (&net_message);
			SV_AckFrame (cl, lastframe);

			memset (&nullcmd, 0, sizeof(nullcmd));
			MSG_ReadDeltaUsercmd (&net_message, &nullcmd, &oldest);
			MSG_ReadDeltaUsercmd (&net_message, &oldest, &oldcmd);
			MSG_ReadDeltaUsercmd (&net_message, &oldcmd, &newcmd);

			// a move that ends before its last field has no checksummed bytes to read
			if (net_message.readcount > net_message.cursize)
			{
				Com_Printf ("SV_ReadClientMessage: badread\n");
				SV_DropClient (cl);
				return;
			}

			if ( cl->state != cs_spawned )
			{
				cl->lastframe = -1;
				break;
			}

			// if the checksum fails, ignore the rest of the packet
			calculatedChecksum = COM_BlockSequenceCRCByte (
				net_message.data + checksumIndex + 1,
				net_message.readcount - checksumIndex - 1,
				cl->netchan.incoming_sequence, cl->challenge);

			if (calculatedChecksum != checksum)
			{
				Com_DPrintf ("Failed command checksum for %s\n", 
					cl->name);
				return;
			}

			if (!sv_paused->value)
			{
				net_drop = cl->netchan.dropped;
				SV_AntilagAck (cl->edict, SV_AckedTime (cl, lastframe), SV_CLIENT_MSEC (cl));
				if (net_drop < 20)
				{

//if (net_drop > 2)

//	Com_Printf ("drop %i\n", net_drop);
					while (net_drop > 2)
					{
						SV_ClientThink (cl, &cl->lastcmd);

						net_drop--;
					}
					if (net_drop > 1)
						SV_ClientThink (cl, &oldest);

					if (net_drop > 0)
						SV_ClientThink (cl, &oldcmd);

				}
				SV_ClientThink (cl, &newcmd);
			}

			cl->lastcmd = newcmd;
			break;

		case clc_stringcmd:	
			s = MSG_ReadString (&net_message);

			// malicious users may try using too many string commands
			if (++stringCmdCount < MAX_STRINGCMDS)
				SV_ExecuteUserCommand (s);

			if (cl->state == cs_zombie)
				return;	// disconnect command
			break;
		}
	}
}

