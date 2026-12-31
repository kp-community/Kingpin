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
// sv_main.c -- server main program

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "server.h"
#include "../qcommon/movelevel.h"

// As in Quake II 3.19 sv_outputbuf is defined here; voice_test is read here (SV_StartSound).
char sv_outputbuf[SV_OUTPUTBUF_LENGTH];
cvar_t	*voice_test;

static void SV_MulticastSound (vec3_t origin, multicast_t to, const msgk_sound_t *sound, qboolean p32);

/*
=============================================================================

MESSAGES FOR ONE CLIENT

=============================================================================
*/

// adds an unreliable unit to those waiting for a protocol 32 client's next frame. A unit the datagram buffer has no
// room for is left out; the ones already there stay.
static void SV_AddDatagramUnit (client_t *cl, const sizebuf_t *unit)
{
	if (cl->datagram.cursize + unit->cursize > cl->datagram.maxsize)
	{
		cl->p32.units_left_out++;
		return;
	}
	SZ_Write (&cl->datagram, unit->data, unit->cursize);
	if (cl->num_datagram_units < MAX_DATAGRAM_UNITS)
		cl->num_datagram_units++;
	// past MAX_DATAGRAM_UNITS the unit joins the last one
	cl->datagram_ends[cl->num_datagram_units - 1] = (short)cl->datagram.cursize;
}

// empties a protocol 32 client's datagram
static void SV_ClearDatagram (client_t *cl)
{
	SZ_Clear (&cl->datagram);
	cl->num_datagram_units = 0;
}

/*
=================
SV_ClientUnit

Adds a unit of messages to what a client is sent: a protocol 32 client's
reliable message or datagram, or its KPNP connection
=================
*/
void SV_ClientUnit (client_t *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound)
{
	if (cl->awaiting_reconnect)
		return;
	if (cl->kpnp.id)
		SV_KpnpUnit (cl, unit, reliable, sound);
	else if (reliable)
		SZ_Write (&cl->netchan.message, unit->data, unit->cursize);
	else
		SV_AddDatagramUnit (cl, unit);
}

// a print for one client, in its reliable message
static void SV_PrintUnit (client_t *cl, int level, char *s)
{
	byte		data[MAX_MSGLEN];
	sizebuf_t	unit;

	SZ_Init (&unit, data, sizeof(data));
	MSG_WriteByte (&unit, svc_print);
	MSG_WriteByte (&unit, level);
	MSG_WriteString (&unit, s);
	SV_ClientUnit (cl, &unit, true, NULL);
}


/*
=============================================================================

Com_Printf redirection

=============================================================================
*/


void SV_FlushRedirect (int sv_redirected, char *outputbuf)
{
	if (sv_redirected == RD_PACKET)
	{
		Netchan_OutOfBandPrint (NS_SERVER, net_from, "print\n%s", outputbuf);
	}
	else if (sv_redirected == RD_CLIENT)
		SV_PrintUnit (sv_client, PRINT_HIGH, outputbuf);
}


/*
=============================================================================

EVENT MESSAGES

=============================================================================
*/


/*
=================
SV_ClientPrintf

Sends text across to be displayed if the level passes
=================
*/
void SV_ClientPrintf (client_t *cl, int level, char *fmt, ...)
{
	va_list		argptr;
	char		string[1024];
	
	if ((level & PRINT_LEVEL_MASK) < cl->messagelevel)
		return;
	
	va_start (argptr,fmt);
	vsnprintf (string, sizeof(string), fmt, argptr);
	va_end (argptr);
	
	SV_PrintUnit (cl, level, string);
}

/*
=================
SV_BroadcastPrintf

Sends text to all active clients
=================
*/
void SV_BroadcastPrintf (int level, char *fmt, ...)
{
	va_list		argptr;
	char		string[2048];
	client_t	*cl;
	int			i;

	va_start (argptr,fmt);
	vsnprintf (string, sizeof(string), fmt, argptr);
	va_end (argptr);
	
	// echo to console
	if (dedicated->value)
	{
		char	copy[1024];
		int		i;
		
		// mask off high bits
		for (i=0 ; i<1023 && string[i] ; i++)
			copy[i] = string[i]&127;
		copy[i] = 0;
		Com_Printf ("%s", copy);
	}

	for (i=0, cl = svs.clients ; i<maxclients->value; i++, cl++)
	{
		if ((level & PRINT_LEVEL_MASK) < cl->messagelevel)
			continue;
		if (cl->state != cs_spawned)
			continue;
		SV_PrintUnit (cl, level, string);
	}
}

