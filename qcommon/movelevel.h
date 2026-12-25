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
 * movelevel.h: which player movement each side runs, Pmove or a movement module (movecode.h).
 *
 * The server loads its module (sv_movement) once per game, with the game library, and lets it go with the game library;
 * while one is loaded the game library's gi.Pmove runs it. The client predicts with PM_Step, with a module it selected
 * for the level, with the server's own module when it is connected to the local server, or not at all. A step a module
 * fails holds the player in place, on both sides alike: Pmove's answer with no time passed (the box, view height, ground
 * and water where the player stands, the view angles from the command), the state and the command kept.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef MOVELEVEL_H
#define MOVELEVEL_H

#define MOVELEVEL_PMOVE		"kp.pmove"		// the movement a level names: the engine's own
#define MOVELEVEL_MODULE	"kp.movecode"	// a movement module, named by its SHA-256
#define MOVELEVEL_PMOVE_WIDE	"kp.pmove.wide"	// the engine's own on 32-bit positions (game/kp_move_wide.h), named by
										// KP_DRAFT_MOVE_WIDE_1; never selected here: the client predicts it as kp.pmove

typedef void (*pmovefn_t) (pmove_t *pm);

// the server: loads the module at path (game-relative; empty: none) for the game being started, and returns what goes in
// the game library's Pmove slot: Movelevel_Server when the module loaded, else Pmove. A module of the last game is let go first
pmovefn_t	Movelevel_ServerStart (const char *path);

// lets the server's module go (SV_ShutdownGameProgs: the game library is unloaded)
void		Movelevel_ServerStop (void);

// the game library's Pmove while the server's module is loaded
void		Movelevel_Server (pmove_t *pm);

// the movement the server runs, MOVELEVEL_PMOVE or MOVELEVEL_MODULE; for a module, *id and *idlen are its SHA-256 (else
// NULL and 0)
const char	*Movelevel_ServerMovement (const byte **id, int *idlen);

// the server's module as it was read: its bytes, *length and *hash (SHA256_BYTES); NULL when none is loaded
const byte	*Movelevel_ServerFile (int *length, const byte **hash);

// the client: its connection is to the local server (local) or to another; on a local one it predicts with the server's
// module whenever one is loaded. Called once when a connection is accepted, before any Movelevel_ClientSelect of it: it
// lets the last connection's selection go
void		Movelevel_ClientLocal (qboolean local);

// the client: the movement a level names (movement, and a module's id of idlen bytes), offered: the client asked for that
// movement's extension. Selects PM_Step, the module, or no prediction; false when it predicts nothing: a line says why,
// and why (whysize bytes, at least 1) holds the reason
qboolean	Movelevel_ClientSelect (const char *movement, const byte *id, int idlen, qboolean offered, char *why, int whysize);

// the client: the connection closed; lets the selected module go and selects PM_Step
void		Movelevel_ClientClear (void);

// the step function the client predicts with: PM_Step, a module's, or NULL, no prediction (predict, the player's
// cl_predict, is off, or the level's movement is one this client cannot run)
pmstepfn_t	Movelevel_Client (qboolean predict);

#endif
