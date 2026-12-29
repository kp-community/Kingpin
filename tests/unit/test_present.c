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
// that is not one (test_voice_entity), a movement value's, a source that is none and the sound list's with no list
// (test_voice_value); contact bits above num_wheels (test_contact); a predicted state that is not all numbers
// (test_not_finite); the stat never among the effects on (test_all_on).
//
// A voice of the sound list (test_voice_list): the first entry and the last, a name at index 5, the entry word -1 and
// num_sounds, a float word, a word outside the region and another movement type's words (off), on voice 7, no list
// read without a presentation. Its name in the level's sound table (test_list_names): a name not there (silent, one
// developer line, no search again in the same server frame, one search and no line in the next), found once the table
// gains it (the next server frame), found at its new index once the table moves it; one table read per list voice on a
// frame with nothing changed, two names not there each looked for in the next server frame (test_list_reads); the
// lookups forgotten for another list (test_list_cleared: another sounds pointer, another cl.servercount).
//
// The predicted stat (CL_PresentStatFrame, CL_PresentStat): the pack macros (test_stat_pack); one table of the record
// word's bits, the last frame's level and the three movement values against the level or the server's stat
// (test_stat_rule: the mapping at each floor edge, the word held to 0 to 1, not a number or infinite; the limit at and
// just under it; the hold rising, held, dropped, from the limit picture; every number at both edges of its range; all
// zeros); the hold dropped by a change of any of the three values or by a frame that showed the server's stat
// (test_stat_hold); the server's stat for a demo, PMF_NO_PREDICTION, cl_predict off, no module, a record of another
// movement type, an entry without the flag or none (test_stat_off); any other stat left as the server's
// (test_stat_other).
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/client.h"
#include "../../qcommon/movelevel.h"
#include "../../client/cl_present.h"

client_state_t	cl;
centity_t		cl_entities[MAX_EDICTS];
cvar_t			*cl_predict;

#define FAKE_SOUNDS		16

static cvar_t			fake_predict;		// cl_predict
static qboolean			fake_runs;			// the client predicts the frame's movement type in a module
static movecode_view_t	fake_view;			// that module's view and presentation for it
static const char		*fake_sounds[FAKE_SOUNDS];	// the level's sound table (NULL: an empty name)
static int				fake_num_sounds;	// its entries
static int				fake_name_reads;	// the calls of CL_TableName and CL_TableSize
static int				fake_size_reads;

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

// ---- the level's tables cl_present.c reads (cl_tables.c): the sound table, fake_sounds ----

const char *CL_TableName (restable_t t, int index)
{
	fake_name_reads++;
	TEST_CHECK (t == RT_SOUNDS);
	if (index < 0 || index >= fake_num_sounds || !fake_sounds[index])
		return "";
	return fake_sounds[index];
}

int CL_TableSize (restable_t t)
{
	fake_size_reads++;
	TEST_CHECK (t == RT_SOUNDS);
	return fake_num_sounds;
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
#define N_FLOATS	(W_PITCH + 2 * KPM_MAX_VOICES)
#define W_CONTACT	N_FLOATS	// the integer words
#define W_ENTRY		(N_FLOATS + 1)		// a list voice's entry, and a second one's
#define W_ENTRY2	(N_FLOATS + 2)
#define N_INTS		4
#define EFFECTS		(KPM_PRESENT_ALL & ~KPM_PRESENT_STAT)	// the scene's and the sound's: the stat is the layout's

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
	entry.flags = EFFECTS;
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

// every effect on, with its signal; the stat, which the layout reads, is never among them
static void test_all_on (void)
{
	clpresent_t	p;
	int			i;

	reset_all ();
	entry.flags = KPM_PRESENT_ALL;
	TEST_CHECK (CL_ModulePresent (&p) && p.rules == &entry);
	TEST_CHECK (p.on == EFFECTS);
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
	TEST_CHECK ((p.on | s->flag) == EFFECTS);		// no other effect goes off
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

// the local words of another movement type, or none (a refused step): the effects that read words are off, the camera,
// its turn to the aim and the field of view's pair (which read none) stay on
static void test_other_mode (void)
{
	clpresent_t	p;

	reset_all ();
	cl.predlocal.mode = PM_MODE_FIRST + 1;
	TEST_CHECK (CL_ModulePresent (&p) && p.on == (KPM_PRESENT_CAMERA | KPM_PRESENT_FOV | KPM_PRESENT_AIM));
	TEST_CHECK (p.yaw_rate == 0 && p.shake == 0 && p.fov == 0 && p.slip == 0 && p.contact == 0);
	TEST_CHECK (p.voice[0].sound == 0 && p.voice_entity == 0);

	reset_all ();
	cl.predlocal.local.floats = cl.predlocal.local.ints = 0;
	TEST_CHECK (CL_ModulePresent (&p) && p.on == (KPM_PRESENT_CAMERA | KPM_PRESENT_FOV | KPM_PRESENT_AIM));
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
	entry.voice[2].sound = -2;						// no source
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 2)));
	entry.voice[2].sound = KPM_VOICE_LIST;			// the sound list's, with no list
	entry.voice[2].sound_word = W_ENTRY;
	TEST_CHECK (CL_ModulePresent (&p) && !(p.on & (KPM_PRESENT_VOICE0 << 2)) && p.voice[2].sound == 0);
}

