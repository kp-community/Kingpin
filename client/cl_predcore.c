/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// cl_predcore.c -- the client's movement prediction (cl_predcore.h): a function of its input, with no client state
#include <limits.h>
#include "../qcommon/qcommon.h"
#include "cl_predcore.h"

// v held within an int's range
static int CL_HoldInt (int64_t v)
{
	return v > INT_MAX ? INT_MAX : v < INT_MIN ? INT_MIN : (int)v;
}

/*
===================
CL_PredictCheck

The server's origin after command ack, against what was predicted for it: delta gets the difference in 1/8 units, the
error the view eases out is set from it and the ring is corrected. Over PRED_TELEPORT the error is cleared instead.
Returns the sum of the absolute values of delta. The differences are taken in 64 bits; a difference or a sum that an int
cannot hold is held at INT_MIN or INT_MAX.
===================
*/
int CL_PredictCheck (prediction_t *p, int ack, const int origin[3], int delta[3])
{
	int		frame;
	int		i;
	int64_t	d, len = 0;

	// the last usercmd_t we sent that the server has processed
	frame = ack & (CMD_BACKUP-1);

	// compare what the server returned with what we had predicted it to be
	for (i=0 ; i<3 ; i++)
	{
		d = (int64_t)origin[i] - p->origins[frame][i];
		delta[i] = CL_HoldInt (d);
		len += d < 0 ? -d : d;
	}

	// save the prediction error for interpolation
	if (len > PRED_TELEPORT)
	{	// a teleport or something
		VectorClear (p->error);
	}
	else
	{
		VectorCopy (origin, p->origins[frame]);

		// save for error interpolation
		for (i=0 ; i<3 ; i++)
			p->error[i] = delta[i]*0.125;
	}
	return CL_HoldInt (len);
}

// the player was placed by the server: there is no miss to ease out
void CL_PredictClearError (prediction_t *p)
{
	VectorClear (p->error);
}

/*
=================
CL_PmVehicle

The vehicles' movement carries state from one command to the next, so they are predicted from the commands sent only
=================
*/
static qboolean CL_PmVehicle (int pm_type)
{
	return pm_type >= PM_HOVERCAR && pm_type <= PM_CAR;
}

/*
=================
CL_StepSmooth

A rise from oldz to z (in 1/8 units, taken in 64 bits) on the ground by one command is a stair step: the view is lowered
by it and brought up over the next frames. Returns whether it was one.
=================
*/
static qboolean CL_StepSmooth (const predin_t *in, prediction_t *p, int z, int oldz, const pmove_t *pm)
{
	int64_t	step = (int64_t)z - oldz;

	if (step > 63 && step < 160 && (pm->s.pm_flags & PMF_ON_GROUND) )
	{
		p->step = (int)step * 0.125;
		p->step_time = in->realtime - in->frametime * 500;
		return true;
	}
	return false;
}

// the steps' start: the position and velocity from in->basew into *w, the server's rounding, on a wide level the step
// moving *w, and the movement state record of the snapshot's movement type, which the steps read and write in turn
static void CL_StepStart (const predin_t *in, pmstep_t *step, pmwide_t *w, pmstate_t *state)
{
	*w = in->basew;
	step->snap_nearest = in->snap_nearest;	// the server rounds this client's position the same way (kpded2's "snp")
	step->wide = in->wide ? w : NULL;
	state->mode = in->base.pm_type;
	memcpy (state->words, in->state, sizeof(state->words));
}

// one command's step in in->move from the position and velocity in *w: on a wide level the step moves *w itself
// (step->wide), else pm's 16-bit state, which holds a classic level's values. Every step reads the snapshot's movement
// values, as the server gave them, and the movement state record the step before left in *state
static void CL_Step (const predin_t *in, pmove_t *pm, pmwide_t *w, pmstep_t *step, pmstate_t *state)
{
	int		i;

	memcpy (step->values, in->values, sizeof(step->values));
	if (step->wide)
	{
		in->move (pm, step, state, &in->world);
		return;
	}
	for (i = 0; i < 3; i++)
	{
		pm->s.origin[i] = (short)w->origin[i];
		pm->s.velocity[i] = (short)w->velocity[i];
	}
	in->move (pm, step, state, &in->world);
	PM_WidenState (&pm->s, w);
}

// keeps the result of the last sent command's step (sequence seq) in p, for the prediction watch
static void CL_KeepStep (prediction_t *p, int seq, const pmove_t *pm, const pmwide_t *w, const pmstate_t *state)
{
	int		i;

	p->sent.seq = seq;
	for (i=0 ; i<3 ; i++)
	{
		p->sent.origin[i] = w->origin[i] * 0.125;
		p->sent.velocity[i] = w->velocity[i] * 0.125;
	}
	VectorCopy (pm->mins, p->sent.mins);
	VectorCopy (pm->maxs, p->sent.maxs);
	p->sent.pm_type = pm->s.pm_type;
	p->sent.mode = state->mode;
	p->sent.ground = pm->groundentity != NULL;
}

// keeps in p where the run ended: the view origin, and the movement type, velocity and state record after the last
// step (the snapshot's when no step ran)
static void CL_KeepEnd (prediction_t *p, const pmove_t *pm, const pmwide_t *w, const pmstate_t *state)
{
	int		i;

	for (i=0 ; i<3 ; i++)
	{
		p->origin[i] = w->origin[i]*0.125;
		p->end.velocity[i] = w->velocity[i];
	}
	p->end.pm_type = pm->s.pm_type;
	p->end.state = *state;
}

