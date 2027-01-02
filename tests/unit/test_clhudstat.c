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
// unit tests of the client's stat bindings (client/cl_hudstat.c, game/kp_hud.h): what a frame works out, and the stat a
// layout reads
//
// Partitions of a binding's stat in a frame (what, partition, case):
//
//   prediction     the client predicts its own player: the binding applies                 number_from_record
//                  it does not: the server's stat                                          no_prediction
//   movement type  the one the run ended in: applies; another: the server's stat           another_mode
//   the source     a record word of the mode the module runs, the state's mode the same    number_from_record
//                  a record of another mode, or a module that does not run the mode        record_of_another_mode
//                  a word past the count, or a float not finite                            word_past_count,
//                                                                                          not_finite_word
//                  the speed, from the velocity the run ended with                         speed
//   two bindings   on one stat and mode: the lower one takes it, even when its number      lower_binding_wins
//                  fails
//                  on one stat in two modes: each in its own                               one_stat_two_modes
//   the hold       kept under the same binding in the frame before; not after a frame      hold_same_binding
//                  without it, nor after the binding is set again, nor under another
//                  binding of the stat
//   the value      a bad one is refused, with one line a level                             refused_value
//   the read       no binding in this frame: the server's value                            server_stat
#include <string.h>
#include "acutest.h"
#include "fakes.h"
#include "fakes_clhudstat.h"
#include "../../client/client.h"
#include "../../qcommon/hudstat.h"

#define MODE	16		// the movement type of the module the fake client runs

static clhudstat_t	h;

static void start (void)
{
	Fake_Reset ();
	KPLog_OnceClear (LO_CLIENT_LEVEL);
	memset (&h, 0, sizeof(h));
	memset (&fake_client_module, 0, sizeof(fake_client_module));
	fake_client_module.runs = true;
	fake_client_module.mode = MODE;
	fake_client_module.floats = 2;
	fake_client_module.ints = 2;
}

// binding index becomes b, sent as its wire text
static void set_binding (int index, const kp_hud_binding_t *b)
{
	char	text[HUDSTAT_TEXT_LONGEST + 1];

	TEST_ASSERT (HudStat_Text (b, text, sizeof(text)));
	CL_HudStatSet (&h, index, text, strlen (text), 100);
}

static void set_number (int index, int stat, int mode, int source, int word)
{
	const kp_hud_binding_t	b = { .size = (int32_t)sizeof(kp_hud_binding_t), .stat = stat, .mode = mode,
		.source = source, .index = word, .kind = KP_HUD_BIND_KIND_NUMBER, .factor = 1 };

	set_binding (index, &b);
}

// a picture stat in mode from source: 10 pictures from image 2, a level per unit, a hold of a half
static void set_picture (int index, int stat, int mode, int source)
{
	const kp_hud_binding_t	b = { .size = (int32_t)sizeof(kp_hud_binding_t), .stat = stat, .mode = mode,
		.source = source, .kind = KP_HUD_BIND_KIND_PICTURE, .factor = 1, .base = 2, .levels = 10, .hold = 0.5f };

	set_binding (index, &b);
}

// a prediction run that ended in MODE with x in float word 0 of the record
static prediction_t ended (float x)
{
	prediction_t	p;

	memset (&p, 0, sizeof(p));
	p.end.pm_type = MODE;
	p.end.state.mode = MODE;
	memcpy (&p.end.state.words[0], &x, sizeof(x));
	return p;
}

static void test_server_stat (void)
{
	start ();
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7);
	TEST_CHECK (CL_HudStat (&h, 0, -3) == -3);
	TEST_CHECK (CL_HudStat (&h, -1, 5) == 5 && CL_HudStat (&h, MAX_STATS, 6) == 6);
}

static void test_number_from_record (void)
{
	prediction_t	p = ended (3.5f);

	start ();
	set_number (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 4);			// a half rounds away from 0
	TEST_CHECK (CL_HudStat (&h, 14, 7) == 7);
	p = ended (-3.5f);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == -4);
	p.end.state.words[2] = 123;
	set_number (1, 16, MODE, KP_HUD_BIND_SOURCE_RECORD_INT, 0);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 16, 7) == 123);
}

static void test_no_prediction (void)
{
	prediction_t	p = ended (3);

	start ();
	set_number (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 3);
	CL_HudStatFrame (&h, &p, false);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 3);
}