// ---- the voices of the sound list ----

#define N_LIST		4

static const kpm_sound_t	sound_list[N_LIST] = { { "car/idle.wav" }, { "car/low.wav" }, { "car/mid.wav" },
	{ "car/high.wav" } };

// the same names at another address: a view of another module
static const kpm_sound_t	sound_list2[N_LIST] = { { "car/idle.wav" }, { "car/low.wav" }, { "car/mid.wav" },
	{ "car/high.wav" } };

// every effect on, voice 0 of the sound list's entry 0 (word W_ENTRY), in server frame 100 of a level not seen before,
// whose sound table holds the list's entries 0, 1 and 3 at 2, 5 and 6 and not entry 2
static void reset_list (void)
{
	static int	level;
	int			i;

	reset_all ();
	entry.voice[0].sound = KPM_VOICE_LIST;
	entry.voice[0].sound_word = W_ENTRY;
	cl.predlocal.local.words[W_ENTRY] = 0;
	fake_view.sounds = sound_list;
	fake_view.num_sounds = N_LIST;
	for (i = 0; i < FAKE_SOUNDS; i++)
		fake_sounds[i] = NULL;
	fake_sounds[1] = "misc/step.wav";
	fake_sounds[2] = sound_list[0].name;
	fake_sounds[5] = sound_list[1].name;
	fake_sounds[6] = sound_list[3].name;
	fake_num_sounds = 8;
	cl.servercount = ++level;			// the lookups of an earlier test are forgotten
	cl.frame.serverframe = 100;
	fake_log[0] = 0;
	fake_name_reads = fake_size_reads = 0;
}

// one frame: the sound voice plays, 0 when it is off
static int list_sound (int voice)
{
	clpresent_t	p;

	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK (!(p.on & (KPM_PRESENT_VOICE0 << voice)) == !p.voice[voice].sound);
	return p.voice[voice].sound;
}

// one frame of voice 0 on entry: its sound
static int list_entry (int32_t entry_word)
{
	cl.predlocal.local.words[W_ENTRY] = entry_word;
	return list_sound (0);
}

// the developer lines that said a list name was not in the level
static int said (void)
{
	const char	*s;
	int			n = 0;

	for (s = strstr (fake_log, "voice sound "); s; s = strstr (s + 1, "voice sound "))
		n++;
	return n;
}

// the entry word picks the list's name and the voice plays its index in the level's table; an entry outside the list, a
// word that is not an integer word of the region, or another movement type's words: off
static void test_voice_list (void)
{
	clpresent_t	p;

	reset_list ();
	TEST_CHECK (list_entry (0) == 2);
	TEST_CHECK (list_entry (N_LIST - 1) == 6);
	TEST_CHECK (list_entry (1) == 5);
	TEST_CHECK (list_entry (-1) == 0);
	TEST_CHECK (list_entry (N_LIST) == 0);
	TEST_CHECK (list_entry (INT32_MIN) == 0);
	TEST_CHECK (said () == 0);

	cl.predlocal.local.words[W_ENTRY] = 1;
	entry.voice[0].sound_word = W_SLIP;				// a float word
	TEST_CHECK (list_sound (0) == 0);
	entry.voice[0].sound_word = N_FLOATS + N_INTS;	// outside the region
	TEST_CHECK (list_sound (0) == 0);
	entry.voice[0].sound_word = W_ENTRY;
	cl.predlocal.mode = PM_MODE_FIRST + 1;			// another movement type's words
	TEST_CHECK (list_sound (0) == 0);
	cl.predlocal.mode = PM_MODE_FIRST;
	TEST_CHECK (list_sound (0) == 5);

	entry.voice[7].sound = KPM_VOICE_LIST;			// the last voice
	entry.voice[7].sound_word = W_ENTRY2;
	cl.predlocal.local.words[W_ENTRY2] = N_LIST - 1;
	TEST_CHECK (CL_ModulePresent (&p) && p.on == EFFECTS);
	TEST_CHECK (p.voice[7].sound == 6 && p.voice[7].pitch == 1 && p.voice[7].volume == 0.5f && p.voice[0].sound == 5);

	reset_list ();									// no presentation: no list read
	fake_view.present = NULL;
	TEST_CHECK (CL_ModulePresent (&p) && p.on == 0 && p.rules == NULL);
	TEST_CHECK (fake_name_reads == 0 && fake_size_reads == 0);
}