/*
=================
SV_BroadcastCommand

Sends text to all active protocol 32 clients: the commands of a level
change, which a KPNP connection is told as a new level
=================
*/
void SV_BroadcastCommand (char *fmt, ...)
{
	va_list		argptr;
	char		string[1024];
	
	if (!sv.state)
		return;
	va_start (argptr,fmt);
	vsnprintf (string, sizeof(string), fmt, argptr);
	va_end (argptr);

	MSG_WriteByte (&sv.multicast, svc_stufftext);
	MSG_WriteString (&sv.multicast, string);
	SV_MulticastSound (NULL, MULTICAST_ALL_R, NULL, true);
}


/*
=================
SV_MulticastSound

Sends the contents of sv.multicast to a subset of the clients,
then clears sv.multicast. sound: the sound the contents start, or NULL;
p32: protocol 32 clients only.

MULTICAST_ALL	same as broadcast (origin can be NULL)
MULTICAST_PVS	send to clients potentially visible from org
MULTICAST_PHS	send to clients potentially hearable from org
=================
*/
static void SV_MulticastSound (vec3_t origin, multicast_t to, const msgk_sound_t *sound, qboolean p32)
{
	client_t	*client;
	byte		*mask;
	int			leafnum, cluster;
	int			j;
	qboolean	reliable;
	int			area1, area2;

	reliable = false;

	if (to != MULTICAST_ALL_R && to != MULTICAST_ALL)
	{
		leafnum = CM_PointLeafnum (origin);
		area1 = CM_LeafArea (leafnum);
	}
	else
	{
		leafnum = 0;	// just to avoid compiler warnings
		area1 = 0;
	}

	// if doing a serverrecord, store everything
	if (svs.demofile)
		SZ_Write (&svs.demo_multicast, sv.multicast.data, sv.multicast.cursize);
	
	switch (to)
	{
	case MULTICAST_ALL_R:
		reliable = true;	// intentional fallthrough
	case MULTICAST_ALL:
		leafnum = 0;
		mask = NULL;
		break;

	case MULTICAST_PHS_R:
		reliable = true;	// intentional fallthrough
	case MULTICAST_PHS:
		leafnum = CM_PointLeafnum (origin);
		cluster = CM_LeafCluster (leafnum);
		mask = CM_ClusterPHS (cluster);
		break;

	case MULTICAST_PVS_R:
		reliable = true;	// intentional fallthrough
	case MULTICAST_PVS:
		leafnum = CM_PointLeafnum (origin);
		cluster = CM_LeafCluster (leafnum);
		mask = CM_ClusterPVS (cluster);
		break;

	default:
		mask = NULL;
		Com_Error (ERR_FATAL, "SV_Multicast: bad to:%i", to);
	}

	// send the data to all relevent clients
	for (j = 0, client = svs.clients; j < maxclients->value; j++, client++)
	{
		if (client->state == cs_free || client->state == cs_zombie)
			continue;
		if (client->state != cs_spawned && !reliable)
			continue;
		if (p32 && client->kpnp.id)
			continue;

		if (mask)
		{
			// kpded2's GMF_CLIENTNOENTS: a client the game sends no entities gets no positioned effects or sounds either
			if ((svs.game_features & GMF_CLIENTNOENTS) && client->edict->client && SV_GCLIENT_EXT (client->edict)->noents)
				continue;
			leafnum = CM_PointLeafnum (client->edict->s.origin);
			cluster = CM_LeafCluster (leafnum);
			area2 = CM_LeafArea (leafnum);
			if (!CM_AreasConnected (area1, area2))
				continue;
			if ( mask && (cluster == -1 || !(mask[cluster>>3] & (1<<(cluster&7)) ) ) )
				continue;
		}

		SV_ClientUnit (client, &sv.multicast, reliable, sound);
	}

	SZ_Clear (&sv.multicast);
}

// gi.multicast: contents that start no sound
void SV_Multicast (vec3_t origin, multicast_t to)
{
	SV_MulticastSound (origin, to, NULL, false);
}

