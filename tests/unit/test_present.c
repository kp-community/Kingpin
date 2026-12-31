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
// with a fake movelevel: the module's view and local words are what the test sets, the tables are bytes in a test image
//
// Partitions (what, partition, case):
//
//   CL_ModulePresent  not a module's type, a demo, PMF_NO_PREDICTION, cl_predict 0: false, all 0       present_none
//                     a type of the module with no entry: true, no view and no camera                  present_no_entry
//                     the heading: the predicted view's yaw, or vehicle_vec[1] with KPM_VIEW_HEADING;
//                     the view bits                                                                    present_heading
//                     the velocity: the last sent command's prediction while one ran, else the frame's present_velocity
//                     the camera: resolved from the entry's span, or none                              present_camera
//                     the effects: the entry's table and its count, or none                            present_effects
//   CL_CurveAt        below the first x, above the last, between two points (exact), at a point's x    curve_at_edges
//                     shared x: the later point's y holds from that x                                  curve_at_shared
//                     one segment, and every segment of nine points (the binary search)                curve_at_segments
//                     held between the two points' y, however the line rounds; the largest finite y    curve_at_held
//   CL_PresentCurve   no points: the fallback; one point: its y                                        curve_few_points
//                     two or more points at each source: local float and integer words, record float
//                     and integer words, speed 0 and 1, angle 0 to 2                                   curve_sources
//                     local words of another movement type, none, an index past the copy's counts      curve_local_unreadable
//                     a record of another movement type, an index past the declared words              curve_record_unreadable
//                     a signal that is not a number or infinite; an unknown source                     curve_not_finite
//   CL_PresentEffect  no gate: always true, the kind and point copied, the rate from the curve         effect_no_gate
//                     the gate's bit (0, 5, 31) set and clear, from a local and a record integer       effect_gate_bits
//                     a gate that cannot be read (another movement type, no words, an index past the
//                     counts): false, the effect all 0                                           effect_gate_unreadable
//                     the rate: its curve over the signal, below, between and above the points,
//                     none (0), a signal that cannot be read; the effect picked by its index           effect_rate
//   CL_ModulePresent  the layers: the entry's table and its count, or none                           present_layers
//   CL_PresentLayer   the sound from the player's entity: in the frame, out of it, the player number
//                     at and past its range; from a movement value (the entity not read)              layer_sources
//                     sound 0 or below: false, all 0                                                   layer_no_sound
//                     the empty curves' defaults: volume 1, gain 1, pitch 1, lowpass 0                 layer_defaults
//                     volume times gain, held to 1, from 0 and at the largest floats                   layer_volume_gain
//                     pitch and lowpass from their curves                                              layer_pitch_lowpass
//                     a signal of any of the four curves that cannot be read: false, all 0             layer_unreadable
//   CL_PresentLoopEntity
//                     the player's entity while it is in the frame and a layer plays its loop
//                     sound, whichever layer, heard or off; none with value layers only, no layers,
//                     the entity out of the frame or the player number out of range                    loop_entity
//   CL_PresentLayer   KPM_SOUND_NAMES: the first name without a pick; the entity not read              names_first
//   (names)           each pick value, from a local and a record integer word; the first and last name  names_pick
//                     a pick below 0 or at the count and past, one name only                           names_pick_outside
//                     a pick that cannot be read: another type's words, none, an index past the counts  names_pick_unreadable
//                     the name found in the level's sound table (the first entry above 0, not entry 0)  names_found
//                     not found: false, reported once, looked for again only in a later server frame;
//                     found once the level registers it; an entry that no longer holds the name        names_missing
//                     a new level (servercount) looks again, with the cache of the last level's        names_new_level
//                     two names in one cache slot: each still the right sound; each name looked for
//                     once while it holds the slot                                                     names_shared_slot
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/client.h"
#include "../../qcommon/movelevel.h"
#include "../../client/cl_present.h"

client_state_t	cl;
centity_t		cl_entities[MAX_EDICTS];		// the player entity's loop sound is read from here
cvar_t			*cl_predict;

#define MODE	16			// the movement type the fake module runs

static cvar_t			fake_predict;		// cl_predict
static movecode_view_t	fake_view;			// what Movelevel_ClientModuleView gives for MODE
static qboolean			fake_runs;			// the client predicts MODE with a module
static int				fake_view_calls;	// the calls of Movelevel_ClientModuleView
static qboolean			fake_view_predict;	// the predict argument of the last
static int				fake_view_type;		// the movement type argument of the last
static movecode_local_t	fake_local;			// the local words of the last step
static qboolean			fake_has_local;
static int				fake_local_mode;	// the movement type that step ran
static int32_t			fake_words[8];
static const char		*fake_sounds[16];	// the level's sound table: entry 0, then what the level registered
static int				fake_sound_count;	// its size, entry 0 included
static int				fake_size_calls;	// the calls of CL_TableSize: one for each look through the table
static int				fake_level;			// the servercount of the current level, new for each test

// ---- the movelevel cl_present.c calls ----

qboolean Movelevel_ClientModuleView (qboolean predict, int pm_type, movecode_view_t *view)
{
	fake_view_calls++;
	fake_view_predict = predict;
	fake_view_type = pm_type;
	memset (view, 0, sizeof(*view));
	if (!predict || !fake_runs || pm_type != MODE)
		return false;
	*view = fake_view;
	return true;
}

const movecode_local_t *Movelevel_ClientLocalWords (int *mode)
{
	*mode = fake_local_mode;
	return fake_has_local ? &fake_local : NULL;
}

// ---- the level's sound table cl_present.c searches for a layer's name ----

int CL_TableSize (restable_t t)
{
	fake_size_calls++;
	return t == RT_SOUNDS ? fake_sound_count : 0;
}

const char *CL_TableName (restable_t t, int index)
{
	if (t != RT_SOUNDS || index < 0 || index >= fake_sound_count)
		abort ();
	return fake_sounds[index];
}

// ---- the module's tables: bytes of one image, where the entries and curves lie ----

#define IMAGE_SIZE		1536
#define OFF_ENTRY		0			// a kpm_present_t
#define OFF_CAMERA		64			// a kpm_camera_t
#define OFF_POINTS		256			// the points of the curves under test
#define OFF_EFFECTS		512			// the entry's kpm_effect_t table
#define OFF_LAYERS		704			// the entry's kpm_layer_t table (two layers, 216 bytes)
#define OFF_LCURVES		928			// the points of a layer's four curves, 32 bytes each
#define OFF_NAMES		1088		// the names of a layer of names (up to four kpm_sound_t)

static union { byte bytes[IMAGE_SIZE]; double aligned; } store;	// the image, aligned for the records in it
#define IMAGE			(store.bytes)
static kpm_present_t	*entry = (kpm_present_t *)store.bytes;

// a movement type MODE of the client, predicted with the fake module, which has one entry, and no local words
static void reset (void)
{
	memset (&cl, 0, sizeof(cl));
	memset (cl_entities, 0, sizeof(cl_entities));
	memset (IMAGE, 0, IMAGE_SIZE);
	memset (&fake_view, 0, sizeof(fake_view));
	memset (&fake_local, 0, sizeof(fake_local));
	memset (fake_words, 0, sizeof(fake_words));
	memset (fake_sounds, 0, sizeof(fake_sounds));
	fake_sound_count = 0;
	fake_size_calls = 0;
	fake_log[0] = 0;
	cl.servercount = ++fake_level;				// the names' cache is keyed by the level
	fake_runs = true;
	fake_view_calls = 0;
	fake_has_local = false;
	fake_local_mode = MODE;
	fake_predict.value = 1.0f;
	cl_predict = &fake_predict;
	PM_SetType (&cl.frame.playerstate.pmove, MODE);
	entry->mode = MODE;
	fake_view.present = entry;
	fake_view.image = IMAGE;
	fake_view.state_floats = 2;
	fake_view.state_ints = 1;
	cl.pred.state.mode = MODE;
}

static void set_float (void *where, float f)
{
	memcpy (where, &f, sizeof(f));
}

// copies points to OFF_POINTS in the image and returns the curve of them over the signal (source, index)
static kpm_curve_t curve_of (int source, int index, const kpm_point_t *points, int count)
{
	kpm_curve_t	c;

	memcpy (IMAGE + OFF_POINTS, points, count * sizeof(*points));
	memset (&c, 0, sizeof(c));
	c.input.source = source;
	c.input.index = index;
	c.points.offset = OFF_POINTS;
	c.points.count = count;
	c.points.size = sizeof(kpm_point_t);
	return c;
}

static clpresent_t present_of (void)
{
	clpresent_t	p;

	memset (&p, 0, sizeof(p));
	p.module = fake_view;
	return p;
}

// ---- CL_ModulePresent ----

