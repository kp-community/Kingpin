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

#define MODVIEW_FOV_MIN		10		// the field of view the mode's own cannot take the view's below, degrees
#define MODVIEW_FOV_MAX		170		// nor above (the renderer refuses a field of view above 179)
#define MODVIEW_PUFF_RATE	40		// puffs a second from a wheel whose slip is a whole 1 above smoke_slip
#define MODVIEW_AIM_RANGE	8192	// the aim line's length, units: the reach of the instant-hit weapons

static camstate_t	modview_cam;	// the chase camera's state
static int			modview_frame;	// cls.framecount + 1 of the frame the camera last moved in; 0: never

static float		modview_drawn[MAX_PARSE_ENTITIES][3];	// where the scene draws the frame's entities, in its order
static vec3_t		modview_aim_end;	// where the aim line stops
static vec3_t		modview_aim_dir;	// the aim line's direction
static int			modview_aim_frame;	// cls.framecount + 1 of the frame the aim line was traced in; 0: never

// the camera's bit for each of the presentation's
static const struct
{
	int		present, cam;
} modview_cam_bits[] =
{
	{ KPM_PRESENT_FOV, CAM_FOV },
	{ KPM_PRESENT_FOV_WORD, CAM_FOV_WORD },
	{ KPM_PRESENT_SHAKE, CAM_SHAKE },
	{ KPM_PRESENT_LOOK, CAM_LOOK },
	{ KPM_PRESENT_AIM, CAM_AIM },
};

// a puff's place from the wheel and its velocity, units and units a second: the smoke's fixed sequence
typedef struct
{
	vec3_t	offset, vel;
} modview_puff_t;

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

static float	modview_due[KPM_MAX_WHEELS];	// each wheel's puffs due, the fraction carried to the next frame
static unsigned	modview_puff;					// the next entry of modview_puffs

// the yaw the mode's player faces: its heading with KPM_VIEW_CHASE_HEADING, else the predicted view's
static float CL_ModuleHeading (const clpresent_t *p)
{
	return (p->view & KPM_VIEW_CHASE_HEADING) ? p->heading : cl.pred.angles[YAW];
}

// the camera's CAM_* bits for the presentation's effects that are on (KPM_PRESENT_* bits): the aim's unless the
// player's cam_aim is below 1
static int CL_ModuleCamOn (int on)
{
	int			bits = 0;
	unsigned	i;

	if (!(cam_aim->value >= 1))
		on &= ~KPM_PRESENT_AIM;
	for (i = 0; i < sizeof(modview_cam_bits) / sizeof(modview_cam_bits[0]); i++)
	{
		if (on & modview_cam_bits[i].present)
			bits |= modview_cam_bits[i].cam;
	}
	return bits;
}

// the camera's numbers from the mode's presentation, with the effects that are on this frame
static void CL_ModuleCamRules (const clpresent_t *p, camrules_t *r)
{
	const kpm_present_t	*e = p->rules;

	r->on = CL_ModuleCamOn (p->on);
	memcpy (r->speed, e->speed, sizeof(r->speed));
	memcpy (r->distance, e->distance, sizeof(r->distance));
	memcpy (r->height, e->height, sizeof(r->height));
	memcpy (r->follow, e->follow, sizeof(r->follow));
	memcpy (r->spring, e->spring, sizeof(r->spring));
	memcpy (r->fov, e->fov, sizeof(r->fov));
	r->course = e->course;
	r->roll = e->roll;
	r->look = e->look;
	r->shake_hz = e->shake_hz;
	r->aim_hold = e->aim_hold;
	r->aim_follow = e->aim_follow;
}

// the time the camera moves by this frame, the time the eye's prediction newly covers: none when it already moved in
// this frame; it starts again when it did not move in the last one (the mode was left, or another camera drew)
static float CL_ModuleCamTime (void)
{
	if (modview_frame == cls.framecount + 1)
		return 0;
	if (modview_frame != cls.framecount)
		modview_cam.valid = false;
	modview_frame = cls.framecount + 1;
	return cl_pred_ms * 0.001f;
}

// the camera's input this frame: the view origin CL_CalcViewValues set, the mode's signals, the aim (the predicted
// view's yaw) and the player's own look; the camera stays on the aim while cam_aim is 2 or above, or attack is held in
// the command last built
static void CL_ModuleCamIn (const clpresent_t *p, const player_state_t *ps, const camrules_t *rules, camin_t *in)
{
	memset (in, 0, sizeof(*in));
	in->rules = rules;
	in->pm_type = ps->pmove.pm_type;
	VectorCopy (cl.refdef.vieworg, in->eye);
	VectorCopy (p->velocity, in->velocity);
	in->heading = CL_ModuleHeading (p);
	in->pitch = cl.refdef.viewangles[PITCH];
	in->roll = cl.pred.view_vec[2];
	in->yaw_rate = p->yaw_rate;
	in->shake = p->shake;
	in->fov_word = p->fov;
	in->motion = cam_motion->value;
	in->dt = CL_ModuleCamTime ();
	in->teleport = (ps->pmove.pm_flags & PMF_TIME_TELEPORT) != 0;
	in->aim = cl.pred.angles[YAW];
	in->look[0] = cl.viewangles[YAW];
	in->look[1] = cl.viewangles[PITCH];
	in->hold_aim = cam_aim->value >= 2 || (cl.cmd.buttons & BUTTON_ATTACK);
}

