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
// cl_present.c -- the frame's presentation of the client's own player in a movement module's mode (cl_present.h)
#include "client.h"
#include "../qcommon/movelevel.h"
#include "cl_present.h"

// the player's velocity: the one predicted for the last command sent, or the snapshot's while no prediction ran
static void CL_PresentVelocity (vec3_t velocity)
{
	int		i;

	for (i = 0; i < 3; i++)
		velocity[i] = cl.pred.sent.seq ? cl.pred.sent.velocity[i] : cl.frame.pmw.velocity[i] * 0.125f;
}

// reads word index of its kind from words, whose first floats words are floats and the rest integers; an integer
// reads as its number. false for a float that is not finite
static qboolean CL_PresentWord (const int32_t *words, int floats, int index, qboolean integer, double *value)
{
	float	f;

	if (integer)
	{
		*value = words[floats + index];
		return true;
	}
	memcpy (&f, &words[index], sizeof(f));
	*value = f;
	return isfinite (f);
}

// a local word of the last predicted step, while that step's movement type is the frame's
static qboolean CL_PresentLocal (const kpm_signal_t *s, double *value)
{
	const movecode_local_t	*local;
	int						mode;
	qboolean				integer = s->source == KPM_SIGNAL_LOCAL_INT;

	local = Movelevel_ClientLocalWords (&mode);
	if (!local || mode != cl.frame.playerstate.pmove.pm_type || s->index < 0
		|| s->index >= (integer ? local->ints : local->floats))
		return false;
	return CL_PresentWord (local->words, local->floats, s->index, integer, value);
}

// a word of the predicted state record, while the record is the frame's movement type's
static qboolean CL_PresentRecord (const clpresent_t *p, const kpm_signal_t *s, double *value)
{
	qboolean	integer = s->source == KPM_SIGNAL_RECORD_INT;
	int			floats = p->module.state_floats;

	if (cl.pred.state.mode != cl.frame.playerstate.pmove.pm_type || s->index < 0
		|| s->index >= (integer ? p->module.state_ints : floats))
		return false;
	return CL_PresentWord ((const int32_t *)cl.pred.state.words, floats, s->index, integer, value);
}

// signal s this frame into *value; false when it cannot be read or is not finite. Its source and index were checked
// at load against the declaration's counts
static qboolean CL_PresentSignal (const clpresent_t *p, const kpm_signal_t *s, double *value)
{
	const float	*v = p->velocity;

	switch (s->source)
	{
	case KPM_SIGNAL_LOCAL:
	case KPM_SIGNAL_LOCAL_INT:
		return CL_PresentLocal (s, value);
	case KPM_SIGNAL_RECORD:
	case KPM_SIGNAL_RECORD_INT:
		return CL_PresentRecord (p, s, value);
	case KPM_SIGNAL_SPEED:
		*value = sqrt ((double)v[0] * v[0] + (double)v[1] * v[1] + (s->index ? (double)v[2] * v[2] : 0));
		return true;
	case KPM_SIGNAL_ANGLE:
		*value = cl.pred.step_vehicle_vec[s->index];
		return true;
	default:
		return false;
	}
}

float CL_CurveAt (const kpm_point_t *points, int count, double x)
{
	int		lo = 0, hi = count - 1, mid;
	double	y0, y1, y, dx;

	if (x < points[0].x)
		return points[0].y;
	if (x >= points[hi].x)
		return points[hi].y;
	while (hi - lo > 1)
	{	// points[lo].x <= x < points[hi].x
		mid = lo + (hi - lo) / 2;
		if (points[mid].x <= x)
			lo = mid;
		else
			hi = mid;
	}
	y0 = points[lo].y;
	y1 = points[hi].y;
	dx = (double)points[hi].x - points[lo].x;
	// cannot happen (the search leaves points[lo].x <= x < points[hi].x); kept so nothing divides by 0
	if (!(dx > 0))
		return points[hi].y;
	y = y0 + (y1 - y0) * ((x - points[lo].x) / dx);
	if (y < (y0 < y1 ? y0 : y1))
		y = y0 < y1 ? y0 : y1;
	else if (y > (y0 > y1 ? y0 : y1))
		y = y0 > y1 ? y0 : y1;
	return (float)y;
}

