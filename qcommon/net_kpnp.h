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
 * net_kpnp.h: what the server's and the client's KPNP shells (KP-RFC 0003) give libkpnp alike: its memory, its clock,
 * addresses in its form, the datagrams it sends and the software text of the HELLO. The random bytes are each shell's
 * own. None of these calls ends the program or leaves by Com_Error: the library calls some of them. Needs qcommon.h
 * first.
 */
#ifndef NET_KPNP_H
#define NET_KPNP_H

#include "kpidentity.h"
#include "kpnp/kpnp.h"

// the HELLO's software text: the release as players see it (Com_ReleaseText)
#define	NETKPNP_SOFTWARE	KP_ID_NAME_PREFIX "Kingpin " KP_RELEASE KP_ID_RELEASE_TAIL

#define	NETKPNP_COPY_MS		50		// a close's three CLOSE copies go this far apart (5.6)

// the library's clock, in microseconds: moved on from curtime, which the frame loop sets, and never back. Reading the
// system clock instead would move protocol 32's clock in mid-frame.
typedef struct
{
	uint64_t	now;
	int			last;		// curtime when now was last moved; set it to curtime before the clock is first read
} netkpnp_clock_t;

// the library's memory (malloc) and random bytes (fill)
void Netkpnp_Ports (kpnp_allocator *alloc, kpnp_random *rnd, kpnp_result (*fill) (void *ctx, kpnp_mspan out));
kpnp_time_us Netkpnp_Now (netkpnp_clock_t *clock);
void Netkpnp_Advance (netkpnp_clock_t *clock, int msec);	// moves the clock on without waiting
int Netkpnp_SleepMs (netkpnp_clock_t *clock, kpnp_time_us wake, int msec);	// at most msec, less when wake is sooner

qboolean Netkpnp_Addr (netadr_t a, kpnp_addr *out);			// false for an address the library does not take
void Netkpnp_NetAdr (const kpnp_addr *a, netadr_t *out);
void Netkpnp_Send (netsrc_t sock, const void *data, size_t len, netadr_t to);

// the diagnostics a connection met, "NAME=count" each, the names without their KPNP_DIAG_ prefix (the kpnp.closed
// event's diag on both sides); what does not fit in size bytes is left out
void Netkpnp_DiagText (const kpnp_conn_summary *sum, char *out, int size);

#endif