// not the module's type, a demo, PMF_NO_PREDICTION or cl_predict 0: false, and every member 0
static void test_present_none (void)
{
	clpresent_t	p;

	reset ();
	memset (&p, 0xFF, sizeof(p));
	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK (fake_view_predict && fake_view_type == MODE);

	memset (&p, 0xFF, sizeof(p));
	fake_runs = false;
	TEST_CHECK (!CL_ModulePresent (&p));
	TEST_CHECK (!p.module.present && !p.module.image && !p.view && p.heading == 0 && !p.camera && p.velocity[0] == 0
		&& p.velocity[1] == 0 && p.velocity[2] == 0);

	reset ();
	PM_SetType (&cl.frame.playerstate.pmove, MODE + 1);					// a type that is not the module's
	memset (&p, 0xFF, sizeof(p));
	TEST_CHECK (!CL_ModulePresent (&p) && !p.view && !p.camera && !p.module.present);
	TEST_CHECK (fake_view_type == MODE + 1);

	reset ();
	cl.attractloop = true;
	memset (&p, 0xFF, sizeof(p));
	TEST_CHECK (!CL_ModulePresent (&p) && !p.view && !p.camera && !p.module.present && p.heading == 0);

	reset ();
	cl.frame.playerstate.pmove.pm_flags = PMF_NO_PREDICTION;
	memset (&p, 0xFF, sizeof(p));
	TEST_CHECK (!CL_ModulePresent (&p) && !p.view && !p.camera && !p.module.present);

	reset ();
	fake_predict.value = 0;
	memset (&p, 0xFF, sizeof(p));
	TEST_CHECK (!CL_ModulePresent (&p) && !p.view && !p.camera && !p.module.present);
	TEST_CHECK (fake_view_calls == 1 && !fake_view_predict);			// the movelevel is told cl_predict is off
	fake_predict.value = 2;												// any other value is on
	TEST_CHECK (CL_ModulePresent (&p) && fake_view_predict);
}

// a movement type of the module with no entry: presented as the client's own, with no view bits and no camera
static void test_present_no_entry (void)
{
	clpresent_t	p;

	reset ();
	fake_view.present = NULL;
	cl.pred.angles[YAW] = 33;
	cl.pred.step_vehicle_vec[1] = 77;
	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK (p.module.present == NULL && p.module.image == IMAGE && p.view == 0 && p.camera == NULL);
	TEST_CHECK (p.heading == 33 && p.module.state_floats == 2 && p.module.state_ints == 1);
}

// the heading is the predicted view's yaw, or vehicle_vec[1] of the last step with KPM_VIEW_HEADING; the view bits are
// the entry's
static void test_present_heading (void)
{
	static const int	views[] = { 0, KPM_VIEW_ROLL, KPM_VIEW_PITCH, KPM_VIEW_ROLL | KPM_VIEW_PITCH, KPM_VIEW_HEADING,
							KPM_VIEW_ALL };
	clpresent_t			p;
	int					i;

	for (i = 0; i < (int)(sizeof(views) / sizeof(views[0])); i++)
	{
		reset ();
		entry->view = views[i];
		cl.pred.angles[YAW] = 33;
		cl.pred.step_vehicle_vec[1] = 77;
		TEST_CASE_ ("view %d", views[i]);
		TEST_CHECK (CL_ModulePresent (&p));
		TEST_CHECK (p.view == views[i] && p.module.present == entry);
		TEST_CHECK_ (p.heading == ((views[i] & KPM_VIEW_HEADING) ? 77 : 33), "heading %g", p.heading);
	}
}

// the velocity is the last sent command's prediction while one ran, else the frame's (in eighths)
static void test_present_velocity (void)
{
	clpresent_t	p;

	reset ();
	cl.frame.pmw.velocity[0] = 800;
	cl.frame.pmw.velocity[1] = -16;
	cl.frame.pmw.velocity[2] = -8;
	TEST_CHECK (CL_ModulePresent (&p) && p.velocity[0] == 100 && p.velocity[1] == -2 && p.velocity[2] == -1);

	cl.pred.sent.seq = 5;
	cl.pred.sent.velocity[0] = 0;
	cl.pred.sent.velocity[1] = 250;
	cl.pred.sent.velocity[2] = -3;
	TEST_CHECK (CL_ModulePresent (&p) && p.velocity[0] == 0 && p.velocity[1] == 250 && p.velocity[2] == -3);

	cl.pred.sent.seq = 0;												// none ran: the frame's again
	TEST_CHECK (CL_ModulePresent (&p) && p.velocity[0] == 100);
}

// the camera is the entry's one kpm_camera_t where its span puts it in the image, or none
static void test_present_camera (void)
{
	clpresent_t	p;

	reset ();
	entry->camera.offset = OFF_CAMERA;
	entry->camera.count = 1;
	entry->camera.size = sizeof(kpm_camera_t);
	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK (p.camera == (const kpm_camera_t *)(IMAGE + OFF_CAMERA));

	entry->camera.offset = OFF_CAMERA + 4;
	TEST_CHECK (CL_ModulePresent (&p) && p.camera == (const kpm_camera_t *)(IMAGE + OFF_CAMERA + 4));

	entry->camera.count = 0;
	entry->camera.offset = 12345;										// any offset with no entry
	TEST_CHECK (CL_ModulePresent (&p) && p.camera == NULL);
}

// the layers are the entry's table where its span puts it in the image, with its count, or none
static void test_present_layers (void)
{
	clpresent_t	p;

	reset ();
	TEST_CHECK (CL_ModulePresent (&p) && p.layers == NULL && p.num_layers == 0);

	entry->layers.offset = OFF_LAYERS;
	entry->layers.count = 2;
	entry->layers.size = sizeof(kpm_layer_t);
	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK (p.layers == (const kpm_layer_t *)(IMAGE + OFF_LAYERS) && p.num_layers == 2);

	entry->layers.offset = OFF_LAYERS + 4;
	TEST_CHECK (CL_ModulePresent (&p) && p.layers == (const kpm_layer_t *)(IMAGE + OFF_LAYERS + 4));

	entry->layers.count = 0;
	entry->layers.offset = 12345;										// any offset with no entry
	TEST_CHECK (CL_ModulePresent (&p) && p.layers == NULL && p.num_layers == 0);
}

// the effects are the entry's table where its span puts it in the image, with its count, or none
static void test_present_effects (void)
{
	clpresent_t	p;

	reset ();
	TEST_CHECK (CL_ModulePresent (&p) && p.effects == NULL && p.num_effects == 0);

	entry->effects.offset = OFF_EFFECTS;
	entry->effects.count = 3;
	entry->effects.size = sizeof(kpm_effect_t);
	TEST_CHECK (CL_ModulePresent (&p));
	TEST_CHECK (p.effects == (const kpm_effect_t *)(IMAGE + OFF_EFFECTS) && p.num_effects == 3);

	entry->effects.offset = OFF_EFFECTS + 4;
	TEST_CHECK (CL_ModulePresent (&p) && p.effects == (const kpm_effect_t *)(IMAGE + OFF_EFFECTS + 4));

	entry->effects.count = 0;
	entry->effects.offset = 12345;										// any offset with no entries
	TEST_CHECK (CL_ModulePresent (&p) && p.effects == NULL && p.num_effects == 0);

	fake_runs = false;													// not presented: no effects either
	TEST_CHECK (!CL_ModulePresent (&p) && p.effects == NULL && p.num_effects == 0);
}

// ---- CL_CurveAt ----

// below the first x, above the last, in between on the line, at the points' own x
static void test_curve_at_edges (void)
{
	static const kpm_point_t	pts[] = { { 10, 100 }, { 20, 300 }, { 30, 200 } };

	TEST_CHECK (CL_CurveAt (pts, 3, 9.99) == 100);
	TEST_CHECK (CL_CurveAt (pts, 3, -1e30) == 100);
	TEST_CHECK (CL_CurveAt (pts, 3, -INFINITY) == 100);
	TEST_CHECK (CL_CurveAt (pts, 3, 30) == 200);
	TEST_CHECK (CL_CurveAt (pts, 3, 30.01) == 200);
	TEST_CHECK (CL_CurveAt (pts, 3, 1e30) == 200);
	TEST_CHECK (CL_CurveAt (pts, 3, INFINITY) == 200);
	TEST_CHECK (CL_CurveAt (pts, 3, 10) == 100);
	TEST_CHECK (CL_CurveAt (pts, 3, 20) == 300);
	TEST_CHECK (CL_CurveAt (pts, 3, 12.5) == 150);						// a quarter of the way up
	TEST_CHECK (CL_CurveAt (pts, 3, 15) == 200);
	TEST_CHECK (CL_CurveAt (pts, 3, 17.5) == 250);
	TEST_CHECK (CL_CurveAt (pts, 3, 25) == 250);						// and down
	TEST_CHECK (CL_CurveAt (pts, 3, 27.5) == 225);
	TEST_CHECK (CL_CurveAt (pts, 1, 5) == 100 && CL_CurveAt (pts, 1, 10) == 100 && CL_CurveAt (pts, 1, 50) == 100);
}