// a name the level's table does not hold: silent, said once, looked for again at most once a server frame; found once
// the table gains it, and at its new place once the table moves it
static void test_list_names (void)
{
	reset_list ();
	TEST_CHECK (list_entry (2) == 0 && said () == 1 && fake_name_reads > 0);
	fake_name_reads = fake_size_reads = 0;
	TEST_CHECK (list_entry (2) == 0 && said () == 1);		// the same server frame: not looked for
	TEST_CHECK (fake_name_reads == 0 && fake_size_reads == 0);
	cl.frame.serverframe = 101;
	TEST_CHECK (list_entry (2) == 0 && said () == 1);		// the next: looked for once, not said
	TEST_CHECK (fake_name_reads == fake_num_sounds - 1 && fake_size_reads == 1);
	fake_name_reads = fake_size_reads = 0;
	TEST_CHECK (list_entry (2) == 0 && fake_name_reads == 0 && fake_size_reads == 0);

	fake_sounds[7] = sound_list[2].name;				// registered later
	TEST_CHECK (list_entry (2) == 0);
	cl.frame.serverframe = 102;
	TEST_CHECK (list_entry (2) == 7 && said () == 1);

	TEST_CHECK (list_entry (1) == 5);
	fake_sounds[5] = "misc/other.wav";					// the table moves entry 1's name to 9
	fake_sounds[9] = sound_list[1].name;
	fake_num_sounds = 10;
	cl.frame.serverframe = 103;
	TEST_CHECK (list_entry (1) == 9 && said () == 1);
}

// two list voices: a frame with nothing changed reads the table once for each; two names not there are each looked for
// in the next server frame
static void test_list_reads (void)
{
	reset_list ();										// nothing changed
	entry.voice[7].sound = KPM_VOICE_LIST;
	entry.voice[7].sound_word = W_ENTRY2;
	cl.predlocal.local.words[W_ENTRY2] = N_LIST - 1;
	TEST_CHECK (list_sound (0) == 2 && list_sound (7) == 6);
	fake_name_reads = fake_size_reads = 0;
	cl.frame.serverframe = 101;
	TEST_CHECK (list_sound (0) == 2);
	TEST_CHECK (fake_name_reads == 2 && fake_size_reads == 0);
	TEST_MSG ("name reads %d, size reads %d", fake_name_reads, fake_size_reads);

	reset_list ();										// two names not there: each looked for in the next frame
	fake_sounds[6] = NULL;
	entry.voice[7].sound = KPM_VOICE_LIST;
	entry.voice[7].sound_word = W_ENTRY2;
	cl.predlocal.local.words[W_ENTRY] = 2;
	cl.predlocal.local.words[W_ENTRY2] = N_LIST - 1;
	TEST_CHECK (list_sound (0) == 0 && list_sound (7) == 0 && said () == 2);
	fake_sounds[3] = sound_list[2].name;
	fake_sounds[4] = sound_list[3].name;
	cl.frame.serverframe = 101;
	TEST_CHECK (list_sound (0) == 3 && list_sound (7) == 4 && said () == 2);
}

// another module's list or another level forgets the lookups: a name not found is looked for and said again in the
// same server frame
static void test_list_cleared (void)
{
	reset_list ();
	TEST_CHECK (list_entry (2) == 0 && said () == 1);
	fake_view.sounds = sound_list2;						// another sounds pointer
	fake_name_reads = 0;
	TEST_CHECK (list_entry (2) == 0 && said () == 2 && fake_name_reads > 0);
	TEST_CHECK (list_entry (0) == 2);
	cl.servercount++;									// another level
	fake_name_reads = 0;
	TEST_CHECK (list_entry (2) == 0 && said () == 3 && fake_name_reads > 0);
	TEST_CHECK (list_entry (3) == 6);
}