// the aim line: from the eye along the predicted view's angles (where the game library shoots; the kick is left out),
// to the first point of the map or of a solid entity other than the player's own that stops a shot, through what is
// see-through as the weapon effects trace, with each entity where the scene draws it; at most MODVIEW_AIM_RANGE long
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
	modview_aim_frame = cls.framecount + 1;
}

/*
===============
CL_ModuleChase
===============
*/
void CL_ModuleChase (const clpresent_t *p, const player_state_t *ps)
{
	camrules_t	rules;
	camin_t		in;
	camout_t	out;
	cl_world_t	world;
	cl_clip_t	clip = { MASK_PLAYERSOLID, 0, 0 };
	trace_t		trace;
	vec3_t		dir;

	CL_ModuleCamRules (p, &rules);
	CL_CamAdjust (&rules, cam_dist->value - CAM_DIST_DEFAULT, cam_zofs->value - CAM_ZOFS_DEFAULT);
	CL_ModuleCamIn (p, ps, &rules, &in);
	if (ps->pmove.pm_type < PM_DEAD || ps->pmove.pm_type > PM_FREEZE)
		CL_ModuleAimLine (cl.refdef.vieworg);
	CL_CamStep (&modview_cam, &in, &out);

	// the eye is kept out of the map's walls; the solid entities do not stop it
	memset (&world, 0, sizeof(world));
	trace = CL_WorldTrace (&world, cl.refdef.vieworg, cam_hull_mins, cam_hull_maxs, out.eye, &clip);

	VectorSubtract (out.target, trace.endpos, dir);
	vectoangles (dir, cl.refdef.viewangles);
	if (cl.refdef.viewangles[PITCH] < -180)
		cl.refdef.viewangles[PITCH] += 360;
	cl.refdef.viewangles[ROLL] = out.roll;
	AngleVectors (cl.refdef.viewangles, cl.v_forward, cl.v_right, cl.v_up);
	VectorCopy (trace.endpos, cl.refdef.vieworg);
}

/*
===============
CL_ModuleFov
===============
*/
float CL_ModuleFov (const clpresent_t *p, float fov)
{
	camrules_t	rules;
	float		speed, sum;

	if (!(p->on & (KPM_PRESENT_FOV | KPM_PRESENT_FOV_WORD)))
		return fov;
	CL_ModuleCamRules (p, &rules);
	speed = sqrtf (p->velocity[0] * p->velocity[0] + p->velocity[1] * p->velocity[1]);
	sum = fov + CL_CamFov (&rules, speed, p->fov, cam_motion->value);
	if (sum > MODVIEW_FOV_MAX)
		return fov > MODVIEW_FOV_MAX ? fov : MODVIEW_FOV_MAX;
	if (sum < MODVIEW_FOV_MIN)
		return fov < MODVIEW_FOV_MIN ? fov : MODVIEW_FOV_MIN;
	return sum;
}

// wheel i's smoke this frame: while it touches and the slip is above smoke_slip, puffs at the point axis turns it to,
// as many a second as MODVIEW_PUFF_RATE times the slip above smoke_slip, each from the next entry of the sequence
static void CL_ModuleWheelSmoke (const clpresent_t *p, int i, vec3_t axis[3])
{
	const kpm_present_t		*e = p->rules;
	const modview_puff_t	*puff;
	vec3_t					org, pos, vel;
	int						j;

	if (!(p->contact & (1 << i)) || !(p->slip > e->smoke_slip))
	{
		modview_due[i] = 0;
		return;
	}
	for (j = 0; j < 3; j++)
		org[j] = cl.pred.origin[j] + axis[0][j] * e->wheel[i][0] - axis[1][j] * e->wheel[i][1]
			+ axis[2][j] * e->wheel[i][2];
	modview_due[i] += (p->slip - e->smoke_slip) * MODVIEW_PUFF_RATE * cls.frametime;
	while (modview_due[i] >= 1)
	{
		puff = &modview_puffs[modview_puff++ % (sizeof(modview_puffs) / sizeof(modview_puffs[0]))];
		VectorAdd (org, puff->offset, pos);
		VectorCopy (puff->vel, vel);
		CL_SmokePuff (pos, vel);
		modview_due[i] -= 1;
	}
}

/*
===============
CL_ModuleAimMark
===============
*/
void CL_ModuleAimMark (void)
{
	camview_t	view;

	cl.aim.marked = modview_aim_frame == cls.framecount + 1;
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

/*
===============
CL_ModuleEffects
===============
*/
void CL_ModuleEffects (void)
{
	clpresent_t	p;
	vec3_t		angles, axis[3];
	int			i;

	if (!CL_ModulePresent (&p) || !(p.on & KPM_PRESENT_SMOKE))
	{
		memset (modview_due, 0, sizeof(modview_due));
		modview_puff = 0;
		return;
	}

	// the wheels turn with the player's model: the heading, and the predicted pitch and roll by the view rules
	VectorSet (angles, (p.view & KPM_VIEW_PITCH) ? cl.pred.view_vec[0] : 0, CL_ModuleHeading (&p),
		(p.view & KPM_VIEW_ROLL) ? cl.pred.view_vec[2] : 0);
	AngleVectors (angles, axis[0], axis[1], axis[2]);
	for (i = 0; i < p.rules->num_wheels; i++)
		CL_ModuleWheelSmoke (&p, i, axis);
}
