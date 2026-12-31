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

static camstate_t	modview_cam;	// the chase camera's state
static int			modview_frame;	// cls.framecount + 1 of the frame the camera last moved in; 0: never

// the camera's numbers at this frame's signals into r: false when one it needs (the distance, height or a rate) cannot
// be read. The course, look-ahead and shake are each left out for the frame when their signal cannot be read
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
	return true;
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

// the camera's input this frame: the view origin CL_CalcViewValues set, the heading and the vehicle's roll
static void CL_ModuleCamIn (const clpresent_t *p, const player_state_t *ps, const camrules_t *rules, camin_t *in)
{
	memset (in, 0, sizeof(*in));
	in->rules = rules;
	in->pm_type = ps->pmove.pm_type;
	VectorCopy (cl.refdef.vieworg, in->eye);
	VectorCopy (p->velocity, in->velocity);
	in->heading = p->heading;
	in->pitch = cl.refdef.viewangles[PITCH];
	in->roll = cl.pred.step_vehicle_vec[2];
	in->motion = cam_motion->value;
	in->dt = CL_ModuleCamTime ();
	in->teleport = (ps->pmove.pm_flags & PMF_TIME_TELEPORT) != 0;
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
