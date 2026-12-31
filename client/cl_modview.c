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
// cl_modview.c -- the scene's side of a movement module's presentation (cl_modview.h)
#include "client.h"
#include "cl_present.h"
#include "cl_camcore.h"
#include "cl_modview.h"

#define MODVIEW_FOV_MIN		10		// a mode's added degrees do not take the field of view below this
#define MODVIEW_FOV_MAX		170		// nor above this (the renderer refuses a field of view above 179)
#define MODVIEW_AIM_RANGE	8192	// the aim line's length, units: the reach of the instant-hit weapons

static camstate_t	modview_cam;			// the chase camera's state
static int			modview_frame = -1;		// the cls.framecount the camera last moved in; -1: never

// where the scene draws each entity of the frame, in the frame's order
static float		modview_drawn[MAX_PARSE_ENTITIES][3];
static vec3_t		modview_aim_end;	// where the aim line stops
static vec3_t		modview_aim_dir;	// the aim line's direction
static int			modview_aim_frame = -1;	// the cls.framecount the aim line was last traced in; -1: never

// what the effects keep between frames: the emissions each effect of one table is due (less than one, between
// frames), and how far the fixed sequence has run
static struct
{
	const kpm_effect_t	*effects;	// the table due was made for; NULL: none
	int					count;		// the table's effects
	double				*due;		// one for each effect
	unsigned			next;		// the puffs so far: the next one takes modview_puffs[next modulo its length]
} modview_carry;

// where a puff starts, from its effect's point (units), and its velocity (units a second)
typedef struct
{
	vec3_t	offset, vel;
} modview_puff_t;

// the fixed sequence: each puff takes the next entry in turn, so the same frames give the same puffs
static const modview_puff_t	modview_puffs[] =
{
	{ { 2, -3, 1 }, { 6, -9, 12 } },
	{ { -3, 2, 2 }, { -10, 5, 8 } },
	{ { 1, 4, 0 }, { 3, 11, 15 } },
	{ { -2, -1, 3 }, { -7, -4, 10 } },
	{ { 4, 1, 1 }, { 12, 2, 6 } },
	{ { -1, -4, 2 }, { -2, -12, 14 } },
	{ { 3, 3, 0 }, { 8, 8, 9 } },
	{ { -4, 0, 1 }, { -12, -1, 11 } },
};

// the camera's numbers at this frame's signals into r: false when the distance, the height or a rate cannot be read.
// A course, look-ahead or shake whose signal cannot be read is left out for the frame. The turn to the aim is on when
// the camera has an aim_rate and cam_aim is 1 or above
static qboolean CL_ModuleCamRules (const clpresent_t *p, camrules_t *r)
{
	const kpm_camera_t	*c = p->camera;

	memset (r, 0, sizeof(*r));
	if (!CL_PresentCurve (p, &c->distance, 0, &r->distance) || !CL_PresentCurve (p, &c->height, 0, &r->height)
		|| !CL_PresentCurve (p, &c->rotation_rate, 0, &r->rotation_rate)
		|| !CL_PresentCurve (p, &c->position_rate, 0, &r->position_rate))
		return false;
	CL_PresentCurve (p, &c->course, 0, &r->course);
	if (c->look_ahead.points.count && CL_PresentCurve (p, &c->look_ahead, 0, &r->look))
		r->on |= CAM_LOOK;
	if (c->shake.points.count && CL_PresentCurve (p, &c->shake, 0, &r->shake))
		r->on |= CAM_SHAKE;
	r->roll = c->roll;
	r->shake_hz = c->shake_hz;
	r->aim_rate = c->aim_rate;
	r->recenter_wait = c->recenter_wait;
	if (c->aim_rate > 0 && cam_aim->value >= 1)
		r->on |= CAM_AIM;
	return true;
}

// the seconds the camera moves by this frame: the time the prediction newly covers, or 0 when the camera already
// moved in this frame. The camera restarts when it did not move in the last frame (the mode was left, or another camera
// drew)
static float CL_ModuleCamTime (void)
{
	if (modview_frame == cls.framecount)
		return 0;
	if (modview_frame != cls.framecount - 1)
		modview_cam.valid = false;
	modview_frame = cls.framecount;
	return cl_pred_ms * 0.001f;
}