/*
=================
SV_SendConfigstring

A configstring set during the game: every client is sent it
=================
*/
void SV_SendConfigstring (int index, const char *val)
{
	SZ_Clear (&sv.multicast);
	MSG_WriteChar (&sv.multicast, svc_configstring);
	MSG_WriteShort (&sv.multicast, index);
	MSG_WriteString (&sv.multicast, (char *)val);		// (it only reads val)

	SV_Multicast (vec3_origin, MULTICAST_ALL_R);
	SV_KpnpConfigstring (index);
}


/*  
==================
SV_StartSound

Each entity can have eight independant sound sources, like voice,
weapon, feet, etc.

If cahnnel & 8, the sound will be sent to everyone, not just
things in the PHS.

FIXME: if entity isn't in PHS, they must be forced to be sent or
have the origin explicitly sent.

Channel 0 is an auto-allocate channel, the others override anything
already running on that entity/channel pair.

An attenuation of 0 will play full volume everywhere in the level.
Larger attenuations will drop off.  (max 4 attenuation)

Timeofs can range from 0.0 to 0.1 to cause sounds to be started
later in the frame than they normally would.

If origin is NULL, the origin is determined from the entity origin
or the midpoint of the entity box for bmodels.
==================
*/  
/*
===============================================================================

FRAME UPDATES

===============================================================================
*/
// the longest svc_sound message: three bytes of type, flags and index, three of volume, attenuation and offset, the
// entity and channel's short and a position of three shorts
#define SV_SOUND_MESSAGE_MAX	(3 + 3 + 2 + 6)

// the svc_sound message of sound s
static void SV_StartSoundMessage (sizebuf_t *msg, int flags, const msgk_sound_t *s, int sendchan)
{
	vec3_t	origin;

	MSG_WriteByte (msg, svc_sound);
	MSG_WriteByte (msg, flags);
	MSG_WriteByte (msg, s->index);

	if (flags & SND_VOLUME)
		MSG_WriteByte (msg, s->volume*255);
	if (flags & SND_ATTENUATION)
		MSG_WriteByte (msg, s->attenuation*64);
	if (flags & SND_OFFSET)
		MSG_WriteByte (msg, s->offset*1000);

	if (flags & SND_OFFSET_NEG)
		MSG_WriteByte (msg, -s->offset*64);

	if (flags & SND_ENT)
		MSG_WriteShort (msg, sendchan);

	if (flags & SND_POS)
	{
		VectorCopy (s->origin, origin);
		MSG_WritePos (msg, origin);
	}
}

void SV_StartSound (vec3_t origin, edict_t *entity, int channel,
					int soundindex, float volume,
					float attenuation, float timeofs)
{
	msgk_sound_t	snd;

	if (volume < 0 || volume > 1.0)
		Com_Error (ERR_FATAL, "SV_StartSound: volume = %f", volume);

	if (attenuation < 0 || attenuation > SV_SOUND_ATTENUATION_MAX)
		Com_Error (ERR_FATAL, "SV_StartSound: attenuation = %f", attenuation);

//	if (channel < 0 || channel > 15)
//		Com_Error (ERR_FATAL, "SV_StartSound: channel = %i", channel);

	if (timeofs < SV_SOUND_TIMEOFS_MIN || timeofs > SV_SOUND_TIMEOFS_MAX)
		Com_Error (ERR_FATAL, "SV_StartSound: timeofs = %f", timeofs);

	memset (&snd, 0, sizeof(snd));
	snd.index = soundindex;
	snd.volume = volume;
	snd.attenuation = attenuation;
	snd.offset = timeofs;
	if (origin)
	{
		snd.flags = MSGK_SOUND_POSITIONED;
		VectorCopy (origin, snd.origin);
	}
	SV_SendSound (entity, channel, &snd);
}

// whether a sound fits in sv.multicast (and a protocol 32 client's reliable buffer when reliable), and in the server
// demo's copy of the frame's multicasts while a demo records: no buffer may overflow
qboolean SV_SoundFits (qboolean reliable)
{
	int		pending = sv.multicast.cursize + SV_SOUND_MESSAGE_MAX;
	int		limit = sv.multicast.maxsize;

	if (reliable && (int)sizeof(((netchan_t *)0)->message_buf) < limit)
		limit = (int)sizeof(((netchan_t *)0)->message_buf);
	if (pending > limit)
		return false;
	return !svs.demofile || svs.demo_multicast.cursize + pending <= svs.demo_multicast.maxsize;
}

