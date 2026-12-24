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
*/
/*
 * svrec.c: the server log (tests/README.md, "The server log"). The datagrams the server reads from and sends to each
 * scripted client, taken at the host's packet queue, what it prints, and after each wake in which a server frame ran,
 * its state, read from its own variables (sv, svs and the game's edicts) and written as text, one record per line:
 *   svrec 1, host os= arch= cc= protocol= game= wake=         the header
 *   wake <time> msec=                       a wake, written before the first line it causes
 *   oob in|out <client> "<text>"            a connectionless datagram from or to a scripted client
 *   in <client> seq= rel= ack= relack= qport= len= sha= [str=] [info=] [move sum= last= field=...] hex=
 *                                           a datagram the server read, with the commands it carries
 *   out <client> seq= rel= ack= relack= len= sha= hex=        a datagram the server sent
 *   con "<text>"                            what the server printed
 *   kin|kout <client> len= sha= hex=        a datagram from or to a scripted client accepted as a KPNP client
 *   kpnp <client> "<text>"                  what such a client's library told it (accepted, connected, level, tables,
 *                                           ready, each snapshot, event and unit of game bytes, statistics, closed:
 *                                           svkpnp.c)
 *   hs <client> packets= data=              a scripted client with the option handshake reached its precache: the
 *                                           reliable datagrams it was sent since its new, and a hash of the
 *                                           configstrings and baselines in them
 *   frame <framenum> time= realtime=        a server frame ran; the lines up to its c line hold what changed
 *   sv state= spawncount= name= serverinfo=                   the server's own state (the serverinfo without its
 *                                                             version, which has a line of its own)
 *   version "<text>"                        the serverinfo's version, when it changes; no hash reads it
 *   cs <index> "<string>"                   a configstring
 *   base <number> field=...                 an entity baseline
 *   e <number> field=... | ed.field=...     an entity in use: its state, then what the engine keeps on the edict (an
 *                                           entity that was not in use at the last frame is written even if none
 *                                           changed)
 *   x <number>                              an entity that is no longer in use
 *   ps <slot> field=...                     the player state of a client in the game (slots count from 1)
 *   files entries= / file <index> path= len= hash= flags=   the server's list of the level's files (SV_FileOf), before
 *                                           the paths the protocol refuses are left out, written when it differs from
 *                                           the last one written: each entry's path, length, the first 8 hex digits of
 *                                           its SHA-256 and its flags (1 needed, 2 in-band). The cl line's file= counts
 *                                           the entries sent, which can differ from <index>
 *   cl <slot> state= name= field=...        the server's record of a client; client= is the scripted client at its
 *                                           address
 *   c <framenum>                            the end of the frame
 *   ge NAME ... | gi NAME ...               a call into the game, a call the game made (gitrace.c)
 * Fields are written by name (rrfields.h); a line holds only what changed since it was last written.
 */
#include "../../server/server.h"
#include "../../qcommon/sha256.h"
#include "../replay/rrtext.h"
#include "../replay/rrfields.h"
#include "../host/host.h"
#include "svclient.h"

// what the engine keeps on an edict besides its state, named apart from the state's fields (both have a solid)
static const rr_field_t link_fields[] =
{
	RRN (edict_t, "ed.linkcount", linkcount, RR_I32, 1),
	RRN (edict_t, "ed.num_clusters", num_clusters, RR_I32, 1),
	RRN (edict_t, "ed.clusternums", clusternums, RR_I32, MAX_ENT_CLUSTERS),
	RRN (edict_t, "ed.headnode", headnode, RR_I32, 1),
	RRN (edict_t, "ed.areanum", areanum, RR_I32, 1),
	RRN (edict_t, "ed.areanum2", areanum2, RR_I32, 1),
	RRN (edict_t, "ed.svflags", svflags, RR_I32, 1),
	RRN (edict_t, "ed.mins", mins, RR_F32, 3),
	RRN (edict_t, "ed.maxs", maxs, RR_F32, 3),
	RRN (edict_t, "ed.absmin", absmin, RR_F32, 3),
	RRN (edict_t, "ed.absmax", absmax, RR_F32, 3),
	RRN (edict_t, "ed.solid", solid, RR_I32, 1),
	RRN (edict_t, "ed.clipmask", clipmask, RR_I32, 1),
	{ NULL }
};