// two points with the same x: the later one's y holds from that x on, the earlier one's before it
static void test_curve_at_shared (void)
{
	static const kpm_point_t	step[] = { { 0, 0 }, { 5, 10 }, { 5, 20 }, { 10, 30 } };
	static const kpm_point_t	end[] = { { 0, 0 }, { 5, 10 }, { 5, 20 } };
	static const kpm_point_t	start[] = { { 5, 10 }, { 5, 20 }, { 10, 30 } };
	static const kpm_point_t	three[] = { { 0, 0 }, { 5, 10 }, { 5, 20 }, { 5, 30 }, { 10, 40 } };

	TEST_CHECK (CL_CurveAt (step, 4, 5) == 20);
	TEST_CHECK (fabsf (CL_CurveAt (step, 4, 4.99) - 9.98f) < 1e-3f);	// on the first line, up to 10
	TEST_CHECK (fabsf (CL_CurveAt (step, 4, 5.01) - 20.02f) < 1e-3f);	// on the second, from 20
	TEST_CHECK (CL_CurveAt (step, 4, 7.5) == 25);

	TEST_CHECK (CL_CurveAt (end, 3, 5) == 20 && CL_CurveAt (end, 3, 6) == 20);
	TEST_CHECK (fabsf (CL_CurveAt (end, 3, 4.99) - 9.98f) < 1e-3f);

	TEST_CHECK (CL_CurveAt (start, 3, 4) == 10);						// below the first x: the first y
	TEST_CHECK (CL_CurveAt (start, 3, 5) == 20);						// from it: the later
	TEST_CHECK (CL_CurveAt (start, 3, 7.5) == 25);

	TEST_CHECK (CL_CurveAt (three, 5, 5) == 30);						// the last of three at one x
	TEST_CHECK (CL_CurveAt (three, 5, 7.5) == 35);
}

// two points, and every segment of nine (a binary search): at each point's x, and in the middle of each segment
static void test_curve_at_segments (void)
{
	static const kpm_point_t	two[] = { { -4, 8 }, { 4, -8 } };
	kpm_point_t					nine[9];
	int							i;

	TEST_CHECK (CL_CurveAt (two, 2, 0) == 0 && CL_CurveAt (two, 2, -2) == 4 && CL_CurveAt (two, 2, 2) == -4);
	TEST_CHECK (CL_CurveAt (two, 2, -4) == 8 && CL_CurveAt (two, 2, 4) == -8);

	for (i = 0; i < 9; i++)
	{
		nine[i].x = (float)i;
		nine[i].y = (float)(10 * i * i);
	}
	for (i = 0; i < 9; i++)
	{
		TEST_CHECK_ (CL_CurveAt (nine, 9, i) == 10.0f * i * i, "at %d: %g", i, CL_CurveAt (nine, 9, i));
		if (i < 8)
			TEST_CHECK_ (CL_CurveAt (nine, 9, i + 0.5) == 10.0f * i * i + 10.0f * i + 5, "in segment %d: %g", i,
				CL_CurveAt (nine, 9, i + 0.5));
	}
	for (i = 4; i <= 9; i++)											// the search over the first four to nine points
		TEST_CHECK (CL_CurveAt (nine, i, 2.5) == 65);					// halfway from 40 to 90
}

// the value stays between the two points' y however the line rounds, and the line is computed in double: a
// span of y larger than a float holds
static void test_curve_at_held (void)
{
	static const kpm_point_t	rising[] = { { 0, 0.1f }, { 3, 0.7f } };
	static const kpm_point_t	falling[] = { { 0, 0.7f }, { 3, 0.1f } };
	static const kpm_point_t	wide[] = { { 0, -FLT_MAX }, { 1e-30f, FLT_MAX } };
	static const kpm_point_t	narrow[] = { { 1, 16777216 }, { 1.0000001f, 16777218 } };
	float						y, last;
	int							k;

	last = 0;
	for (k = 0; k <= 1000; k++)
	{
		y = CL_CurveAt (rising, 2, 3.0 * k / 1000);
		TEST_CHECK (y >= 0.1f && y <= 0.7f && y >= last);
		last = y;
		y = CL_CurveAt (falling, 2, 3.0 * k / 1000);
		TEST_CHECK (y >= 0.1f && y <= 0.7f);
	}
	y = CL_CurveAt (wide, 2, 5e-31);
	TEST_CHECK (isfinite (y) && y >= -FLT_MAX && y <= FLT_MAX && fabsf (y) < 1e32f);
	TEST_MSG ("the middle of the widest span: %g", y);
	TEST_CHECK (CL_CurveAt (wide, 2, wide[1].x) == FLT_MAX && CL_CurveAt (wide, 2, 0) == -FLT_MAX);
	y = CL_CurveAt (narrow, 2, 1.00000005);
	TEST_CHECK (y >= 16777216 && y <= 16777218);
}

// ---- CL_PresentCurve ----

// no points: none and true; one point: its y, with no input
static void test_curve_few_points (void)
{
	static const kpm_point_t	one[] = { { 3, 42 } };
	clpresent_t					p;
	kpm_curve_t					c;
	float						v = 99;

	reset ();
	p = present_of ();
	memset (&c, 0, sizeof(c));
	c.points.offset = 12345;											// no points: any offset, never read
	TEST_CHECK (CL_PresentCurve (&p, &c, 7, &v) && v == 7);
	TEST_CHECK (CL_PresentCurve (&p, &c, 0, &v) && v == 0);

	c = curve_of (KPM_SIGNAL_NONE, 0, one, 1);
	v = 99;
	TEST_CHECK (CL_PresentCurve (&p, &c, 7, &v) && v == 42);
}

// two or more points over each source: the signal read this frame, through the line
static void test_curve_sources (void)
{
	static const kpm_point_t	line[] = { { 0, 0 }, { 10, 100 } };			// y is ten times x between 0 and 10
	static const kpm_point_t	fine[] = { { 0, 0 }, { 100, 100 }, { 200, 100 } };
	clpresent_t					p;
	kpm_curve_t					c;
	float						v;

	reset ();
	fake_has_local = true;
	fake_local.floats = 2;
	fake_local.ints = 1;
	fake_local.words = fake_words;
	set_float (&fake_words[0], 1.5f);
	set_float (&fake_words[1], 2.5f);
	fake_words[2] = 4;
	p = present_of ();

	c = curve_of (KPM_SIGNAL_LOCAL, 0, line, 2);						// a local float word
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 15);
	c = curve_of (KPM_SIGNAL_LOCAL, 1, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 25);
	c = curve_of (KPM_SIGNAL_LOCAL_INT, 0, line, 2);					// an integer word reads as its number
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 40);
	fake_words[2] = -3;
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 0);			// below the first x: the first y
	fake_words[2] = 100000;
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 100);			// above the last

	// the record: floats then integers, while the record is the frame's movement type's
	set_float (&cl.pred.state.words[0], 3.5f);
	set_float (&cl.pred.state.words[1], 6);
	cl.pred.state.words[2] = 8;
	c = curve_of (KPM_SIGNAL_RECORD, 0, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 35);
	c = curve_of (KPM_SIGNAL_RECORD, 1, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 60);
	c = curve_of (KPM_SIGNAL_RECORD_INT, 0, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 80);

	// the speed: horizontal (index 0), or in all three axes (index 1)
	p.velocity[0] = 3;
	p.velocity[1] = 4;
	p.velocity[2] = 12;
	c = curve_of (KPM_SIGNAL_SPEED, 0, fine, 3);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 5);
	c = curve_of (KPM_SIGNAL_SPEED, 1, fine, 3);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 13);
	p.velocity[2] = 0;
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 5);
	p.velocity[0] = p.velocity[1] = p.velocity[2] = 0;
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 0);
	p.velocity[0] = 1e30f;												// its square is past a float, and the speed is a number
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 100);

	// the angles of the last step's vehicle_vec
	cl.pred.step_vehicle_vec[0] = 2;
	cl.pred.step_vehicle_vec[1] = 5;
	cl.pred.step_vehicle_vec[2] = 7.5f;
	c = curve_of (KPM_SIGNAL_ANGLE, 0, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 20);
	c = curve_of (KPM_SIGNAL_ANGLE, 1, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 50);
	c = curve_of (KPM_SIGNAL_ANGLE, 2, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 75);
}