/*
==================
SV_SendSound

Sends a checked sound to the clients that hear it (server.h)
==================
*/
void SV_SendSound (edict_t *entity, int channel, const msgk_sound_t *sound)
{
	int			sendchan;
	int			flags;
	int			i;
	int			ent;
	qboolean	use_phs;
	msgk_sound_t	snd = *sound;

	// Kingpin: voices are pitched by a negative time offset
	if ((channel & 7) == 2 && entity->voice_pitch && entity->voice_pitch != 1.0)
		snd.offset = -entity->voice_pitch;
	if ((channel & 7) == 2 && voice_test->value != 1.0)
		snd.offset = -voice_test->value;

	ent = NUM_FOR_EDICT(entity);

	if (channel & 8)	// no PHS flag
	{
		use_phs = false;
		channel &= 7;
	}
	else
		use_phs = true;

	sendchan = (ent<<3) | (channel&7);

	flags = 0;
	if (snd.volume != DEFAULT_SOUND_PACKET_VOLUME)
		flags |= SND_VOLUME;
	if (snd.attenuation != DEFAULT_SOUND_PACKET_ATTENUATION)
		flags |= SND_ATTENUATION;

	// the client doesn't know that bmodels have weird origins
	// the origin can also be explicitly set
	if ( (entity->svflags & SVF_NOCLIENT)
		|| (entity->solid == SOLID_BSP)
		|| (sound->flags & MSGK_SOUND_POSITIONED) )
		flags |= SND_POS;

	// always send the entity number for channel overrides
	flags |= SND_ENT;

	if (snd.offset > 0)
		flags |= SND_OFFSET;
	else if (snd.offset < 0)
		flags |= SND_OFFSET_NEG;

	// use the entity origin unless it is a bmodel or explicitly specified
	if (!(sound->flags & MSGK_SOUND_POSITIONED))
	{
		if (entity->solid == SOLID_BSP)
		{
			for (i=0 ; i<3 ; i++)
				snd.origin[i] = entity->s.origin[i]+0.5*(entity->mins[i]+entity->maxs[i]);
		}
		else
		{
			VectorCopy (entity->s.origin, snd.origin);
		}
	}

	snd.entity = ent;
	snd.channel = channel & 7;
	snd.flags = (flags & SND_POS) ? MSGK_SOUND_POSITIONED : 0;
	SV_StartSoundMessage (&sv.multicast, flags, &snd, sendchan);

	// if the sound doesn't attenuate,send it to everyone
	// (global radio chatter, voiceovers, etc)
	if (snd.attenuation == ATTN_NONE)
		use_phs = false;

	if (channel & CHAN_RELIABLE)
		SV_MulticastSound (snd.origin, use_phs ? MULTICAST_PHS_R : MULTICAST_ALL_R, &snd, false);
	else
		SV_MulticastSound (snd.origin, use_phs ? MULTICAST_PHS : MULTICAST_ALL, &snd, false);
}


/*
===============================================================================

FRAME UPDATES

===============================================================================
*/



// the movement values and state words of the frame just built for the local client, kept for its prediction of that
// frame; the slot's record is read, not changed
static void SV_LocalMoveRecords (const client_t *client)
{
	int		words[PM_STATE_WORDS];

	Movelevel_StateWords (&client->movestate, client->frames[SV_CLIENT_FRAME (client) & UPDATE_MASK].ps.pmove.pm_type,
		words);
	Movelevel_ServerLocalRecords (client->movevalues, words);
}

// writes the units of a client's datagram after its frame, in order, then empties the datagram. A unit that would
// take the message past room bytes is counted and left out.
static void SV_WriteUnits (client_t *client, sizebuf_t *msg, int room)
{
	int		i, start, length, left_out;

	left_out = 0;
	for (i = start = 0; i < client->num_datagram_units; start = client->datagram_ends[i++])
	{
		length = client->datagram_ends[i] - start;
		if (msg->cursize + length <= room)
			SZ_Write (msg, client->datagram.data + start, length);
		else
			left_out++;
	}
	if (left_out)
	{
		client->p32.units_left_out += left_out;
		Com_DPrintf ("%i unreliable units left out for %s: no room beside the frame\n", left_out, client->name);
	}
	SV_ClearDatagram (client);
}

