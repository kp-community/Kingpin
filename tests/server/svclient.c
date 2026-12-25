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
 * svclient.c: the scripted clients (tests/README.md, "The server scenarios"). Each is a protocol 32 client: at its join
 * time it asks for a challenge, connects, and follows the handshake by the command the server stuffs at the end of each
 * chunk (cmd spawnack, precache, reconnect, changing). It asks again every SVCLIENT_RESEND
 * milliseconds until the challenge, and then the connection, is answered, as the engine's client does. Once the first
 * frame after its begin arrives it plays its input file (svin.c): a move command in each datagram, with the two before
 * it as the engine's client sends them, string commands and userinfo changes with the next move. It leaves at its
 * leave time as the engine's client does, or when the server sends it away. Options change that (Svclient_Option): it
 * connects with a wrong challenge, leaves without a word, joins again after leaving, or follows a fast server's update
 * rate (the connect word fps, and the rate it asks for when told the server's). A query client (an input file
 * of oob and wait lines) sends those connectionless datagrams at its join time and never connects. A client with the
 * option kpnp plays its input file through libkpnp's client once it has entered its level (svkpnp.c): its moves are
 * commands. A client at the address "local" is the server's local client: its datagrams come from the loopback.
 *
 * It writes with the engine's own functions: the netchan, the move writer and the move checksum. Of what the server
 * sends it reads the challenge, the stuffed commands, the server's final message and the number of the frame it
 * acknowledges (the first long after svc_frame, which opens a datagram without a reliable part; with one, it keeps the
 * last number, as a client that lost the datagram does). It answers SVCLIENT_LATENCY milliseconds after a datagram
 * arrives. With the option handshake it also writes a line (Svrec_Handshake) when its precache arrives: the number of
 * reliable datagrams since its new and a hash of the configstrings and baselines they held.
 */
#include <limits.h>
#include "../../qcommon/qcommon.h"
#include "../../qcommon/sha256.h"
#include "../host/host.h"
#include "svclient.h"
#include "svin.h"
#include "../../client/cl_inflate.h"

// the client's own parsing of an entity baseline (client/cl_ents.c; both read net_message)
int		CL_ParseEntityBits (unsigned *bits);
void	CL_ParseDelta (entity_state_t *from, entity_state_t *to, int number, int bits);

typedef enum
{
	STATE_IDLE,			// before it joins
	STATE_CHALLENGING,	// it asked for a challenge
	STATE_CONNECTING,	// it has the challenge and asks to connect
	STATE_QUERYING,		// it sends its input file's oob lines
	STATE_CONNECTED,	// it follows the handshake (or a map change)
	STATE_SPAWNED,		// it plays its input file
	STATE_KPNP,			// it was accepted as a KPNP client (svkpnp.c): its datagrams are the library's
	STATE_LEFT			// it left, or was refused or sent away
} svclient_state_t;

typedef struct
{
	qboolean			used;
	svclient_state_t	state;
	netadr_t			adr;
	int					qport;
	int					join, leave;
	int					next;				// when it next sends something (INT_MAX: when the server has answered)
	svin_t				input;
	int					item;				// the input file's next item
	int					play;				// when a KPNP client sends the next item (INT_MAX: it has not entered)
	int					challenge;
	int					lastframe;			// the server frame it acknowledges (-1: none)
	qboolean			begun;				// it asked to begin: the first frame puts it in the game
	netchan_t			chan;
	usercmd_t			cmds[3];			// the last three moves sent on this connection, the newest last
	usercmd_t			last;				// the input file's last move played, sent again at its end
	qboolean			wrong_challenge;	// it connects with its challenge plus one
	qboolean			silent;				// it leaves without the disconnect datagrams
	int					rejoin;				// when it joins again after leaving (0: it does not)
	qboolean			record;				// it writes a line for its handshake (the option handshake)
	qboolean			compress;			// it adds the connect word cmp=1 (the option cmp)
	int					fps;				// it adds the connect word fps and asks for this update rate (the option fps or
											// fps=N; 0: the server's rate; -1: it does not)
	qboolean			kpnp;				// it asks for KPNP (the option kpnp)
	qboolean			later;				// with kpnp: its first connection is protocol 32's, and it asks for KPNP once
											// the server has sent it svc_reconnect (the option later)
	qboolean			accepted;			// its connection is a KPNP one, until it starts again
	int					hs_packets;			// the reliable datagrams that came from its new to its precache
	char				(*hs_strings)[MAX_QPATH];	// the configstrings it was sent since its new
	entity_state_t		*hs_bases;					// and the baselines
} svclient_t;

