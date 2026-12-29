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

#define CL_STAT_WHOLE		1000	// a predicted stat's limit and hold are thousandths of the word

// a predicted stat's numbers (kpmovecode.h's KPM_PRESENT_STAT), unpacked from its movement values
typedef struct
{
	int		stat;			// CL_STAT_FIRST to KPM_STAT_MAX_STAT
	int		word;			// a float word of the record
	int		levels;			// 1 to KPM_STAT_MAX_LEVELS
	int		limit, hold;	// thousandths of the word; limit 0: none
} clstatrule_t;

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
	int					on = r->flags & ~KPM_PRESENT_STAT;	// not the stat: the status bar reads it (CL_PresentStat)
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

// the module's view of the frame's movement type, while the client predicts its own player in the module: cl_predict
// on, not a demo, PMF_NO_PREDICTION clear
static qboolean CL_PresentView (movecode_view_t *v)
{
	const player_state_t	*ps = &cl.frame.playerstate;

	return !cl.attractloop && !(ps->pmove.pm_flags & PMF_NO_PREDICTION)
		&& Movelevel_ClientModuleView (cl_predict->value != 0, ps->pmove.pm_type, v);
}

/*
===============
CL_ModulePresent
===============
*/
qboolean CL_ModulePresent (clpresent_t *p)
{
	movecode_view_t	v;

	memset (p, 0, sizeof(*p));
	if (!CL_PresentView (&v))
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

// the three movement values that hold the predicted stat's numbers, or NULL when no stat is predicted this frame: the
// client must be predicting its own player in a mode whose presentation has KPM_PRESENT_STAT, with a predicted record
// of that mode. *floats gets the number of float words in the record
static const int *CL_PresentStatValues (int *floats)
{
	movecode_view_t	v;

	if (!CL_PresentView (&v) || !v.present || !(v.present->flags & KPM_PRESENT_STAT)
		|| cl.pred.state.mode != cl.frame.playerstate.pmove.pm_type)
		return NULL;
	*floats = v.state_floats;
	return &cl.frame.movevalues[v.present->stat_value];		// 0 to num_values - KPM_STAT_VALUES (checked at load)
}

// unpacks the stat, the record word and the number of levels from the movement value source into r. true when each
// is in its range and the word is below floats, the record's count of float words
static qboolean CL_PresentStatSource (int32_t source, int floats, clstatrule_t *r)
{
	r->stat = KPM_STAT_INDEX (source);
	r->word = KPM_STAT_WORD (source);
	r->levels = KPM_STAT_LEVELS (source);
	return !KPM_STAT_RESERVED (source) && r->stat >= CL_STAT_FIRST && r->stat <= KPM_STAT_MAX_STAT
		&& r->word < floats && r->levels >= 1 && r->levels <= KPM_STAT_MAX_LEVELS;
}

// unpacks the limit and the hold from the movement value thresholds into r, whose levels are already set. true when
// both are in range and every picture, from level 0's (image) to the top level's, is one of the level's images
static qboolean CL_PresentStatThresholds (int32_t thresholds, int32_t image, clstatrule_t *r)
{
	int		top;

	r->limit = KPM_STAT_LIMIT (thresholds);
	r->hold = KPM_STAT_HOLD (thresholds);
	if (r->limit > CL_STAT_WHOLE || r->hold * r->levels >= CL_STAT_WHOLE || (r->limit && r->hold >= r->limit)
		|| image < 1 || image >= MAX_IMAGES)
		return false;
	top = image + r->levels - (r->limit ? 0 : 1);
	return top < MAX_IMAGES;
}

// the level the record word shows under the rule r, or -1 when the word is not a number. The word is held to 0 to 1
// and cut into r->levels equal levels; at or above the limit it shows one more, the limit picture. last is the last
// frame's level (-1: none): the level drops below it only once the word is the hold below last's lower edge
static int CL_PresentStatLevel (const clstatrule_t *r, float word, int last)
{
	double	w, edge;
	int		level;

	if (!isfinite (word))
		return -1;
	w = word < 0 ? 0 : word > 1 ? 1 : (double)word;
	if (r->limit && w >= r->limit / (double)CL_STAT_WHOLE)
		level = r->levels;
	else
	{
		level = (int)floor (w * r->levels);
		if (level > r->levels - 1)
			level = r->levels - 1;
	}
	if (last < 0 || level >= last)
		return level;
	edge = last == r->levels ? r->limit / (double)CL_STAT_WHOLE : last / (double)r->levels;
	return w < edge - r->hold / (double)CL_STAT_WHOLE ? level : last;
}

/*
===============
CL_PresentStatFrame

Works out this frame's level. The last frame's level counts for the hold only while the stat has stayed on with the
same three movement values.
===============
*/
void CL_PresentStatFrame (clpredstat_t *stat)
{
	const int		*values;
	clstatrule_t	r;
	float			word;
	int				floats = 0, last, level = -1;

	values = CL_PresentStatValues (&floats);
	if (values && CL_PresentStatSource (values[KPM_STAT_SOURCE], floats, &r)
		&& CL_PresentStatThresholds (values[KPM_STAT_THRESHOLDS], values[KPM_STAT_IMAGE], &r))
	{
		last = stat->on && !memcmp (values, stat->rule, sizeof(stat->rule)) ? stat->level : -1;
		memcpy (&word, &cl.pred.state.words[r.word], sizeof(word));
		level = CL_PresentStatLevel (&r, word, last);
	}
	memset (stat, 0, sizeof(*stat));
	if (level < 0)
		return;
	stat->on = true;
	stat->level = level;
	memcpy (stat->rule, values, sizeof(stat->rule));
}

/*
===============
CL_PresentStat
===============
*/
qboolean CL_PresentStat (int index, int *value)
{
	const clpredstat_t	*s = &cl.predstat;

	if (!s->on || index != KPM_STAT_INDEX (s->rule[KPM_STAT_SOURCE]))
		return false;
	*value = s->rule[KPM_STAT_IMAGE] + s->level;
	return true;
}