// the contact bits above num_wheels are dropped
static void test_contact (void)
{
	clpresent_t	p;

	reset_all ();
	cl.predlocal.local.words[W_CONTACT] = 0x7FFFFFFE;
	TEST_CHECK (CL_ModulePresent (&p) && (p.on & KPM_PRESENT_SMOKE) && p.contact == 2);
	entry.num_wheels = KPM_MAX_WHEELS;
	cl.predlocal.local.words[W_CONTACT] = -1;
	TEST_CHECK (CL_ModulePresent (&p) && p.contact == (1 << KPM_MAX_WHEELS) - 1);
}

// a predicted state the scene starts from that is not all numbers turns the scene's effects off for the frame (the
// camera falls back to the classic one); the voices stay
static void test_not_finite (void)
{
	const int	scene = KPM_PRESENT_CAMERA | KPM_PRESENT_FOV | KPM_PRESENT_FOV_WORD | KPM_PRESENT_SHAKE
					| KPM_PRESENT_LOOK | KPM_PRESENT_SMOKE | KPM_PRESENT_AIM;
	float		*fields[] = { cl.pred.view_vec, cl.pred.origin, cl.pred.error, cl.pred.angles, cl.pred.velocity };
	clpresent_t	p;
	int			i;

	for (i = 0; i < (int)(sizeof(fields) / sizeof(fields[0])); i++)
	{
		reset_all ();
		cl.pred.end_seq = 1;
		fields[i][i % 3] = NAN;
		TEST_CHECK (CL_ModulePresent (&p) && p.on == (EFFECTS & ~scene));
		TEST_MSG ("field %d", i);
	}
	reset_all ();
	cl.pred.step = INFINITY;
	TEST_CHECK (CL_ModulePresent (&p) && p.on == (EFFECTS & ~scene));
}

// ---- the predicted stat ----

#define V_STAT		6		// the entry's stat_value: the stat's numbers are movement values 6 to 8
#define S_FLOATS	27		// the declaration's float words of the record (the race bike's grip is word 26)
#define S_IMAGES	1024	// the level's images, unless a row says otherwise

#define SOURCE(stat, word, levels)	KPM_STAT_PACK_SOURCE (stat, word, levels)
#define THRESHOLDS(limit, hold)			KPM_STAT_PACK_THRESHOLDS (limit, hold)

// a module's mode whose presentation is the stat alone, with the predicted record the mode's
static void reset_stat (void)
{
	reset ();
	memset (&entry, 0, sizeof(entry));
	entry.mode = PM_MODE_FIRST;
	entry.flags = KPM_PRESENT_STAT;
	entry.stat_value = V_STAT;
	fake_runs = true;
	fake_view.present = &entry;
	fake_view.state_floats = S_FLOATS;
	cl.pred.state.mode = PM_MODE_FIRST;
	cl.num_images = S_IMAGES;
}

// the three movement values, and the record's word that the first names set to the bits word
static void set_stat (int32_t source, int32_t thresholds, int32_t image, uint32_t word)
{
	cl.frame.movevalues[V_STAT + KPM_STAT_SOURCE] = source;
	cl.frame.movevalues[V_STAT + KPM_STAT_THRESHOLDS] = thresholds;
	cl.frame.movevalues[V_STAT + KPM_STAT_IMAGE] = image;
	if (KPM_STAT_WORD (source) < PM_STATE_WORDS)
		memcpy (&cl.pred.state.words[KPM_STAT_WORD (source)], &word, sizeof(word));
}

// one frame with the word's bits; the level it shows, -1 for the server's stat
static int stat_frame (uint32_t word)
{
	memcpy (&cl.pred.state.words[KPM_STAT_WORD (cl.frame.movevalues[V_STAT + KPM_STAT_SOURCE])], &word, sizeof(word));
	CL_PresentStatFrame (&cl.predstat);
	return cl.predstat.on ? cl.predstat.level : -1;
}

// the pack macros put each number in its bits, and the readers take them out
static void test_stat_pack (void)
{
	int32_t	source = KPM_STAT_PACK_SOURCE (31, 63, 64), thresholds = KPM_STAT_PACK_THRESHOLDS (1000, 15);

	TEST_CHECK (source == 0x00403F1F && thresholds == 0x000F03E8);
	TEST_CHECK (KPM_STAT_INDEX (source) == 31 && KPM_STAT_WORD (source) == 63 && KPM_STAT_LEVELS (source) == 64
		&& KPM_STAT_RESERVED (source) == 0);
	TEST_CHECK (KPM_STAT_LIMIT (thresholds) == 1000 && KPM_STAT_HOLD (thresholds) == 15);
	TEST_CHECK (KPM_STAT_RESERVED (-1) == 255 && KPM_STAT_HOLD (-1) == 65535 && KPM_STAT_LIMIT (-1) == 65535);
}

