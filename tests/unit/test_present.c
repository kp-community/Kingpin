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
//
// Partitions: the query (not a module's mode, a demo, PMF_NO_PREDICTION, cl_predict off: none, test_none); the view
// rules and heading (test_view); the velocity (the prediction's with end_seq, else the frame's: test_velocity); every
// effect on (test_all_on); each float signal at both range edges, just past each, not a number and infinite
// (test_signal_edges); local words of another movement type or none at all (test_other_mode); a word of the wrong kind
// or outside the region (test_word_kinds); each voice source: the entity's in and out of the frame, with a player number
// that is not one (test_voice_entity), and a movement value's (test_voice_value); contact bits above num_wheels
// (test_contact); a predicted state that is not all numbers (test_not_finite).
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/client.h"
#include "../../qcommon/movelevel.h"
#include "../../client/cl_present.h"

client_state_t	cl;
centity_t		cl_entities[MAX_EDICTS];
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
	memset (cl_entities, 0, sizeof(cl_entities));
	memset (&fake_view, 0, sizeof(fake_view));
	fake_runs = false;
	fake_predict.value = 1.0f;
	cl_predict = &fake_predict;
	PM_SetType (&cl.frame.playerstate.pmove, PM_MODE_FIRST);
}

// ---- a presentation with every effect, and its local words ----

#define W_TURN		0		// the float words
#define W_SHAKE		1
#define W_FOV		2
#define W_SLIP		3
#define W_PITCH		4		// voice i's pitch is word W_PITCH + 2 i, its volume the next
#define N_FLOATS	12
#define W_CONTACT	12		// the integer word
#define N_INTS		2

static kpm_present_t	entry;

static void set_float (int word, float f)
{
	memcpy (&cl.predlocal.local.words[word], &f, sizeof(f));
}

// a module's mode presented with every effect, each word in range, and the prediction run's words the frame's
static void reset_all (void)
{
	int		i;

	reset ();
	memset (&entry, 0, sizeof(entry));
	entry.mode = PM_MODE_FIRST;
	entry.flags = KPM_PRESENT_ALL;
	entry.yaw_rate_word = W_TURN;
	entry.shake_word = W_SHAKE;
	entry.fov_word = W_FOV;
	entry.slip_word = W_SLIP;
	entry.contact_word = W_CONTACT;
	entry.num_wheels = 2;
	for (i = 0; i < KPM_MAX_VOICES; i++)
	{
		entry.voice[i].sound = i + 1;
		entry.voice[i].pitch_word = W_PITCH + 2 * i;
		entry.voice[i].volume_word = W_PITCH + 2 * i + 1;
		cl.frame.movevalues[i] = 10 + i;
		set_float (W_PITCH + 2 * i, 1);
		set_float (W_PITCH + 2 * i + 1, 0.5f);
	}
	fake_runs = true;
	fake_view.present = &entry;
	cl.predlocal.mode = PM_MODE_FIRST;
	cl.predlocal.local.floats = N_FLOATS;
	cl.predlocal.local.ints = N_INTS;
	set_float (W_TURN, 1);
	set_float (W_SHAKE, 2);
	set_float (W_FOV, 3);
	set_float (W_SLIP, 0.5f);
	cl.predlocal.local.words[W_CONTACT] = 3;
}

// ---- the tests ----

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
	static const kpm_present_t	camera = { 16, KPM_PRESENT_CAMERA };
	clpresent_t					p;
	float						radians = (float)(M_PI / 2);

	reset ();
	fake_runs = true;
	fake_view.rules = KPM_VIEW_ROLL | KPM_VIEW_CHASE_HEADING;
	fake_view.heading_word = 1;
	fake_view.present = &camera;
	memcpy (&cl.pred.state.words[1], &radians, sizeof(radians));
	cl.pred.state.mode = 16;
	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK (p.view == (KPM_VIEW_ROLL | KPM_VIEW_CHASE_HEADING) && fabsf (p.heading - 90) < 1e-4f);
	TEST_CHECK (p.rules == &camera && p.on == KPM_PRESENT_CAMERA);

	radians = 1e37f;					// a number, but not one in degrees
	memcpy (&cl.pred.state.words[1], &radians, sizeof(radians));
	TEST_CHECK (CL_ModulePresent (&p) && p.view == KPM_VIEW_ROLL && p.heading == 0);

	radians = (float)(M_PI / 2);
	memcpy (&cl.pred.state.words[1], &radians, sizeof(radians));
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