qboolean CL_PredictsMovement (const predin_t *in)
{
	return in->move && !(in->base.pm_flags & PMF_NO_PREDICTION);
}

/*
=================
CL_Predict

Runs the commands the server has not acknowledged yet, and the pending one, starting from the snapshot's movement
state, and writes the view and where the run ended (p->end) to p. With prediction off it sets only the view angles.
Returns false and leaves p as it was when more than CMD_BACKUP commands are outstanding.
=================
*/
qboolean CL_Predict (const predin_t *in, prediction_t *p)
{
	int			ack, current;
	int			frame;
	const usercmd_t	*cmd;
	pmove_t		pm;
	pmstep_t	step;
	pmwide_t	w;
	pmstate_t	state;
	int			i;
	int			oldz;
	int			frame_ran = 0;		// a command was predicted (see the end)

	if (!CL_PredictsMovement (in))
	{	// just set angles
		for (i=0 ; i<3 ; i++)
		{
			p->angles[i] = in->viewangles[i] + SHORT2ANGLE(in->base.delta_angles[i]);
		}
		return true;
	}

	ack = in->ack;
	current = in->current;

	// if we are too far out of date, just freeze
	if (current - ack >= CMD_BACKUP)
		return false;

	// copy current state to pmove
	memset (&pm, 0, sizeof(pm));
	pm.trace = in->trace;
	pm.pointcontents = in->pointcontents;

	pm.s = in->base;
	CL_StepStart (in, &step, &w, &state);

//	SCR_DebugGraph (current - ack - 1, 0);

	frame = 0;

	// run frames
	while (++ack < current)
	{
		frame = ack & (CMD_BACKUP-1);
		cmd = &in->cmds[frame];

		pm.cmd = *cmd;
		CL_Step (in, &pm, &w, &step, &state);
		frame_ran = 1;

		// save for debug checking
		VectorCopy (w.origin, p->origins[frame]);

		if (pm.s.pm_type == PM_HOVERCAR_GROUND || pm.s.pm_type == PM_BIKE)
		{
			p->vehicle_vec[0] = step.vehicle_vec[0];
			p->vehicle_vec[1] = step.vehicle_vec[1];
			p->vehicle_vec[2] = step.vehicle_vec[2];
		}
		VectorCopy (step.vehicle_vec, p->step_vehicle_vec);
	}
	if (frame_ran)
		CL_KeepStep (p, current - 1, &pm, &w, &state);

	// the stair step of the last command sent. With cl_async several frames are drawn per command: the step is taken once
	// per command (it restarted the smoothing on each of those frames), and not again if it was taken while the command
	// was pending
	if (!in->async || (p->step_seq != current - 1 && p->pending_step_seq != current - 1))
	{
		int		oldframe = (ack-2) & (CMD_BACKUP-1);

		oldz = p->origins[oldframe][2];
		CL_StepSmooth (in, p, w.origin[2], oldz, &pm);
	}
	p->step_seq = current - 1;

	// cl_async: the time since the last command, as the command that would be sent now. Without it the view only moved when
	// a command went out (cl_maxfps, or about 20 a second while idle) however many frames were drawn. Vehicles keep the commands
	// sent: their movement carries state from one command to the next.
	if (in->pending_msec >= 1 && !CL_PmVehicle (pm.s.pm_type))
	{
		oldz = w.origin[2];
		pm.cmd = in->pending;
		CL_Step (in, &pm, &w, &step, &state);
		frame_ran = 1;

		if (p->pending_step_seq != current && CL_StepSmooth (in, p, w.origin[2], oldz, &pm))
			p->pending_step_seq = current;
		VectorCopy (step.vehicle_vec, p->step_vehicle_vec);
	}


	CL_KeepEnd (p, &pm, &w, &state);

	// the commands cover whole milliseconds; the rest of the frame's exact time (under a millisecond either way, cl_main.c)
	// is covered by the velocity, so the view moves by the same distance in every frame of a steady run. The same movement
	// types as the pending command (spectators too), except frozen: Pmove does not move it, but keeps the server's velocity
	if (in->move_frac && !CL_PmVehicle (pm.s.pm_type) && pm.s.pm_type != PM_FREEZE)
	{
		for (i=0 ; i<3 ; i++)
			p->origin[i] += w.velocity[i] * 0.125 * (in->move_frac * 0.001);
	}

	if (frame_ran)
		VectorCopy (pm.viewangles, p->angles);
	else
	{
		// every command sent has been acknowledged, so no movement step ran and pm.viewangles is the memset's
		// (0, 0, 0). Quake II sent a command every frame before this call, so one was always outstanding; with cl_async commands go
		// out at cl_maxfps and frames are drawn in between, and those frames looked north (yaw 0) until the next command: the view
		// alternated between two directions at a high frame rate. The angles are those of the last command sent, as PM_ClampAngles
		// makes them (the origin above is the server's, which has run that command).
		cmd = &in->cmds[(current - 1) & (CMD_BACKUP-1)];
		if (pm.s.pm_flags & PMF_TIME_TELEPORT)
		{
			p->angles[YAW] = SHORT2ANGLE(cmd->angles[YAW] + pm.s.delta_angles[YAW]);
			p->angles[PITCH] = 0;
			p->angles[ROLL] = 0;
		}
		else
		{
			for (i=0 ; i<3 ; i++)
				p->angles[i] = SHORT2ANGLE((short)(cmd->angles[i] + pm.s.delta_angles[i]));
			p->angles[PITCH] = PM_ClampPitch (p->angles[PITCH]);
		}
	}
	return true;
}