// a frame of the stat: the record word's bits, the last frame's level (-1: none), the three movement values and the
// level's images (0: S_IMAGES); the level shown, or -1 for the server's stat. The same rows check the game's rule
// (kp-sdk's test_meter.c), which takes the numbers but not the images
typedef struct
{
	uint32_t	word;
	int			last;
	int32_t		source, thresholds, image;
	int			images;
	int			level;
} statrow_t;

#define F_0			0x00000000u		// the words: 0
#define F_N0		0x80000000u		// -0
#define F_MIN		0x00000001u		// the least float above 0
#define F_1_64		0x3C800000u		// 1/64, and the float below it
#define F_1_64_B	0x3C7FFFFFu
#define F_1_1024	0x3A800000u		// 1/1024, below the limit 1/1000
#define F_1_512		0x3B000000u		// 1/512, above it
#define F_25		0x3E800000u		// 0.25 and the float below
#define F_25_B		0x3E7FFFFFu
#define F_375		0x3EC00000u		// 0.375 and the float below
#define F_375_B		0x3EBFFFFFu
#define F_484		0x3EF80000u		// 0.484375 (31/64)
#define F_492		0x3EFC0000u		// 0.4921875 (63/128)
#define F_5			0x3F000000u		// 0.5 and the float below
#define F_5_B		0x3EFFFFFFu
#define F_625		0x3F200000u		// 0.625 and the float below
#define F_625_B		0x3F1FFFFFu
#define F_75		0x3F400000u		// 0.75 and the float below
#define F_75_B		0x3F3FFFFFu
#define F_95_B		0x3F733333u		// 0.95f, just below 0.95
#define F_95		0x3F733334u		// the float above it, the first at or above 0.95
#define F_1			0x3F800000u		// 1 and the float below
#define F_1_B		0x3F7FFFFFu
#define F_15		0x3FC00000u		// 1.5
#define F_2			0x40000000u		// 2
#define F_M5		0xBF000000u		// -0.5
#define F_INF		0x7F800000u		// infinity, its negative, not a number
#define F_MINF		0xFF800000u
#define F_NAN		0x7FC00000u

#define L4			SOURCE (15, 12, 4)		// stat 15, word 12, 4 levels
#define L10			SOURCE (15, 12, 10)
#define L64			SOURCE (15, 12, 64)
#define L1			SOURCE (15, 12, 1)
#define BIKE		SOURCE (15, 26, 10)		// the race bike's grip, word 26