qboolean CL_PresentCurve (const clpresent_t *p, const kpm_curve_t *c, float fallback, float *value)
{
	const kpm_point_t	*points;
	double				x;

	*value = fallback;
	if (!c->points.count)
		return true;		// an empty table's offset may be anything
	points = (const kpm_point_t *)(p->module.image + c->points.offset);
	if (c->points.count == 1)
	{
		*value = points[0].y;
		return true;
	}
	if (!CL_PresentSignal (p, &c->input, &x) || !isfinite (x))
		return false;
	*value = CL_CurveAt (points, c->points.count, x);
	return true;
}

qboolean CL_PresentEffect (const clpresent_t *p, int i, cleffect_t *out)
{
	const kpm_effect_t	*e = &p->effects[i];
	double				gate;

	memset (out, 0, sizeof(*out));
	if (e->gate.source != KPM_SIGNAL_NONE
		&& (!CL_PresentSignal (p, &e->gate, &gate) || !(((uint32_t)(int32_t)gate >> e->gate_bit) & 1)))
		return false;
	if (!CL_PresentCurve (p, &e->rate, 0, &out->rate))
		return false;
	out->effect = e->effect;
	VectorCopy (e->point, out->point);
	return true;
}

// the player's entity while it is in the frame; 0: it is not
static int CL_PresentPlayerEntity (void)
{
	if (cl.playernum < 0 || cl.playernum >= MAX_CLIENTS
		|| cl_entities[cl.playernum + 1].serverframe != cl.frame.serverframe)
		return 0;
	return cl.playernum + 1;
}

// the sound layer l plays: its movement value's, or the loop sound of the player's entity in the frame; 0: none
static int CL_PresentLayerSound (const kpm_layer_t *l)
{
	int		entity;

	if (l->sound == KPM_SOUND_VALUE)
		return cl.frame.movevalues[l->value];		// 0 to num_values - 1 (checked at load)
	entity = CL_PresentPlayerEntity ();
	return entity ? cl_entities[entity].current.sound : 0;
}

int CL_PresentLoopEntity (const clpresent_t *p)
{
	int		i;

	for (i = 0; i < p->num_layers; i++)
		if (p->layers[i].sound == KPM_SOUND_ENTITY)
			return CL_PresentPlayerEntity ();
	return 0;
}

qboolean CL_PresentLayer (const clpresent_t *p, int i, cllayer_t *out)
{
	const kpm_layer_t	*l = &p->layers[i];
	float				volume, gain;

	memset (out, 0, sizeof(*out));
	out->sound = CL_PresentLayerSound (l);
	if (out->sound <= 0 || !CL_PresentCurve (p, &l->volume, 1, &volume) || !CL_PresentCurve (p, &l->gain, 1, &gain)
		|| !CL_PresentCurve (p, &l->pitch, 1, &out->pitch) || !CL_PresentCurve (p, &l->lowpass, 0, &out->lowpass))
	{
		memset (out, 0, sizeof(*out));
		return false;
	}
	out->volume = (double)volume * gain < 1 ? (float)((double)volume * gain) : 1;
	return true;
}

/*
===============
CL_ModulePresent
===============
*/
qboolean CL_ModulePresent (clpresent_t *p)
{
	const player_state_t	*ps = &cl.frame.playerstate;
	const kpm_present_t		*e;

	memset (p, 0, sizeof(*p));
	if (cl.attractloop || (ps->pmove.pm_flags & PMF_NO_PREDICTION)
		|| !Movelevel_ClientModuleView (cl_predict->value != 0, ps->pmove.pm_type, &p->module))
		return false;
	CL_PresentVelocity (p->velocity);
	p->heading = cl.pred.angles[YAW];
	e = p->module.present;
	if (!e)
		return true;
	p->view = e->view;
	if (p->view & KPM_VIEW_HEADING)
		p->heading = cl.pred.step_vehicle_vec[1];
	if (e->camera.count)
		p->camera = (const kpm_camera_t *)(p->module.image + e->camera.offset);
	if (e->effects.count)
	{
		p->effects = (const kpm_effect_t *)(p->module.image + e->effects.offset);
		p->num_effects = e->effects.count;
	}
	if (e->layers.count)
	{
		p->layers = (const kpm_layer_t *)(p->module.image + e->layers.offset);
		p->num_layers = e->layers.count;
	}
	return true;
}
