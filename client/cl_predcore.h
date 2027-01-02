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
 * cl_predcore.h: the client's movement prediction as a function of its input, without the client around it.
 *
 * CL_Predict runs the commands the server has not acknowledged yet from the server's movement state and writes what the view
 * needs to a prediction_t; CL_PredictCheck compares a snapshot with what was predicted. Both are written for the shell in
 * cl_pred.c, which fills a predin_t from the client's state and prints.
 *
 * What the core may and may not do:
 *  - Everything a predin_t points to is borrowed for the call and kept by no one.
 *  - A prediction_t holds values only, no pointers. Only cl_predcore.c writes it (and the first valid frame's placement in
 *    cl_ents.c, which puts the view where the server put the player).
 *  - The core touches no global: it moves the player with the step function predin_t names (the engine's, or a movement
 *    module's), which takes the server's rounding (and on a wide level the 32-bit position) and gives the vehicle
 *    angles as values.
 *
 * q_shared.h (or qcommon.h) comes first: this header needs its types.
 */
#ifndef CL_PREDCORE_H
#define CL_PREDCORE_H

#define	CMD_BACKUP		64	// allow a lot of command backups for very fast systems

#define PRED_TELEPORT	640		// a miss over this (80 world units, in 1/8 units) is a teleport: the error is cleared instead

// what one prediction reads. Everything pointed to is borrowed for the call
typedef struct
{
	// from the last snapshot
	pmove_state_t	base;			// the server's player movement state
	pmwide_t		basew;			// its position and velocity in 32 bits, which prediction reads instead of base's
	int				values[PM_NUM_VALUES];	// the player's movement values, which every step reads (pmstep_t.values)
	qboolean		wide;			// the level is wide (CL_MOVE_WIDE): the step moves values held in 32 bits, not 16

	// from the channel
	int				ack;			// last command the server has run
	int				current;		// sequence the next command will get
	qboolean		snap_nearest;	// the server rounds positions to the nearest eighth

	// from input
	const usercmd_t	*cmds;			// ring of CMD_BACKUP commands, by sequence
	usercmd_t		pending;		// the command that would be sent now (cl_async)
	int				pending_msec;	// the time it covers; 0 = none
	vec3_t			viewangles;		// the client's own view angles

	// from the frame loop
	int				realtime;		// milliseconds
	float			frametime;		// seconds
	float			move_frac;		// the part of this frame's time the commands do not cover, in milliseconds
	qboolean		async;			// several frames are drawn per command

	// the movement: one step of it, as the server runs it; NULL: do not predict
	pmstepfn_t		move;

	// the world, as pmove_t takes it
	trace_t			(*trace) (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end);
	int				(*pointcontents) (vec3_t point);
	pmworld_t		world;			// the world of a movement module's shaped traces, given to each step

	// from the last snapshot
	int				state[PM_STATE_WORDS];	// the snapshot's movement state words, which the first step reads
} predin_t;

// what prediction keeps: its result, read by the view, and the origins it predicted for the commands sent. Values only
typedef struct
{
	vec3_t		origin;				// predicted view origin, world units
	vec3_t		angles;
	vec3_t		error;				// the last miss, eased out by the view over one snapshot interval
	float		step;				// stair step the view is lowered by
	unsigned	step_time;			// when it was taken
	vec3_t		vehicle_vec;		// vehicle pitch and roll from the last step; written only for a hovercar on the ground or a bike
	vec3_t		step_vehicle_vec;	// the last step's vehicle angles, whatever its movement type

	// the result of the last sent command's step (not the pending one's)
	struct
	{
		int			seq;			// the command's sequence number; 0: none ran
		vec3_t		origin;			// where it ended, world units
		vec3_t		mins, maxs;		// the box it left
		vec3_t		velocity;		// world units a second
		int			pm_type, mode;	// the movement type and the state record's mode it left
		qboolean	ground;			// it ended on the ground
	} sent;

	// where the run ended: after its last step, the pending command's included, or the snapshot's state when no step
	// ran. A run that does not predict leaves it as it was
	struct
	{
		int			pm_type;		// the movement type
		int			velocity[3];	// 1/8 units a second
		pmstate_t	state;			// the movement state record
	} end;

	int			origins[CMD_BACKUP][3];	// predicted origin after each command, 1/8 units: for comparing against the server
	int			step_seq;			// the sent command whose stair step has been taken (with cl_async: once per command)
	int			pending_step_seq;	// the same for the pending command
} prediction_t;

// runs the unacknowledged commands (and the pending one) from in->base, the position and velocity from in->basew (held in
// 32 bits with in->wide); updates p. Returns false when more than CMD_BACKUP commands are outstanding: p is left as
// it was
qboolean CL_Predict (const predin_t *in, prediction_t *p);

// whether CL_Predict runs the movement for in, rather than setting only the view angles
qboolean CL_PredictsMovement (const predin_t *in);

// a snapshot arrived: compares the server's origin after command ack with what was predicted for it, sets p->error and
// corrects the ring. delta gets the difference in 1/8 units; returns the sum of its absolute values (a difference or a
// sum an int cannot hold is held at INT_MIN or INT_MAX). Over PRED_TELEPORT the error is cleared instead
int CL_PredictCheck (prediction_t *p, int ack, const int origin[3], int delta[3]);

// the player was placed by the server: there is no miss to ease out
void CL_PredictClearError (prediction_t *p);

#endif
