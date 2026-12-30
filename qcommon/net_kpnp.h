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
 * addresses in its form, the datagrams it sends and the software text of the HELLO, and the log events both write. The
 * random bytes are each shell's own. None of these calls ends the program or leaves by Com_Error: the library calls some
 * of them. Needs qcommon.h first.
 */
#ifndef NET_KPNP_H
#define NET_KPNP_H

#include "kpnp/kpnp.h"
_Static_assert (KPNP_API_REVISION >= 3, "the engine needs libkpnp API revision 3 (v0.4.0) or later");
_Static_assert (KPNP_VERSION_MAJOR > 0 || KPNP_VERSION_MINOR > 4
	|| (KPNP_VERSION_MINOR == 4 && KPNP_VERSION_PATCH >= 2), "a fresh old origin needs libkpnp 0.4.2, which sends an "
	"entity again whole, or removes it, rather than show it from a base that still holds it");
#include "msg_kpnp.h"

// the HELLO's software text: this project's release, also in a downstream build, which announces itself only by its
// userinfo key (KP-RFC 0001, 8.3)
#define	NETKPNP_SOFTWARE	"Kingpin " KP_RELEASE

// the extension a client takes up when it can play a level the game library declared wide (game/kp_move.h); a wide
// level admits no other client. Also the identity of the movement kp.pmove.wide (qcommon/movelevel.h)
#define	NETKPNP_EXT_MOVEWIDE	"KP_DRAFT_MOVE_WIDE_1"
// the extension under which a server offers its movement module and a client fetches it (qcommon/movelevel.h)
#define	NETKPNP_EXT_MOVECODE	"KP_DRAFT_MOVECODE_1"
// the extension a client takes up when it runs movement modules that declare their movement types and a state record
// (qcommon/kpmovecode.h); a server whose module declares them admits no other remote client
#define	NETKPNP_EXT_MOVEMODES	"KP_DRAFT_MOVE_MODES_1"
// the extension a client takes up when its engine answers a movement module's kp_trace_oriented (qcommon/kpmovecode.h);
// a server whose module imports that call admits no other remote client
#define	NETKPNP_EXT_MOVEORIENTED	"KP_DRAFT_MOVE_ORIENTED_1"
// the extension a client takes up when its engine reads a movement module's declaration of sizeof (kpm_decl_t) bytes
// (its view rules, local words, presentation and sound list: qcommon/kpmovecode.h); a server whose module's declaration
// is longer than KPM_DECL_SIZE_1 admits no other remote client
#define	NETKPNP_EXT_MOVEPRESENT	"KP_DRAFT_MOVE_PRESENT_1"
// the extension a client takes up when its engine answers a movement module's kp_trace_sphere (qcommon/kpmovecode.h); a
// server whose module imports that call admits no other remote client
#define	NETKPNP_EXT_MOVESPHERE	"KP_DRAFT_MOVE_SPHERE_1"

// the offers Netkpnp_Extensions takes, as flags
#define	NETKPNP_OFFER_MOVECODE	1		// NETKPNP_EXT_MOVECODE
#define	NETKPNP_OFFER_MODES		2		// NETKPNP_EXT_MOVEMODES, with NETKPNP_OFFER_MOVECODE
#define	NETKPNP_OFFER_ORIENTED	4		// NETKPNP_EXT_MOVEORIENTED, with NETKPNP_OFFER_MOVECODE
#define	NETKPNP_OFFER_PRESENT	8		// NETKPNP_EXT_MOVEPRESENT, with NETKPNP_OFFER_MOVECODE
#define	NETKPNP_OFFER_SPHERE	16		// NETKPNP_EXT_MOVESPHERE, with NETKPNP_OFFER_MOVECODE
// every offer of the movement modules this engine answers
#define	NETKPNP_OFFER_MOVEMENT	(NETKPNP_OFFER_MOVECODE | NETKPNP_OFFER_MODES | NETKPNP_OFFER_ORIENTED \
	| NETKPNP_OFFER_PRESENT | NETKPNP_OFFER_SPHERE)