static svclient_t	clients[SVCLIENT_MAX + 1];
static netadr_t		server;
static int			sending;

// a client's address: a numeric one with a port, or "local", the loopback (one client: every loopback address is the
// same)
static qboolean Address (const char *address, netadr_t *adr)
{
	char	copy[64];

	snprintf (copy, sizeof(copy), "%s", address);
	if (strcmp (copy, "local"))
		return copy[0] >= '0' && copy[0] <= '9' && NET_StringToAdr (copy, adr) && adr->port;
	memset (adr, 0, sizeof(*adr));
	adr->type = NA_LOOPBACK;
	adr->port = PORT_CLIENT;		// (any port: the loopback has none)
	return !Svclient_Find (*adr);
}

qboolean Svclient_Add (int number, const char *address, int qport, const char *input, int join, int leave, char *error,
	int size)
{
	svclient_t		*c;

	if (number < 1 || number > SVCLIENT_MAX || clients[number].used)
	{
		snprintf (error, size, "client %d: not a free number from 1 to %d", number, SVCLIENT_MAX);
		return false;
	}
	c = &clients[number];
	if (!Address (address, &c->adr))
	{
		snprintf (error, size, "client %d: not a numeric address with a port, or a second local client: %s", number,
			address);
		return false;
	}
	if (qport < 0 || qport > 0xffff || join < 0 || (leave && leave <= join))
	{
		snprintf (error, size, "client %d: not a qport, or a leave time before its join time", number);
		return false;
	}
	if (!SVIN_Read (input, &c->input, error, size))
		return false;
	c->used = true;
	c->state = STATE_IDLE;
	c->qport = qport;
	c->join = c->next = join;
	c->leave = leave;
	c->lastframe = -1;
	c->fps = -1;
	return true;
}

qboolean Svclient_Option (int number, const char *option)
{
	svclient_t	*c;
	char		*end;
	long		t;

	if (number < 1 || number > SVCLIENT_MAX || !clients[number].used)
		return false;
	c = &clients[number];
	if (!strcmp (option, "challenge=wrong"))
		c->wrong_challenge = true;
	else if (!strcmp (option, "silent"))
		c->silent = true;
	else if (!strcmp (option, "handshake"))
		c->record = true;
	else if (!strcmp (option, "cmp"))
		c->compress = true;
	else if (!strcmp (option, "fps"))
		c->fps = 0;
	else if (!strncmp (option, "fps=", 4))
	{
		t = strtol (option + 4, &end, 10);
		if (option[4] < '0' || option[4] > '9' || *end || t > INT_MAX)
			return false;
		c->fps = (int)t;
	}
	else if (!strcmp (option, "kpnp") && Svkpnp_Available ())
		c->kpnp = true;
	else if (!strcmp (option, "later") && c->kpnp)
		c->later = true;
	else if (c->kpnp && Svkpnp_Option (number, option))	// the options of a KPNP client (after the option kpnp)
		;
	else if (!strncmp (option, "rejoin=", 7))
	{
		t = strtol (option + 7, &end, 10);
		if (option[7] < '0' || option[7] > '9' || *end || t > INT_MAX || c->leave <= 0 || t <= c->leave)
			return false;
		c->rejoin = (int)t;
	}
	else
		return false;
	return true;
}

void Svclient_SetServer (netadr_t adr)
{
	server = adr;
}

// ---- sending ----

void Svclient_Send (int number, int len, const void *data)
{
	sending = number;
	NET_SendPacket (NS_CLIENT, len, (void *)data, server);
	sending = 0;
}

static void OutOfBand (int number, const char *text)
{
	sending = number;
	Netchan_OutOfBandPrint (NS_CLIENT, server, "%s", text);
	sending = 0;
}

// a datagram on the client's netchan, with its qport (the netchan writes the qport cvar)
static void Transmit (int number, int length, byte *data)
{
	svclient_t		*c = &clients[number];

	if ((int)Cvar_VariableValue ("qport") != c->qport)
		Cvar_ForceSet ("qport", va ("%i", c->qport));
	sending = number;
	Netchan_Transmit (&c->chan, length, data);
	sending = 0;
}