// local words that are not the frame's: the last step ran another movement type, there are none (a refused step), or the
// index is past the copy's counts: false, and the value is what the caller gave for none
static void test_curve_local_unreadable (void)
{
	static const kpm_point_t	line[] = { { 0, 0 }, { 10, 100 } };
	clpresent_t					p;
	kpm_curve_t					c;
	float						v;

	reset ();
	fake_has_local = true;
	fake_local.floats = 2;
	fake_local.ints = 1;
	fake_local.words = fake_words;
	set_float (&fake_words[0], 1.5f);
	set_float (&fake_words[1], 2.5f);
	fake_words[2] = 4;
	p = present_of ();

	c = curve_of (KPM_SIGNAL_LOCAL, 0, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 15);
	fake_local_mode = MODE + 1;											// the last step was another type's
	v = 99;
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v) && v == -1);
	c = curve_of (KPM_SIGNAL_LOCAL_INT, 0, line, 2);
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v));
	fake_local_mode = MODE;
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v));

	fake_has_local = false;												// none at all
	v = 99;
	TEST_CHECK (!CL_PresentCurve (&p, &c, 5, &v) && v == 5);
	c = curve_of (KPM_SIGNAL_LOCAL, 0, line, 2);
	TEST_CHECK (!CL_PresentCurve (&p, &c, 5, &v) && v == 5);
	fake_has_local = true;

	c = curve_of (KPM_SIGNAL_LOCAL, 2, line, 2);						// the copy has 2 float words: 0 and 1
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v));
	c = curve_of (KPM_SIGNAL_LOCAL, 1, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v));
	c = curve_of (KPM_SIGNAL_LOCAL_INT, 1, line, 2);					// and 1 integer word
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v));
	c = curve_of (KPM_SIGNAL_LOCAL_INT, 0, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v));
	fake_local.floats = 0;												// a copy with no float words
	c = curve_of (KPM_SIGNAL_LOCAL, 0, line, 2);
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v));
}

// the predicted record: false when it is another movement type's, or for an index past the declared words
static void test_curve_record_unreadable (void)
{
	static const kpm_point_t	line[] = { { 0, 0 }, { 10, 100 } };
	clpresent_t					p;
	kpm_curve_t					c;
	float						v;

	reset ();
	set_float (&cl.pred.state.words[0], 3.5f);
	cl.pred.state.words[2] = 8;
	p = present_of ();
	c = curve_of (KPM_SIGNAL_RECORD, 0, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v) && v == 35);
	cl.pred.state.mode = MODE + 1;										// a record of another type
	v = 99;
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v) && v == -1);
	c = curve_of (KPM_SIGNAL_RECORD_INT, 0, line, 2);
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v));
	cl.pred.state.mode = MODE;
	TEST_CHECK (CL_PresentCurve (&p, &c, -1, &v));

	c = curve_of (KPM_SIGNAL_RECORD, 2, line, 2);						// 2 float words: 0 and 1
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v));
	c = curve_of (KPM_SIGNAL_RECORD_INT, 1, line, 2);					// and 1 integer word
	TEST_CHECK (!CL_PresentCurve (&p, &c, -1, &v));
}

// a signal that is not a number or infinite turns the curve off (false); so does a record's or a local float word
// that is not finite, and a source the engine does not know
static void test_curve_not_finite (void)
{
	static const kpm_point_t	line[] = { { 0, 0 }, { 10, 100 } };
	static const float			bad[] = { NAN, INFINITY, -INFINITY };
	clpresent_t					p;
	kpm_curve_t					c;
	float						v;
	int							i;

	reset ();
	fake_has_local = true;
	fake_local.floats = 2;
	fake_local.ints = 1;
	fake_local.words = fake_words;
	p = present_of ();
	for (i = 0; i < 3; i++)
	{
		TEST_CASE_ ("%g", bad[i]);
		set_float (&fake_words[0], bad[i]);
		c = curve_of (KPM_SIGNAL_LOCAL, 0, line, 2);
		v = 99;
		TEST_CHECK (!CL_PresentCurve (&p, &c, 3, &v) && v == 3);

		set_float (&cl.pred.state.words[1], bad[i]);
		c = curve_of (KPM_SIGNAL_RECORD, 1, line, 2);
		TEST_CHECK (!CL_PresentCurve (&p, &c, 3, &v) && v == 3);

		cl.pred.step_vehicle_vec[2] = bad[i];
		c = curve_of (KPM_SIGNAL_ANGLE, 2, line, 2);
		TEST_CHECK (!CL_PresentCurve (&p, &c, 3, &v) && v == 3);

		p.velocity[1] = bad[i];
		c = curve_of (KPM_SIGNAL_SPEED, 0, line, 2);
		TEST_CHECK (!CL_PresentCurve (&p, &c, 3, &v) && v == 3);
		p.velocity[1] = 0;
	}

	// an integer word is always a number; a float word with the bits of an integer is not touched
	c = curve_of (KPM_SIGNAL_LOCAL_INT, 0, line, 2);
	fake_words[2] = 0x7FC00000;										// the bits of a NaN, as an integer: 2143289344
	TEST_CHECK (CL_PresentCurve (&p, &c, 3, &v) && v == 100);
	cl.pred.state.words[2] = (int)0xFF800000;
	c = curve_of (KPM_SIGNAL_RECORD_INT, 0, line, 2);
	TEST_CHECK (CL_PresentCurve (&p, &c, 3, &v) && v == 0);

	// a source the engine does not know, or none with two points: off
	c = curve_of (99, 0, line, 2);
	v = 99;
	TEST_CHECK (!CL_PresentCurve (&p, &c, 3, &v) && v == 3);
	c = curve_of (KPM_SIGNAL_NONE, 0, line, 2);
	TEST_CHECK (!CL_PresentCurve (&p, &c, 3, &v) && v == 3);
}

// ---- CL_PresentEffect ----

// an effect of kind at (1, 2, 3) with the gate bit of the signal (source, index), and the rate curve given
static kpm_effect_t effect_of (int kind, int source, int index, int bit, const kpm_curve_t *rate)
{
	kpm_effect_t	e;

	memset (&e, 0, sizeof(e));
	e.effect = kind;
	VectorSet (e.point, 1, 2, 3);
	e.gate.source = source;
	e.gate.index = index;
	e.gate_bit = bit;
	e.rate = *rate;
	return e;
}

// the presentation of the effects, as CL_ModulePresent gives it
static clpresent_t present_with (const kpm_effect_t *effects, int count)
{
	clpresent_t	p = present_of ();

	p.effects = effects;
	p.num_effects = count;
	return p;
}

// gives the fake local words: 2 floats, then integer word 0, which holds bits
static void local_bits (int32_t bits)
{
	fake_has_local = true;
	fake_local.floats = 2;
	fake_local.ints = 1;
	fake_local.words = fake_words;
	fake_words[2] = bits;
}

// whether every member of an effect is 0
static qboolean effect_zero (const cleffect_t *e)
{
	return !e->effect && !e->point[0] && !e->point[1] && !e->point[2] && !e->rate;
}

// with no gate the effect is always there: its kind, point and rate are the effect's, the gate's bit is not looked at
static void test_effect_no_gate (void)
{
	static const kpm_point_t	one[] = { { 0, 12 } };
	kpm_curve_t					rate;
	kpm_effect_t				e;
	clpresent_t					p;
	cleffect_t					out;

	reset ();
	rate = curve_of (KPM_SIGNAL_NONE, 0, one, 1);
	e = effect_of (KPM_EFFECT_DUST, KPM_SIGNAL_NONE, 0, 0, &rate);
	p = present_with (&e, 1);
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentEffect (&p, 0, &out));
	TEST_CHECK (out.effect == KPM_EFFECT_DUST && out.point[0] == 1 && out.point[1] == 2 && out.point[2] == 3
		&& out.rate == 12);

	e.effect = KPM_EFFECT_SMOKE;										// local words or none make no difference
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.effect == KPM_EFFECT_SMOKE);
	fake_has_local = false;
	cl.pred.state.mode = MODE + 1;
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.rate == 12);

	memset (&rate, 0, sizeof(rate));									// a curve with no points: a rate of 0
	rate.points.offset = 12345;
	e.rate = rate;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.rate == 0 && out.effect == KPM_EFFECT_SMOKE);
}