// every effect on, with its signal
static void test_all_on (void)
{
	clpresent_t	p;
	int			i;

	reset_all ();
	TEST_CHECK (CL_ModulePresent (&p) && p.rules == &entry);
	TEST_CHECK (p.on == KPM_PRESENT_ALL);
	TEST_CHECK (p.yaw_rate == 1 && p.shake == 2 && p.fov == 3 && p.slip == 0.5f && p.contact == 3);
	for (i = 0; i < KPM_MAX_VOICES; i++)
	{
		TEST_CHECK (p.voice[i].sound == 10 + i && p.voice[i].pitch == 1 && p.voice[i].volume == 0.5f);
		TEST_MSG ("voice %d", i);
	}
	TEST_CHECK (p.voice_entity == 0);
}

// a float signal's range
typedef struct
{
	const char	*name;
	int			flag;
	int			word;
	float		lo, hi;
	size_t		value;			// its offset in clpresent_t
} signal_t;

static const signal_t	signals[] =
{
	{ "turn rate", KPM_PRESENT_LOOK, W_TURN, -KPM_PRESENT_MAX_TURN, KPM_PRESENT_MAX_TURN,
		offsetof (clpresent_t, yaw_rate) },
	{ "shake", KPM_PRESENT_SHAKE, W_SHAKE, 0, KPM_PRESENT_MAX_SHAKE, offsetof (clpresent_t, shake) },
	{ "fov", KPM_PRESENT_FOV_WORD, W_FOV, -KPM_PRESENT_MAX_FOV, KPM_PRESENT_MAX_FOV, offsetof (clpresent_t, fov) },
	{ "slip", KPM_PRESENT_SMOKE, W_SLIP, 0, 1, offsetof (clpresent_t, slip) },
	{ "pitch", KPM_PRESENT_VOICE0, W_PITCH, KPM_PRESENT_MIN_PITCH, KPM_PRESENT_MAX_PITCH,
		offsetof (clpresent_t, voice[0].pitch) },
	{ "volume", KPM_PRESENT_VOICE0, W_PITCH + 1, 0, 1, offsetof (clpresent_t, voice[0].volume) },
};

// the signal s with its word at f: whether its flag is on, and its value then (0 when off)
static qboolean signal_at (const signal_t *s, float f, float *value)
{
	clpresent_t	p;

	reset_all ();
	set_float (s->word, f);
	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK ((p.on | s->flag) == KPM_PRESENT_ALL);		// no other effect goes off
	memcpy (value, (const byte *)&p + s->value, sizeof(*value));
	return (p.on & s->flag) != 0;
}

// each float signal at both edges of its range is on with its value; just past either, not a number or infinite, it is
// off and 0
static void test_signal_edges (void)
{
	const float	bad[] = { NAN, INFINITY, -INFINITY };
	float		v;
	int			i, j;

	for (i = 0; i < (int)(sizeof(signals) / sizeof(signals[0])); i++)
	{
		const signal_t	*s = &signals[i];

		TEST_CASE (s->name);
		TEST_CHECK (signal_at (s, s->lo, &v) && v == s->lo);
		TEST_CHECK (signal_at (s, s->hi, &v) && v == s->hi);
		TEST_CHECK (!signal_at (s, nextafterf (s->lo, -INFINITY), &v) && v == 0);
		TEST_CHECK (!signal_at (s, nextafterf (s->hi, INFINITY), &v) && v == 0);
		for (j = 0; j < 3; j++)
			TEST_CHECK (!signal_at (s, bad[j], &v) && v == 0);
	}
}

// the local words of another movement type, or none (a refused step): the effects that read words are off, the camera
// and the field of view's pair (which read none) stay on
static void test_other_mode (void)
{
	clpresent_t	p;

	reset_all ();
	cl.predlocal.mode = PM_MODE_FIRST + 1;
	TEST_CHECK (CL_ModulePresent (&p) && p.on == (KPM_PRESENT_CAMERA | KPM_PRESENT_FOV));
	TEST_CHECK (p.yaw_rate == 0 && p.shake == 0 && p.fov == 0 && p.slip == 0 && p.contact == 0);
	TEST_CHECK (p.voice[0].sound == 0 && p.voice_entity == 0);

	reset_all ();
	cl.predlocal.local.floats = cl.predlocal.local.ints = 0;
	TEST_CHECK (CL_ModulePresent (&p) && p.on == (KPM_PRESENT_CAMERA | KPM_PRESENT_FOV));
}

// a float word past the floats, or an integer word among them: that effect is off
static void test_word_kinds (void)
{
	clpresent_t	p;

	reset_all ();
	entry.shake_word = N_FLOATS;
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & KPM_PRESENT_SHAKE) && p.shake == 0);
	entry.shake_word = -1;
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & KPM_PRESENT_SHAKE));

	reset_all ();
	entry.contact_word = W_SLIP;
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & KPM_PRESENT_SMOKE) && p.slip == 0 && p.contact == 0);
	entry.contact_word = N_FLOATS + N_INTS;
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & KPM_PRESENT_SMOKE));
}