// the server's record of a client, as the log writes it (the state and the name are written apart)
typedef struct
{
	int		client;			// the scripted client at the address (0: none)
	int		lastframe, ping, rate, suppress, commandmsec;
	int		in, out, dropped, rel;		// the netchan's sequences, its count of lost datagrams, its reliable backlog
	int		file;			// the entry of the file list whose file the slot holds ready to send, plus one (0: none)
} client_view_t;

static const rr_field_t client_fields[] =
{
	RRF (client_view_t, client, RR_I32, 1),
	RRF (client_view_t, lastframe, RR_I32, 1),
	RRF (client_view_t, ping, RR_I32, 1),
	RRF (client_view_t, rate, RR_I32, 1),
	RRF (client_view_t, suppress, RR_I32, 1),
	RRF (client_view_t, commandmsec, RR_I32, 1),
	RRF (client_view_t, in, RR_I32, 1),
	RRF (client_view_t, out, RR_I32, 1),
	RRF (client_view_t, dropped, RR_I32, 1),
	RRF (client_view_t, rel, RR_I32, 1),
	RRF (client_view_t, file, RR_I32, 1),
	{ NULL }
};

static const char	*state_names[] = { "free", "zombie", "connected", "spawned" };

static FILE				*out;
static rr_buf_t			buf;
static int				wake_time, wake_msec;
static qboolean			woken, wake_written;	// a wake started; its wake line is written

static int				frame_seen = -1, spawn_seen = -1;
static int				sv_state_seen = -1;
static char				name_seen[MAX_QPATH], serverinfo_seen[MAX_INFO_STRING], version_seen[MAX_INFO_STRING];
static char				cs_seen[MAX_CONFIGSTRINGS][MAX_QPATH];
static entity_state_t	base_seen[MAX_EDICTS];
static edict_t			ent_seen[MAX_EDICTS];
static qboolean			in_use[MAX_EDICTS];
static player_state_t	ps_seen[MAX_CLIENTS];
static int				cl_state_seen[MAX_CLIENTS];
static char				cl_name_seen[MAX_CLIENTS][32];
static client_view_t	cl_seen[MAX_CLIENTS];
static int				slots_seen;				// the slots written so far (maxclients can shrink at a map)

static void Flush (void)
{
	if (!Host_FrameText (buf.p, (int)buf.len))
		fwrite (buf.p, 1, buf.len, out);
	buf.len = 0;
}

// a line is about to be written in this wake: the wake line first
static qboolean Line (void)
{
	if (!out || !woken)
		return false;
	if (!wake_written)
		RR_Printf (&buf, "wake %d msec=%d\n", wake_time, wake_msec);
	wake_written = true;
	return true;
}

static int Long (const byte *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (int)((unsigned)p[3] << 24);
}

// "oob in|out <client> <text>" for a connectionless datagram; false for a sequenced one
static qboolean Connectionless (const char *dir, int client, const byte *data, int len)
{
	char	text[OOB_TEXT];
	int		n = len - 4 < OOB_TEXT - 1 ? len - 4 : OOB_TEXT - 1;

	if (len < 4 || Long (data) != -1)
		return false;
	memcpy (text, data + 4, n);
	text[n] = 0;
	RR_Printf (&buf, "oob %s %d ", dir, client);
	RR_PutString (&buf, text);
	RR_Printf (&buf, "\n");
	return true;
}

// " seq= rel= ack= relack=" from a sequenced datagram's header
static void Header (const byte *data)
{
	int		seq = Long (data), ack = Long (data + 4);

	RR_Printf (&buf, " seq=%d rel=%d ack=%d relack=%d", seq & ~(1u << 31), (unsigned)seq >> 31, ack & ~(1u << 31),
		(unsigned)ack >> 31);
}