static const statrow_t	stat_rows[] =
{
	// the mapping, 4 levels, no limit: floor (w * 4) held to 3, w held to 0 to 1; not a number or infinite: the
	// server's stat
	{ F_0, -1, L4, THRESHOLDS (0, 0), 100, 0, 0 },
	{ F_N0, -1, L4, THRESHOLDS (0, 0), 100, 0, 0 },
	{ F_MIN, -1, L4, THRESHOLDS (0, 0), 100, 0, 0 },
	{ F_25_B, -1, L4, THRESHOLDS (0, 0), 100, 0, 0 },
	{ F_25, -1, L4, THRESHOLDS (0, 0), 100, 0, 1 },
	{ F_5_B, -1, L4, THRESHOLDS (0, 0), 100, 0, 1 },
	{ F_5, -1, L4, THRESHOLDS (0, 0), 100, 0, 2 },
	{ F_75, -1, L4, THRESHOLDS (0, 0), 100, 0, 3 },
	{ F_1, -1, L4, THRESHOLDS (0, 0), 100, 0, 3 },
	{ F_15, -1, L4, THRESHOLDS (0, 0), 100, 0, 3 },
	{ F_M5, -1, L4, THRESHOLDS (0, 0), 100, 0, 0 },
	{ F_INF, -1, L4, THRESHOLDS (0, 0), 100, 0, -1 },
	{ F_MINF, -1, L4, THRESHOLDS (0, 0), 100, 0, -1 },
	{ F_NAN, -1, L4, THRESHOLDS (0, 0), 100, 0, -1 },
	{ F_1_64_B, -1, L64, THRESHOLDS (0, 0), 100, 0, 0 },
	{ F_1_64, -1, L64, THRESHOLDS (0, 0), 100, 0, 1 },
	{ F_1_B, -1, L64, THRESHOLDS (0, 0), 100, 0, 63 },
	{ F_1, -1, L1, THRESHOLDS (0, 0), 100, 0, 0 },
	// the limit picture (level 4) from the limit: 0.75, 1 (the whole word), 1/1000; the race bike's 950
	{ F_75_B, -1, L4, THRESHOLDS (750, 0), 100, 0, 2 },
	{ F_75, -1, L4, THRESHOLDS (750, 0), 100, 0, 4 },
	{ F_1, -1, L4, THRESHOLDS (750, 0), 100, 0, 4 },
	{ F_2, -1, L4, THRESHOLDS (750, 0), 100, 0, 4 },
	{ F_1_B, -1, L4, THRESHOLDS (1000, 0), 100, 0, 3 },
	{ F_1, -1, L4, THRESHOLDS (1000, 0), 100, 0, 4 },
	{ F_1_1024, -1, L4, THRESHOLDS (1, 0), 100, 0, 0 },
	{ F_1_512, -1, L4, THRESHOLDS (1, 0), 100, 0, 4 },
	{ F_95_B, -1, BIKE, THRESHOLDS (950, 15), 100, 0, 9 },
	{ F_95, -1, BIKE, THRESHOLDS (950, 15), 100, 0, 10 },
	{ F_5, -1, BIKE, THRESHOLDS (950, 15), 100, 0, 5 },
	// the hold, 0.125 with 4 levels: a level below last only below last / 4 - 0.125; rising at once
	{ F_375, 2, L4, THRESHOLDS (0, 125), 100, 0, 2 },
	{ F_375_B, 2, L4, THRESHOLDS (0, 125), 100, 0, 1 },
	{ F_25, 2, L4, THRESHOLDS (0, 125), 100, 0, 1 },
	{ F_0, 2, L4, THRESHOLDS (0, 125), 100, 0, 0 },
	{ F_M5, 2, L4, THRESHOLDS (0, 125), 100, 0, 0 },
	{ F_NAN, 2, L4, THRESHOLDS (0, 125), 100, 0, -1 },
	{ F_625, 3, L4, THRESHOLDS (0, 125), 100, 0, 3 },
	{ F_625_B, 3, L4, THRESHOLDS (0, 125), 100, 0, 2 },
	{ F_1, 3, L4, THRESHOLDS (0, 125), 100, 0, 3 },
	{ F_75, 1, L4, THRESHOLDS (0, 125), 100, 0, 3 },
	{ F_5_B, -1, L4, THRESHOLDS (0, 125), 100, 0, 1 },
	{ F_5_B, 2, L4, THRESHOLDS (0, 0), 100, 0, 1 },		// no hold
	{ F_5, 2, L4, THRESHOLDS (0, 0), 100, 0, 2 },
	{ F_492, 5, L10, THRESHOLDS (0, 15), 100, 0, 5 },		// 0.015 with 10 levels: below 0.485
	{ F_484, 5, L10, THRESHOLDS (0, 15), 100, 0, 4 },
	// the hold from the limit picture: below 0.75 - 0.125; rising to it at once
	{ F_75_B, 4, L4, THRESHOLDS (750, 125), 100, 0, 4 },
	{ F_625, 4, L4, THRESHOLDS (750, 125), 100, 0, 4 },
	{ F_625_B, 4, L4, THRESHOLDS (750, 125), 100, 0, 2 },
	{ F_75, 2, L4, THRESHOLDS (750, 125), 100, 0, 4 },
	{ F_75, 3, L4, THRESHOLDS (750, 125), 100, 0, 4 },
	// each number at both edges of its range (w 0.5)
	{ F_5, -1, SOURCE (7, 12, 4), THRESHOLDS (0, 0), 100, 0, -1 },		// the stat: 8 to 31
	{ F_5, -1, SOURCE (8, 12, 4), THRESHOLDS (0, 0), 100, 0, 2 },
	{ F_5, -1, SOURCE (31, 12, 4), THRESHOLDS (0, 0), 100, 0, 2 },
	{ F_5, -1, SOURCE (32, 12, 4), THRESHOLDS (0, 0), 100, 0, -1 },
	{ F_5, -1, SOURCE (15, S_FLOATS - 1, 4), THRESHOLDS (0, 0), 100, 0, 2 },	// the word: below state_floats
	{ F_5, -1, SOURCE (15, S_FLOATS, 4), THRESHOLDS (0, 0), 100, 0, -1 },
	{ F_5, -1, SOURCE (15, 12, 0), THRESHOLDS (0, 0), 100, 0, -1 },		// the levels: 1 to 64
	{ F_5, -1, SOURCE (15, 12, 1), THRESHOLDS (0, 0), 100, 0, 0 },
	{ F_5, -1, SOURCE (15, 12, 64), THRESHOLDS (0, 0), 100, 0, 32 },
	{ F_5, -1, SOURCE (15, 12, 65), THRESHOLDS (0, 0), 100, 0, -1 },
	{ F_5, -1, L4 | 1 << 24, THRESHOLDS (0, 0), 100, 0, -1 },			// bits 24 to 31: 0
	{ F_5, -1, -1, THRESHOLDS (0, 0), 100, 0, -1 },
	{ F_5, -1, L4, THRESHOLDS (1000, 0), 100, 0, 2 },					// the limit: 0, or 1 to 1000
	{ F_5, -1, L4, THRESHOLDS (1001, 0), 100, 0, -1 },
	{ F_5, -1, L4, THRESHOLDS (65535, 0), 100, 0, -1 },
	{ F_5, -1, SOURCE (15, 12, 27), THRESHOLDS (0, 37), 100, 0, 13 },		// the hold: hold * levels below 1000
	{ F_5, -1, SOURCE (15, 12, 25), THRESHOLDS (0, 40), 100, 0, -1 },
	{ F_5, -1, L1, THRESHOLDS (100, 99), 100, 0, 1 },					// and below the limit
	{ F_5, -1, L1, THRESHOLDS (100, 100), 100, 0, -1 },
	{ F_5, -1, L4, (int32_t)0xFFFF0000u, 100, 0, -1 },			// hold 65535
	{ F_5, -1, L4, THRESHOLDS (0, 0), 0, 0, -1 },						// the image: 1 or more
	{ F_5, -1, L4, THRESHOLDS (0, 0), -1, 0, -1 },
	{ F_5, -1, L4, THRESHOLDS (0, 0), INT32_MIN, 0, -1 },
	{ F_5, -1, L4, THRESHOLDS (0, 0), 1, 0, 2 },
	{ F_5, -1, L4, THRESHOLDS (0, 0), 96, 100, 2 },						// the top picture below the images
	{ F_5, -1, L4, THRESHOLDS (0, 0), 97, 100, -1 },
	{ F_5, -1, L4, THRESHOLDS (750, 0), 95, 100, 2 },					// a limit's picture is the top one
	{ F_5, -1, L4, THRESHOLDS (750, 0), 96, 100, -1 },
	{ F_5, -1, L1, THRESHOLDS (0, 0), 32767, 40000, 0 },					// and at most 32767
	{ F_5, -1, L1, THRESHOLDS (0, 0), 32768, 40000, -1 },
	{ F_5, -1, L1, THRESHOLDS (1000, 0), 32766, 40000, 0 },
	{ F_5, -1, L1, THRESHOLDS (1000, 0), 32767, 40000, -1 },
	{ F_5, -1, L1, THRESHOLDS (0, 0), 65537, 100000, -1 },				// not 1 in 16 bits
	{ F_5, -1, L1, THRESHOLDS (0, 0), INT32_MAX, 100000, -1 },
	{ F_5, -1, 0, 0, 0, 0, -1 },									// all 0: none
};