static void test_another_mode (void)
{
	prediction_t	p = ended (3);

	start ();
	set_number (0, 15, MODE + 1, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7);
	p.end.pm_type = MODE + 1;
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7);		// the module does not run MODE + 1
}

static void test_record_of_another_mode (void)
{
	prediction_t	p = ended (3);

	start ();
	set_number (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	p.end.state.mode = MODE + 1;
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7);
	p.end.state.mode = MODE;
	fake_client_module.mode = MODE + 1;				// the module does not run MODE
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7);
	fake_client_module.mode = MODE;
	fake_client_module.runs = false;
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7);
}

static void test_word_past_count (void)
{
	prediction_t	p = ended (3);

	start ();
	fake_client_module.floats = 1;
	fake_client_module.ints = 1;
	set_number (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 1);
	set_number (1, 16, MODE, KP_HUD_BIND_SOURCE_RECORD_INT, 1);
	set_number (2, 17, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7 && CL_HudStat (&h, 16, 7) == 7);
	TEST_CHECK (CL_HudStat (&h, 17, 7) == 3);
}

static void test_not_finite_word (void)
{
	static const unsigned	bits[] = { 0x7FC00000, 0x7F800000, 0xFF800000 };		// a NaN, and both infinities
	prediction_t			p = ended (0);
	size_t					i;

	start ();
	set_number (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	for (i = 0; i < sizeof(bits) / sizeof(bits[0]); i++)
	{
		memcpy (&p.end.state.words[0], &bits[i], sizeof(bits[i]));
		CL_HudStatFrame (&h, &p, true);
		TEST_CHECK_ (CL_HudStat (&h, 15, 7) == 7, "bits %08x", bits[i]);
	}
}

static void test_speed (void)
{
	prediction_t	p = ended (0);

	start ();
	fake_client_module.runs = false;			// SPEED needs no module
	set_number (0, 15, 0, KP_HUD_BIND_SOURCE_SPEED, 0);
	set_number (1, 16, 0, KP_HUD_BIND_SOURCE_SPEED, 1);
	p.end.pm_type = PM_NORMAL;
	p.end.velocity[0] = 24;
	p.end.velocity[1] = 0;
	p.end.velocity[2] = 32;
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 9) == 3 && CL_HudStat (&h, 16, 9) == 5);
	p.end.pm_type = PM_SPECTATOR;				// another movement type than the bindings': the server's
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 9) == 9 && CL_HudStat (&h, 16, 9) == 9);
	p.end.pm_type = PM_NORMAL;
	p.end.velocity[0] = 1 << 25;				// past the limit: the server's
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 9) == 9 && CL_HudStat (&h, 16, 9) == 9);
}

// the lower binding takes the stat even when its number fails: the higher one does not take it
static void test_lower_binding_wins (void)
{
	prediction_t	p = ended (3);

	const kp_hud_binding_t	twice = { .size = (int32_t)sizeof(kp_hud_binding_t), .stat = 15, .mode = MODE,
		.source = KP_HUD_BIND_SOURCE_RECORD_FLOAT, .kind = KP_HUD_BIND_KIND_NUMBER, .factor = 2 };

	start ();
	fake_client_module.floats = 1;
	set_number (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	set_binding (1, &twice);								// would show 6
	set_number (2, 16, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 1);		// past the floats: fails
	set_number (3, 16, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 3);
	TEST_CHECK (CL_HudStat (&h, 16, 7) == 7);
}

// two vehicles can bind the same stat: each binding applies in its own movement type
static void test_one_stat_two_modes (void)
{
	prediction_t	p = ended (0);

	start ();
	set_number (0, 15, PM_SPECTATOR, KP_HUD_BIND_SOURCE_SPEED, 0);
	set_number (1, 15, PM_NORMAL, KP_HUD_BIND_SOURCE_SPEED, 1);
	p.end.velocity[0] = 24;
	p.end.velocity[2] = 32;
	p.end.pm_type = PM_NORMAL;
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 9) == 5);
	p.end.pm_type = PM_SPECTATOR;
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 9) == 3);
}