// the commands a client's datagram carries after its header and qport
static void Commands (const byte *data, int len)
{
	static byte	copy[MAX_MSGLEN];
	sizebuf_t	msg;
	usercmd_t	nullcmd, oldest, oldcmd, newcmd;
	int			c, sum, last;

	memcpy (copy, data, len);
	SZ_Init (&msg, copy, sizeof(copy));
	msg.cursize = len;
	msg.readcount = 10;
	while ((c = MSG_ReadByte (&msg)) != -1)
	{
		if (c == clc_stringcmd || c == clc_userinfo)
		{
			RR_Printf (&buf, c == clc_stringcmd ? " str=" : " info=");
			RR_PutString (&buf, MSG_ReadString (&msg));
		}
		else if (c == clc_move)
		{
			sum = MSG_ReadByte (&msg);
			last = MSG_ReadLong (&msg);
			memset (&nullcmd, 0, sizeof(nullcmd));
			MSG_ReadDeltaUsercmd (&msg, &nullcmd, &oldest);
			MSG_ReadDeltaUsercmd (&msg, &oldest, &oldcmd);
			MSG_ReadDeltaUsercmd (&msg, &oldcmd, &newcmd);
			if (msg.readcount > msg.cursize)
				break;
			RR_Printf (&buf, " move sum=%d last=%d", sum, last);
			RR_PutStruct (&buf, rr_usercmd_fields, &newcmd, NULL, NULL);
		}
		else if (c != clc_nop)
		{
			RR_Printf (&buf, " bad=%d", c);
			break;
		}
	}
}

// " len= sha= hex=" for a datagram's bytes, with the commands a client's carries between them
static void Bytes (const byte *data, int len, qboolean commands)
{
	char	hex[SHA256_HEX], digits[MAX_MSGLEN * 2 + 1];
	int		i;

	SHA256_Of (data, len, hex);
	hex[16] = 0;
	RR_Printf (&buf, " len=%d sha=%s", len, hex);
	if (commands)
		Commands (data, len);
	for (i = 0; i < len; i++)
		snprintf (digits + i * 2, 3, "%02x", data[i]);
	digits[len * 2] = 0;
	RR_Printf (&buf, " hex=%s\n", digits);
}

// ---- the state ----

static void ServerLine (void)
{
	char	info[MAX_INFO_STRING];

	snprintf (info, sizeof(info), "%s", Cvar_Serverinfo ());
	if (strcmp (Info_ValueForKey (info, "version"), version_seen))
	{
		snprintf (version_seen, sizeof(version_seen), "%s", Info_ValueForKey (info, "version"));
		RR_Printf (&buf, "version ");
		RR_PutString (&buf, version_seen);
		RR_Printf (&buf, "\n");
	}
	Info_RemoveKey (info, "version");

	if (sv.state == sv_state_seen && svs.spawncount == spawn_seen && !strcmp (sv.name, name_seen)
		&& !strcmp (info, serverinfo_seen))
		return;
	sv_state_seen = sv.state;
	snprintf (name_seen, sizeof(name_seen), "%s", sv.name);
	snprintf (serverinfo_seen, sizeof(serverinfo_seen), "%s", info);
	RR_Printf (&buf, "sv state=%d spawncount=%d name=", sv.state, svs.spawncount);
	RR_PutString (&buf, sv.name);
	RR_Printf (&buf, " serverinfo=");
	RR_PutString (&buf, info);
	RR_Printf (&buf, "\n");
}

// a configstring's own slot, as far as its first zero byte (the status bar runs on into the slots after it)
static void Configstrings (void)
{
	char	text[MAX_QPATH + 1];
	int		i;

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		if (!strncmp (sv.configstrings[i], cs_seen[i], sizeof(cs_seen[i])))
			continue;
		memcpy (cs_seen[i], sv.configstrings[i], sizeof(cs_seen[i]));
		memcpy (text, cs_seen[i], sizeof(cs_seen[i]));
		text[sizeof(cs_seen[i])] = 0;
		RR_Printf (&buf, "cs %d ", i);
		RR_PutString (&buf, text);
		RR_Printf (&buf, "\n");
	}
}