// fills the camera's input for this frame from the view CL_CalcViewValues set and the prediction. The camera stays on
// the aim while cam_aim is 2 or above, or while attack is held in the command last built
static void CL_ModuleCamIn (const clpresent_t *p, const player_state_t *ps, const camrules_t *rules, camin_t *in)
{
	memset (in, 0, sizeof(*in));
	in->rules = rules;
	in->pm_type = ps->pmove.pm_type;
	VectorCopy (cl.refdef.vieworg, in->pivot);
	VectorCopy (p->velocity, in->velocity);
	in->heading = p->heading;
	in->pitch = cl.refdef.viewangles[PITCH];
	in->roll = cl.pred.step_vehicle_vec[2];
	in->motion = cam_motion->value;
	in->dt = CL_ModuleCamTime ();
	in->teleport = (ps->pmove.pm_flags & PMF_TIME_TELEPORT) != 0;
	in->aim = cl.pred.angles[YAW];
	in->look[0] = cl.viewangles[YAW];
	in->look[1] = cl.viewangles[PITCH];
	in->hold_aim = cam_aim->value >= 2 || (cl.cmd.buttons & BUTTON_ATTACK);
}

// traces the aim line, MODVIEW_AIM_RANGE long, from the eye along the predicted view's angles, which the game shoots
// along before the weapon's kick. It stops at the map or at a solid entity other than the player, each placed where
// the scene draws it, and passes through what the weapon effects see through
static void CL_ModuleAimLine (vec3_t eye)
{
	cl_world_t				world;
	cl_clip_t				clip = { MASK_SHOT, MASK_SHOT, cl.playernum + 1 };
	const entity_state_t	*state;
	trace_t					trace;
	vec3_t					end;
	int						i;

	CL_WorldView (&world);
	// a frame with more entities than the buffer holds keeps its states' origins
	if (world.count <= MAX_PARSE_ENTITIES)
	{
		for (i = 0; i < world.count; i++)
		{
			state = &world.ents[(world.first + i) & world.ring_mask];
			CL_EntityDrawnOrigin (&cl_entities[state->number], state->renderfx, modview_drawn[i]);
		}
		world.origins = modview_drawn[0];
	}

	AngleVectors (cl.pred.angles, modview_aim_dir, NULL, NULL);
	VectorMA (eye, MODVIEW_AIM_RANGE, modview_aim_dir, end);
	trace = CL_WorldTraceThroughAlpha (&world, eye, vec3_origin, vec3_origin, end, &clip);
	VectorCopy (trace.endpos, modview_aim_end);
	modview_aim_frame = cls.framecount;
}

/*
===============
CL_ModuleChase
===============
*/
qboolean CL_ModuleChase (const clpresent_t *p, const player_state_t *ps)
{
	camrules_t	rules;
	camin_t		in;
	camout_t	out;
	trace_t		trace;
	vec3_t		dir;

	if (!p->camera || !CL_ModuleCamRules (p, &rules))
		return false;
	CL_ModuleCamIn (p, ps, &rules, &in);
	// the dead and the frozen do not aim: their crosshair stays at the view's centre
	if (ps->pmove.pm_type < PM_DEAD || ps->pmove.pm_type > PM_FREEZE)
		CL_ModuleAimLine (cl.refdef.vieworg);
	CL_CamStep (&modview_cam, &in, &out);

	// the eye is kept out of the map's walls; the solid entities do not stop it
	trace = CM_BoxTrace (cl.refdef.vieworg, out.eye, cam_hull_mins, cam_hull_maxs, 0, MASK_PLAYERSOLID);

	VectorSubtract (out.target, trace.endpos, dir);
	vectoangles (dir, cl.refdef.viewangles);
	if (cl.refdef.viewangles[PITCH] < -180)
		cl.refdef.viewangles[PITCH] += 360;
	cl.refdef.viewangles[ROLL] = out.roll;
	AngleVectors (cl.refdef.viewangles, cl.v_forward, cl.v_right, cl.v_up);
	VectorCopy (trace.endpos, cl.refdef.vieworg);
	return true;
}

/*
===============
CL_ModuleFov
===============
*/
float CL_ModuleFov (const clpresent_t *p, float fov)
{
	float	added, sum;

	if (!p->module.present || !p->module.present->fov.points.count
		|| !CL_PresentCurve (p, &p->module.present->fov, 0, &added))
		return fov;
	sum = fov + CL_CamScale (added, cam_motion->value);
	if (sum > MODVIEW_FOV_MAX)
		return fov > MODVIEW_FOV_MAX ? fov : MODVIEW_FOV_MAX;
	if (sum < MODVIEW_FOV_MIN)
		return fov < MODVIEW_FOV_MIN ? fov : MODVIEW_FOV_MIN;
	return sum;
}

