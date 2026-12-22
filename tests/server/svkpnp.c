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
 * svkpnp.c: the KPNP side of a scripted client with the option kpnp (svclient.c; tests/README.md, "The server
 * scenarios"), through libkpnp's client: the connect word, the answer, then the connection's datagrams both ways. It
 * enters each level it is sent and does nothing more: a KPNP client is not spawned yet. It writes a server log line
 * (Svrec_Kpnp) for each thing the library tells it. svkpnp_null.c stands in for this file without libkpnp.
 */
#include <limits.h>
#include "../../qcommon/qcommon.h"
#include "../host/host.h"
#include "svclient.h"
#include "kpnp/kpnp.h"

static kpnp_client	*kc[SVCLIENT_MAX + 1];

static void *Allocate (void *ctx, size_t bytes, size_t align)
{
	(void)ctx;
	return aligned_alloc (align, (bytes + align - 1) / align * align);
}

static void Release (void *ctx, void *p, size_t bytes)
{
	(void)ctx;
	(void)bytes;
	free (p);
}

static kpnp_result Fill (void *ctx, kpnp_mspan out)
{
	(void)ctx;
	if (out.n)
		Sys_RandomBytes (out.p, out.n);
	return KPNP_OK;
}

static kpnp_time_us Time (int now)
{
	return kpnp_time_of ((uint64_t)now * 1000u);
}

static void Log (int number, const char *text)
{
	Svrec_Kpnp (number, text);
}

qboolean Svkpnp_Available (void)
{
	return true;
}

// a new attempt: a new library client (the library serves one attempt each)
static qboolean Create (int number)
{
	kpnp_limits			limits;
	kpnp_allocator		alloc;
	kpnp_random			rnd;
	kpnp_client_config	cfg;
	kpnp_proto_ver		version = kpnp_proto_ver_of (1);

	kpnp_client_destroy (kc[number]);
	kc[number] = NULL;
	// the RFC's defaults (4.5)
	memset (&limits, 0, sizeof(limits));
	limits.size = sizeof(limits);
	limits.mtu = 1200;
	limits.rate = kpnp_rate_of (25000);
	limits.window = 65536;
	limits.max_message = 65536;
	limits.max_table_bytes = 4194304;
	limits.max_manifest = 1048576;
	limits.ack_delay = kpnp_dur_of_ms (25);
	limits.max_entities = 2048;
	limits.max_classes = 256;
	limits.max_tables = 64;
	limits.max_table_entries = 65536;
	limits.history = 32;
	limits.max_parts = 32;
	memset (&alloc, 0, sizeof(alloc));
	alloc.size = sizeof(alloc);
	alloc.allocate = Allocate;
	alloc.release = Release;
	memset (&rnd, 0, sizeof(rnd));
	rnd.size = sizeof(rnd);
	rnd.fill = Fill;
	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.random = &rnd;
	cfg.software = "kpsvclient";
	cfg.versions = &version;
	cfg.version_count = 1;
	return kpnp_client_create (&cfg, &kc[number]) == KPNP_OK;
}

void Svkpnp_Word (int number, size_t request_len, char *word, size_t size)
{
	kpnp_word	w;

	word[0] = 0;
	if (!Create (number))
		return;
	memset (&w, 0, sizeof(w));
	w.size = sizeof(w);
	if (kpnp_client_connect_word (kc[number], request_len, &w) == KPNP_OK && w.len)
		snprintf (word, size, " %s", w.text);
}

svkpnp_answer_t Svkpnp_Answer (int number, const char *line, qboolean print, int now)
{
	kpnp_answer_in	in;
	kpnp_answer_out	out;

	if (!kc[number])
		return SVKPNP_P32;
	memset (&in, 0, sizeof(in));
	in.size = sizeof(in);
	in.kind = print ? KPNP_AIN_PRINT : KPNP_AIN_CLIENT_CONNECT;
	in.line = line;
	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	if (kpnp_client_answer (kc[number], &in, Time (now), &out) != KPNP_OK)
		return SVKPNP_STOP;
	switch (out.kind)
	{
	case KPNP_AOUT_KPNP:
		Log (number, "accepted");
		return SVKPNP_KPNP;
	case KPNP_AOUT_P32:
		return SVKPNP_P32;
	case KPNP_AOUT_IGNORED:
		return SVKPNP_IGNORED;
	default:
		Log (number, out.kind == KPNP_AOUT_STOP ? "refused" : "abandoned");
		return SVKPNP_STOP;
	}
}

// takes the library's events: enters each level, and says when the connection is over
static svkpnp_state_t Events (int number)
{
	kpnp_client_event	ev;
	char				text[160];
	svkpnp_state_t		state = SVKPNP_LIVE;

	for (;;)
	{
		memset (&ev, 0, sizeof(ev));
		ev.size = sizeof(ev);
		if (kpnp_client_next_event (kc[number], &ev) != KPNP_OK)
			return state;
		switch (ev.kind)
		{
		case KPNP_CEV_CONNECTED:
			Log (number, "connected");
			break;
		case KPNP_CEV_LEVEL:
			snprintf (text, sizeof(text), "level serial=%llu map=%.*s", (unsigned long long)ev.u.level.serial.v,
				(int)ev.u.level.map.n, (const char *)ev.u.level.map.p);
			Log (number, text);
			break;
		case KPNP_CEV_READY:
			snprintf (text, sizeof(text), "ready serial=%llu", (unsigned long long)ev.u.ready.serial.v);
			Log (number, text);
			kpnp_client_enter (kc[number], ev.u.ready.serial);
			break;
		case KPNP_CEV_CLOSED:
			snprintf (text, sizeof(text), "closed reason=%llu cause=%u by_peer=%u text=%.*s",
				(unsigned long long)ev.u.closed.reason.v, ev.u.closed.cause, ev.u.closed.by_peer,
				(int)ev.u.closed.text.n, (const char *)ev.u.closed.text.p);
			Log (number, text);
			state = ev.u.closed.reason.v == KPNP_CLOSE_RESTART ? SVKPNP_AGAIN : SVKPNP_ENDED;
			break;
		default:
			break;
		}
	}
}

void Svkpnp_Receive (int number, const byte *data, int len, int now)
{
	kpnp_span	d;

	if (!kc[number])
		return;
	d.p = data;
	d.n = (size_t)len;
	kpnp_client_datagram (kc[number], d, Time (now));
}

svkpnp_state_t Svkpnp_Frame (int number, int now)
{
	static byte		buf[KPNP_MTU_MAX];
	kpnp_outgoing	out;
	svkpnp_state_t	state;

	if (!kc[number])
		return SVKPNP_ENDED;
	for (;;)
	{
		memset (&out, 0, sizeof(out));
		out.size = sizeof(out);
		out.buf.p = buf;
		out.buf.n = sizeof(buf);
		if (kpnp_client_poll (kc[number], Time (now), &out) != KPNP_OK)
			break;
		Svclient_Send (number, (int)out.len, buf);
	}
	state = Events (number);
	if (state != SVKPNP_LIVE)
	{
		kpnp_client_destroy (kc[number]);
		kc[number] = NULL;
	}
	return state;
}

int Svkpnp_NextDue (int number)
{
	uint64_t	wake;

	if (!kc[number])
		return INT_MAX;
	wake = kpnp_client_wake (kc[number]).v;
	return wake == KPNP_TIME_NEVER || wake / 1000 >= INT_MAX ? INT_MAX : (int)((wake + 999) / 1000);
}

void Svkpnp_Close (int number)
{
	if (kc[number])
		kpnp_client_close (kc[number], kpnp_close_reason_of (KPNP_CLOSE_FINISHED), "");
}

void Svkpnp_Shutdown (void)
{
	int		n;

	for (n = 0; n <= SVCLIENT_MAX; n++)
	{
		kpnp_client_destroy (kc[n]);
		kc[n] = NULL;
	}
}