/*
=======================
SV_SendClientDatagram

Sends a protocol 32 client its frame, with the unreliable units that fit
beside it
=======================
*/
qboolean SV_SendClientDatagram (client_t *client)
{
	byte		msg_buf[MAX_MSGLEN];
	sizebuf_t	msg;
	int			room;

	SV_BuildClientFrame (client);

	SZ_Init (&msg, msg_buf, sizeof(msg_buf));
	msg.allowoverflow = true;

	// send over all the relevant entity_state_t
	// and the player_state_t
	SV_WriteFrameToClient (client, &msg);
	if (NET_IsLocalAddress (client->netchan.remote_address))
		SV_LocalMoveRecords (client);	// for the local client's prediction of this frame

	if (msg.overflowed)
	{	// must have room left for the packet header
		Com_Printf ("WARNING: msg overflowed for %s\n", client->name);
		SZ_Clear (&msg);
		room = 0;		// no units without their frame
	}
	else
		room = Netchan_UnreliableRoom (&client->netchan);

	// the units after the frame, so that their entity references are current
	SV_WriteUnits (client, &msg, room);

	// send the datagram
	Netchan_Transmit (&client->netchan, msg.cursize, msg.data);

	// record the size for rate estimation
	client->message_size[SV_CLIENT_FRAME (client) % RATE_MESSAGES] = msg.cursize;
	client->p32.frames_sent++;
	client->p32.frame_bytes += msg.cursize;
	if (msg.cursize > client->p32.frame_bytes_max)
		client->p32.frame_bytes_max = msg.cursize;

	return true;
}


/*
==================
SV_DemoCompleted
==================
*/
void SV_DemoCompleted (void)
{
	if (sv.demofile)
	{
		fclose (sv.demofile);
		sv.demofile = NULL;
	}
	SV_DemoEnd ();
	SV_Nextserver ();
}


/*
=======================
SV_RateDrop

Returns true if the client is over its current
bandwidth estimation and should not be sent another packet
=======================
*/
qboolean SV_RateDrop (client_t *c)
{
	int		total;
	int		i;

	// never drop over the loopback
	if (c->netchan.remote_address.type == NA_LOOPBACK)
		return false;

	total = 0;

	for (i = 0 ; i < RATE_MESSAGES ; i++)
	{
		total += c->message_size[i];
	}

	if (total > c->rate)
	{
		c->surpressCount++;
		c->p32.rate_suppressed++;
		c->message_size[SV_CLIENT_FRAME (c) % RATE_MESSAGES] = 0;
		return true;
	}

	return false;
}

/*
=======================
SV_LogClosed

A protocol 32 client's client.closed event, with the keys of kpnp.closed
where they mean the same; via is what ended it (drop, shutdown). The counts
are the connection's, across map changes (the slot lives on), and map is the
last one's. Dropped, the client's goodbye datagram is not yet sent; at a
shutdown, the final message is counted
=======================
*/
void SV_LogClosed (client_t *cl, const char *via)
{
	const client_p32_t	*p = &cl->p32;
	const netchan_t		*chan = &cl->netchan;

	if (cl->state < cs_connected || !KPLOG_ON (LA_SERVER, LL_INFO))
		return;		// (a zombie's was written as it was dropped)
	KPLOG (LA_SERVER, LL_INFO, "client.closed", "protocol=32 slot=%d client=%s address=%s map=%s seconds=%.1f "
		"bytes_sent=%llu bytes_received=%llu datagrams_sent=%u datagrams_received=%u frames_sent=%u frame_bytes_avg=%llu "
		"frame_bytes_max=%d rate_suppressed=%u units_left_out=%u ping_ms=%d drops=%u send_ms=%.2f move_stuck=%d "
		"move_stuck_ms=%d move_held=%d via=%s", (int)(cl - svs.clients),
		KPLog_Q (cl->name), KPLog_Q (NET_AdrToString (chan->remote_address)), KPLog_Q (sv.name[0] ? sv.name : "-"),
		(svs.realtime - cl->lastconnect) / 1000.0, (unsigned long long)chan->bytes_sent,
		(unsigned long long)chan->bytes_received, chan->datagrams_sent, chan->datagrams_received, p->frames_sent,
		(unsigned long long)(p->frames_sent ? p->frame_bytes / p->frames_sent : 0), p->frame_bytes_max,
		p->rate_suppressed, p->units_left_out, cl->ping, chan->drops, p->send_s * 1000.0, cl->movewatch.total.episodes,
		cl->movewatch.total.msec, cl->movewatch.total.held, via);
}