/*
===============
CL_ModuleViewClear
===============
*/
void CL_ModuleViewClear (void)
{
	if (modview_carry.due)
		Z_Free (modview_carry.due);
	memset (&modview_carry, 0, sizeof(modview_carry));
	memset (&modview_cam, 0, sizeof(modview_cam));
	modview_frame = -1;
	modview_aim_frame = -1;
}

/*
===============
CL_ModuleAimMark
===============
*/
void CL_ModuleAimMark (void)
{
	camview_t	view;

	cl.aim.marked = modview_aim_frame == cls.framecount;
	cl.aim.visible = false;
	if (!cl.aim.marked)
		return;
	VectorCopy (modview_aim_dir, cl.aim.forward);

	VectorCopy (cl.refdef.vieworg, view.origin);
	VectorCopy (cl.refdef.viewangles, view.angles);
	view.fov_x = cl.refdef.fov_x;
	view.fov_y = cl.refdef.fov_y;
	view.x = (float)cl.refdef.x;
	view.y = (float)cl.refdef.y;
	view.width = (float)cl.refdef.width;
	view.height = (float)cl.refdef.height;
	if (!(view.fov_x > 0 && view.fov_x < 180 && view.fov_y > 0 && view.fov_y < 180)
		|| view.width <= 0 || view.height <= 0)
		return;
	cl.aim.visible = CL_CamProject (&view, modview_aim_end, cl.aim.mark);
}

// what each of a table's count effects is due (NULL: the table has none). A table or count other than the last
// frame's gets a new block, all 0, and the sequence starts again
static double *CL_ModuleCarry (const kpm_effect_t *effects, int count)
{
	if (effects == modview_carry.effects && count == modview_carry.count)
		return modview_carry.due;
	if (modview_carry.due)
		Z_Free (modview_carry.due);
	modview_carry.effects = effects;
	modview_carry.count = count;
	modview_carry.due = count ? Z_Malloc (count * (int)sizeof(double)) : NULL;
	modview_carry.next = 0;
	return modview_carry.due;
}

// emits effect e this frame at its point from origin, turned by axis. *due grows by the rate times the frame's time, held to the
// particle pool's size; each whole emission is one puff, and what is left counts in the next frame. A pool that runs
// out drops what is due
static void CL_ModuleEmit (const cleffect_t *e, const vec3_t origin, vec3_t axis[3], double *due)
{
	const modview_puff_t	*puff;
	vec3_t					org, pos;
	qboolean				emitted;
	int						j, n;

	*due += e->rate * (double)cls.frametime;
	if (*due > MAX_PARTICLES)
		*due = MAX_PARTICLES;
	for (j = 0; j < 3; j++)
		org[j] = origin[j] + axis[0][j] * e->point[0] - axis[1][j] * e->point[1] + axis[2][j] * e->point[2];
	for (n = (int)*due; n > 0; n--)
	{
		puff = &modview_puffs[modview_carry.next++ % (sizeof(modview_puffs) / sizeof(modview_puffs[0]))];
		VectorAdd (org, puff->offset, pos);
		emitted = e->effect == KPM_EFFECT_DUST ? CL_DustPuff (pos, puff->vel) : CL_SmokePuff (pos, puff->vel);
		if (!emitted)
		{
			*due = 0;
			return;
		}
		*due -= 1;
	}
}

/*
===============
CL_ModuleEffects
===============
*/
void CL_ModuleEffects (const clpresent_t *p, const vec3_t origin)
{
	cleffect_t	e;
	vec3_t		angles, axis[3];
	double		*due;
	int			i;

	due = CL_ModuleCarry (p->effects, p->num_effects);
	if (!due)
		return;

	// the points turn with the player's model: the heading, and the predicted pitch and roll by the view flags
	VectorSet (angles, (p->view & KPM_VIEW_PITCH) ? cl.pred.step_vehicle_vec[0] : 0, p->heading,
		(p->view & KPM_VIEW_ROLL) ? cl.pred.step_vehicle_vec[2] : 0);
	AngleVectors (angles, axis[0], axis[1], axis[2]);
	for (i = 0; i < p->num_effects; i++)
	{
		if (CL_PresentEffect (p, i, &e) && e.rate > 0)
			CL_ModuleEmit (&e, origin, axis, &due[i]);
		else
			due[i] = 0;
	}
}
