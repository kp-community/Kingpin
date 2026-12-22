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
net_kpnp.c: libkpnp's ports and value conversions, as the server's and the client's KPNP shells give them (net_kpnp.h).
Compiled only in a build with libkpnp.
*/
#include "qcommon.h"
#include "net_kpnp.h"

_Static_assert (sizeof (NETKPNP_SOFTWARE) - 1 <= KPNP_SOFTWARE_MAX,
	"the HELLO's software text is too long: shorten the downstream build's name or version suffix (kpidentity.h)");

// malloc, aligned by hand (the library asks for up to 16 bytes); the byte before the block holds its offset
static void *Netkpnp_Allocate (void *ctx, size_t bytes, size_t align)
{
	byte	*block, *p;

	if (bytes > KPNP_ALLOC_MAX - align)
		return NULL;
	block = malloc (bytes + align);
	if (!block)
		return NULL;
	p = block + align - ((uintptr_t)block & (align - 1));
	p[-1] = (byte)(p - block);
	return p;
}

static void Netkpnp_Release (void *ctx, void *p, size_t bytes)
{
	byte	*b = p;

	free (b - b[-1]);
}

void Netkpnp_Ports (kpnp_allocator *alloc, kpnp_random *rnd, kpnp_result (*fill) (void *ctx, kpnp_mspan out))
{
	memset (alloc, 0, sizeof(*alloc));
	alloc->size = sizeof(*alloc);
	alloc->allocate = Netkpnp_Allocate;
	alloc->release = Netkpnp_Release;
	memset (rnd, 0, sizeof(*rnd));
	rnd->size = sizeof(*rnd);
	rnd->fill = fill;
}

kpnp_time_us Netkpnp_Now (netkpnp_clock_t *clock)
{
	clock->now += (uint64_t)((unsigned)curtime - (unsigned)clock->last) * 1000u;
	clock->last = curtime;
	return kpnp_time_of (clock->now);
}

void Netkpnp_Advance (netkpnp_clock_t *clock, int msec)
{
	clock->now += (uint64_t)msec * 1000u;
}

int Netkpnp_SleepMs (netkpnp_clock_t *clock, kpnp_time_us wake, int msec)
{
	uint64_t	now, due;

	if (wake.v == KPNP_TIME_NEVER)
		return msec;
	now = Netkpnp_Now (clock).v;
	due = wake.v <= now ? 1 : (wake.v - now - 1) / 1000 + 1;	// at least 1: a wake time in the past must not spin the loop
	return due < (uint64_t)msec ? (int)due : msec;
}

qboolean Netkpnp_Addr (netadr_t a, kpnp_addr *out)
{
	memset (out, 0, sizeof(*out));
	out->size = sizeof(*out);
	if (a.type == NA_IP)
	{
		out->family = KPNP_AF_IPV4;
		memcpy (out->ip, a.ip, 4);
	}
	else if (a.type == NA_LOOPBACK)
		out->family = KPNP_AF_LOCAL;
	else
		return false;
	out->port = a.port;
	return true;
}

void Netkpnp_NetAdr (const kpnp_addr *a, netadr_t *out)
{
	memset (out, 0, sizeof(*out));
	out->type = a->family == KPNP_AF_LOCAL ? NA_LOOPBACK : NA_IP;
	memcpy (out->ip, a->ip, 4);
	out->port = a->port;
}

void Netkpnp_Send (netsrc_t sock, const void *data, size_t len, netadr_t to)
{
	NET_SendPacket (sock, (int)len, (void *)data, to);		// (it only reads data)
}