static void Reliable (svclient_t *c, int op, char *text)
{
	MSG_WriteByte (&c->chan.message, op);
	MSG_WriteString (&c->chan.message, text);
}

// as the engine's client: a move command, with the two before it
static void SendMove (int number, const usercmd_t *cmd)
{
	svclient_t		*c = &clients[number];
	sizebuf_t		buf;
	byte			data[128];
	usercmd_t		nullcmd;
	int				sum;

	c->cmds[0] = c->cmds[1];
	c->cmds[1] = c->cmds[2];
	c->cmds[2] = *cmd;
	memset (&nullcmd, 0, sizeof(nullcmd));
	SZ_Init (&buf, data, sizeof(data));
	MSG_WriteByte (&buf, clc_move);
	sum = buf.cursize;
	MSG_WriteByte (&buf, 0);
	MSG_WriteLong (&buf, c->lastframe);
	MSG_WriteDeltaUsercmd (&buf, &nullcmd, &c->cmds[0]);
	MSG_WriteDeltaUsercmd (&buf, &c->cmds[0], &c->cmds[1]);
	MSG_WriteDeltaUsercmd (&buf, &c->cmds[1], &c->cmds[2]);
	buf.data[sum] = COM_BlockSequenceCRCByte (buf.data + sum + 1, buf.cursize - sum - 1, c->chan.outgoing_sequence,
		c->challenge);
	Transmit (number, buf.cursize, buf.data);
}

// the input file's items due by now; at its end the last move is sent again (an input file has one)
static void Play (int number, int now)
{
	svclient_t		*c = &clients[number];
	svin_item_t		*item;

	while (c->next <= now)
	{
		if (c->item == c->input.count)
		{
			SendMove (number, &c->last);
			c->next += c->last.msec;
			continue;
		}
		item = &c->input.items[c->item++];
		if (item->kind == SVIN_MOVE)
		{
			c->last = item->cmd;
			SendMove (number, &item->cmd);
			c->next += item->cmd.msec;
		}
		else if (item->kind == SVIN_WAIT)
			c->next += item->wait;
		else
			Reliable (c, item->kind == SVIN_CMD ? clc_stringcmd : clc_userinfo, item->text);
	}
}

// the input file's oob lines, in order, and its waits
static void Query (int number, int now)
{
	svclient_t		*c = &clients[number];
	svin_item_t		*item;

	while (c->next <= now)
	{
		if (c->item == c->input.count)
		{
			c->state = STATE_LEFT;
			c->next = INT_MAX;
			return;
		}
		item = &c->input.items[c->item++];
		if (item->kind == SVIN_OOB)
			OutOfBand (number, item->text);
		else
			c->next += item->wait;
	}
}

// forgets the handshake's data
static void HandshakeFree (svclient_t *c)
{
	free (c->hs_strings);
	free (c->hs_bases);
	c->hs_strings = NULL;
	c->hs_bases = NULL;
	c->hs_packets = 0;
}

// a new connection, or the same one again after the server was restarted: the handshake from the start
static void Restart (svclient_t *c, svclient_state_t state, int now)
{
	c->state = state;
	c->next = now + SVCLIENT_LATENCY;
	c->lastframe = -1;
	c->begun = false;
	c->accepted = false;
	c->play = INT_MAX;
	HandshakeFree (c);
	memset (c->cmds, 0, sizeof(c->cmds));
}

// as the engine's client leaves: the disconnect command in three datagrams (none when it is silent); with a rejoin
// time it joins again then
static void Leave (int number)
{
	svclient_t		*c = &clients[number];
	char			final[16] = { clc_stringcmd };
	int				i;

	if (c->state == STATE_KPNP && !c->silent)
	{	// its CLOSE goes out at its next frame, and it is gone when the library says the connection has ended
		Svkpnp_Close (number);
		c->next = c->leave;
		c->leave = 0;
		return;
	}
	if (!c->silent && (c->state == STATE_CONNECTED || c->state == STATE_SPAWNED))
	{
		snprintf (final + 1, sizeof(final) - 1, "disconnect");
		for (i = 0; i < 3; i++)
			Transmit (number, (int)strlen (final), (byte *)final);
	}
	if (c->rejoin)
	{
		Restart (c, STATE_IDLE, c->leave);
		c->next = c->rejoin;
		c->leave = c->rejoin = 0;
		return;
	}
	c->state = STATE_LEFT;
	c->next = INT_MAX;
}

