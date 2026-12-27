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

// the heading in the predicted record's float word word, in degrees; false when the record is another movement type's
// than the frame's, or the word is not a number
static qboolean CL_PresentHeading (int word, float *heading)
{
	float	radians;

	// the word is a float word of the record (checked at load), which every step leaves finite
	memcpy (&radians, &cl.pred.state.words[word], sizeof(radians));
	if (cl.pred.state.mode != cl.frame.playerstate.pmove.pm_type || !isfinite (radians))
		return false;
	*heading = radians * (180.0 / M_PI);
	return true;
}

// the player's velocity: the prediction's for the last sent command while one ran, else the frame's
static void CL_PresentVelocity (vec3_t velocity)
{
	int		i;

	for (i = 0; i < 3; i++)
		velocity[i] = cl.pred.end_seq ? cl.pred.velocity[i] : cl.frame.pmw.velocity[i] * 0.125f;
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
	// the signals and the voices are not read yet: every effect is off
	return true;
}
