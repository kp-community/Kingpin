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
 * sv_kpnp.h: what the server's KPNP files share in libkpnp's types: sv_kpnp.c holds the server object and its
 * connections, sv_kpnpsnap.c tells it the level's declarations and the world it sends. Each call takes the server
 * object and returns the library's result; a call prints its own console line for a result the server can go on after.
 */
#ifndef SV_KPNP_H
#define SV_KPNP_H

#include "server.h"
#include "../qcommon/net_kpnp.h"

// declares a level just begun (kpnp_server_level_begin): its tables, its classes (the movement module's values and
// state words, and the two HUD classes when the game looked KP_DRAFT_HUD_1 up), every configstring set so far and the
// baselines; decl records what was declared
kpnp_result SV_KpnpDeclare (kpnp_server *svk, msgk_level_log_t *decl);
// configstring index, set during the game, as its table entry (a write of the status bar's slots 8 to 28 sends entry 7,
// the whole status bar, again); KPNP_EMPTY for a string of no table
kpnp_result SV_KpnpSetConfigstring (kpnp_server *svk, int index);
// sends entry index of resource table t, set during the game, as its KPNP table entry (any index, the classic range too)
kpnp_result SV_KpnpSetEntry (kpnp_server *svk, restable_t t, int index);
// sets entry binding of KP_hud_binding from the level's binding (empty for none)
kpnp_result SV_KpnpSetHudBinding (kpnp_server *svk, int binding);
// the world at sv.framenum as a tick, once a frame while a KPNP client is in the level
kpnp_result SV_KpnpStoreTick (kpnp_server *svk);
// cl's view of the newest tick, when one is due: KPNP_EMPTY when none is
kpnp_result SV_KpnpWriteSnapshot (kpnp_server *svk, client_t *cl);
// the bytes a second cl may be sent: the rate it states, or sv_maxrate when that is lower (no cap over the loopback)
uint64_t SV_KpnpRate (const client_t *cl);
// sv_kpnphud.c: sends cl the HUD changes it has not been sent yet, as events, within its budget
void SV_KpnpHudFlush (kpnp_server *svk, client_t *cl);
void SV_KpnpHudShutdown (void);		// frees every client's HUD set

#endif