#undef L4
#undef L10
#undef L64
#undef L1
#undef BIKE

// each row of stat_rows: the level it shows and image + level for its stat, or the server's stat (no value) for it
static void test_stat_rule (void)
{
	int		i, value, index;

	for (i = 0; i < (int)(sizeof(stat_rows) / sizeof(stat_rows[0])); i++)
	{
		const statrow_t	*row = &stat_rows[i];

		reset_stat ();
		cl.num_images = row->images ? row->images : S_IMAGES;
		set_stat (row->source, row->thresholds, row->image, row->word);
		if (row->last >= 0)
		{	// last frame's level from the same values
			cl.predstat.on = true;
			cl.predstat.level = row->last;
			memcpy (cl.predstat.rule, &cl.frame.movevalues[V_STAT], sizeof(cl.predstat.rule));
		}
		CL_PresentStatFrame (&cl.predstat);
		index = KPM_STAT_INDEX (row->source);
		value = -12345;
		TEST_CASE_ ("row %d: word %08x, last %d, values %08x %08x %d, images %d", i, (unsigned)row->word, row->last,
			(unsigned)row->source, (unsigned)row->thresholds, row->image, row->images);
		if (row->level < 0)
			TEST_CHECK (!cl.predstat.on && !CL_PresentStat (index, &value) && value == -12345);
		else
		{
			TEST_CHECK_ (cl.predstat.on && cl.predstat.level == row->level, "on %d, level %d (%d)", cl.predstat.on,
				cl.predstat.level, row->level);
			TEST_CHECK (CL_PresentStat (index, &value) && value == row->image + row->level);
		}
	}
}

