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

void CL_SmokePuff (vec3_t org, vec3_t vel);	// TEMPORARY until client.h has it

#define MODVIEW_FOV_MIN		10		// the field of view the mode's own cannot take the view's below, degrees
#define MODVIEW_FOV_MAX		170		// nor above (the renderer refuses a field of view above 179)
#define MODVIEW_PUFF_RATE	40		// puffs a second from a wheel whose slip is a whole 1 above smoke_slip

static camstate_t	modview_cam;	// the chase camera's state
static int			modview_frame;	// cls.framecount + 1 of the frame the camera last moved in; 0: never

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

// the camera's numbers from the mode's presentation, with the effects that are on this frame
static void CL_ModuleCamRules (const clpresent_t *p, camrules_t *r)
{
	const kpm_present_t	*e = p->rules;

	r->on = ((p->on & KPM_PRESENT_FOV) ? CAM_FOV : 0) | ((p->on & KPM_PRESENT_FOV_WORD) ? CAM_FOV_WORD : 0)
		| ((p->on & KPM_PRESENT_SHAKE) ? CAM_SHAKE : 0) | ((p->on & KPM_PRESENT_LOOK) ? CAM_LOOK : 0);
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
}

// the time the camera moves by this frame: none when it already moved in this frame; it starts again when it did not
// move in the last one (the mode was left, or another camera drew)
static float CL_ModuleCamTime (void)
{
	if (modview_frame == cls.framecount + 1)
		return 0;
	if (modview_frame != cls.framecount)
		modview_cam.valid = false;
	modview_frame = cls.framecount + 1;
	return cls.frametime;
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
	memset (&in, 0, sizeof(in));
	in.rules = &rules;
	in.pm_type = ps->pmove.pm_type;
	VectorCopy (cl.refdef.vieworg, in.eye);
	VectorCopy (p->velocity, in.velocity);
	in.heading = CL_ModuleHeading (p);
	in.pitch = cl.refdef.viewangles[PITCH];
	in.roll = cl.pred.view_vec[2];
	in.yaw_rate = p->yaw_rate;
	in.shake = p->shake;
	in.fov_word = p->fov;
	in.motion = cam_motion->value;
	in.dt = CL_ModuleCamTime ();
	in.teleport = (ps->pmove.pm_flags & PMF_TIME_TELEPORT) != 0;
	CL_CamStep (&modview_cam, &in, &out);

	// the eye is kept out of the map's walls; the solid entities do not stop it
	memset (&world, 0, sizeof(world));
	trace = CL_WorldTrace (&world, cl.refdef.vieworg, cam_hull_mins, cam_hull_maxs, out.eye, &clip);

	VectorSubtract (out.target, trace.endpos, dir);
	vectoangles (dir, cl.refdef.viewangles);
	if (cl.refdef.viewangles[PITCH] < -180)
		cl.refdef.viewangles[PITCH] += 360;
	cl.refdef.viewangles[ROLL] += out.roll;
	if (CL_ViewDragging ())
	{	// the view looks where the hand-turned angles say
		cl.viewangles[PITCH] = PM_ClampPitch (cl.viewangles[PITCH]);
		VectorCopy (cl.viewangles, cl.refdef.viewangles);
	}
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
CL_ModuleEffects
===============
*/
void CL_ModuleEffects (void)
{
	clpresent_t	p;
	vec3_t		angles, axis[3];
	int			i;

	if (!CL_ModulePresent (&p) || !(p.on & KPM_PRESENT_SMOKE) || !(cls.frametime >= 0 && cls.frametime <= 1))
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
