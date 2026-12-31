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
 * while one is loaded the game library's gi.Pmove runs it, and so does WidePmove (game/kp_move.h) on a wide level.
 * The client predicts with PM_Step, with a module it selected for the level, with the server's own module when it is
 * connected to the local server, or not at all. A module runs the movement types (pm_type) it declares; a step of any
 * other type is the engine's own, PM_Step (with vehicle angles of 0 for every type but the hovercar on the ground and
 * the bike). A step a module fails holds the player in place, on both sides alike: Pmove's answer with no time passed
 * (the box, view height, ground and water where the player stands, the view angles from the command), the state and
 * the command kept.
 *
 * A player's movement state record (pmstate_t) belongs to the movement type whose step wrote it: before every step, on
 * both sides, a record of another type becomes zeros of the step's type (the owner rule).
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef MOVELEVEL_H
#define MOVELEVEL_H

#include "movewatch.h"

#define MOVELEVEL_PMOVE		"kp.pmove"		// the movement a level names: the engine's own
#define MOVELEVEL_MODULE	"kp.movecode"	// a movement module, named by its SHA-256
#define MOVELEVEL_PMOVE_WIDE	"kp.pmove.wide"	// the engine's own on 32-bit positions (game/kp_move.h), named by
										// KP_DRAFT_MOVE_WIDE_1; never selected here: the client predicts it as kp.pmove
#define MOVELEVEL_MODULE_WIDE	"kp.movecode.wide"	// a movement module on 32-bit positions, named by its SHA-256; never
										// selected here: the client predicts it as kp.movecode

typedef void (*pmovefn_t) (pmove_t *pm);

// the server: loads the module at path (game-relative; empty: none) for the game being started, and returns what goes in
// the game library's Pmove slot: Movelevel_Server when the module loaded, else Pmove. A module of the last game is let
// go first. trace_shape is the server's world for the module's shaped (oriented and sphere) traces, kept while the
// module is (NULL: they trap)
pmovefn_t	Movelevel_ServerStart (const char *path, pmshapefn_t trace_shape);

// lets the server's module go (SV_ShutdownGameProgs: the game library is unloaded), and the player bound by
// Movelevel_ServerPlayer with it: an error can long-jump out of the library's ClientThink, and the slots go with the game
void		Movelevel_ServerStop (void);

// the server: sets the player whose command is about to run (SV_ClientThink, around the game's ClientThink): who it is
// (copied; the movement watch reads it, and the module's shaped traces leave out its entity), its rounding, its
// movement values and its state record. Call it with (NULL, false, NULL, NULL) after the command: a step then reads
// zeros, keeps nothing and is not watched, and its shaped traces clip no entity box
void		Movelevel_ServerPlayer (const movewatch_player_t *who, qboolean snap_nearest, const int *values,
	pmstate_t *state);

// the server: the movement values and state words (PM_STATE_WORDS) that go with the protocol 32 frame it sends the
// local client now, kept for that client's prediction until the next such frame
void		Movelevel_ServerLocalRecords (const int *values, const int *state);

// the game library's Pmove while the server's module is loaded
void		Movelevel_Server (pmove_t *pm);

// the server: one step of WidePmove (game/kp_move.h): the module's while one is loaded, else the engine's own.
// state is the player's record (NULL: none); who is the player to watch, whose entity the module's shaped traces
// leave out (NULL: none)
void		Movelevel_ServerStep (pmove_t *pm, pmstep_t *step, pmstate_t *state, const movewatch_player_t *who);

// the server module's movement values (*values) and state record's words (*words), as it declares them; false and 0,
// 0 when the server runs none
qboolean	Movelevel_ServerRecords (int *values, int *words);

// Movecode_StateRefused of the server's module for words (PM_STATE_WORDS); -1 when the server runs none
int			Movelevel_ServerStateRefused (const int *words);

// whether the server's module declares its movement types and state record (Movecode_Declares); false when the server
// runs none
qboolean	Movelevel_ServerDeclares (void);

// whether a step of movement type pm_type runs in the server's module (Movecode_Runs); false when the server runs none
qboolean	Movelevel_ServerRuns (int pm_type);

// how many words of the server's module's state record are floats (Movecode_StateFloats); 0 when the server runs none
int			Movelevel_ServerStateFloats (void);
// whether the server's module imports host call name (Movecode_Imports); false when the server runs none
qboolean	Movelevel_ServerImports (const char *name);

// whether a client needs KP_DRAFT_MOVE_PRESENT_1 to play the server's module (Movecode_Presents); false when the server
// runs none
qboolean	Movelevel_ServerPresents (void);

// the words a step of movement type pm_type would read from state (PM_STATE_WORDS of them): state's, or zeros when it
// is another type's (the owner rule, which each step applies to the record itself); state is not changed
void		Movelevel_StateWords (const pmstate_t *state, int pm_type, int *words);

// the movement the server runs, MOVELEVEL_PMOVE or MOVELEVEL_MODULE; for a module, *id and *idlen are its SHA-256 (else
// NULL and 0)
const char	*Movelevel_ServerMovement (const byte **id, int *idlen);

// the server's module as it was read: its bytes, *length and *hash (SHA256_BYTES); NULL when none is loaded
const byte	*Movelevel_ServerFile (int *length, const byte **hash);

// a level the server started, for its move.level event
typedef struct
{
	int			lev;					// its number in this process (sv_lev)
	const char	*map;
	int			fps;					// the server's frames a second
	int			game_frame_offset;		// RunFrame calls made before server frame 1 while this level loaded (not the
										// frames a saved level's game had counted)
} mllevel_t;

// the server: logs move.level for the level that has just started
void		Movelevel_ServerLevel (const mllevel_t *level);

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

// the client: whether it predicts with a loaded module (the local server's, or the level's)
qboolean	Movelevel_ClientRunsModule (void);

// the client: a protocol 32 frame's movement values (PM_NUM_VALUES) and state words (PM_STATE_WORDS): on a local
// connection the ones the server kept with the last frame it sent (the local client reads every frame sent before it
// predicts, so they are those of the frame it predicts from), else zeros; zeros too from an accepted connection, or a
// game's start or end, until the next frame is sent
void		Movelevel_ClientLocalRecords (int *values, int *state);

// the step function the client predicts with: the engine's (PM_Step), a module's, or NULL, no prediction (predict, the
// player's cl_predict, is off, or the level's movement is one this client cannot run)
pmstepfn_t	Movelevel_Client (qboolean predict);

// the client: whether it predicts a step of movement type pm_type with a module (predict is the player's cl_predict);
// if so, the module's presentation of that type in *view (Movecode_View), else all 0 and NULL
qboolean	Movelevel_ClientModuleView (qboolean predict, int pm_type, movecode_view_t *view);

// the client: the local words of its last step, when it ran in the module and succeeded, else NULL; *mode gets the
// movement type that step ran. Valid until the client's next step
const movecode_local_t	*Movelevel_ClientLocalWords (int *mode);

#endif
