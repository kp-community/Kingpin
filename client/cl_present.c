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

// the effects the scene draws from the predicted state: off for a frame whose state is not all numbers
#define CL_PRESENT_SCENE	(KPM_PRESENT_CAMERA | KPM_PRESENT_FOV | KPM_PRESENT_FOV_WORD | KPM_PRESENT_SHAKE \
							| KPM_PRESENT_LOOK | KPM_PRESENT_SMOKE | KPM_PRESENT_AIM)

// the heading in the predicted record's float word word, in degrees; false when the record is another movement type's
// than the frame's, or the word in degrees is not a number
static qboolean CL_PresentHeading (int word, float *heading)
{
	float	radians, degrees;

	// the word is a float word of the record (checked at load); a finite one can still be too large in degrees
	memcpy (&radians, &cl.pred.state.words[word], sizeof(radians));
	degrees = (float)(radians * (180.0 / M_PI));
	if (cl.pred.state.mode != cl.frame.playerstate.pmove.pm_type || !isfinite (degrees))
		return false;
	*heading = degrees;
	return true;
}

// the player's velocity: the prediction's for the last sent command while one ran, else the frame's
static void CL_PresentVelocity (vec3_t velocity)
{
	int		i;

	for (i = 0; i < 3; i++)
		velocity[i] = cl.pred.end_seq ? cl.pred.velocity[i] : cl.frame.pmw.velocity[i] * 0.125f;
}

// whether the last prediction run's local words are the frame's movement type's (with none, no word is in the region)
static qboolean CL_PresentWords (void)
{
	return cl.predlocal.mode == cl.frame.playerstate.pmove.pm_type;
}

// the local float word word, when it is a float word of the region and a number from lo to hi
static qboolean CL_PresentFloat (int word, float lo, float hi, float *value)
{
	const movecode_local_t	*local = &cl.predlocal.local;
	float					f;

	if (!CL_PresentWords () || word < 0 || word >= local->floats)
		return false;
	memcpy (&f, &local->words[word], sizeof(f));
	if (!(f >= lo && f <= hi))
		return false;
	*value = f;
	return true;
}

// the local integer word word, when it is an integer word of the region
static qboolean CL_PresentInt (int word, int *value)
{
	const movecode_local_t	*local = &cl.predlocal.local;

	if (!CL_PresentWords () || word < local->floats || word >= local->floats + local->ints)
		return false;
	*value = local->words[word];
	return true;
}

// voice i of the mode's presentation: its sound, and its pitch and volume in their ranges; false (and the voice all 0)
// when one of them is not there
static qboolean CL_PresentVoice (clpresent_t *p, int i)
{
	const kpm_voice_t	*v = &p->rules->voice[i];
	clvoice_t			*out = &p->voice[i];
	int					entity = 0;

	if (v->sound == KPM_VOICE_ENTITY)
	{	// the player's own entity, while it is in the frame (the server names the player)
		if (cl.playernum >= 0 && cl.playernum < MAX_CLIENTS
			&& cl_entities[cl.playernum + 1].serverframe == cl.frame.serverframe)
		{
			entity = cl.playernum + 1;
			out->sound = cl_entities[entity].current.sound;
		}
	}
	else if (v->sound > 0 && v->sound <= PM_NUM_VALUES)
		out->sound = cl.frame.movevalues[v->sound - 1];
	if (out->sound <= 0 || !CL_PresentFloat (v->pitch_word, KPM_PRESENT_MIN_PITCH, KPM_PRESENT_MAX_PITCH, &out->pitch)
		|| !CL_PresentFloat (v->volume_word, 0, 1, &out->volume))
	{
		memset (out, 0, sizeof(*out));
		return false;
	}
	if (entity)
		p->voice_entity = entity;
	return true;
}

// the smoke's slip and the wheels that touch (the contact word's bits below num_wheels, which the module's check holds to
// 1 to KPM_MAX_WHEELS); false (and both 0) when one of them is not there
static qboolean CL_PresentSmoke (clpresent_t *p)
{
	const kpm_present_t	*r = p->rules;

	if (!CL_PresentFloat (r->slip_word, 0, 1, &p->slip) || !CL_PresentInt (r->contact_word, &p->contact))
	{
		p->slip = 0;
		p->contact = 0;
		return false;
	}
	p->contact &= (1 << r->num_wheels) - 1;
	return true;
}

// whether every vector is all numbers
static qboolean CL_PresentFinite (const float *const *v, int count)
{
	int		i;

	for (i = 0; i < count; i++)
	{
		if (!isfinite (v[i][0]) || !isfinite (v[i][1]) || !isfinite (v[i][2]))
			return false;
	}
	return true;
}

// the effects of the mode's presentation that are on this frame (p->on), each with its signal checked against its range
static void CL_PresentSignals (clpresent_t *p)
{
	const kpm_present_t	*r = p->rules;
	const float			*state[] = { p->velocity, cl.pred.origin, cl.pred.error, cl.pred.angles, cl.pred.view_vec };
	int					on = r->flags;
	int					i;

	if ((on & KPM_PRESENT_LOOK) && !CL_PresentFloat (r->yaw_rate_word, -KPM_PRESENT_MAX_TURN, KPM_PRESENT_MAX_TURN,
		&p->yaw_rate))
		on &= ~KPM_PRESENT_LOOK;
	if ((on & KPM_PRESENT_SHAKE) && !CL_PresentFloat (r->shake_word, 0, KPM_PRESENT_MAX_SHAKE, &p->shake))
		on &= ~KPM_PRESENT_SHAKE;
	if ((on & KPM_PRESENT_FOV_WORD) && !CL_PresentFloat (r->fov_word, -KPM_PRESENT_MAX_FOV, KPM_PRESENT_MAX_FOV,
		&p->fov))
		on &= ~KPM_PRESENT_FOV_WORD;
	if ((on & KPM_PRESENT_SMOKE) && !CL_PresentSmoke (p))
		on &= ~KPM_PRESENT_SMOKE;
	for (i = 0; i < KPM_MAX_VOICES; i++)
	{
		if ((on & (KPM_PRESENT_VOICE0 << i)) && !CL_PresentVoice (p, i))
			on &= ~(KPM_PRESENT_VOICE0 << i);
	}
	if (!isfinite (cl.pred.step) || !CL_PresentFinite (state, (int)(sizeof(state) / sizeof(state[0]))))
		on &= ~CL_PRESENT_SCENE;
	p->on = on;
}

/*
===============
CL_ModulePresent
===============
*/
qboolean CL_ModulePresent (clpresent_t *p)
{
	const player_state_t	*ps = &cl.frame.playerstate;
	movecode_view_t			v;

	memset (p, 0, sizeof(*p));
	if (cl.attractloop || (ps->pmove.pm_flags & PMF_NO_PREDICTION)
		|| !Movelevel_ClientModuleView (cl_predict->value != 0, ps->pmove.pm_type, &v))
		return false;
	p->view = v.rules;
	if ((p->view & KPM_VIEW_CHASE_HEADING) && !CL_PresentHeading (v.heading_word, &p->heading))
		p->view &= ~KPM_VIEW_CHASE_HEADING;
	p->rules = v.present;
	CL_PresentVelocity (p->velocity);
	if (p->rules)
		CL_PresentSignals (p);
	return true;
}

/*
===============
CL_PresentStatFrame
===============
*/
void CL_PresentStatFrame (clpredstat_t *stat)
{
	memset (stat, 0, sizeof(*stat));
}

/*
===============
CL_PresentStat
===============
*/
qboolean CL_PresentStat (int index, int *value)
{
	return false;
}