// the last level is kept while the three values stay; a change of any of them, or a frame that showed the server's
// stat, drops it (the falling level is then taken at once)
static void test_stat_hold (void)
{
	const int32_t	source = SOURCE (15, 12, 4), thresholds = THRESHOLDS (0, 125);
	const uint32_t	w4 = 0x3ECCCCCDu;		// 0.4: level 1, held at 2 (not below 0.375)
	int				i;

	for (i = 0; i < 5; i++)
	{
		reset_stat ();
		set_stat (source, thresholds, 100, F_5);
		TEST_CHECK (stat_frame (F_5) == 2);
		TEST_CHECK (stat_frame (w4) == 2);
		TEST_CASE_ ("change %d", i);
		switch (i)
		{
		case 0:		// the stat
			set_stat (SOURCE (16, 12, 4), thresholds, 100, w4);
			break;
		case 1:		// the hold
			set_stat (source, THRESHOLDS (0, 124), 100, w4);
			break;
		case 2:		// the image
			set_stat (source, thresholds, 101, w4);
			break;
		case 3:		// a frame of the server's stat (a word that is not a number)
			TEST_CHECK (stat_frame (F_NAN) == -1);
			break;
		case 4:		// a frame of the server's stat (the record another movement type's)
			cl.pred.state.mode = PM_MODE_FIRST + 1;
			TEST_CHECK (stat_frame (w4) == -1);
			cl.pred.state.mode = PM_MODE_FIRST;
			break;
		}
		TEST_CHECK (stat_frame (w4) == 1);
	}

	reset_stat ();							// the same values again: kept
	set_stat (source, thresholds, 100, F_5);
	TEST_CHECK (stat_frame (F_5) == 2);
	set_stat (source, thresholds, 100, w4);
	TEST_CHECK (stat_frame (w4) == 2 && stat_frame (w4) == 2);
}

// the server's stat while the client does not predict its own player in a module's mode with the stat: a demo,
// PMF_NO_PREDICTION, cl_predict off, no module, a record of another movement type, an entry without the flag, no entry
static void test_stat_off (void)
{
	static const kpm_present_t	camera = { PM_MODE_FIRST, KPM_PRESENT_CAMERA };
	int							i, value;

	for (i = 0; i < 8; i++)
	{
		reset_stat ();
		set_stat (SOURCE (15, 12, 4), THRESHOLDS (0, 0), 100, F_5);
		TEST_CHECK (stat_frame (F_5) == 2);
		TEST_CASE_ ("case %d", i);
		switch (i)
		{
		case 0: cl.attractloop = true; break;
		case 1: cl.frame.playerstate.pmove.pm_flags = PMF_NO_PREDICTION; break;
		case 2: fake_predict.value = 0; break;
		case 3: fake_runs = false; break;
		case 4: cl.pred.state.mode = PM_MODE_FIRST + 1; break;
		case 5: entry.flags = 0; break;
		case 6: fake_view.present = &camera; break;
		case 7: fake_view.present = NULL; break;
		}
		value = 7;
		TEST_CHECK (stat_frame (F_5) == -1 && !CL_PresentStat (15, &value) && value == 7);
		TEST_CHECK (cl.predstat.level == 0 && !cl.predstat.rule[0] && !cl.predstat.rule[1] && !cl.predstat.rule[2]);
	}
}

// a read of any other stat is the server's while the stat is predicted
static void test_stat_other (void)
{
	int		i, value;

	reset_stat ();
	set_stat (SOURCE (15, 12, 4), THRESHOLDS (0, 0), 100, F_75);
	TEST_CHECK (stat_frame (F_75) == 3);
	for (i = 0; i < MAX_STATS; i++)
	{
		value = -7;
		TEST_CHECK (CL_PresentStat (i, &value) == (i == 15) && value == (i == 15 ? 103 : -7));
		TEST_MSG ("stat %d", i);
	}
}

#undef SOURCE
#undef THRESHOLDS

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
	{ "voice_list", test_voice_list },
	{ "list_names", test_list_names },
	{ "list_reads", test_list_reads },
	{ "list_cleared", test_list_cleared },
	{ "contact", test_contact },
	{ "not_finite", test_not_finite },
	{ "stat_pack", test_stat_pack },
	{ "stat_rule", test_stat_rule },
	{ "stat_hold", test_stat_hold },
	{ "stat_off", test_stat_off },
	{ "stat_other", test_stat_other },
	{ NULL, NULL }
};