// one item of the input file, sent by the library's client; false: it was refused, ask again
static qboolean KpnpSend (int number, const svin_item_t *item, int now)
{
	switch (item->kind)
	{
	case SVIN_MOVE:
		return Svkpnp_Command (number, &item->cmd, now);
	case SVIN_CMD:
		return Svkpnp_Console (number, item->text);
	case SVIN_INFO:
		return Svkpnp_Userinfo (number, item->text);
	default:
		return true;
	}
}

// a KPNP client in its level: the input file's items due by now, a move as a command (the next at its msec), a line
// as console text or user info; a call the library refuses is made again at the next millisecond. At the file's end
// the last move is sent again.
static void KpnpPlay (int number, int now)
{
	svclient_t		*c = &clients[number];
	svin_item_t		*item;
	usercmd_t		repeat;

	if (!Svkpnp_Plays (number))
	{
		c->play = INT_MAX;
		return;
	}
	if (c->play == INT_MAX)
		c->play = now;
	while (c->play <= now)
	{
		repeat = c->last;
		if (c->item == c->input.count)
		{
			if (!repeat.msec)
				repeat.msec = 20;		// MOVE_MSEC of svscenes.py
			if (!Svkpnp_Command (number, &repeat, now))
				break;
			c->play += repeat.msec;
			continue;
		}
		item = &c->input.items[c->item];
		if (!KpnpSend (number, item, now))
			break;
		c->item++;
		if (item->kind == SVIN_MOVE)
		{
			c->last = item->cmd;
			c->play += item->cmd.msec;
		}
		else if (item->kind == SVIN_WAIT)
			c->play += item->wait;
	}
	if (c->play <= now)
		c->play = now + 1;
}

void Svclient_Frame (int now)
{
	svclient_t		*c;
	char			text[MAX_INFO_STRING + 64], word[64];
	int				n, len;

	for (n = 1; n <= SVCLIENT_MAX; n++)
	{
		c = &clients[n];
		if (!c->used || c->state == STATE_LEFT)
			continue;
		if (c->leave && now >= c->leave)
		{
			Leave (n);
			continue;
		}
		if (c->next > now)
			continue;
		switch (c->state)
		{
		case STATE_IDLE:
			if (c->input.query)
			{
				c->state = STATE_QUERYING;
				Query (n, now);
				break;
			}
			c->state = STATE_CHALLENGING;
			/* fall through */
		case STATE_CHALLENGING:
			OutOfBand (n, "getchallenge\n");
			c->next = now + SVCLIENT_RESEND;
			break;
		case STATE_CONNECTING:
			len = snprintf (text, sizeof(text), "connect %i %i %i \"%s\"%s%s", PROTOCOL_VERSION, c->qport,
				c->challenge + (c->wrong_challenge ? 1 : 0), c->input.info, c->compress ? " cmp=1" : "",
				c->fps >= 0 ? " fps" : "");
			word[0] = 0;
			if (c->kpnp && !c->later)	// the request's size with its four bytes of all ones and its line feed (4.1)
				Svkpnp_Word (n, 4 + (size_t)len + 1, word, sizeof(word));
			snprintf (text + len, sizeof(text) - len, "%s\n", word);
			OutOfBand (n, text);
			c->next = now + SVCLIENT_RESEND;
			break;
		case STATE_QUERYING:
			Query (n, now);
			break;
		case STATE_CONNECTED:
			Transmit (n, 0, NULL);
			c->next = now + 1000;		// as the engine's client, at least a datagram a second
			break;
		case STATE_SPAWNED:
			Play (n, now);
			break;
		case STATE_KPNP:
			KpnpPlay (n, now);
			switch (Svkpnp_Frame (n, now))
			{
			case SVKPNP_AGAIN:
				Restart (c, STATE_IDLE, now);
				break;
			case SVKPNP_ENDED:
				c->state = STATE_LEFT;
				c->next = INT_MAX;
				break;
			default:
				if (c->play == INT_MAX && Svkpnp_Plays (n))
					c->play = now;		// it entered in this frame: it plays from now
				c->next = Svkpnp_NextDue (n);
				if (c->play < c->next)
					c->next = c->play;
				break;
			}
			break;
		default:
			c->next = INT_MAX;
			break;
		}
	}
}