// a lower level is taken only below the level's edge less the hold, and only under the binding of the frame before
static void test_hold_same_binding (void)
{
	prediction_t	p = ended (5.2f);

	start ();
	set_picture (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 0) == 7);
	p = ended (4.8f);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 0) == 7);		// within the hold
	p = ended (4.4f);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 0) == 6);

	p = ended (5.2f);
	CL_HudStatFrame (&h, &p, true);
	p = ended (4.8f);
	CL_HudStatFrame (&h, &p, false);				// a frame without the binding ends the hold
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 0) == 6);

	p = ended (5.2f);
	CL_HudStatFrame (&h, &p, true);
	set_picture (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT);	// set again: the hold starts over
	p = ended (4.8f);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 0) == 6);

	p = ended (5.2f);
	CL_HudStatFrame (&h, &p, true);
	set_picture (1, 16, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT);	// another binding leaves stat 15's hold alone
	p = ended (4.8f);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 0) == 7);

	start ();											// stat 15 given by another binding in the frame before
	set_picture (0, 15, PM_NORMAL, KP_HUD_BIND_SOURCE_SPEED);
	set_picture (1, 15, PM_SPECTATOR, KP_HUD_BIND_SOURCE_SPEED);
	p = ended (0);
	p.end.pm_type = PM_NORMAL;
	p.end.velocity[0] = 42;								// 5.25: picture 7
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 0) == 7);
	p.end.pm_type = PM_SPECTATOR;
	p.end.velocity[0] = 38;								// 4.75: picture 6, not held at 7
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 0) == 6);
}

static void test_refused_value (void)
{
	static const char	bad[] = "15 16 1 0 1 1065353216 0 0 0 0 x";
	prediction_t		p = ended (3);

	start ();
	set_number (0, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	TEST_CHECK (h.count == 1 && h.bindings[0].size == (int32_t)sizeof(kp_hud_binding_t));
	CL_HudStatSet (&h, 0, bad, strlen (bad), 100);
	TEST_CHECK (h.bindings[0].size == 0 && h.count == 0);
	TEST_CHECK (strstr (fake_log, "KPNP: entry 0 of KP_hud_binding is not used (this client cannot read it): its stat "
		"shows the server's value\n") == fake_log);
	CL_HudStatSet (&h, 1, bad, strlen (bad), 100);
	CL_HudStatSet (&h, 2, "", 0, 100);
	TEST_CHECK_ (strchr (strchr (fake_log, '\n') + 1, '\n') == NULL, "one line a level: %s", fake_log);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 7);

	set_number (3, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	set_number (9, 16, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	TEST_CHECK (h.count == 10);
	CL_HudStatSet (&h, 9, NULL, 0, 100);
	TEST_CHECK (h.count == 4);
	CL_HudStatSet (&h, -1, bad, strlen (bad), 100);
	CL_HudStatSet (&h, KP_HUD_BINDINGS, bad, strlen (bad), 100);
	TEST_CHECK (h.count == 4);
}

// a binding past the table's last entry, or naming a stat past the stats, is not used
static void test_out_of_range (void)
{
	prediction_t	p = ended (3);

	start ();
	set_number (KP_HUD_BINDINGS - 1, 15, MODE, KP_HUD_BIND_SOURCE_RECORD_FLOAT, 0);
	TEST_CHECK (h.count == KP_HUD_BINDINGS);
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 3);
	h.bindings[0] = h.bindings[KP_HUD_BINDINGS - 1];
	h.bindings[0].stat = MAX_STATS;
	h.bindings[1] = h.bindings[0];
	h.bindings[1].stat = -1;
	CL_HudStatFrame (&h, &p, true);
	TEST_CHECK (CL_HudStat (&h, 15, 7) == 3);
}

TEST_LIST = {
	{ "server_stat", test_server_stat },
	{ "number_from_record", test_number_from_record },
	{ "no_prediction", test_no_prediction },
	{ "another_mode", test_another_mode },
	{ "record_of_another_mode", test_record_of_another_mode },
	{ "word_past_count", test_word_past_count },
	{ "not_finite_word", test_not_finite_word },
	{ "speed", test_speed },
	{ "lower_binding_wins", test_lower_binding_wins },
	{ "one_stat_two_modes", test_one_stat_two_modes },
	{ "hold_same_binding", test_hold_same_binding },
	{ "refused_value", test_refused_value },
	{ "out_of_range", test_out_of_range },
	{ NULL, NULL }
};
