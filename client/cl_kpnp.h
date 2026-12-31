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
// EVENT: a sound (kp.sound) is started, or the server's HUD elements change (game/kp_hud.h); counts takes the sounds
// and the HUD records kept
qboolean CL_KpnpEvent (const kpnp_client_event *ev, msgk_counts_t *counts, clk_close_t *why);
// a KPNP demo's stuffed text (KP-RFC 0003, 9.4): plays its sounds and runs nothing else (a demo has no server);
// false when it ends the play (disconnect)
qboolean CL_KpnpStuffText (const char *text);
// a class the level declared that the library bound to one of this engine's rows
void CL_KpnpClassSeen (const char *name, kpnp_class_id id);
// records whether KP_DRAFT_HUD_1 is active on the connection, from its CONNECTED event
void CL_KpnpSetHudActive (qboolean active);

/*
cl_kpnpdemo.c: the files of KPNP demos. A recording's bytes are taken from the connection's client and written; a demo's
bytes are read in pieces and fed to its player, and its events come out at the pace of their records.
*/
qboolean CLD_Recording (void);
void CLD_RecordSnapshot (void);		// a snapshot was read
qboolean CLD_RecordStart (kpnp_client *client, const char *path, kpnp_time_us now);	// false, with its line, when it cannot
void CLD_RecordTake (kpnp_client *client);		// writes what the library has recorded
void CLD_RecordStop (kpnp_client *client);		// the library's end record, the bytes written, the file closed
void CLD_RecordEnd (kpnp_client *client);		// the connection ends: what is recorded is written and the file closed
qboolean CLD_PlayStart (const char *path);		// opens the file of a game path under demos/ or a full local path
void CLD_PlayFrame (void);						// once a frame: the play's clock moves on
qboolean CLD_PlayNext (kpnp_demo_player *p, kpnp_client_event *ev);	// the next event, once its time has come
void CLD_PlaySetSpeed (float speed);
void CLD_PlayStep (void);
void CLD_PlayState (cl_kpnpplay_t *out);
const char *CLD_PlayName (void);
void CLD_PlayEnd (const char *cause);			// ends the play: its demo.play event and the file closed

#endif