// the gate's bit of an integer word: set is true and clear is false, for the first, a middle and the last bit, from a
// local word and from the record's
static void test_effect_gate_bits (void)
{
	static const kpm_point_t	one[] = { { 0, 5 } };
	static const int			bits[] = { 0, 5, 31 };
	static const int32_t		words[] = { 0, 1, 32, INT32_MIN, -1, INT32_MAX, -2, (int32_t)0xFFFFFFDF };
	kpm_curve_t					rate;
	kpm_effect_t				e;
	clpresent_t					p;
	cleffect_t					out;
	int							i, j, source;

	reset ();
	rate = curve_of (KPM_SIGNAL_NONE, 0, one, 1);
	for (source = 0; source < 2; source++)
		for (i = 0; i < 3; i++)
		{
			e = effect_of (KPM_EFFECT_SMOKE, source ? KPM_SIGNAL_RECORD_INT : KPM_SIGNAL_LOCAL_INT, 0, bits[i], &rate);
			p = present_with (&e, 1);
			for (j = 0; j < (int)(sizeof(words) / sizeof(words[0])); j++)
			{
				const qboolean	set = (((uint32_t)words[j] >> bits[i]) & 1) != 0;

				local_bits (words[j]);
				cl.pred.state.words[2] = words[j];
				memset (&out, 0xFF, sizeof(out));
				TEST_CASE_ ("%s bit %d of %#x", source ? "record" : "local", bits[i], (unsigned)words[j]);
				TEST_CHECK (CL_PresentEffect (&p, 0, &out) == set);
				if (set)
					TEST_CHECK (out.effect == KPM_EFFECT_SMOKE && out.rate == 5 && out.point[2] == 3);
				else
					TEST_CHECK (effect_zero (&out));
			}
		}
}

// a gate signal that cannot be read: the last step ran another movement type, there are no local words, the index is
// past the copy's counts, or the record is another type's: false, and the effect all 0
static void test_effect_gate_unreadable (void)
{
	static const kpm_point_t	one[] = { { 0, 5 } };
	cleffect_t					out;
	kpm_curve_t					rate;
	kpm_effect_t				e;
	clpresent_t					p;

	reset ();
	rate = curve_of (KPM_SIGNAL_NONE, 0, one, 1);
	e = effect_of (KPM_EFFECT_DUST, KPM_SIGNAL_LOCAL_INT, 0, 0, &rate);
	p = present_with (&e, 1);
	local_bits (1);
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.rate == 5);

	fake_local_mode = MODE + 1;											// the last step was another type's
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentEffect (&p, 0, &out) && effect_zero (&out));
	fake_local_mode = MODE;

	fake_has_local = false;												// none at all
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentEffect (&p, 0, &out) && effect_zero (&out));
	local_bits (1);

	e.gate.index = 1;													// the copy has one integer word
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentEffect (&p, 0, &out) && effect_zero (&out));
	e.gate.index = 0;

	e.gate.source = KPM_SIGNAL_RECORD_INT;
	cl.pred.state.words[2] = 1;
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.rate == 5);
	cl.pred.state.mode = MODE + 1;										// a record of another type
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentEffect (&p, 0, &out) && effect_zero (&out));
	cl.pred.state.mode = MODE;
	e.gate.index = 1;													// the record has one integer word
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentEffect (&p, 0, &out) && effect_zero (&out));
}

// the rate is the curve at the signal, held at the first and last y; a curve with a signal that cannot be read gives
// no effect (rate 0, false), as does a clear gate; the effect is picked by its index
static void test_effect_rate (void)
{
	static const kpm_point_t	line[] = { { 0.05f, 0 }, { 1.05f, 40 } };
	kpm_curve_t					rate, none;
	kpm_effect_t				e[2];
	clpresent_t					p;
	cleffect_t					out;

	reset ();
	local_bits (1);
	rate = curve_of (KPM_SIGNAL_LOCAL, 1, line, 2);						// over local float 1
	memset (&none, 0, sizeof(none));
	e[0] = effect_of (KPM_EFFECT_SMOKE, KPM_SIGNAL_LOCAL_INT, 0, 0, &rate);
	e[1] = effect_of (KPM_EFFECT_DUST, KPM_SIGNAL_NONE, 0, 0, &none);
	e[1].point[0] = 9;
	p = present_with (e, 2);

	set_float (&fake_words[1], 0.55f);
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && fabsf (out.rate - 20) < 1e-3f);
	set_float (&fake_words[1], 0);										// below the first point: its y
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.rate == 0);
	set_float (&fake_words[1], 0.05f);
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.rate == 0);
	set_float (&fake_words[1], 1.05f);
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.rate == 40);
	set_float (&fake_words[1], 100);									// above the last
	TEST_CHECK (CL_PresentEffect (&p, 0, &out) && out.rate == 40 && out.effect == KPM_EFFECT_SMOKE);

	TEST_CHECK (CL_PresentEffect (&p, 1, &out) && out.rate == 0 && out.effect == KPM_EFFECT_DUST && out.point[0] == 9);

	set_float (&fake_words[1], NAN);									// a rate signal that is not a number
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentEffect (&p, 0, &out) && out.rate == 0 && out.effect == 0);
	set_float (&fake_words[1], 0.55f);
	fake_words[2] = 0;
	e[0].gate_bit = 3;													// a gate clear: no effect, whatever the rate
	TEST_CHECK (!CL_PresentEffect (&p, 0, &out) && out.rate == 0);
	TEST_CHECK (CL_PresentEffect (&p, 1, &out));

	fake_local_mode = MODE + 1;											// the signal's words are another type's
	e[0].gate.source = KPM_SIGNAL_NONE;									// ungated: the rate alone cannot be read
	e[0].gate_bit = 0;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentEffect (&p, 0, &out) && out.rate == 0 && out.effect == 0 && out.point[0] == 0);
}

// ---- CL_PresentLayer ----

#define SOUND_FRAME		7			// the frame's serverframe
#define PLAYERNUM		3			// the client's player: entity 4

// two layers in the image's layer table, as CL_ModulePresent gives them; layer 0 plays the player entity's loop sound
// and layer 1 the sound in movement value 1, both with no curves
static clpresent_t layers_present (kpm_layer_t **layers)
{
	clpresent_t	p = present_of ();

	*layers = (kpm_layer_t *)(IMAGE + OFF_LAYERS);
	memset (*layers, 0, 2 * sizeof(kpm_layer_t));
	(*layers)[0].sound = KPM_SOUND_ENTITY;
	(*layers)[1].sound = KPM_SOUND_VALUE;
	(*layers)[1].value = 1;
	p.layers = *layers;
	p.num_layers = 2;
	return p;
}

// the player's entity in the frame, playing sound
static void entity_plays (int sound)
{
	cl.frame.serverframe = SOUND_FRAME;
	cl.playernum = PLAYERNUM;
	cl_entities[PLAYERNUM + 1].serverframe = SOUND_FRAME;
	cl_entities[PLAYERNUM + 1].current.sound = sound;
}

// curve slot (0 to 3) of the layer's four, over source and index, of count points
static kpm_curve_t layer_curve (int slot, int source, int index, const kpm_point_t *points, int count)
{
	kpm_curve_t	c;

	memcpy (IMAGE + OFF_LCURVES + 32 * slot, points, count * sizeof(*points));
	memset (&c, 0, sizeof(c));
	c.input.source = source;
	c.input.index = index;
	c.points.offset = OFF_LCURVES + 32 * slot;
	c.points.count = count;
	c.points.size = sizeof(kpm_point_t);
	return c;
}

// a curve of one point
static kpm_curve_t layer_constant (int slot, float y)
{
	const kpm_point_t	one = { 0, y };

	return layer_curve (slot, KPM_SIGNAL_NONE, 0, &one, 1);
}

// whether every member of a layer is 0
static qboolean Layer_Zero (const cllayer_t *l)
{
	return !l->sound && !l->volume && !l->pitch && !l->lowpass;
}

// the sound is the entity's loop sound while the entity is in the frame, or a movement value's
static void test_layer_sources (void)
{
	kpm_layer_t	*ly;
	clpresent_t	p;
	cllayer_t	out;

	reset ();
	p = layers_present (&ly);
	entity_plays (12);
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentLayer (&p, 0, &out));
	TEST_CHECK (out.sound == 12);

	cl_entities[PLAYERNUM + 1].serverframe = SOUND_FRAME - 1;			// the entity is not in this frame
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && out.sound == 0 && out.volume == 0);
	cl_entities[PLAYERNUM + 1].serverframe = SOUND_FRAME + 1;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
	cl_entities[PLAYERNUM + 1].serverframe = SOUND_FRAME;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 12);

	cl_entities[PLAYERNUM + 1].current.sound = 0;						// the entity plays none
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
	cl_entities[PLAYERNUM + 1].current.sound = 255;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 255);
	entity_plays (12);

	cl.playernum = 0;													// the first and the last player entities
	cl_entities[1].serverframe = SOUND_FRAME;
	cl_entities[1].current.sound = 5;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 5);
	cl.playernum = MAX_CLIENTS - 1;
	cl_entities[MAX_CLIENTS].serverframe = SOUND_FRAME;
	cl_entities[MAX_CLIENTS].current.sound = 6;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 6);

	cl_entities[MAX_CLIENTS + 1].serverframe = SOUND_FRAME;				// a player number out of range reads no entity
	cl_entities[MAX_CLIENTS + 1].current.sound = 8;
	cl_entities[0].serverframe = SOUND_FRAME;
	cl_entities[0].current.sound = 9;
	cl.playernum = MAX_CLIENTS;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && out.sound == 0);
	cl.playernum = -1;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && out.sound == 0);
	cl.playernum = INT_MAX;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
	cl.playernum = INT_MIN;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));

	entity_plays (12);													// a movement value's sound: the entity is not read
	cl.frame.movevalues[1] = 33;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 33);
	cl_entities[PLAYERNUM + 1].serverframe = 0;
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 33);
	cl.playernum = -1;
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 33);
	ly[1].value = PM_NUM_VALUES - 1;									// the last of the frame's values
	cl.frame.movevalues[PM_NUM_VALUES - 1] = 77;
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 77);
	ly[1].value = 0;
	cl.frame.movevalues[0] = 21;
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 21);
}