// what a protocol 32 client is sent this frame: the demo's or the cinematic's message, its frame, or its reliable data
static void SV_SendClient32 (client_t *c, int msglen, byte *msgbuf)
{
	// if the reliable message overflowed,
	// drop the client
	if (c->netchan.message.overflowed)
	{
		SZ_Clear (&c->netchan.message);
		SV_ClearDatagram (c);
		SV_BroadcastPrintf (PRINT_HIGH, "%s overflowed\n", c->name);
		SV_DropClient (c);
	}

	if (sv.state == ss_cinematic || sv.state == ss_demo || sv.state == ss_pic)
		Netchan_Transmit (&c->netchan, msglen, msgbuf);
	else if (c->state == cs_spawned)
	{
		// not one of its frames (its multicasts wait in its datagram), or over its rate
		if (!SV_CLIENT_DUE (c) || SV_RateDrop (c))
			return;

		SV_SendClientDatagram (c);
	}
	else
	{
		// just update reliable if needed
		if (c->netchan.message2.cursize || c->netchan.message.cursize || curtime - c->netchan.last_sent > SV_ResendWait (c))
		{
			if (!Netchan_CanReliable (&c->netchan))
				c->spawn_sent = 0;		// the acknowledgement may answer this datagram: not timed
			Netchan_Transmit (&c->netchan, c->netchan.message2.cursize, c->netchan.message2_buf);
			SZ_Clear (&c->netchan.message2);
		}
	}
}

// the seconds one client's send took: its connection's total, and its protocol's in this frame's perf window
static void SV_SendTimed (client_t *c, qboolean kpnp, double s)
{
	if (kpnp)
	{
		if (c->kpnp.id)		// (not when the send ended its connection: the slot's KPNP state is cleared)
			c->kpnp.send_s += s;
		if (perf_on)
			perf_send_kpnp_s += s;
	}
	else
	{
		c->p32.send_s += s;
		if (perf_on)
			perf_send_p32_s += s;
	}
}

/*
=======================
SV_SendClientMessages
=======================
*/
void SV_SendClientMessages (void)
{
	int			i;
	client_t	*c;
	int			msglen;
	byte		msgbuf[MAX_MSGLEN];
	int			r;
	double		t, now;
	qboolean	kpnp;
	int			n32 = 0, nkpnp = 0;		// the slots of each protocol sent to in this pass

	msglen = 0;

	// read the next demo message if needed
	if (sv.state == ss_demo && sv.demofile)
	{
		if (SV_DemoHold ())
			msglen = 0;
		else
		{
			// get the next message
			r = fread (&msglen, 4, 1, sv.demofile);
			if (r != 1)
			{
				if (!SV_DemoWait ())
					SV_DemoCompleted ();
				return;
			}
			msglen = LittleLong (msglen);
			if (msglen == -1)
			{
				if (!SV_DemoWait ())
					SV_DemoCompleted ();
				return;
			}
			if (msglen < 0 || msglen > MAX_MSGLEN)
				Com_Error (ERR_DROP, "SV_SendClientMessages: demo message length %i", msglen);
			r = msglen ? fread (msgbuf, msglen, 1, sv.demofile) : 1;
			if (r != 1)
			{
				SV_DemoCompleted ();
				return;
			}
			SV_DemoCount ();
		}
	}

	t = KPLog_Time ();
	SV_KpnpTick ();
	now = KPLog_Time ();
	if (perf_on)
		perf_kpnp_tick_s += now - t;
	t = now;

	// send a message to each connected client; one clock read after each send times it
	for (i=0, c = svs.clients ; i<maxclients->value; i++, c++)
	{
		if (!c->state || c->awaiting_reconnect)
			continue;
		kpnp = c->kpnp.id != 0;		// (before the send, which may drop the client)
		if (kpnp)
			SV_KpnpSend (c);
		else
			SV_SendClient32 (c, msglen, msgbuf);
		now = KPLog_Time ();
		SV_SendTimed (c, kpnp, now - t);
		t = now;
		if (kpnp)
			nkpnp++;
		else
			n32++;
	}

	if (perf_on)
	{
		if (n32 > perf_p32_clients)
			perf_p32_clients = n32;
		if (nkpnp > perf_kpnp_clients)
			perf_kpnp_clients = nkpnp;
	}
}