// the server's list of the level's files (SV_FileOf), before the paths the protocol refuses are left out, when it is
// not the one written last; the cl line's file= counts the entries sent, which can differ
static void Files (void)
{
	static unsigned	seen;
	static qboolean	written;
	const sv_file_t	*f;
	unsigned		i, sum;
	size_t			start = buf.len;
	int				count = 0;

	while (SV_FileOf ((unsigned)count))
		count++;
	if (!count)
		return;
	RR_Printf (&buf, "files entries=%d\n", count);
	for (i = 0; (f = SV_FileOf (i)); i++)
		RR_Printf (&buf, "file %u path=%s len=%d hash=%02x%02x%02x%02x flags=%d\n", i, f->path, f->length, f->hash.b[0],
			f->hash.b[1], f->hash.b[2], f->hash.b[3], (f->needed ? 1 : 0) | (f->in_band ? 2 : 0));
	sum = Com_BlockChecksum (buf.p + start, (int)(buf.len - start));
	if (written && sum == seen)
	{
		buf.len = start;
		return;
	}
	seen = sum;
	written = true;
}

static void Baselines (void)
{
	int		i;

	for (i = 0; i < MAX_EDICTS; i++)
	{
		if (!memcmp (&sv.baselines[i], &base_seen[i], sizeof(base_seen[i])))	// NOLINT(bugprone-suspicious-memory-comparison,cert-exp42-c,cert-flp37-c)
			continue;
		RR_Printf (&buf, "base %d", i);
		RR_PutChanged (&buf, rr_entstate_fields, &sv.baselines[i], &base_seen[i], NULL);
		RR_Printf (&buf, "\n");
		base_seen[i] = sv.baselines[i];
	}
}

static void Entities (void)
{
	edict_t	*ent;
	size_t	start, mark;
	int		i, n;

	for (i = 0; i < MAX_EDICTS; i++)
	{
		ent = i < ge->num_edicts ? EDICT_NUM (i) : NULL;
		if (!ent || !ent->inuse)
		{
			if (in_use[i])
				RR_Printf (&buf, "x %d\n", i);
			in_use[i] = false;
			continue;
		}
		start = buf.len;
		RR_Printf (&buf, "e %d", i);
		n = RR_PutChanged (&buf, rr_entstate_fields, &ent->s, &ent_seen[i].s, NULL);
		mark = buf.len;
		RR_Printf (&buf, " |");
		if (!RR_PutChanged (&buf, link_fields, ent, &ent_seen[i], NULL))
			buf.len = mark;
		if (n || buf.len > mark || !in_use[i])
			RR_Printf (&buf, "\n");
		else
			buf.len = start;
		ent_seen[i] = *ent;
		in_use[i] = true;
	}
}

static void Clients (void)
{
	client_t		*cl;
	client_view_t	view;
	size_t			start;
	int				i;

	for (i = (int)maxclients->value; i < slots_seen; i++)
		if (cl_state_seen[i] != cs_free)
		{
			RR_Printf (&buf, "cl %d state=free client=0\n", i + 1);
			cl_state_seen[i] = cs_free;
			memset (&cl_seen[i], 0, sizeof(cl_seen[i]));
		}
	slots_seen = slots_seen > maxclients->value ? slots_seen : (int)maxclients->value;
	for (i = 0; i < maxclients->value; i++)
	{
		cl = &svs.clients[i];
		if (cl->state == cs_spawned && cl->edict && cl->edict->client)
		{
			start = buf.len;
			RR_Printf (&buf, "ps %d", i + 1);
			if (RR_PutChanged (&buf, rr_player_fields, &cl->edict->client->ps, &ps_seen[i], NULL))
				RR_Printf (&buf, "\n");
			else
				buf.len = start;
			ps_seen[i] = cl->edict->client->ps;
		}

		memset (&view, 0, sizeof(view));
		if (cl->state != cs_free)
		{
			view.client = Svclient_Find (cl->netchan.remote_address);
			view.lastframe = cl->lastframe;
			view.ping = cl->ping;
			view.rate = cl->rate;
			view.suppress = cl->surpressCount;
			view.commandmsec = cl->commandMsec;
			view.in = cl->netchan.incoming_sequence;
			view.out = cl->netchan.outgoing_sequence;
			view.dropped = cl->netchan.dropped;
			view.rel = cl->netchan.reliable_length;
			view.file = cl->kpnp.file_loaded ? (int)cl->kpnp.file_entry + 1 : 0;
		}
		start = buf.len;
		RR_Printf (&buf, "cl %d", i + 1);
		if ((int)cl->state != cl_state_seen[i])
			RR_Printf (&buf, " state=%s", state_names[cl->state]);
		if (strcmp (cl->name, cl_name_seen[i]))
		{
			RR_Printf (&buf, " name=");
			RR_PutString (&buf, cl->name);
		}
		if (RR_PutChanged (&buf, client_fields, &view, &cl_seen[i], NULL) || (int)cl->state != cl_state_seen[i]
			|| strcmp (cl->name, cl_name_seen[i]))
			RR_Printf (&buf, "\n");
		else
			buf.len = start;
		cl_state_seen[i] = cl->state;
		snprintf (cl_name_seen[i], sizeof(cl_name_seen[i]), "%s", cl->name);
		cl_seen[i] = view;
	}
}

