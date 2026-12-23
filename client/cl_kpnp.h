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
 * cl_kpnp.h: what the client's KPNP files share in libkpnp's types: cl_kpnp.c holds the client object and takes its
 * events, cl_kpnpstate.c makes the client's state of what an event gives. A state call never ends the connection
 * itself: false fills a clk_close_t, and cl_kpnp.c closes with it. None raises an error (Com_Error).
 */
#ifndef CL_KPNP_H
#define CL_KPNP_H

#include "client.h"
#include "../qcommon/net_kpnp.h"

#define	CLK_MAX_MESSAGE		65536	// the longest message the client takes (max_message): the longest LEGACY unit
#define	CLK_MAX_TABLES		64		// the tables of a level the client takes (max_tables) and keeps by their number

// why the client closes the connection: the reason (5.6) and a line for the server's log
typedef struct
{
	kpnp_close_reason	reason;
	char				text[KPNP_CLOSE_TEXT_MAX + 1];
} clk_close_t;

// fills why with a close reason and its text, and returns false
qboolean CL_KpnpRefuse (clk_close_t *why, uint64_t reason, const char *fmt, ...);

qboolean CL_KpnpLevel (const kpnp_client_event *ev, clk_close_t *why);		// LEVEL: the level's data and the player
qboolean CL_KpnpTable (const kpnp_client_event *ev, clk_close_t *why);		// TABLE: a table of the level
qboolean CL_KpnpTableSet (const kpnp_client_event *ev, clk_close_t *why);	// TABLE_SET: an entry as its configstring
// SNAPSHOT: the snapshot read whole into cl.frame. It sets cls.netchan.incoming_acknowledged to the snapshot's
// input_applied once that is checked against the newest command sent, and before CL_FrameArrived, whose prediction
// check reads it. counts takes the rows read, the time reading took, and a snapshot the library no longer held.
qboolean CL_KpnpSnapshot (const kpnp_client *client, const kpnp_client_event *ev, msgk_counts_t *counts,
	clk_close_t *why);
qboolean CL_KpnpEvent (const kpnp_client_event *ev, clk_close_t *why);		// EVENT: a sound (kp.sound) is started

#endif
