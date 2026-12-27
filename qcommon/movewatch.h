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
 * movewatch.h: the server's stuck watch, after each step of a player's movement that the server runs through movelevel.c
 * while a movement module is loaded (the module's step, or PM_Step for a type the module does not run).
 *
 * A player is stuck when a step ends inside a solid (why=solid), when the module fails a step and the player is held in
 * place (why=held), or when the commands ask for movement and the position has not changed for MOVEWATCH_BLOCKED_MSEC
 * of command time (why=blocked). The first such step opens an episode with one move.stuck event, which holds everything
 * the step had and did; the episode's next steps give none, and the first step that ends it gives one move.free event:
 * for solid and held, a step that ends clear and is not held; for blocked, one that also moves the player. At most one
 * episode a second of command time is logged; the next logged one says how many were not (skipped). The spectator and
 * the frozen player do not clip and are not watched: their step ends an episode.
 *
 * Each watched step costs one position test; the events are at the info level, which the log keeps by default.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef MOVEWATCH_H
#define MOVEWATCH_H

#include "movecode.h"

#define MOVEWATCH_BLOCKED_MSEC	500		// the command time a player asks to move and stays where it is before it is stuck
#define MOVEWATCH_LOG_MSEC		1000	// the command time from one logged episode's start to the next one's, at least

// what a player's stuck episodes add up to on its connection, for its closed event
typedef struct
{
	int			episodes;		// episodes opened, logged or not
	int			msec;			// their command time
	int			held;			// steps the module failed (held in place)
} movewatch_totals_t;

// a player's stuck record (client_t.movewatch): all zero with the slot
typedef struct
{
	const char	*why;			// the open episode's: "solid", "held" or "blocked"; NULL: none open
	qboolean	quiet;			// it was not logged (MOVEWATCH_LOG_MSEC), nor is its end
	int			steps, msec;	// its steps and their command time
	vec3_t		origin;			// where its first step ended
	int			still_msec;		// command time of the last steps in a row that asked to move and did not
	int			clock;			// the player's command time, summed
	int			next_log;		// clock from which an episode is logged again
	int			skipped;		// episodes not logged since the last one that was
	qboolean	boxed;			// mins and maxs hold the box the player's last step left
	vec3_t		mins, maxs;
	movewatch_totals_t	total;
} movewatch_t;

// the player a step moves, as the server gives it to the watch
typedef struct
{
	movewatch_t	*record;		// its stuck record; NULL: not watched
	int			slot;
	const char	*name;
	unsigned	conn;			// its KPNP connection's identifier; 0: protocol 32
	const char	*map;
	int			frame;			// the server frame
	int			(*entity) (struct edict_s *ent);	// an entity's number; -1 for NULL
	trace_t		(*trace) (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end);	// the watch's own tests; NULL: the step's
} movewho_t;

// which step ran
typedef enum
{
	MOVEWATCH_PMOVE,			// PM_Step
	MOVEWATCH_MODULE,			// the module's
	MOVEWATCH_HELD				// the module's, failed: the player was held in place
} movewatch_ran_t;

// one step as the watch sees it: Movewatch_Before fills the player as it was, the caller what ran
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

// the player of pm and step as it is before the step
void		Movewatch_Before (movewatch_step_t *s, pmove_t *pm, const pmstep_t *step, const pmstate_t *state);

// after the step: the watch of who (who->record set), its events and totals
void		Movewatch_After (const movewho_t *who, const movewatch_step_t *s);

// a level starts: the open episode ends without an event; the totals stay
void		Movewatch_Level (movewatch_t *w);

#endif
