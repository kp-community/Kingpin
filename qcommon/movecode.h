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
 * movecode.h: movement modules (the interface in kpmovecode.h): the check of a module's bytes, an instance of one, and one
 * movement step run in it in place of Pmove.
 *
 * movecode_check.c checks bytes and names a module's stored file, with no runtime; movecode.c runs a module through the
 * runtime seam (movecode_rt.h). Nothing here reads a file or prints: a refusal is returned with its reason in why (at
 * most whysize bytes, always terminated), and an instance belongs to whoever opened it, until Movecode_Close.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef MOVECODE_H
#define MOVECODE_H

#include "sha256.h"
#include "kpmovecode.h"

#define MOVECODE_STORE_ID	24		// the bytes of a module's SHA-256 its stored file's name carries, in hex

typedef struct movecode_s movecode_t;

// whether data (length bytes) is a module this engine runs: WebAssembly 1.0 with exactly the imports, exports, memory and
// globals kpmovecode.h names, every count and size inside the buffer. imports (when not NULL) gets the host calls data
// imports, as the bits Movecode_ImportBit names (0 when refused). false: why says what is wrong
qboolean	Movecode_Check (const byte *data, int length, int *imports, char *why, int whysize);

// the bit of host call name (kpmovecode.h's KPM_IMPORT_*) in Movecode_Check's set; 0 for a name that is none
int			Movecode_ImportBit (const char *name);

// an instance of the module in data, checked (Movecode_Check), loaded by the runtime and ready to run; data is not kept.
// NULL: why says why
movecode_t	*Movecode_Open (const byte *data, int length, char *why, int whysize);

// frees an instance (NULL is allowed)
void		Movecode_Close (movecode_t *m);

// one movement step in m, as PM_Step (pm, step) would take it: the module's memory is restored, pm's state and command,
// step->snap_nearest, step->values and on a wide step the position and velocity in step->wide are given to it, its
// traces and point contents are pm's, its oriented traces go to world (NULL: they trap), and what it writes is checked
// (on a wide step against the 32-bit range) before anything of pm or step is written. false (pm and step left as they
// were): the call trapped or what it wrote was refused; why says which
qboolean	Movecode_Run (movecode_t *m, pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world,
				char *why, int whysize);

// one trace of a step, for the server's move.stuck event (movewatch.h)
typedef struct
{
	vec3_t			start, end, mins, maxs;	// what was asked
	vec3_t			endpos, normal;			// what it gave
	float			fraction;
	int				contents;
	struct edict_s	*ent;
} movecode_trace_t;

#define MOVECODE_ENDS	16		// the end positions of a step's last traces that movecode_traces_t keeps

// the traces of a module's step: how many, how many started or stayed inside a solid, the last one, the last one that
// stopped short of its end, and the end positions of the last MOVECODE_ENDS
typedef struct
{
	int					traces, startsolid, allsolid;
	qboolean			stopped;				// one stopped short: stop is the last of them
	movecode_trace_t	last, stop;
	vec3_t				ends[MOVECODE_ENDS];	// trace n's (from 1) at (n - 1) % MOVECODE_ENDS
} movecode_traces_t;

// the traces of m's last step (Movecode_Run), until its next step
const movecode_traces_t	*Movecode_Traces (const movecode_t *m);

// whether a step of movement type pm_type runs in m: a type it declares, or any for a module that declares none
qboolean	Movecode_Runs (const movecode_t *m, int pm_type);

// how the client draws a movement type of a module (kpmovecode.h's view rules and presentation)
typedef struct
{
	int						rules;			// KPM_VIEW_* bits; 0 for a type m does not declare
	int						heading_word;	// the record's float word of the heading, with KPM_VIEW_CHASE_HEADING; else 0
	int						state_floats;	// the declaration's float words of the record; 0 for a type m does not declare
	const kpm_present_t		*present;		// the type's checked presentation, kept by m until Movecode_Close; NULL: none
	const kpm_sound_t		*sounds;		// the module's checked sound list, in its first image until Movecode_Close;
											// NULL: none, or the type has no presentation
	int						num_sounds;		// its names, 0 to KPM_MAX_SOUNDS
} movecode_view_t;

// a step's local words (kpmovecode.h), as the engine copied them out
typedef struct
{
	int			floats, ints;				// the declaration's counts
	int32_t		words[KPM_MAX_LOCAL];		// raw bits, the floats first
} movecode_local_t;

// m's view rules and presentation for movement type pm_type; all 0 and NULL for a type it does not declare, a
// declaration without them, or a module that declares none
void		Movecode_View (const movecode_t *m, int pm_type, movecode_view_t *view);

// the local words of m's last step, when it succeeded and the module declares any; NULL: none
const movecode_local_t	*Movecode_Local (const movecode_t *m);

// whether m's declaration is longer than KPM_DECL_SIZE_1, so a client needs KP_DRAFT_MOVE_PRESENT_1 to play it
qboolean	Movecode_Presents (const movecode_t *m);

// the movement values m reads (*values) and its state record's words (*words), as it declares them; KPM_NUM_VALUES and
// 0 for a module that declares none
void		Movecode_Records (const movecode_t *m, int *values, int *words);

// the movement types m declares, in modes (KPM_MAX_MODES of them, kpmovecode.h), and their count; 0 for a module that
// declares none
int			Movecode_Modes (const movecode_t *m, int *modes);

// the first of words (PM_STATE_WORDS) that m declares a float and that is not a finite number; -1 for none
int			Movecode_StateRefused (const movecode_t *m, const int *words);

// whether m declares its movement types and state record (kpmovecode.h's KPM_EXPORT_DECL_OFFSET)
qboolean	Movecode_Declares (const movecode_t *m);

// whether m's file imports host call name (kpmovecode.h's KPM_IMPORT_*), as the check found when m was opened
qboolean	Movecode_Imports (const movecode_t *m, const char *name);

// the game-relative path a module with this SHA-256 is stored under: "kpmove/" and the hex of the hash's first
// MOVECODE_STORE_ID bytes, ".wasm"; size (path's) is at least MAX_QPATH
void		Movecode_StorePath (const byte hash[SHA256_BYTES], char *path, int size);

#endif