// ---- the host's hooks ----

void Svrec_Open (FILE *f, const char *wake)
{
	out = f;
	RR_Printf (&buf, "svrec 1\nhost os=%s arch=%s cc=%s protocol=%d game=stub wake=%s\n", host_os, HOST_ARCH, HOST_CC,
		PROTOCOL_VERSION, wake);
	Flush ();
}

void Svrec_Close (void)
{
	free (buf.p);
	memset (&buf, 0, sizeof(buf));
	out = NULL;
}

void Svrec_Wake (int time, int msec)
{
	wake_time = time;
	wake_msec = msec;
	woken = true;
	wake_written = false;
}

// "kin|kout <client> len= sha= hex=" for a KPNP client's datagram; false for any other
static qboolean Kpnp (const char *dir, int client, const byte *data, int len)
{
	if (!Svclient_Kpnp (client) || (len >= 4 && Long (data) == -1))
		return false;
	RR_Printf (&buf, "%s %d", dir, client);
	Bytes (data, len, false);
	return true;
}

void Svrec_Received (int client, const void *data, int len)
{
	if (!Line ())
		return;
	if (!Kpnp ("kin", client, data, len) && !Connectionless ("in", client, data, len) && len >= 10)
	{
		RR_Printf (&buf, "in %d", client);
		Header (data);
		RR_Printf (&buf, " qport=%d", ((const byte *)data)[8] | ((const byte *)data)[9] << 8);
		Bytes (data, len, true);
	}
	Flush ();
}

void Svrec_Sent (int client, const void *data, int len)
{
	if (!Line ())
		return;
	if (!Kpnp ("kout", client, data, len) && !Connectionless ("out", client, data, len) && len >= 8)
	{
		RR_Printf (&buf, "out %d", client);
		Header (data);
		Bytes (data, len, false);
	}
	Flush ();
}

void Svrec_Mark (void)
{
	if (Line () && buf.len)
		Flush ();
}

void Svrec_Text (const void *text, int len)
{
	if (out)
		fwrite (text, 1, (size_t)len, out);
}

void Svrec_Handshake (int client, int packets, const char *hash)
{
	if (!Line ())
		return;
	RR_Printf (&buf, "hs %d packets=%d data=%s\n", client, packets, hash);
	Flush ();
}

void Svrec_Kpnp (int client, const char *text)
{
	if (!Line ())
		return;
	RR_Printf (&buf, "kpnp %d ", client);
	RR_PutString (&buf, text);
	RR_Printf (&buf, "\n");
	Flush ();
}

void Svrec_Print (const char *text)
{
	if (!Line ())
		return;
	RR_Printf (&buf, "con ");
	RR_PutHomeString (&buf, text, getenv ("HOME"));
	RR_Printf (&buf, "\n");
	Flush ();
}

void Svrec_Trace (const char *text)
{
	if (!out)
		return;
	if (woken)
		Line ();
	RR_Printf (&buf, "%s", text);
	Flush ();
}

void Svrec_State (void)
{
	if (!out || !svs.initialized || sv.state != ss_game || (sv.framenum == frame_seen && svs.spawncount == spawn_seen))
		return;
	Line ();
	frame_seen = sv.framenum;
	RR_Printf (&buf, "frame %d time=%u realtime=%d\n", sv.framenum, sv.time, svs.realtime);
	ServerLine ();
	spawn_seen = svs.spawncount;
	Configstrings ();
	Files ();
	Baselines ();
	Entities ();
	Clients ();
	RR_Printf (&buf, "c %d\n", sv.framenum);
	Flush ();
}