// a sound of 0 or below is no sound: false and all 0, whichever source, even with a curve that cannot be read
static void test_layer_no_sound (void)
{
	static const kpm_point_t	line[] = { { 0, 1 }, { 1, 2 } };
	kpm_layer_t					*ly;
	clpresent_t					p;
	cllayer_t					out;

	reset ();
	p = layers_present (&ly);
	ly[1].volume = layer_curve (0, KPM_SIGNAL_LOCAL, 0, line, 2);		// over a signal that cannot be read: no local words
	cl.frame.movevalues[1] = 0;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 1, &out) && Layer_Zero (&out));
	cl.frame.movevalues[1] = -1;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 1, &out) && Layer_Zero (&out));
	cl.frame.movevalues[1] = INT_MIN;
	TEST_CHECK (!CL_PresentLayer (&p, 1, &out) && Layer_Zero (&out));
	cl.frame.movevalues[1] = 1;											// a sound of 1 is one
	local_bits (0);
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 1);

	cl.frame.serverframe = SOUND_FRAME;									// the entity's sound 0
	cl.playernum = PLAYERNUM;
	cl_entities[PLAYERNUM + 1].serverframe = SOUND_FRAME;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && Layer_Zero (&out));
}

// with no points a curve gives its default: volume 1, gain 1, pitch 1 and lowpass 0 (none); the layer is true
static void test_layer_defaults (void)
{
	kpm_layer_t	*ly;
	clpresent_t	p;
	cllayer_t	out;

	reset ();
	p = layers_present (&ly);
	entity_plays (12);
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentLayer (&p, 0, &out));
	TEST_CHECK (out.sound == 12 && out.volume == 1 && out.pitch == 1 && out.lowpass == 0);

	ly[0].volume.points.offset = 12345;									// the offset of a curve with no points is not read
	ly[0].pitch.points.size = 3;
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.volume == 1 && out.pitch == 1 && out.lowpass == 0);

	cl.frame.movevalues[1] = 4;											// the value's sound has the same
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 4 && out.volume == 1 && out.pitch == 1
		&& out.lowpass == 0);
}

// the volume is volume times gain, held to 1: 0 stays 0, a product below 1 is exact, 1 and above is 1, and the product
// of the largest floats does not overflow
static void test_layer_volume_gain (void)
{
	static const struct
	{
		float	volume, gain, expect;
	} cases[] = {
		{ 0.5f, 0.5f, 0.25f },
		{ 0.75f, 0.5f, 0.375f },
		{ 1, 1, 1 },
		{ 0, 1, 0 },
		{ 1, 0, 0 },
		{ 0, 0, 0 },
		{ 0, FLT_MAX, 0 },
		{ FLT_MAX, 0, 0 },
		{ 2, 0.5f, 1 },
		{ 2, 0.25f, 0.5f },
		{ 0.5f, 3, 1 },
		{ 1.0000001f, 1, 1 },
		{ 2, 2, 1 },
		{ FLT_MAX, FLT_MAX, 1 },
		{ FLT_MAX, 1, 1 },
		{ FLT_MIN, 1, FLT_MIN },
		{ 0.1f, 0.1f, (float)((double)0.1f * 0.1f) },			// the product in double, rounded to float
	};
	kpm_layer_t	*ly;
	clpresent_t	p;
	cllayer_t	out;
	int			i;

	reset ();
	p = layers_present (&ly);
	entity_plays (12);
	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		const float	expect = cases[i].expect;

		ly[0].volume = layer_constant (0, cases[i].volume);
		ly[0].gain = layer_constant (1, cases[i].gain);
		memset (&out, 0xFF, sizeof(out));
		TEST_CASE_ ("%g times %g", cases[i].volume, cases[i].gain);
		TEST_CHECK (CL_PresentLayer (&p, 0, &out));
		TEST_CHECK_ (out.volume == expect, "volume %g, not %g", out.volume, expect);
	}

	// the volume alone, and the gain alone: the other is 1
	ly[0].volume = layer_constant (0, 0.5f);
	memset (&ly[0].gain, 0, sizeof(ly[0].gain));
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.volume == 0.5f);
	memset (&ly[0].volume, 0, sizeof(ly[0].volume));
	ly[0].gain = layer_constant (1, 0.25f);
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.volume == 0.25f);

	// two signals: the volume over local float 0, the gain over local float 1
	{
		static const kpm_point_t	line[] = { { 0, 0 }, { 1, 1 } };

		local_bits (0);
		ly[0].volume = layer_curve (0, KPM_SIGNAL_LOCAL, 0, line, 2);
		ly[0].gain = layer_curve (1, KPM_SIGNAL_LOCAL, 1, line, 2);
		set_float (&fake_words[0], 0.5f);
		set_float (&fake_words[1], 0.5f);
		TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.volume == 0.25f);
		set_float (&fake_words[1], 5);									// the curve holds its last y, 1
		TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.volume == 0.5f);
		set_float (&fake_words[0], -3);									// and its first, 0
		TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.volume == 0);
	}
}

// the pitch and the lowpass cut-off are the curves' values, as they are: not held to the mixer's range here
static void test_layer_pitch_lowpass (void)
{
	static const kpm_point_t	line[] = { { 0, 0.5f }, { 1, 2 } };
	kpm_layer_t					*ly;
	clpresent_t					p;
	cllayer_t					out;

	reset ();
	p = layers_present (&ly);
	entity_plays (12);
	ly[0].pitch = layer_constant (2, 3);
	ly[0].lowpass = layer_constant (3, 800);
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentLayer (&p, 0, &out));
	TEST_CHECK (out.pitch == 3 && out.lowpass == 800 && out.volume == 1);

	ly[0].pitch = layer_constant (2, 100);								// past what the mixer plays: still the curve's
	ly[0].lowpass = layer_constant (3, FLT_MAX);
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.pitch == 100 && out.lowpass == FLT_MAX);
	ly[0].pitch = layer_constant (2, 0.01f);
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.pitch == 0.01f);

	local_bits (0);														// over the speed's twin: a local float
	ly[0].pitch = layer_curve (2, KPM_SIGNAL_LOCAL, 0, line, 2);
	ly[0].lowpass = layer_curve (3, KPM_SIGNAL_LOCAL, 1, line, 2);
	set_float (&fake_words[0], 0.5f);
	set_float (&fake_words[1], 1);
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.pitch == 1.25f && out.lowpass == 2);
	set_float (&fake_words[0], 0);
	set_float (&fake_words[1], 0);
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.pitch == 0.5f && out.lowpass == 0.5f);

	ly[1].pitch = layer_constant (2, 1.5f);								// the second layer reads its own curves
	cl.frame.movevalues[1] = 9;
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 9 && out.pitch == 1.5f && out.lowpass == 0);
}

// a curve whose signal cannot be read or is not finite turns the layer off, whichever of the four it is: false and
// all 0; so does a signal of another movement type's local words
static void test_layer_unreadable (void)
{
	static const kpm_point_t	line[] = { { 0, 1 }, { 1, 2 } };
	cllayer_t					out;
	kpm_layer_t					*ly;
	clpresent_t					p;
	kpm_curve_t					*curves[4];
	int							i;

	reset ();
	p = layers_present (&ly);
	entity_plays (12);
	curves[0] = &ly[0].volume;
	curves[1] = &ly[0].gain;
	curves[2] = &ly[0].pitch;
	curves[3] = &ly[0].lowpass;
	for (i = 0; i < 4; i++)
	{
		local_bits (0);
		*curves[i] = layer_curve (i, KPM_SIGNAL_LOCAL, 0, line, 2);
		set_float (&fake_words[0], 0.5f);
		TEST_CASE_ ("curve %d", i);
		TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 12);

		set_float (&fake_words[0], NAN);
		memset (&out, 0xFF, sizeof(out));
		TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && Layer_Zero (&out));
		set_float (&fake_words[0], INFINITY);
		memset (&out, 0xFF, sizeof(out));
		TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && Layer_Zero (&out));
		set_float (&fake_words[0], 0.5f);

		fake_local_mode = MODE + 1;										// the words are another movement type's
		memset (&out, 0xFF, sizeof(out));
		TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && Layer_Zero (&out));
		fake_local_mode = MODE;

		fake_has_local = false;											// no words
		memset (&out, 0xFF, sizeof(out));
		TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && Layer_Zero (&out));

		memset (curves[i], 0, sizeof(*curves[i]));
	}
	local_bits (0);
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 12 && out.volume == 1);
}