// ---- receiving ----

static void Connectionless (svclient_t *c, const char *text, int now)
{
	svkpnp_answer_t	kpnp = SVKPNP_P32;

	// a client that asked for KPNP gives the answer to the library first
	if (c->state == STATE_CONNECTING && c->kpnp && !c->later && !strncmp (text, "client_connect", 14))
		kpnp = Svkpnp_Answer ((int)(c - clients), text, false, now);
	if (kpnp == SVKPNP_KPNP)
	{
		c->state = STATE_KPNP;
		c->accepted = true;
		c->next = now + SVCLIENT_LATENCY;
	}
	else if (kpnp == SVKPNP_STOP)
	{
		c->state = STATE_LEFT;
		c->next = INT_MAX;
	}
	else if (kpnp == SVKPNP_IGNORED)
		;
	else if (c->state == STATE_CHALLENGING && !strncmp (text, "challenge ", 10))
	{
		c->challenge = atoi (text + 10);
		c->state = STATE_CONNECTING;
		c->next = now + SVCLIENT_LATENCY;
	}
	else if (c->state == STATE_CONNECTING && !strcmp (text, "client_connect"))
	{
		Netchan_Setup (NS_CLIENT, &c->chan, server, c->qport);
		Reliable (c, clc_stringcmd, "new");
		Restart (c, STATE_CONNECTED, now);
	}
	else if ((c->state == STATE_CHALLENGING || c->state == STATE_CONNECTING) && !strncmp (text, "print\n", 6))
	{
		c->state = STATE_LEFT;		// refused
		c->next = INT_MAX;
	}
}

// ---- the handshake's data (a client with the option handshake): the configstrings and baselines it was sent, and in
// how many reliable datagrams, from its new to its precache; the line it writes holds the count and a hash of the data
// itself, so the size of the datagrams that carried it does not matter ----

// reads the messages of a handshake datagram into the client's tables (the others are skipped; an unknown one ends it);
// the messages of a svc_cpacket are inflated and read the same way (not inside another)
static void HandshakeMessages (svclient_t *c, const byte *p, int len, qboolean inside)
{
	sizebuf_t		saved = net_message, in, outer;
	byte			copy[65536], inflated[65536];
	entity_state_t	null, es;
	unsigned		bits;
	int				cmd, n, m;
	char			*s;

	if (len > (int)sizeof(copy))
		return;
	memcpy (copy, p, len);
	SZ_Init (&in, copy, sizeof(copy));
	in.cursize = len;
	net_message = in;
	memset (&null, 0, sizeof(null));
	while (net_message.readcount < len)
	{
		cmd = MSG_ReadByte (&net_message);
		if (cmd == svc_cpacket)
		{
			n = MSG_ReadShort (&net_message);
			if (inside || n < 0 || net_message.readcount + n > len)
				break;
			outer = net_message;
			m = Inf_Buffer (net_message.data + net_message.readcount, n, inflated, sizeof(inflated));
			if (m < 0)
				Sys_Error ("svclient: bad svc_cpacket (%d)", m);
			HandshakeMessages (c, inflated, m, true);
			net_message = outer;
			net_message.readcount += n;
		}
		else if (cmd == svc_serverdata)
		{
			MSG_ReadLong (&net_message);
			MSG_ReadLong (&net_message);
			MSG_ReadByte (&net_message);
			MSG_ReadString (&net_message);
			MSG_ReadShort (&net_message);
			MSG_ReadString (&net_message);
		}
		else if (cmd == svc_stufftext)
			MSG_ReadString (&net_message);
		else if (cmd == svc_configstring)
		{
			n = MSG_ReadShort (&net_message);
			s = MSG_ReadString (&net_message);
			if (n >= 0 && n < MAX_CONFIGSTRINGS)
				snprintf (c->hs_strings[n], MAX_QPATH, "%s", s);
		}
		else if (cmd == svc_spawnbaseline)
		{
			n = CL_ParseEntityBits (&bits);
			CL_ParseDelta (&null, &es, n, bits);
			if (n >= 0 && n < MAX_EDICTS)
				c->hs_bases[n] = es;
		}
		else
			break;
	}
	net_message = saved;
}

