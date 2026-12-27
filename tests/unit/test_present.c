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
// unit tests of the frame's presentation of the client's own player in a movement module's mode (client/cl_present.c),
// with a fake movelevel: the module's view and presentation are what the test sets
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/client.h"
#include "../../qcommon/movelevel.h"
#include "../../client/cl_present.h"

client_state_t	cl;
cvar_t			*cl_predict;

static cvar_t			fake_predict;		// cl_predict
static qboolean			fake_runs;			// the client predicts the frame's movement type in a module
static movecode_view_t	fake_view;			// that module's view and presentation for it

// ---- the movelevel cl_present.c calls ----

qboolean Movelevel_ClientModuleView (qboolean predict, int pm_type, movecode_view_t *view)
{
	(void)pm_type;
	if (!predict || !fake_runs)
	{
		memset (view, 0, sizeof(*view));
		return false;
	}
	*view = fake_view;
	return true;
}

// a frame of movement type PM_MODE_FIRST (16) with no module, predicted, and no prediction run yet
static void reset (void)
{
	memset (&cl, 0, sizeof(cl));
	memset (&fake_view, 0, sizeof(fake_view));
	fake_runs = false;
	fake_predict.value = 1.0f;
	cl_predict = &fake_predict;
	PM_SetType (&cl.frame.playerstate.pmove, PM_MODE_FIRST);
}

// not a module's mode, a demo or PMF_NO_PREDICTION: false, and everything 0
static void test_none (void)
{
	clpresent_t	p;

	reset ();
	memset (&p, 0xFF, sizeof(p));
	TEST_CHECK (!CL_ModulePresent (&p));
	TEST_CHECK (!p.view && !p.rules && !p.on && !p.voice_entity && p.velocity[0] == 0);

	fake_runs = true;
	cl.attractloop = true;
	TEST_CHECK (!CL_ModulePresent (&p));
	cl.attractloop = false;
	cl.frame.playerstate.pmove.pm_flags = PMF_NO_PREDICTION;
	TEST_CHECK (!CL_ModulePresent (&p));
	cl.frame.playerstate.pmove.pm_flags = 0;
	fake_predict.value = 0;
	TEST_CHECK (!CL_ModulePresent (&p));
}

// the view rules and the heading, from the predicted record while it is the frame's movement type
static void test_view (void)
{
	static const kpm_present_t	entry = { 16, KPM_PRESENT_CAMERA };
	clpresent_t					p;
	float						radians = (float)(M_PI / 2);

	reset ();
	fake_runs = true;
	fake_view.rules = KPM_VIEW_ROLL | KPM_VIEW_CHASE_HEADING;
	fake_view.heading_word = 1;
	fake_view.present = &entry;
	memcpy (&cl.pred.state.words[1], &radians, sizeof(radians));
	cl.pred.state.mode = 16;
	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK (p.view == (KPM_VIEW_ROLL | KPM_VIEW_CHASE_HEADING) && fabsf (p.heading - 90) < 1e-4f);
	TEST_CHECK (p.rules == &entry && !p.on);

	cl.pred.state.mode = 17;			// the record is another movement type's: no heading
	TEST_CHECK (CL_ModulePresent (&p) && p.view == KPM_VIEW_ROLL && p.heading == 0);
}

// the velocity: the prediction's for the last sent command while one ran, else the frame's
static void test_velocity (void)
{
	clpresent_t	p;

	reset ();
	fake_runs = true;
	cl.frame.pmw.velocity[0] = 800;
	cl.frame.pmw.velocity[2] = -8;
	TEST_CHECK (CL_ModulePresent (&p) && p.velocity[0] == 100 && p.velocity[1] == 0 && p.velocity[2] == -1);
	cl.pred.end_seq = 5;
	cl.pred.velocity[1] = 250;
	TEST_CHECK (CL_ModulePresent (&p) && p.velocity[0] == 0 && p.velocity[1] == 250 && p.velocity[2] == 0);
}

TEST_LIST = {
	{ "none", test_none },
	{ "view", test_view },
	{ "velocity", test_velocity },
	{ NULL, NULL }
};