// the entity whose loop sound the layers play: the player's entity while it is in the frame and a layer's sound is
// KPM_SOUND_ENTITY, whatever that layer evaluates to; else none
static void test_loop_entity (void)
{
	static const kpm_point_t	line[] = { { 0, 1 }, { 1, 2 } };
	kpm_layer_t					*ly;
	clpresent_t					p;
	cllayer_t					out;

	reset ();
	p = layers_present (&ly);
	entity_plays (12);
	TEST_CHECK (CL_PresentLoopEntity (&p) == PLAYERNUM + 1);

	cl_entities[PLAYERNUM + 1].current.sound = 0;						// the entity plays none: still the entity
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && CL_PresentLoopEntity (&p) == PLAYERNUM + 1);
	entity_plays (12);
	ly[0].volume = layer_curve (0, KPM_SIGNAL_LOCAL, 0, line, 2);		// the layer is off (no local words): still
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && CL_PresentLoopEntity (&p) == PLAYERNUM + 1);
	memset (&ly[0].volume, 0, sizeof(ly[0].volume));

	cl_entities[PLAYERNUM + 1].serverframe = SOUND_FRAME - 1;			// the entity is not in this frame
	TEST_CHECK (CL_PresentLoopEntity (&p) == 0);
	cl_entities[PLAYERNUM + 1].serverframe = SOUND_FRAME;

	cl.playernum = 0;													// the first and the last player entities
	cl_entities[1].serverframe = SOUND_FRAME;
	TEST_CHECK (CL_PresentLoopEntity (&p) == 1);
	cl.playernum = MAX_CLIENTS - 1;
	cl_entities[MAX_CLIENTS].serverframe = SOUND_FRAME;
	TEST_CHECK (CL_PresentLoopEntity (&p) == MAX_CLIENTS);
	cl_entities[MAX_CLIENTS + 1].serverframe = SOUND_FRAME;				// a player number out of range: none
	cl_entities[0].serverframe = SOUND_FRAME;
	cl.playernum = MAX_CLIENTS;
	TEST_CHECK (CL_PresentLoopEntity (&p) == 0);
	cl.playernum = -1;
	TEST_CHECK (CL_PresentLoopEntity (&p) == 0);
	cl.playernum = INT_MAX;
	TEST_CHECK (CL_PresentLoopEntity (&p) == 0);
	cl.playernum = PLAYERNUM;

	ly[0].sound = KPM_SOUND_VALUE;										// the entity's layer second in the table
	ly[1].sound = KPM_SOUND_ENTITY;
	ly[1].value = 0;
	TEST_CHECK (CL_PresentLoopEntity (&p) == PLAYERNUM + 1);
	ly[1].sound = KPM_SOUND_VALUE;										// value layers only: none
	TEST_CHECK (CL_PresentLoopEntity (&p) == 0);
	ly[0].sound = KPM_SOUND_ENTITY;
	p.num_layers = 0;													// no layers: none
	p.layers = NULL;
	TEST_CHECK (CL_PresentLoopEntity (&p) == 0);
}

// ---- CL_PresentLayer: a layer of names ----

// the level's sound table: entry 0 (empty), then the names given
static void level_has (const char *const *names, int count)
{
	int		i;

	fake_sounds[0] = "";
	for (i = 0; i < count; i++)
		fake_sounds[i + 1] = names[i];
	fake_sound_count = count + 1;
}
#define LEVEL(...)	do { static const char *const level_[] = { __VA_ARGS__ }; \
						level_has (level_, (int)(sizeof(level_) / sizeof(level_[0]))); } while (0)

// how many times text occurs in the log
static int log_count (const char *text)
{
	int			n = 0;
	const char	*at = fake_log;

	while ((at = strstr (at, text)) != NULL)
	{
		n++;
		at += strlen (text);
	}
	return n;
}

// layer 0 of layers_present plays the first count names of "gen/a.wav", "gen/b.wav", "gen/c.wav" and "gen/d.wav" (in
// the image at OFF_NAMES), picked by pick (a signal, or none)
static clpresent_t names_present (kpm_layer_t **layers, int count, kpm_signal_t pick)
{
	clpresent_t			p = layers_present (layers);
	kpm_sound_t			*names = (kpm_sound_t *)(IMAGE + OFF_NAMES);
	static const char	*const text[4] = { "gen/a.wav", "gen/b.wav", "gen/c.wav", "gen/d.wav" };
	int					i;

	for (i = 0; i < count; i++)
		strcpy (names[i].name, text[i]);
	(*layers)[0].sound = KPM_SOUND_NAMES;
	(*layers)[0].names.offset = OFF_NAMES;
	(*layers)[0].names.count = count;
	(*layers)[0].names.size = sizeof(kpm_sound_t);
	(*layers)[0].pick = pick;
	return p;
}

static kpm_signal_t signal_of (int source, int index)
{
	kpm_signal_t	s;

	s.source = source;
	s.index = index;
	return s;
}

// with no pick the first name plays, as the level's sound of that name; the player's entity is not read, and the
// layer's curves apply
static void test_names_first (void)
{
	static const kpm_point_t	half = { 0, 0.5f };
	kpm_layer_t					*ly;
	clpresent_t					p;
	cllayer_t					out;

	reset ();
	p = names_present (&ly, 3, signal_of (KPM_SIGNAL_NONE, 0));
	LEVEL ("x.wav", "gen/a.wav", "gen/b.wav", "gen/c.wav");
	entity_plays (12);
	ly[0].volume = layer_curve (0, KPM_SIGNAL_NONE, 0, &half, 1);
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (CL_PresentLayer (&p, 0, &out));
	TEST_CHECK (out.sound == 2 && out.volume == 0.5f);

	cl_entities[PLAYERNUM + 1].serverframe = 0;							// the entity's frame does not matter
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 2 && out.entity == 0);

	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_NONE, 0));			// one name
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 2);
}

// the pick's value (a local or a record integer word) chooses the name, from the first to the last
static void test_names_pick (void)
{
	static const int	sources[2] = { KPM_SIGNAL_LOCAL_INT, KPM_SIGNAL_RECORD_INT };
	kpm_layer_t			*ly;
	clpresent_t			p;
	cllayer_t			out;
	int					s, i;

	for (s = 0; s < 2; s++)
	{
		reset ();
		p = names_present (&ly, 3, signal_of (sources[s], 0));
		LEVEL ("gen/c.wav", "gen/a.wav", "gen/b.wav");				// c at 1, a at 2, b at 3
		local_bits (0);
		for (i = 0; i < 3; i++)
		{
			fake_words[2] = i;
			cl.pred.state.words[2] = i;
			memset (&out, 0xFF, sizeof(out));
			TEST_CASE_ ("%s pick %d", s ? "record" : "local", i);
			TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == (i == 0 ? 2 : i == 1 ? 3 : 1) && out.entity == 0);
		}
		TEST_CHECK (fake_size_calls == 3);									// each name looked for once, then kept
		for (i = 0; i < 3; i++)
		{
			fake_words[2] = i;
			cl.pred.state.words[2] = i;
			TEST_CHECK (CL_PresentLayer (&p, 0, &out));
		}
		TEST_CHECK (fake_size_calls == 3);
	}
}

// a pick below 0 or at the number of names and past is silent: false and all 0, with one name or several
static void test_names_pick_outside (void)
{
	static const int	picks[] = { -1, 3, 4, 100, INT_MIN, INT_MAX };
	cllayer_t			zero, out;
	kpm_layer_t			*ly;
	clpresent_t			p;
	int					i;

	reset ();
	memset (&zero, 0, sizeof(zero));
	p = names_present (&ly, 3, signal_of (KPM_SIGNAL_LOCAL_INT, 0));
	LEVEL ("gen/a.wav", "gen/b.wav", "gen/c.wav");
	local_bits (0);
	for (i = 0; i < (int)(sizeof(picks) / sizeof(picks[0])); i++)
	{
		fake_words[2] = picks[i];
		memset (&out, 0xFF, sizeof(out));
		TEST_CASE_ ("pick %d", picks[i]);
		TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && !memcmp (&out, &zero, sizeof(out)));
	}
	fake_words[2] = 2;													// the last name
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 3);

	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_LOCAL_INT, 0));
	fake_words[2] = 1;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
	fake_words[2] = 0;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 1);
}