// the values of a HELLO both sides state as the defaults (4.5)
#define	NETKPNP_MTU			1200
#define	NETKPNP_WINDOW		65536
#define	NETKPNP_ACK_DELAY_MS	25

// the library's clock, in microseconds: moved on from real time (curtime, which the frame loop sets), or under fixedtime
// from the frames' game time, and never back. One step counts at most a second: a longer one means the process was
// blocked, which is not silence from the peer. Reading the system clock instead would move protocol 32's clock in
// mid-frame.
typedef struct
{
	uint64_t	now;
	unsigned	last;		// the milliseconds counted when now was last moved; start it with Netkpnp_ClockStart
} netkpnp_clock_t;

// whether the library has the interface the engine was built for (kpnp/version.h): the same version, and the same
// revision or a later one; judged once, and the console says so the first time it is not
qboolean Netkpnp_Usable (void);

// the library's memory (malloc) and random bytes (fill)
void Netkpnp_Ports (kpnp_allocator *alloc, kpnp_random *rnd);
void Netkpnp_ClockStart (netkpnp_clock_t *clock);	// before the clock is first read
kpnp_time_us Netkpnp_Now (netkpnp_clock_t *clock);
// moves the clock on to wake without waiting; false, and the clock as it was, when wake is never or not later than it
qboolean Netkpnp_AdvanceTo (netkpnp_clock_t *clock, kpnp_time_us wake);
int Netkpnp_SleepMs (netkpnp_clock_t *clock, kpnp_time_us wake, int msec);	// at most msec, less when wake is sooner

qboolean Netkpnp_Addr (netadr_t a, kpnp_addr *out);			// false for an address the library does not take
void Netkpnp_NetAdr (const kpnp_addr *a, netadr_t *out);
void Netkpnp_Send (netsrc_t sock, const void *data, size_t len, netadr_t to);

// the extensions a side offers in its HELLO (4.7), *count of them, in this order: NETKPNP_EXT_MOVEWIDE always, then each
// of the movement modules' whose NETKPNP_OFFER_* flags are set in offers. The
// list stays as it is until the next call
const kpnp_ext_offer *Netkpnp_Extensions (int offers, size_t *count);
// whether the peer's HELLO names the extension name as active on the connection
qboolean Netkpnp_HasExtension (const kpnp_ev_hello *hello, const char *name);

// the diagnostics a connection met, "NAME=count" each, the names without their KPNP_DIAG_ prefix (the kpnp.closed
// event's diag on both sides); what does not fit in size bytes is left out
void Netkpnp_DiagText (const kpnp_conn_summary *sum, char *out, int size);

// the log events both sides write alike. conn is the connection's identifier, the same number on both sides.
// kpnp.open's limits, from the peer's HELLO: what the peer accepts (mtu, rate, window, max_message, ack_delay_ms), what
// the client can hold (client: the HELLO's on the server, the client's own on the client), and the peer's software and
// the extensions its HELLO named (a client's: those it offers; a server's: those in use)
void Netkpnp_HelloText (const kpnp_ev_hello *hello, const kpnp_limits *client, char *out, int size);
// how a connection ended: "reason=finished cause=peer by_peer=1", the reason and cause by name (5.6; one this engine does
// not name by its number), and "-" for both when closed is NULL (a connection replaced by its peer's new request)
void Netkpnp_EndText (const kpnp_ev_closed *closed, char *out, int size);
// the end of a kpnp.closed event: the level's map, the connection's time and bytes from the summary, and the counts
void Netkpnp_CountsText (const kpnp_conn_summary *sum, const msgk_level_log_t *level, const msgk_counts_t *n, char *out,
	int size);
// a level's kpnp.level event, once, when its LEVEL was sent or received: peer_key "client" with the client's name, or
// "server" with the server's address
void Netkpnp_LogLevel (uint32_t conn, const char *peer_key, const char *peer, msgk_level_log_t *level);
// a diagnostic event of the library's, as the debug event kpnp.diag (the counts are in kpnp.closed)
void Netkpnp_LogDiag (uint32_t conn, const kpnp_ev_diag *diag);
int Netkpnp_Ms (double from, double to);	// milliseconds from one KPLog_Time to a later one; -1 when to is 0 (not reached)

#endif
