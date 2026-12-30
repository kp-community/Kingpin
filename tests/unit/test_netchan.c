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
// unit tests of the reliable channel (qcommon/net_chan.c): a client's and a server's channel talk through a fake datagram
// transport (fakes.c) that the tests make lose, repeat and reorder packets, with a seeded random number generator
#include "acutest.h"
#include "fakes.h"

#define QPORT		4321
#define CLIENT_PORT	27901
#define HEADER		8		// two longs; the client's packets carry the qport after them
#define BIT31		0x80000000u

// the cvar Netchan_Init registered (the fake table returns the one already made)
static cvar_t *cvar_by_name (char *name)
{
	return Cvar_Get (name, "", 0);
}

// ---- a pair of channels ----

typedef struct
{
	netchan_t	cl;			// the client's side, NS_CLIENT
	netchan_t	sv;			// the server's side, NS_SERVER
} pair_t;

static void pair_open (pair_t *p)
{
	Fake_Reset ();
	fake_ms = QPORT;
	Netchan_Init ();
	Netchan_Setup (NS_CLIENT, &p->cl, Fake_Address (1, 27910), QPORT);
	Netchan_Setup (NS_SERVER, &p->sv, Fake_Address (2, CLIENT_PORT), QPORT);
}

static unsigned read_le32 (const byte *b)
{
	return (unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24;
}

// hands a datagram to a channel as the engine does: it is the current net_message; the result is Netchan_Process's, and the
// payload (what follows the header) is read from the returned buffer
typedef struct
{
	sizebuf_t	msg;
	byte		data[MAX_MSGLEN];
} received_t;

static qboolean receive (netchan_t *chan, const byte *data, int length, received_t *r)
{
	SZ_Init (&r->msg, r->data, sizeof(r->data));
	memcpy (r->data, data, length);
	r->msg.cursize = length;
	return Netchan_Process (chan, &r->msg);
}

static qboolean receive_packet (netchan_t *chan, const fake_packet_t *p, received_t *r)
{
	return receive (chan, p->data, p->length, r);
}

// the packets sent since the last call, taken out of the fake transport
static int take_sent (fake_packet_t *out)
{
	int		n = fake_sent_count;

	memcpy (out, fake_sent, n * sizeof(*out));
	fake_sent_count = 0;
	return n;
}

// one packet from a channel: the unreliable data is "unreliable" bytes of the given text
static fake_packet_t transmit_one (netchan_t *chan, const char *unreliable)
{
	fake_packet_t	p;

	Netchan_Transmit (chan, (int)strlen (unreliable), (byte *)unreliable);
	TEST_ASSERT (fake_sent_count == 1);
	take_sent (&p);
	return p;
}

static void queue_reliable (netchan_t *chan, const char *text)
{
	MSG_WriteString (&chan->message, (char *)text);
}

// ---- the header ----

static void test_setup (void)
{
	pair_t	p;

	pair_open (&p);
	TEST_CHECK (cvar_by_name ("qport")->value == QPORT);
	TEST_CHECK (cvar_by_name ("showpackets")->value == 0 && cvar_by_name ("showdrop")->value == 0);
	TEST_CHECK (p.cl.outgoing_sequence == 1 && p.cl.incoming_sequence == 0);
	TEST_CHECK (p.cl.incoming_reliable_sent == -1);
	TEST_CHECK (p.cl.sock == NS_CLIENT && p.sv.sock == NS_SERVER);
	TEST_CHECK (p.cl.qport == QPORT);
	TEST_CHECK (p.cl.message.allowoverflow && p.sv.message2.allowoverflow);
	TEST_CHECK (Netchan_CanReliable (&p.cl));
	TEST_CHECK (!Netchan_NeedReliable (&p.cl));
}

static void test_header_layout (void)
{
	pair_t			p;
	fake_packet_t	cl, sv;

	pair_open (&p);
	cl = transmit_one (&p.cl, "abc");
	// a client's packet: sequence, acknowledge, the qport, then the data
	TEST_CHECK (cl.length == HEADER + 2 + 3);
	TEST_CHECK (read_le32 (cl.data) == 1);
	TEST_CHECK (read_le32 (cl.data + 4) == 0);
	TEST_CHECK ((cl.data[8] | cl.data[9] << 8) == QPORT);
	TEST_CHECK (!memcmp (cl.data + 10, "abc", 3));
	TEST_CHECK (cl.sock == NS_CLIENT && cl.to.port == 27910);
	// a server's has no qport
	sv = transmit_one (&p.sv, "xy");
	TEST_CHECK (sv.length == HEADER + 2);
	TEST_CHECK (!memcmp (sv.data + 8, "xy", 2));
	TEST_CHECK (sv.sock == NS_SERVER && sv.to.port == CLIENT_PORT);
	TEST_CHECK (p.cl.outgoing_sequence == 2 && p.cl.last_sent == curtime);
}

static void test_receive_basic (void)
{
	pair_t			p;
	fake_packet_t	pk;
	received_t		r;

	pair_open (&p);
	pk = transmit_one (&p.cl, "hello");
	TEST_CHECK (receive_packet (&p.sv, &pk, &r));
	TEST_CHECK (p.sv.incoming_sequence == 1 && p.sv.dropped == 0);
	// the server's Netchan_Process skips the qport; the payload follows
	TEST_CHECK (r.msg.readcount == HEADER + 2);
	TEST_CHECK (!memcmp (r.data + r.msg.readcount, "hello", 5));
	pk = transmit_one (&p.sv, "back");
	curtime = 77;
	TEST_CHECK (receive_packet (&p.cl, &pk, &r));
	TEST_CHECK (r.msg.readcount == HEADER && p.cl.last_received == 77);
	TEST_CHECK (p.cl.incoming_acknowledged == 1);
	// the counts of the close events: one datagram each way, the same bytes at both ends
	TEST_CHECK (p.cl.datagrams_sent == 1 && p.sv.datagrams_received == 1);
	TEST_CHECK (p.sv.datagrams_sent == 1 && p.cl.datagrams_received == 1);
	TEST_CHECK (p.cl.bytes_sent == HEADER + 2 + 5 && p.sv.bytes_received == p.cl.bytes_sent);
	TEST_CHECK (p.sv.bytes_sent == HEADER + 4 && p.cl.bytes_received == p.sv.bytes_sent);
	TEST_CHECK (p.cl.drops == 0 && p.sv.drops == 0);
}

// ---- reliable messages ----

static void test_reliable_roundtrip (void)
{
	pair_t			p;
	fake_packet_t	pk;
	received_t		r;

	pair_open (&p);
	queue_reliable (&p.cl, "reliable one");
	TEST_CHECK (Netchan_NeedReliable (&p.cl));
	pk = transmit_one (&p.cl, "");
	TEST_CHECK ((read_le32 (pk.data) & BIT31) != 0);	// the packet carries a reliable message
	TEST_CHECK (!Netchan_CanReliable (&p.cl) && p.cl.reliable_sequence == 1 && p.cl.message.cursize == 0);
	TEST_CHECK (receive_packet (&p.sv, &pk, &r));
	TEST_CHECK (p.sv.incoming_reliable_sequence == 1);
	TEST_CHECK (!strcmp ((char *)r.data + r.msg.readcount, "reliable one"));
	// the server's next packet acknowledges it, with the reliable bit
	pk = transmit_one (&p.sv, "");
	TEST_CHECK ((read_le32 (pk.data + 4) & BIT31) != 0);
	TEST_CHECK (receive_packet (&p.cl, &pk, &r));
	TEST_CHECK (Netchan_CanReliable (&p.cl) && !Netchan_NeedReliable (&p.cl));
	// a second message uses the other bit
	queue_reliable (&p.cl, "reliable two");
	pk = transmit_one (&p.cl, "");
	TEST_CHECK (p.cl.reliable_sequence == 0);
	TEST_CHECK (receive_packet (&p.sv, &pk, &r) && p.sv.incoming_reliable_sequence == 0);
}

static void test_reliable_resent_when_lost (void)
{
	pair_t			p;
	fake_packet_t	pk, again;
	received_t		r;

	pair_open (&p);
	queue_reliable (&p.cl, "lost once");
	pk = transmit_one (&p.cl, "");				// sequence 1: lost
	// without news from the server the client does not send it again at once...
	pk = transmit_one (&p.cl, "");				// sequence 2: carries no reliable data
	TEST_CHECK ((read_le32 (pk.data) & BIT31) == 0);
	TEST_CHECK (receive_packet (&p.sv, &pk, &r));	// ...the server gets sequence 2 and answers it
	TEST_CHECK (r.msg.cursize - r.msg.readcount == 0);
	pk = transmit_one (&p.sv, "");
	TEST_CHECK ((read_le32 (pk.data + 4) & BIT31) == 0 && (read_le32 (pk.data + 4) & ~BIT31) == 2);
	TEST_CHECK (receive_packet (&p.cl, &pk, &r));
	// the acknowledge is for a later packet than the one with the message and has the old bit: it is sent again
	TEST_CHECK (Netchan_NeedReliable (&p.cl));
	again = transmit_one (&p.cl, "");
	TEST_CHECK ((read_le32 (again.data) & BIT31) != 0);
	TEST_CHECK (receive_packet (&p.sv, &again, &r));
	TEST_CHECK (!strcmp ((char *)r.data + r.msg.readcount, "lost once"));
}

// a seeded generator (xorshift32): every run of a test does the same
typedef struct { unsigned state; } rng_t;

static unsigned rng_next (rng_t *r)
{
	r->state ^= r->state << 13;
	r->state ^= r->state >> 17;
	r->state ^= r->state << 5;
	return r->state;
}

static int rng_percent (rng_t *r, int percent)
{
	return (int)(rng_next (r) % 100) < percent;
}

// what a side sends as its reliable messages: index, a length and that many bytes made from the index
#define STREAM_MESSAGES	60
#define TAG_RELIABLE	0x52
#define TAG_UNRELIABLE	0x55

typedef struct
{
	int		next_to_send;	// the index of the next message to queue
	int		next_expected;	// the index the receiver must see next
	int		errors;			// a message out of order, twice, or damaged
	int		unreliable_seen;
} stream_t;

static int stream_length (int index)
{
	return 1 + (index * 37) % 180;
}

static void stream_queue (netchan_t *chan, stream_t *s)
{
	int		i, n;

	if (s->next_to_send >= STREAM_MESSAGES || !Netchan_CanReliable (chan) || chan->message.cursize)
		return;
	n = stream_length (s->next_to_send);
	MSG_WriteByte (&chan->message, TAG_RELIABLE);
	MSG_WriteShort (&chan->message, s->next_to_send);
	MSG_WriteByte (&chan->message, n);
	for (i = 0; i < n; i++)
		MSG_WriteByte (&chan->message, (s->next_to_send + i) & 0xff);
	s->next_to_send++;
}

// reads the payload of a received packet: reliable messages in order, each once, and the unreliable bytes after them
static void stream_read (stream_t *s, received_t *r)
{
	int		index, n, i;

	while (r->msg.readcount < r->msg.cursize)
	{
		int tag = MSG_ReadByte (&r->msg);

		if (tag == TAG_UNRELIABLE)
		{
			MSG_ReadShort (&r->msg);
			s->unreliable_seen++;
			continue;
		}
		if (tag != TAG_RELIABLE)
		{
			s->errors++;
			return;
		}
		index = MSG_ReadShort (&r->msg);
		n = MSG_ReadByte (&r->msg);
		if (index != s->next_expected || n != stream_length (index))
			s->errors++;
		for (i = 0; i < n; i++)
			if (MSG_ReadByte (&r->msg) != ((index + i) & 0xff))
				s->errors++;
		s->next_expected = index + 1;
	}
}

// the network between the two: what is sent is lost, repeated or held back and let out later
typedef struct
{
	int		loss, duplicate, reorder;		// percent
	int		max_delay;						// ticks a held packet waits at most
} weather_t;

typedef struct
{
	fake_packet_t	packet;
	int				release;				// the tick it is let out
	int				used;
} held_t;

#define MAX_HELD	64

typedef struct
{
	pair_t		pair;
	stream_t	to_server, to_client;
	held_t		held[MAX_HELD];
	rng_t		rng;
	weather_t	w;
	int			delivered, dropped_by_chan;
} net_t;

static void net_deliver (net_t *n, const fake_packet_t *pk)
{
	received_t	r;
	netchan_t	*to = pk->sock == NS_CLIENT ? &n->pair.sv : &n->pair.cl;
	stream_t	*s = pk->sock == NS_CLIENT ? &n->to_server : &n->to_client;

	if (receive_packet (to, pk, &r))
	{
		n->delivered++;
		stream_read (s, &r);
	}
	else
		n->dropped_by_chan++;
}

static void net_send (net_t *n, const fake_packet_t *pk, int tick)
{
	int		i;

	if (rng_percent (&n->rng, n->w.loss))
		return;
	if (rng_percent (&n->rng, n->w.reorder))
	{
		for (i = 0; i < MAX_HELD; i++)
			if (!n->held[i].used)
			{
				n->held[i].used = 1;
				n->held[i].packet = *pk;
				n->held[i].release = tick + 1 + (int)(rng_next (&n->rng) % n->w.max_delay);
				break;
			}
		if (i < MAX_HELD)
			return;
	}
	net_deliver (n, pk);
	if (rng_percent (&n->rng, n->w.duplicate))
		net_deliver (n, pk);
}

static void net_release (net_t *n, int tick)
{
	int		i;

	for (i = 0; i < MAX_HELD; i++)
		if (n->held[i].used && n->held[i].release <= tick)
		{
			n->held[i].used = 0;
			net_deliver (n, &n->held[i].packet);
		}
}

static void net_side (net_t *n, netchan_t *chan, stream_t *s, int tick)
{
	fake_packet_t	out[FAKE_MAX_PACKETS];
	byte			unreliable[3];
	int				count, i;

	stream_queue (chan, s);
	unreliable[0] = TAG_UNRELIABLE;
	unreliable[1] = (byte)tick;
	unreliable[2] = 0;
	Netchan_Transmit (chan, 3, unreliable);
	count = take_sent (out);
	for (i = 0; i < count; i++)
		net_send (n, &out[i], tick);
}

// both sides send a packet every tick until both have all the other's messages; returns the ticks it took (0: it did not)
static int net_run (net_t *n, unsigned seed, weather_t w)
{
	int		tick;

	memset (n, 0, sizeof(*n));
	pair_open (&n->pair);
	n->rng.state = seed;
	n->w = w;
	for (tick = 1; tick <= 4000; tick++)
	{
		fake_ms = tick * 50;
		net_release (n, tick);
		net_side (n, &n->pair.cl, &n->to_server, tick);
		net_side (n, &n->pair.sv, &n->to_client, tick);
		if (n->to_server.next_expected == STREAM_MESSAGES && n->to_client.next_expected == STREAM_MESSAGES)
			return tick;
	}
	return 0;
}

static void check_stream (const net_t *n, unsigned seed)
{
	TEST_CHECK (n->to_server.errors == 0);
	TEST_CHECK (n->to_client.errors == 0);
	TEST_CHECK (n->to_server.next_expected == STREAM_MESSAGES);
	TEST_CHECK (n->to_client.next_expected == STREAM_MESSAGES);
	if (n->to_server.errors || n->to_client.errors)
		TEST_MSG ("seed %u: %d and %d errors", seed, n->to_server.errors, n->to_client.errors);
}

static void run_seeds (weather_t w, int ticks_at_most)
{
	static const unsigned seeds[] = { 1, 2, 3, 12345, 0xdeadbeef, 777, 99991, 31337 };
	static net_t	n;
	size_t			i;
	int				refused = 0;

	for (i = 0; i < sizeof(seeds) / sizeof(seeds[0]); i++)
	{
		int ticks = net_run (&n, seeds[i], w);

		TEST_CHECK (ticks != 0 && ticks <= ticks_at_most);
		TEST_MSG ("seed %u: %d ticks", seeds[i], ticks);
		check_stream (&n, seeds[i]);
		refused += n.dropped_by_chan;
	}
	// the repeated and the late packets did reach the channels, and were refused
	TEST_CHECK ((w.duplicate == 0 && w.reorder == 0) || refused > 0);
}

static void test_stream_clean (void)
{
	weather_t	w = { 0, 0, 0, 1 };

	run_seeds (w, STREAM_MESSAGES * 2 + 4);
}

static void test_stream_loss (void)
{
	weather_t	w = { 30, 0, 0, 1 };

	run_seeds (w, 2000);
}

static void test_stream_duplicates (void)
{
	weather_t	w = { 0, 50, 0, 1 };

	run_seeds (w, STREAM_MESSAGES * 2 + 4);
}

static void test_stream_reordering (void)
{
	weather_t	w = { 0, 0, 40, 6 };

	run_seeds (w, 2000);
}

static void test_stream_everything (void)
{
	weather_t	w = { 25, 25, 30, 8 };

	run_seeds (w, 4000);
}

// ---- old and repeated packets ----

static void test_old_and_repeated_dropped (void)
{
	pair_t			p;
	fake_packet_t	a, b, c;
	received_t		r;

	pair_open (&p);
	cvar_by_name ("showdrop")->value = 1;
	a = transmit_one (&p.cl, "1");
	b = transmit_one (&p.cl, "2");
	c = transmit_one (&p.cl, "3");
	TEST_CHECK (receive_packet (&p.sv, &c, &r));	// sequence 3 first: 1 and 2 are counted as dropped
	TEST_CHECK (p.sv.incoming_sequence == 3 && p.sv.dropped == 2);
	TEST_CHECK (strstr (fake_log, "Dropped 2 packets at 3"));
	TEST_CHECK (!receive_packet (&p.sv, &c, &r));	// a repeat of it
	TEST_CHECK (!receive_packet (&p.sv, &b, &r));	// a late one
	TEST_CHECK (!receive_packet (&p.sv, &a, &r));
	TEST_CHECK (p.sv.incoming_sequence == 3);
	TEST_CHECK (strstr (fake_log, "Out of order packet 2 at 3") && strstr (fake_log, "Out of order packet 1 at 3"));
	TEST_CHECK (strstr (fake_log, "10.0.0.2:27901:Out of order") != NULL);
}

static void test_old_packet_does_not_change_state (void)
{
	pair_t			p;
	fake_packet_t	a, b;
	received_t		r;

	pair_open (&p);
	a = transmit_one (&p.cl, "");
	queue_reliable (&p.cl, "payload");
	b = transmit_one (&p.cl, "");
	TEST_CHECK (receive_packet (&p.sv, &b, &r));
	TEST_CHECK (p.sv.incoming_reliable_sequence == 1);
	TEST_CHECK (!receive_packet (&p.sv, &b, &r));	// the repeat of the reliable one must not flip the bit again
	TEST_CHECK (!receive_packet (&p.sv, &a, &r));
	TEST_CHECK (p.sv.incoming_reliable_sequence == 1 && p.sv.incoming_sequence == 2);
}

static void test_dropped_count (void)
{
	pair_t			p;
	fake_packet_t	pk[4];
	received_t		r;
	int				i;

	pair_open (&p);
	for (i = 0; i < 4; i++)
		pk[i] = transmit_one (&p.cl, "");
	TEST_CHECK (receive_packet (&p.sv, &pk[0], &r) && p.sv.dropped == 0);
	TEST_CHECK (receive_packet (&p.sv, &pk[1], &r) && p.sv.dropped == 0);
	TEST_CHECK (receive_packet (&p.sv, &pk[3], &r) && p.sv.dropped == 1);
	TEST_CHECK (p.sv.incoming_sequence == 4);
	TEST_CHECK (p.sv.drops == 1 && p.sv.datagrams_received == 3 && p.cl.datagrams_sent == 4);
	TEST_CHECK (!receive_packet (&p.sv, &pk[2], &r) && p.sv.drops == 1);	// late: counted as received, not as a gap
	TEST_CHECK (p.sv.datagrams_received == 4);
	TEST_CHECK (strstr (fake_log, "Dropped") == NULL);	// showdrop is off
}

// a packet header written by hand: the sequence word (the reliable flag in bit 31) and an acknowledge of 0
static int write_header (unsigned sequence, byte *out)
{
	int		i;

	for (i = 0; i < 4; i++)
	{
		out[i] = (byte)(sequence >> (8 * i));
		out[4 + i] = 0;
	}
	return HEADER;
}

// a server's packet whose payload starts with the given byte
static int download_packet (unsigned sequence, int first_byte, byte *out)
{
	int		length = write_header (sequence, out);

	out[length++] = (byte)first_byte;
	out[length++] = 1;
	return length;
}

// a client takes a late download chunk of the server (and a server does not)
static void test_late_download_packet_recovered (void)
{
	pair_t		p;
	received_t	r;
	byte		pk[16] = { 0 };
	int			length;

	pair_open (&p);
	cvar_by_name ("showdrop")->value = 1;
	length = download_packet (5, svc_nop, pk);
	TEST_CHECK (receive (&p.cl, pk, length, &r));
	TEST_CHECK (p.cl.incoming_sequence == 5);
	// a late unreliable packet whose first byte is a download chunk is used by a client, without touching the sequence
	length = download_packet (3, svc_xdownload, pk);
	TEST_CHECK (receive (&p.cl, pk, length, &r));
	TEST_CHECK (r.msg.readcount == HEADER && p.cl.incoming_sequence == 5 && p.cl.dropped == 0);
	TEST_CHECK (strstr (fake_log, "Recovered out of order download packet"));
	length = download_packet (4, svc_pushdownload, pk);
	TEST_CHECK (receive (&p.cl, pk, length, &r));
	// another first byte is dropped as ever
	length = download_packet (4, svc_nop, pk);
	TEST_CHECK (!receive (&p.cl, pk, length, &r));
	// a repeat of the current sequence is as late as any
	length = download_packet (5, svc_xdownload, pk);
	TEST_CHECK (receive (&p.cl, pk, length, &r));
	// with the reliable bit set it is not recovered
	length = download_packet (3 | BIT31, svc_xdownload, pk);
	TEST_CHECK (!receive (&p.cl, pk, length, &r));
	// and a server's channel never recovers (the two bytes after the header are the qport there)
	length = download_packet (5, svc_nop, pk);
	TEST_CHECK (receive (&p.sv, pk, length + 2, &r));
	length = download_packet (3, svc_xdownload, pk);
	TEST_CHECK (!receive (&p.sv, pk, length + 2, &r));
}

// ---- sequence numbers ----

static void test_sequence_high_values (void)
{
	pair_t			p;
	fake_packet_t	pk;
	received_t		r;

	pair_open (&p);
	p.cl.outgoing_sequence = 0x7ffffffd;
	queue_reliable (&p.cl, "high");
	pk = transmit_one (&p.cl, "");
	// 31 bits of sequence, the reliable flag above them
	TEST_CHECK (read_le32 (pk.data) == (0x7ffffffdu | BIT31));
	TEST_CHECK (receive_packet (&p.sv, &pk, &r));
	TEST_CHECK (p.sv.incoming_sequence == 0x7ffffffd);
	TEST_CHECK (p.sv.dropped == 0x7ffffffd - 1);
	pk = transmit_one (&p.cl, "");
	TEST_CHECK (read_le32 (pk.data) == 0x7ffffffeu);
	TEST_CHECK (receive_packet (&p.sv, &pk, &r) && p.sv.incoming_sequence == 0x7ffffffe);
	// the acknowledge field is as wide
	pk = transmit_one (&p.sv, "");
	TEST_CHECK ((read_le32 (pk.data + 4) & ~BIT31) == 0x7ffffffeu);
	TEST_CHECK (receive_packet (&p.cl, &pk, &r) && p.cl.incoming_acknowledged == 0x7ffffffe);
}

// A known limit, pinned so that a change to it is made on purpose: the sequence has 31 bits and a sequence not above the
// last one is dropped, so the packet after 0x7fffffff, which carries sequence 0, is taken as old and a channel that has sent
// 2^31 packets is no longer heard. The packets are written by hand: the sender's counter is a signed int and cannot be
// counted past 0x7fffffff.
static void test_sequence_wrap_is_not_handled (void)
{
	pair_t		p;
	received_t	r;
	byte		pk[HEADER + 2] = { 0 };

	pair_open (&p);
	write_header (0x7fffffff, pk);
	TEST_CHECK (receive (&p.sv, pk, sizeof(pk), &r) && p.sv.incoming_sequence == 0x7fffffff);
	write_header (0, pk);
	TEST_CHECK (!receive (&p.sv, pk, sizeof(pk), &r));
	TEST_CHECK (p.sv.incoming_sequence == 0x7fffffff);
}

// ---- qport ----

static void test_qport (void)
{
	pair_t			p;
	fake_packet_t	pk;
	received_t		r;

	pair_open (&p);
	// the client writes the qport cvar's value, not the channel's field
	cvar_by_name ("qport")->value = 4660;
	pk = transmit_one (&p.cl, "");
	TEST_CHECK ((pk.data[8] | pk.data[9] << 8) == 4660);
	TEST_CHECK (p.cl.qport == QPORT);
	// the server's channel ignores it (the server finds the client by it before Netchan_Process: sv_main.c)
	TEST_CHECK (receive_packet (&p.sv, &pk, &r));
	TEST_CHECK (r.msg.readcount == HEADER + 2);
	// the qport is two bytes: values past 16 bits are cut
	cvar_by_name ("qport")->value = 65536 + 7;
	pk = transmit_one (&p.cl, "");
	TEST_CHECK ((pk.data[8] | pk.data[9] << 8) == 7);
	// a server's packets never carry it
	pk = transmit_one (&p.sv, "");
	TEST_CHECK (pk.length == HEADER);
}

static void test_qport_default_is_the_clock (void)
{
	Fake_Reset ();
	fake_ms = 0x12345;
	Netchan_Init ();
	TEST_CHECK (cvar_by_name ("qport")->value == 0x2345);
	TEST_CHECK (cvar_by_name ("qport")->flags & CVAR_NOSET);
}

// ---- sizes ----

static void test_reliable_buffer_limit (void)
{
	pair_t			p;
	fake_packet_t	pk;
	byte			filler[MAX_MSGLEN];
	int				room = (int)sizeof(p.cl.message_buf);

	pair_open (&p);
	memset (filler, 'x', sizeof(filler));
	SZ_Write (&p.cl.message, filler, room);			// exactly the buffer
	TEST_CHECK (!p.cl.message.overflowed && p.cl.message.cursize == room);
	pk = transmit_one (&p.cl, "");
	TEST_CHECK (!p.cl.fatal_error && pk.length == HEADER + 2 + room);
	TEST_CHECK (pk.length <= MAX_MSGLEN);
	TEST_CHECK (p.cl.reliable_length == room);
}

static void test_unreliable_data_only_if_it_fits (void)
{
	pair_t			p;
	fake_packet_t	pk;
	byte			filler[MAX_MSGLEN];
	int				room = (int)sizeof(p.cl.message_buf);
	int				left = MAX_MSGLEN - (HEADER + 2 + room);

	pair_open (&p);
	memset (filler, 'u', sizeof(filler));
	SZ_Write (&p.cl.message, filler, room);
	Netchan_Transmit (&p.cl, left, filler);			// fits exactly
	take_sent (&pk);
	TEST_CHECK (pk.length == MAX_MSGLEN);
	pair_open (&p);
	SZ_Write (&p.cl.message, filler, room);
	Netchan_Transmit (&p.cl, left + 1, filler);		// one byte too many: the reliable data goes alone
	take_sent (&pk);
	TEST_CHECK (pk.length == HEADER + 2 + room);
	// the server's header is two bytes shorter
	pair_open (&p);
	SZ_Write (&p.sv.message, filler, room);
	Netchan_Transmit (&p.sv, left + 2, filler);
	take_sent (&pk);
	TEST_CHECK (pk.length == MAX_MSGLEN);
}

// the unreliable room in each state of the reliable data: none, waiting to go, in flight, due again
static void test_unreliable_room (void)
{
	pair_t			p;
	fake_packet_t	pk;
	received_t		r;
	int				reliable_bytes;

	pair_open (&p);
	TEST_CHECK (Netchan_UnreliableRoom (&p.sv) == MAX_MSGLEN - HEADER);
	TEST_CHECK (Netchan_UnreliableRoom (&p.cl) == MAX_MSGLEN - HEADER - 2);	// the qport
	queue_reliable (&p.sv, "reliable");
	reliable_bytes = p.sv.message.cursize;
	TEST_CHECK (Netchan_UnreliableRoom (&p.sv) == MAX_MSGLEN - HEADER - reliable_bytes);
	(void)transmit_one (&p.sv, "");					// lost
	TEST_CHECK (p.sv.reliable_length == reliable_bytes);
	TEST_CHECK (Netchan_UnreliableRoom (&p.sv) == MAX_MSGLEN - HEADER);	// in flight, not due
	queue_reliable (&p.sv, "next");					// not sent until the first is acknowledged
	TEST_CHECK (Netchan_UnreliableRoom (&p.sv) == MAX_MSGLEN - HEADER);
	pk = transmit_one (&p.sv, "");
	TEST_CHECK (receive_packet (&p.cl, &pk, &r));
	pk = transmit_one (&p.cl, "");					// acknowledges the second packet, which did not carry the reliable data
	TEST_CHECK (receive_packet (&p.sv, &pk, &r));
	TEST_CHECK (Netchan_NeedReliable (&p.sv));
	TEST_CHECK (Netchan_UnreliableRoom (&p.sv) == MAX_MSGLEN - HEADER - reliable_bytes);
}

// Netchan_Transmit carries an unreliable part of exactly the room beside reliable data, and drops one a byte longer
static void test_unreliable_room_is_what_transmit_sends (void)
{
	pair_t			p;
	fake_packet_t	pk;
	byte			filler[MAX_MSGLEN];
	int				room;

	memset (filler, 'r', sizeof(filler));
	pair_open (&p);
	queue_reliable (&p.sv, "reliable");
	room = Netchan_UnreliableRoom (&p.sv);
	Netchan_Transmit (&p.sv, room, filler);
	take_sent (&pk);
	TEST_CHECK (pk.length == MAX_MSGLEN);
	pair_open (&p);
	queue_reliable (&p.sv, "reliable");
	Netchan_Transmit (&p.sv, room + 1, filler);
	take_sent (&pk);
	TEST_CHECK (pk.length == MAX_MSGLEN - room);	// the header and the reliable data alone
}

static void test_message_overflow_is_fatal (void)
{
	pair_t			p;
	byte			filler[MAX_MSGLEN];
	int				room = (int)sizeof(p.cl.message_buf);

	pair_open (&p);
	memset (filler, 'o', sizeof(filler));
	SZ_Write (&p.cl.message, filler, room);
	SZ_Write (&p.cl.message, filler, 1);			// one more than the buffer: the buffer is cleared and flagged
	TEST_CHECK (p.cl.message.overflowed && strstr (fake_log, "SZ_GetSpace: overflow"));
	Netchan_Transmit (&p.cl, 0, NULL);
	TEST_CHECK (p.cl.fatal_error && fake_sent_count == 0);
	TEST_CHECK (strstr (fake_log, "10.0.0.1:27910:Outgoing message overflow"));
	TEST_CHECK (p.cl.outgoing_sequence == 1);
}

static void test_single_message_bigger_than_the_buffer (void)
{
	pair_t			p;
	byte			filler[MAX_MSGLEN];
	int				room = (int)sizeof(p.cl.message_buf);

	pair_open (&p);
	memset (filler, 'b', sizeof(filler));
	fake_error_armed = 1;
	if (!setjmp (fake_error_jump))
		SZ_Write (&p.cl.message, filler, room + 1);
	TEST_CHECK (!fake_error_armed);
	TEST_CHECK (fake_error_code == ERR_FATAL && strstr (fake_error_text, "is > full buffer size"));
}

static void test_reliable_waits_for_the_acknowledge (void)
{
	pair_t			p;
	fake_packet_t	pk;
	received_t		r;

	pair_open (&p);
	queue_reliable (&p.cl, "first");
	pk = transmit_one (&p.cl, "");
	queue_reliable (&p.cl, "second");				// kept in message while the first is in flight
	TEST_CHECK (!Netchan_CanReliable (&p.cl));
	pk = transmit_one (&p.cl, "");
	TEST_CHECK ((read_le32 (pk.data) & BIT31) == 0 && p.cl.message.cursize > 0);
	TEST_CHECK (receive_packet (&p.sv, &pk, &r) && p.sv.incoming_reliable_sequence == 0);	// not carried: the bit is the old one
	pk = transmit_one (&p.sv, "");
	TEST_CHECK (receive_packet (&p.cl, &pk, &r));	// the server has not seen the first: it is sent again
	TEST_CHECK (Netchan_NeedReliable (&p.cl));
}

// ---- out of band ----

static void test_out_of_band (void)
{
	netadr_t	to = Fake_Address (9, 27960);
	byte		data[5] = { 'p', 'i', 'n', 'g', 0 };

	Fake_Reset ();
	Netchan_OutOfBand (NS_CLIENT, to, 5, data);
	TEST_ASSERT (fake_sent_count == 1);
	TEST_CHECK (fake_sent[0].length == 9 && read_le32 (fake_sent[0].data) == 0xffffffffu);
	TEST_CHECK (!memcmp (fake_sent[0].data + 4, "ping", 5));
	TEST_CHECK (fake_sent[0].sock == NS_CLIENT && fake_sent[0].to.port == 27960 && fake_sent[0].to.ip[3] == 9);
	Netchan_OutOfBand (NS_SERVER, to, 0, NULL);
	TEST_CHECK (fake_sent[1].length == 4 && fake_sent[1].sock == NS_SERVER);
}

static void test_out_of_band_print (void)
{
	netadr_t	to = Fake_Address (9, 27960);
	char		big[2000];

	Fake_Reset ();
	Netchan_OutOfBandPrint (NS_SERVER, to, "print%c%s %d", '\n', "hi", 42);
	TEST_ASSERT (fake_sent_count == 1);
	TEST_CHECK (fake_sent[0].length == 4 + (int)strlen ("print\nhi 42"));
	TEST_CHECK (!memcmp (fake_sent[0].data + 4, "print\nhi 42", 11));
	// longer than a packet: cut to MAX_MSGLEN, with no terminating zero
	memset (big, 'z', sizeof(big) - 1);
	big[sizeof(big) - 1] = 0;
	Netchan_OutOfBandPrint (NS_SERVER, to, "%s", big);
	TEST_CHECK (fake_sent[1].length == MAX_MSGLEN - 1);
	TEST_CHECK (fake_sent[1].data[MAX_MSGLEN - 2] == 'z');
}

static void test_out_of_band_is_not_a_sequence (void)
{
	pair_t			p;
	byte			oob[8] = { 0xff, 0xff, 0xff, 0xff, 'h', 'i', 0, 0 };
	received_t		r;

	pair_open (&p);
	// the engine tells it by the first long (-1) before it looks for a channel; a channel given it anyway reads the long as
	// a sequence of 0x7fffffff with the reliable flag, takes the packet as new and flips its bit
	TEST_CHECK (receive (&p.cl, oob, sizeof(oob), &r));
	TEST_CHECK (p.cl.incoming_sequence == 0x7fffffff);
}

TEST_LIST = {
	{ "setup", test_setup },
	{ "header_layout", test_header_layout },
	{ "receive_basic", test_receive_basic },
	{ "reliable_roundtrip", test_reliable_roundtrip },
	{ "reliable_resent_when_lost", test_reliable_resent_when_lost },
	{ "reliable_waits_for_the_acknowledge", test_reliable_waits_for_the_acknowledge },
	{ "stream_clean", test_stream_clean },
	{ "stream_loss", test_stream_loss },
	{ "stream_duplicates", test_stream_duplicates },
	{ "stream_reordering", test_stream_reordering },
	{ "stream_everything", test_stream_everything },
	{ "old_and_repeated_dropped", test_old_and_repeated_dropped },
	{ "old_packet_does_not_change_state", test_old_packet_does_not_change_state },
	{ "dropped_count", test_dropped_count },
	{ "late_download_packet_recovered", test_late_download_packet_recovered },
	{ "sequence_high_values", test_sequence_high_values },
	{ "sequence_wrap_is_not_handled", test_sequence_wrap_is_not_handled },
	{ "qport", test_qport },
	{ "qport_default_is_the_clock", test_qport_default_is_the_clock },
	{ "reliable_buffer_limit", test_reliable_buffer_limit },
	{ "unreliable_data_only_if_it_fits", test_unreliable_data_only_if_it_fits },
	{ "unreliable_room", test_unreliable_room },
	{ "unreliable_room_is_what_transmit_sends", test_unreliable_room_is_what_transmit_sends },
	{ "message_overflow_is_fatal", test_message_overflow_is_fatal },
	{ "single_message_bigger_than_the_buffer", test_single_message_bigger_than_the_buffer },
	{ "out_of_band", test_out_of_band },
	{ "out_of_band_print", test_out_of_band_print },
	{ "out_of_band_is_not_a_sequence", test_out_of_band_is_not_a_sequence },
	{ NULL, NULL }
};