// a pick that cannot be read (another movement type's words or record, none, an index past the counts) is silent
static void test_names_pick_unreadable (void)
{
	cllayer_t		zero, out;
	kpm_layer_t		*ly;
	clpresent_t		p;

	reset ();
	memset (&zero, 0, sizeof(zero));
	LEVEL ("gen/a.wav", "gen/b.wav");
	p = names_present (&ly, 2, signal_of (KPM_SIGNAL_LOCAL_INT, 0));
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && !memcmp (&out, &zero, sizeof(out)));	// no local words
	local_bits (1);
	fake_words[2] = 1;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 2);
	fake_local_mode = MODE + 1;											// another movement type's
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && !memcmp (&out, &zero, sizeof(out)));
	fake_local_mode = MODE;
	ly[0].pick.index = 1;												// the copy has one integer word
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && !memcmp (&out, &zero, sizeof(out)));
	ly[0].pick.index = -1;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));

	ly[0].pick = signal_of (KPM_SIGNAL_RECORD_INT, 0);
	cl.pred.state.words[2] = 1;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 2);
	cl.pred.state.mode = MODE + 1;										// a record of another movement type
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && !memcmp (&out, &zero, sizeof(out)));
	cl.pred.state.mode = MODE;
	ly[0].pick.index = 1;												// past the declared integer words
	memset (&out, 0xFF, sizeof(out));
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && !memcmp (&out, &zero, sizeof(out)));
}

// the sound is the first entry of the level's table, above 0, that has the name; entry 0 is not looked at, and a
// longer name or a prefix is another name
static void test_names_found (void)
{
	kpm_layer_t		*ly;
	clpresent_t		p;
	cllayer_t		out;

	reset ();
	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_NONE, 0));
	LEVEL ("gen/a.wav", "gen/a.wav");
	fake_sounds[0] = "gen/a.wav";										// entry 0 is no sound
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 1);

	reset ();
	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_NONE, 0));
	LEVEL ("gen/a.wav2", "gen/a", "gen/A.wav", "gen/a.wav");
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 4);

	reset ();
	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_NONE, 0));
	fake_sounds[0] = "gen/a.wav";										// an empty level: the table has entry 0 only
	fake_sound_count = 1;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
}

// a name the level does not have is silent and reported once; it is looked for again once a server frame, so a sound
// registered later is found; an entry that no longer holds the name is looked for again
static void test_names_missing (void)
{
	static const char	text[] = "layer sound gen/a.wav: the level has no such sound";
	cllayer_t			zero, out;
	kpm_layer_t			*ly;
	clpresent_t			p;
	int					i;

	reset ();
	memset (&zero, 0, sizeof(zero));
	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_NONE, 0));
	LEVEL ("gen/b.wav");
	cl.frame.serverframe = 10;
	for (i = 0; i < 3; i++)
	{
		memset (&out, 0xFF, sizeof(out));
		TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && !memcmp (&out, &zero, sizeof(out)));
	}
	TEST_CHECK (fake_size_calls == 1 && log_count (text) == 1);			// looked for once, reported once
	TEST_MSG ("%s", fake_log);

	LEVEL ("gen/b.wav", "gen/a.wav");									// registered in the same frame: not looked for yet
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out) && fake_size_calls == 1);

	cl.frame.serverframe = 11;											// the next frame looks again
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 2 && fake_size_calls == 2);
	TEST_CHECK (log_count (text) == 1);
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 2 && fake_size_calls == 2);	// found: kept

	reset ();
	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_NONE, 0));
	LEVEL ("gen/b.wav");
	cl.frame.serverframe = 20;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
	cl.frame.serverframe = 21;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
	cl.frame.serverframe = 22;
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
	TEST_CHECK (fake_size_calls == 3 && log_count (text) == 1);
	TEST_MSG ("%s", fake_log);

	reset ();															// found, then the entry holds another name
	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_NONE, 0));
	LEVEL ("gen/b.wav", "gen/a.wav");
	cl.frame.serverframe = 30;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 2);
	LEVEL ("gen/b.wav", "gen/c.wav", "gen/a.wav");
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 3);		// looked for again at once
	LEVEL ("gen/b.wav", "gen/c.wav", "gen/d.wav");
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));						// gone: silent
	TEST_CHECK (log_count (text) == 1);
}

// a new level (another servercount) looks again, even in the same server frame, and does not use the last level's
// index or its missing mark
static void test_names_new_level (void)
{
	kpm_layer_t		*ly;
	clpresent_t		p;
	cllayer_t		out;

	reset ();
	p = names_present (&ly, 1, signal_of (KPM_SIGNAL_NONE, 0));
	LEVEL ("gen/a.wav");
	cl.frame.serverframe = 5;
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 1);
	cl.servercount++;
	LEVEL ("x.wav", "y.wav", "gen/a.wav");
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 3);

	cl.servercount++;													// a level without the sound
	LEVEL ("x.wav");
	TEST_CHECK (!CL_PresentLayer (&p, 0, &out));
	cl.servercount++;													// the next has it, in the same frame
	LEVEL ("gen/a.wav");
	TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 1);
}

// two names whose addresses are 4096 bytes apart share a cache slot: each layer still plays the sound of its own name
static void test_names_shared_slot (void)
{
	static union { byte bytes[4096 + 64]; double aligned; } big;
	static kpm_layer_t	layers[2];
	kpm_sound_t			*first = (kpm_sound_t *)big.bytes, *second = (kpm_sound_t *)(big.bytes + 4096);
	clpresent_t			p;
	cllayer_t			out;
	int					i;

	reset ();
	memset (big.bytes, 0, sizeof(big.bytes));
	memset (layers, 0, sizeof(layers));
	strcpy (first->name, "gen/a.wav");
	strcpy (second->name, "gen/b.wav");
	for (i = 0; i < 2; i++)
	{
		layers[i].sound = KPM_SOUND_NAMES;
		layers[i].names.offset = i ? 4096 : 0;
		layers[i].names.count = 1;
		layers[i].names.size = sizeof(kpm_sound_t);
	}
	p = present_of ();
	p.module.image = big.bytes;
	p.layers = layers;
	p.num_layers = 2;
	LEVEL ("gen/b.wav", "gen/a.wav");
	for (i = 0; i < 4; i++)
	{
		TEST_CASE_ ("round %d", i);
		TEST_CHECK (CL_PresentLayer (&p, 0, &out) && out.sound == 2);
		TEST_CHECK (CL_PresentLayer (&p, 1, &out) && out.sound == 1);
	}
	i = fake_size_calls;
	TEST_CHECK (CL_PresentLayer (&p, 1, &out) && CL_PresentLayer (&p, 1, &out) && out.sound == 1);
	TEST_CHECK (fake_size_calls == i);									// while it holds the slot a name is kept
}

TEST_LIST = {
	{ "present_none", test_present_none },
	{ "present_no_entry", test_present_no_entry },
	{ "present_heading", test_present_heading },
	{ "present_velocity", test_present_velocity },
	{ "present_camera", test_present_camera },
	{ "present_effects", test_present_effects },
	{ "present_layers", test_present_layers },
	{ "curve_at_edges", test_curve_at_edges },
	{ "curve_at_shared", test_curve_at_shared },
	{ "curve_at_segments", test_curve_at_segments },
	{ "curve_at_held", test_curve_at_held },
	{ "curve_few_points", test_curve_few_points },
	{ "curve_sources", test_curve_sources },
	{ "curve_local_unreadable", test_curve_local_unreadable },
	{ "curve_record_unreadable", test_curve_record_unreadable },
	{ "curve_not_finite", test_curve_not_finite },
	{ "effect_no_gate", test_effect_no_gate },
	{ "effect_gate_bits", test_effect_gate_bits },
	{ "effect_gate_unreadable", test_effect_gate_unreadable },
	{ "effect_rate", test_effect_rate },
	{ "layer_sources", test_layer_sources },
	{ "layer_no_sound", test_layer_no_sound },
	{ "layer_defaults", test_layer_defaults },
	{ "layer_volume_gain", test_layer_volume_gain },
	{ "layer_pitch_lowpass", test_layer_pitch_lowpass },
	{ "layer_unreadable", test_layer_unreadable },
	{ "loop_entity", test_loop_entity },
	{ "names_first", test_names_first },
	{ "names_pick", test_names_pick },
	{ "names_pick_outside", test_names_pick_outside },
	{ "names_pick_unreadable", test_names_pick_unreadable },
	{ "names_found", test_names_found },
	{ "names_missing", test_names_missing },
	{ "names_new_level", test_names_new_level },
	{ "names_shared_slot", test_names_shared_slot },
	{ NULL, NULL }
};