static void HandshakeData (svclient_t *c, const byte *p, int len)
{
	if (!c->hs_strings)
	{
		c->hs_strings = calloc (MAX_CONFIGSTRINGS, MAX_QPATH);
		c->hs_bases = calloc (MAX_EDICTS, sizeof(entity_state_t));
		if (!c->hs_strings || !c->hs_bases)
			Sys_Error ("svclient: out of memory");
	}
	HandshakeMessages (c, p, len, false);
}

// the line of the handshake that ended: the datagrams, and a hash of the configstrings and baselines in index order
static void HandshakeEnd (svclient_t *c)
{
	sha256_t		sha;
	char			line[512], hex[SHA256_HEX];
	entity_state_t	*e;
	int				i;

	if (!c->hs_strings)
		return;
	SHA256_Init (&sha);
	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
		if (c->hs_strings[i][0])
		{
			snprintf (line, sizeof(line), "cs %d %s\n", i, c->hs_strings[i]);
			SHA256_Update (&sha, line, strlen (line));
		}
	for (i = 0; i < MAX_EDICTS; i++)
	{
		e = &c->hs_bases[i];
		if (!e->number)
			continue;
		snprintf (line, sizeof(line), "base %d o=%.2f,%.2f,%.2f a=%.2f,%.2f,%.2f model=%d frame=%d skin=%d fx=%d rfx=%d "
			"rfx2=%d solid=%d sound=%d event=%d parts=%d alpha=%.2f scale=%.2f\n", e->number, e->origin[0], e->origin[1],
			e->origin[2], e->angles[0], e->angles[1], e->angles[2], e->modelindex, e->frame, e->skinnum, e->effects,
			e->renderfx, e->renderfx2, e->solid, e->sound, e->event, e->num_parts, e->alpha, e->scale);
		SHA256_Update (&sha, line, strlen (line));
	}
	SHA256_Hex (&sha, hex);
	hex[16] = 0;
	Svrec_Handshake ((int)(c - clients), c->hs_packets, hex);
	HandshakeFree (c);
}

// the server's final message (SV_FinalMessage): a print, then svc_reconnect or svc_disconnect, at the payload's end
static qboolean FinalMessage (const byte *p, int len, qboolean *reconnect)
{
	int		k;

	if (len < 4 || (p[len - 1] != svc_reconnect && p[len - 1] != svc_disconnect) || p[len - 2])
		return false;
	for (k = len - 3; k > 0 && ((p[k] >= 0x20 && p[k] <= 0x7e) || p[k] == '\n'); k--)
		;
	*reconnect = p[len - 1] == svc_reconnect;
	return k > 0 && p[k] == PRINT_HIGH && p[k - 1] == svc_print;
}

// a command the server stuffs at the end of a handshake chunk, or the server's rate ("\x7Fp fps R", kpded2's) to a
// client with the option fps, which asks for its rate with its next datagram as the engine's client does
// (CL_RequestUpdateRate); false for any other text
static qboolean Stuffed (svclient_t *c, const byte *s, int n, int now)
{
	char	text[MAX_STRING_CHARS];
	int		i, rate;

	if (n < 2 || n >= (int)sizeof(text) || s[n - 1] != '\n')
		return false;
	for (i = s[0] == 0x7f ? 1 : 0; i < n - 1; i++)
		if (s[i] < 0x20 || s[i] > 0x7e)
			return false;
	memcpy (text, s, n - 1);
	text[n - 1] = 0;

	if (!strncmp (text, "\x7fp fps ", 7))
	{
		rate = atoi (text + 7);
		if (c->fps < 0 || rate <= 0)
			return false;
		Reliable (c, clc_stringcmd, va ("\x7fp upd %i", c->fps > 0 && c->fps <= rate ? c->fps : rate));
	}
	else if (!strncmp (text, "cmd ", 4))
		Reliable (c, clc_stringcmd, text + 4);
	else if (!strncmp (text, "precache ", 9))
	{
		Reliable (c, clc_stringcmd, va ("begin %i", atoi (text + 9)));
		c->begun = true;
		if (c->record)
			HandshakeEnd (c);
	}
	else if (!strcmp (text, "reconnect"))
	{
		Reliable (c, clc_stringcmd, "new");
		Restart (c, STATE_CONNECTED, now);
	}
	else if (!strcmp (text, "changing"))
		Restart (c, STATE_CONNECTED, now);
	else
		return false;
	return true;
}