// a voice of the player entity's loop sound: that sound while the entity is in the frame (and the entity is then
// named), else none (off)
static void test_voice_entity (void)
{
	clpresent_t	p;
	centity_t	*self;

	reset_all ();
	cl.playernum = 3;
	self = &cl_entities[4];
	entry.voice[1].sound = KPM_VOICE_ENTITY;
	cl.frame.serverframe = 100;
	self->serverframe = 100;
	self->current.sound = 42;
	TEST_CHECK (CL_ModulePresent (&p) && (p.on & (KPM_PRESENT_VOICE0 << 1)));
	TEST_CHECK (p.voice[1].sound == 42 && p.voice_entity == 4);

	self->serverframe = 99;				// not in the frame
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 1)) && p.voice_entity == 0);
	TEST_CHECK (p.voice[1].sound == 0 && p.voice[1].pitch == 0 && p.voice[1].volume == 0);
	self->serverframe = 100;
	self->current.sound = 0;			// no loop sound
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 1)) && p.voice_entity == 0);
	self->current.sound = 42;
	cl.playernum = MAX_CLIENTS;			// not a player's number
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 1)) && p.voice_entity == 0);
	cl.playernum = -2;
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 1)) && p.voice_entity == 0);
}

// a voice of a movement value's sound: that sound, or none (off) when the value is 0 or the voice names no value
static void test_voice_value (void)
{
	clpresent_t	p;

	reset_all ();
	entry.voice[2].sound = PM_NUM_VALUES;
	cl.frame.movevalues[PM_NUM_VALUES - 1] = 77;
	TEST_CHECK (CL_ModulePresent (&p) && p.voice[2].sound == 77 && (p.on & (KPM_PRESENT_VOICE0 << 2)));
	cl.frame.movevalues[PM_NUM_VALUES - 1] = 0;		// the game set no sound
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 2)) && p.voice[2].sound == 0);
	entry.voice[2].sound = PM_NUM_VALUES + 1;		// not a value
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 2)));
	entry.voice[2].sound = -1;
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 2)));
}

// the contact bits above num_wheels are dropped; a presentation without wheels has no smoke
static void test_contact (void)
{
	clpresent_t	p;

	reset_all ();
	cl.predlocal.local.words[W_CONTACT] = 0x7FFFFFFE;
	TEST_CHECK (CL_ModulePresent (&p) && (p.on & KPM_PRESENT_SMOKE) && p.contact == 2);
	entry.num_wheels = KPM_MAX_WHEELS;
	cl.predlocal.local.words[W_CONTACT] = -1;
	TEST_CHECK (CL_ModulePresent (&p) && p.contact == (1 << KPM_MAX_WHEELS) - 1);
	entry.num_wheels = 0;
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & KPM_PRESENT_SMOKE) && p.contact == 0);
}

// a predicted state the scene starts from that is not all numbers turns the scene's effects off for the frame (the
// camera falls back to the classic one); the voices stay
static void test_not_finite (void)
{
	const int	scene = KPM_PRESENT_CAMERA | KPM_PRESENT_FOV | KPM_PRESENT_FOV_WORD | KPM_PRESENT_SHAKE
					| KPM_PRESENT_LOOK | KPM_PRESENT_SMOKE;
	float		*fields[] = { cl.pred.view_vec, cl.pred.origin, cl.pred.error, cl.pred.angles, cl.pred.velocity };
	clpresent_t	p;
	int			i;

	for (i = 0; i < (int)(sizeof(fields) / sizeof(fields[0])); i++)
	{
		reset_all ();
		cl.pred.end_seq = 1;
		fields[i][i % 3] = NAN;
		TEST_CHECK (CL_ModulePresent (&p) && p.on == (KPM_PRESENT_ALL & ~scene));
		TEST_MSG ("field %d", i);
	}
	reset_all ();
	cl.pred.step = INFINITY;
	TEST_CHECK (CL_ModulePresent (&p) && p.on == (KPM_PRESENT_ALL & ~scene));
}

TEST_LIST = {
	{ "none", test_none },
	{ "view", test_view },
	{ "velocity", test_velocity },
	{ "all_on", test_all_on },
	{ "signal_edges", test_signal_edges },
	{ "other_mode", test_other_mode },
	{ "word_kinds", test_word_kinds },
	{ "voice_entity", test_voice_entity },
	{ "voice_value", test_voice_value },
	{ "contact", test_contact },
	{ "not_finite", test_not_finite },
	{ NULL, NULL }
};
