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
 * movewatch.h: the server's movement watch. While a movement module is loaded it looks at every player step the server
 * runs (movelevel.c) and writes events to the log's move area, each starting with Movewatch_Keys' keys.
 *   info:  move.stuck when a step ends in a solid, the module fails it, or the player asks to move and stays put for
 *          MOVEWATCH_BLOCKED_MSEC; move.free at the first step that gets out.
 *   debug: move.set (the position jumped), move.crash (a sudden stop), move.sample (once a second), and move.trail (the
 *          player's recent path) after each logged stuck, set and crash and after the player's mark.
 * Each watched step costs one position test. The players' documentation lists the events' keys (problem reports).
 *
 * Include qcommon.h before this header: it needs qcommon.h's types.
 */
#ifndef MOVEWATCH_H
#define MOVEWATCH_H

#include "movecode.h"

#define MOVEWATCH_BLOCKED_MSEC	500		// a player who asks to move and stays put for this much command time is stuck
#define MOVEWATCH_LOG_MSEC		1000	// each rate-limited kind of event is logged at most once in this time
										// (the client's watch too)
#define MOVEWATCH_TRAIL			128		// the server frames a player's trail holds, at most
#define MOVEWATCH_TRAIL_MSEC	3000	// the time move.trail covers, at most
#define MOVEWATCH_SAMPLE_MSEC	1000	// the command time from one move.sample to the next
#define MOVEWATCH_SET_UNITS		64		// move.set: a step starts further than this from the last one's end
#define MOVEWATCH_CRASH_DROP	300		// move.crash: a stopped step lost at least this much horizontal speed (units/s)
#define MOVEWATCH_KEYS			256		// a buffer of this size holds any Movewatch_Keys text

// a player's stuck totals over its connection, written in its closed event
typedef struct
{
	int			episodes;		// episodes opened, logged or not
	int			msec;			// their command time
	int			held;			// steps the module failed (held in place)
} movewatch_totals_t;

// why a player is stuck
typedef enum
{
	MOVEWATCH_NOT_STUCK,
	MOVEWATCH_STUCK_SOLID,		// a step ended inside a solid
	MOVEWATCH_STUCK_HELD,		// the module failed a step and held the player in place
	MOVEWATCH_STUCK_BLOCKED		// the player asked to move and stayed put for MOVEWATCH_BLOCKED_MSEC
} movewatch_stuck_t;

// one server frame of a player's trail: its last step in that frame
typedef struct
{
	int				frame;			// the server frame; an entry of another frame is a gap
	float			origin[3];		// where the step ended
	float			speed;			// its speed, units a second
	unsigned char	type, ground;	// its movement type, and whether it ended on the ground
	float			yaw;			// the player's heading, in degrees
	char			keys[4];		// the directions the command asked for: F or B, R or L, U or D; "-" for none
	unsigned char	buttons;		// the command's buttons
} movewatch_trail_t;

// what the watch keeps of a player (client_t.movewatch): all zero with the slot
typedef struct
{
	movewatch_stuck_t	stuck_why;		// why the open episode started; MOVEWATCH_NOT_STUCK: none is open
	qboolean	stuck_quiet;	// the rate limit skipped its move.stuck, so its move.free is skipped too
	int			stuck_steps, stuck_msec;	// its steps and their command time
	vec3_t		stuck_origin;	// where its first step ended
	int			still_msec;		// command time the player has asked to move without moving
	unsigned	clock;			// the player's command time, summed (it may wrap)
	kplimit_t	stuck_limit;	// rate limit of move.stuck, on clock
	qboolean	has_box;		// mins and maxs are set: the player's box after its last step
	vec3_t		mins, maxs;
	movewatch_totals_t	total;
	kplimit_t	set_limit, crash_limit;	// rate limits of move.set and move.crash, on clock
	unsigned	next_sample;	// clock from which move.sample is written again
	qboolean	has_end;		// end and end_frame are set: where, and in which server frame, its last step ended
	vec3_t		end;
	int			end_frame;
	movewatch_trail_t	trail[MOVEWATCH_TRAIL];	// its last steps, indexed by server frame % MOVEWATCH_TRAIL
} movewatch_t;

// an entity as the server describes it to the watch (movewatch_player_t.describe), from the shared part of edict_t
typedef struct
{
	qboolean	inuse;
	char		model[MAX_QPATH];	// the model table's name: a path, "*N", "-" none, "#N" past the table
	int			solid;
	vec3_t		origin, absmin, absmax;
	int			owner;				// its owner's number; -1: none, -2: not an entity
	int			svflags, clipmask;
	int			player;				// the slot of the player it is; -1: none
} movewatch_ent_t;

// the player a step moves, as the server gives it to the watch
typedef struct
{
	movewatch_t	*record;		// what the watch keeps of it; NULL: not watched
	int			slot;
	const char	*name;
	unsigned	conn;			// its KPNP connection's identifier; 0: protocol 32
	const char	*map;
	int			lev;			// the level's number in this process (sv_lev)
	int			frame;			// the server frame
	int			frame_msec;		// a server frame's milliseconds
	int			(*entity) (struct edict_s *ent);	// an entity's number; -1 for NULL
	trace_t		(*trace) (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end);	// the watch's tests; NULL: pm->trace
	void		(*describe) (struct edict_s *ent, movewatch_ent_t *out);	// an entity's description; NULL: numbers only
} movewatch_player_t;

// which step ran
typedef enum
{
	MOVEWATCH_PMOVE,			// PM_Step
	MOVEWATCH_MODULE,			// the module's
	MOVEWATCH_HELD				// the module's, failed: the player was held in place
} movewatch_ran_t;

// one step for the watch: Movewatch_Before fills in the player before the step; the caller sets what ran
typedef struct
{
	pmove_t					*pm;
	const pmstep_t			*step;
	const pmstate_t			*state;		// the player's movement state record; NULL: none
	movewatch_ran_t			ran;
	const movecode_traces_t	*traces;	// the module's step's (MOVEWATCH_MODULE, MOVEWATCH_HELD); NULL for PM_Step's
	int						values, words;	// the module's movement values and state words, as it declares them
	vec3_t					origin, velocity;	// before the step
	int						pm_type, pm_flags, pm_time;
	qboolean				ground;
} movewatch_step_t;

// the player's position in units: from step->wide in a wide step, else from pm->s
void		Movewatch_Origin (const pmove_t *pm, const pmstep_t *step, vec3_t origin);

// call before the step: records the player's state in s
void		Movewatch_Before (movewatch_step_t *s, pmove_t *pm, const pmstep_t *step, const pmstate_t *state);

// call after the step: updates who's record (who->record must be set) and logs its events
void		Movewatch_After (const movewatch_player_t *who, const movewatch_step_t *s);

// a level starts: clears w except its totals, so the open episode ends without an event
void		Movewatch_Level (movewatch_t *w);

// whether a player of this movement type collides: all but the spectator and the frozen player
qboolean	Movewatch_Clips (int pm_type);

// whether a command that asks to move (asks: forward, side or up) can move a player of this type: not a dead or
// frozen one
qboolean	Movewatch_Asks (int pm_type, qboolean asks);

// why a colliding player is stuck after a step; both watches use it. *still_msec is the caller's running count of
// command time spent asking to move without moving; msec is this step's
movewatch_stuck_t	Movewatch_Why (int *still_msec, int msec, qboolean asks, qboolean moved, qboolean solid,
	qboolean held);

// whether the open episode ends at a step whose Movewatch_Why gave why. A blocked episode ends only when the player
// moves or stops colliding
qboolean	Movewatch_Ends (movewatch_stuck_t open, movewatch_stuck_t why, qboolean moved, qboolean clips);

// why's name in the log: "solid", "held" or "blocked"
const char	*Movewatch_StuckName (movewatch_stuck_t why);

// logs who's move.trail: an entry for each server frame of the last MOVEWATCH_TRAIL_MSEC up to who->frame; why names
// the event it follows. The oldest entries are dropped if the text is too long (cut=1). Logs nothing before who's
// first watched step of the level
void		Movewatch_Trail (const movewatch_player_t *who, const char *why);

// writes into buf the keys that start each of who's events, which match the event to the other logs' lines, and returns
// buf; a buffer of MOVEWATCH_KEYS bytes is always large enough
const char	*Movewatch_Keys (const movewatch_player_t *who, char *buf, size_t size);

#endif