static void Payload (svclient_t *c, const byte *p, int len, qboolean reliable, int now)
{
	const byte	*end;
	qboolean	reconnect;
	int			i;

	if (FinalMessage (p, len, &reconnect))
	{
		if (reconnect)
		{
			Restart (c, STATE_IDLE, now);
			c->later = false;
		}
		else
		{
			c->state = STATE_LEFT;
			c->next = INT_MAX;
		}
		return;
	}
	if (c->record && reliable && c->state == STATE_CONNECTED && !c->begun)
	{
		c->hs_packets++;
		HandshakeData (c, p, len);
	}
	for (i = 0; i < len; i++)
	{
		if (p[i] != svc_stufftext || !(end = memchr (p + i + 1, 0, len - i - 1)))
			continue;
		if (Stuffed (c, p + i + 1, (int)(end - p - i - 1), now))
			i = (int)(end - p);
	}
	if (!reliable && len >= 5 && p[0] == svc_frame)
	{
		c->lastframe = p[1] | p[2] << 8 | p[3] << 16 | (int)((unsigned)p[4] << 24);
		if (c->state == STATE_CONNECTED && c->begun)
		{
			c->state = STATE_SPAWNED;
			c->begun = false;
			c->next = now + SVCLIENT_LATENCY;
		}
	}
	if (c->state == STATE_CONNECTED && (reliable || c->chan.message.cursize) && c->next > now + SVCLIENT_LATENCY)
		c->next = now + SVCLIENT_LATENCY;
}

void Svclient_Receive (int number, const byte *data, int len, int now)
{
	svclient_t		*c;
	byte			buf[MAX_MSGLEN];
	char			text[MAX_MSGLEN];
	sizebuf_t		msg;

	if (number < 1 || number > SVCLIENT_MAX || !clients[number].used || len < 4 || len > MAX_MSGLEN)
		return;
	c = &clients[number];
	if (data[0] == 0xff && data[1] == 0xff && data[2] == 0xff && data[3] == 0xff)
	{
		memcpy (text, data + 4, len - 4);
		text[len - 4] = 0;
		Connectionless (c, text, now);
		return;
	}
	if (c->state == STATE_KPNP)
	{
		Svkpnp_Receive (number, data, len, now);
		c->next = now + SVCLIENT_LATENCY;		// it answers then
		return;
	}
	if (c->state != STATE_CONNECTED && c->state != STATE_SPAWNED)
		return;
	memcpy (buf, data, len);
	SZ_Init (&msg, buf, sizeof(buf));
	msg.cursize = len;
	if (Netchan_Process (&c->chan, &msg))
		Payload (c, buf + msg.readcount, len - msg.readcount, (buf[3] & 0x80) != 0, now);
}

// ---- what the front end asks ----

int Svclient_NextDue (void)
{
	int		n, due = INT_MAX;

	for (n = 1; n <= SVCLIENT_MAX; n++)
	{
		if (!clients[n].used || clients[n].state == STATE_LEFT)
			continue;
		if (clients[n].next < due)
			due = clients[n].next;
		if (clients[n].leave && clients[n].leave < due)
			due = clients[n].leave;
	}
	return due;
}

int Svclient_Find (netadr_t adr)
{
	int		n;

	for (n = 1; n <= SVCLIENT_MAX; n++)
		if (clients[n].used && NET_CompareAdr (adr, clients[n].adr))
			return n;
	return 0;
}

int Svclient_Sending (void)
{
	return sending;
}

netadr_t Svclient_Address (int number)
{
	return clients[number].adr;
}

qboolean Svclient_Kpnp (int number)
{
	return number >= 1 && number <= SVCLIENT_MAX && clients[number].accepted;
}

void Svclient_Shutdown (void)
{
	int		n;

	for (n = 1; n <= SVCLIENT_MAX; n++)
	{
		SVIN_Free (&clients[n].input);
		HandshakeFree (&clients[n]);
	}
	Svkpnp_Shutdown ();
	memset (clients, 0, sizeof(clients));
}
