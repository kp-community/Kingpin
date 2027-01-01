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
// unit tests of the table of the entity extension (server/sv_entity.c, game/kp_entity.h). The extension list is a fake
// here: SV_RegisterExtension records each registration, and SV_ExtensionRequested answers a flag the test sets. The
// table's calls are stand-ins that count their calls and keep their arguments (unit.sventdir, unit.entshape,
// unit.svpartlayout and unit.sventlight test the real ones).
//
// Partitions (function, partition, case):
//
//   SV_EntityRegister   one name, KP_DRAFT_ENTITY_1; size the table's; every call present             registered
//                       a size that ends inside call k or just before it (call k at k pointers,     cut_short
//                       k = 1 to ENTITY_CALLS): the calls before k present, k and the later ones
//                       absent; size 0, -1 and a NULL table: none
//                       each member reaches its call with its arguments and returns its status      members,
//                       (the direction and shape calls, then the layout and light calls)   members_layout_light
//   SV_EntityUsed       the flag SV_ExtensionRequested answers, asked for KP_DRAFT_ENTITY_1         used
//   SV_EntityShutdown   clears directions, shapes, part layouts and lights                          shutdown
//   SV_EntityFrameEnd   each entity 1 to MAX_EDICTS - 1 not in use or at/past num_edicts dropped    frame_end
//                       from the four stores; num_edicts above MAX_EDICTS: to MAX_EDICTS - 1 only;
//                       entity 0 never; nothing before the extension is looked up, without edicts
//                       or without a game
#include "../../game/kp_entity.h"	// first: proves the extension header stands alone
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../server/sv_entity.h"

#define ENTITY_CALLS	12		// the number of calls in the table

static int				registrations;		// SV_RegisterExtension's calls, and the last one's arguments
static const char		*registered_name;
static const void		*registered_table;
static qboolean			requested;			// what SV_ExtensionRequested answers
static const char		*requested_name;	// the name it was last asked for

// the stand-ins' calls, and the last one's arguments
static struct
{
	int								calls;
	int32_t							entity, other, contentmask;
	float							yaw, pitch, radius;
	const float						*first, *second;	// first: mins, centre, end or a; second: maxs or b
	int32_t							*touching;
	kp_trace_draft1_t				*out;
	int32_t							layout, count, light;
	const kp_entity_layout_group_t	*groups;
	const char						*text;
} called;

void SV_RegisterExtension (const char *name, const void *table)
{
	registrations++;
	registered_name = name;
	registered_table = table;
}

qboolean SV_ExtensionRequested (const char *name)
{
	requested_name = name;
	return requested;
}

int32_t KP_EXT_CALL SV_DirectionSet (int32_t entity, float yaw, float pitch)
{
	called.calls++;
	called.entity = entity;
	called.yaw = yaw;
	called.pitch = pitch;
	return 11;
}

int32_t KP_EXT_CALL SV_DirectionClear (int32_t entity)
{
	called.calls++;
	called.entity = entity;
	return 12;
}

int32_t KP_EXT_CALL SV_ShapeSetBox (int32_t entity, const float *mins, const float *maxs)
{
	called.calls++;
	called.entity = entity;
	called.first = mins;
	called.second = maxs;
	return 13;
}

int32_t KP_EXT_CALL SV_ShapeSetBall (int32_t entity, const float *centre, float radius)
{
	called.calls++;
	called.entity = entity;
	called.first = centre;
	called.radius = radius;
	return 14;
}

int32_t KP_EXT_CALL SV_ShapeClear (int32_t entity)
{
	called.calls++;
	called.entity = entity;
	return 15;
}

int32_t KP_EXT_CALL SV_ShapeTouching (int32_t entity, int32_t other, int32_t *touching)
{
	called.calls++;
	called.entity = entity;
	called.other = other;
	called.touching = touching;
	return 16;
}

int32_t KP_EXT_CALL SV_ShapeSweep (int32_t entity, const float *end, int32_t contentmask, kp_trace_draft1_t *out)
{
	called.calls++;
	called.entity = entity;
	called.first = end;
	called.contentmask = contentmask;
	called.out = out;
	return 17;
}

int32_t KP_EXT_CALL SV_LayoutDefine (int32_t layout, const kp_entity_layout_group_t *groups, int32_t count)
{
	called.calls++;
	called.layout = layout;
	called.groups = groups;
	called.count = count;
	return 18;
}

int32_t KP_EXT_CALL SV_LayoutSet (int32_t entity, int32_t layout)
{
	called.calls++;
	called.entity = entity;
	called.layout = layout;
	return 19;
}

int32_t KP_EXT_CALL SV_LightDefine (int32_t light, const char *text)
{
	called.calls++;
	called.light = light;
	called.text = text;
	return 20;
}

int32_t KP_EXT_CALL SV_LightSet (int32_t entity, int32_t light)
{
	called.calls++;
	called.entity = entity;
	called.light = light;
	return 21;
}

int32_t KP_EXT_CALL SV_ShapeSetCapsule (int32_t entity, const float *a, const float *b, float radius)
{
	called.calls++;
	called.entity = entity;
	called.first = a;
	called.second = b;
	called.radius = radius;
	return 22;
}

// the stores' drops and shutdown clears: 0 direction, 1 shape, 2 layout, 3 light
#define STORES	4
static int				dropped[STORES][MAX_EDICTS];
static int				cleared[STORES];

void SV_EntityDirectionDrop (int number)
{
	dropped[0][number]++;
}

void SV_EntityShapeDrop (int number)
{
	dropped[1][number]++;
}

void SV_EntityPartLayoutDrop (int number)
{
	dropped[2][number]++;
}

void SV_EntityLightDrop (int number)
{
	dropped[3][number]++;
}

void SV_EntityDirectionsClear (void)
{
	cleared[0]++;
}

void SV_EntityShapesClear (void)
{
	cleared[1]++;
}

void SV_PartLayoutShutdown (void)
{
	cleared[2]++;
}

void SV_EntityLightShutdown (void)
{
	cleared[3]++;
}

game_export_t			*ge;
static game_export_t	test_ge;

// the table SV_EntityRegister gives
static const kp_entity_draft1_t *Table (void)
{
	SV_EntityRegister ();
	return registered_table;
}

// which of the calls table has, in the table's order
static void Has (const kp_entity_draft1_t *table, qboolean has[ENTITY_CALLS])
{
	has[0] = KP_ENTITY_HAS (table, DirectionSet);
	has[1] = KP_ENTITY_HAS (table, DirectionClear);
	has[2] = KP_ENTITY_HAS (table, ShapeSetBox);
	has[3] = KP_ENTITY_HAS (table, ShapeSetBall);
	has[4] = KP_ENTITY_HAS (table, ShapeClear);
	has[5] = KP_ENTITY_HAS (table, ShapeTouching);
	has[6] = KP_ENTITY_HAS (table, ShapeSweep);
	has[7] = KP_ENTITY_HAS (table, LayoutDefine);
	has[8] = KP_ENTITY_HAS (table, LayoutSet);
	has[9] = KP_ENTITY_HAS (table, LightDefine);
	has[10] = KP_ENTITY_HAS (table, LightSet);
	has[11] = KP_ENTITY_HAS (table, ShapeSetCapsule);
}

// checks that table has the calls before call k (1 to ENTITY_CALLS) and none from it on
static void HasBefore (const kp_entity_draft1_t *table, int k)
{
	qboolean	has[ENTITY_CALLS];
	int			i;

	Has (table, has);
	for (i = 0; i < ENTITY_CALLS; i++)
	{
		TEST_CHECK (has[i] == (i + 1 < k));
		TEST_MSG ("size %d: call %d", table ? (int)table->size : -1, i + 1);
	}
}

// one name is registered, KP_DRAFT_ENTITY_1; size is the table's, and every call is there
static void test_registered (void)
{
	const kp_entity_draft1_t	*t;

	registrations = 0;
	registered_name = NULL;
	registered_table = NULL;
	SV_EntityRegister ();
	t = registered_table;
	TEST_CHECK (registrations == 1 && registered_name && !strcmp (registered_name, KP_ENTITY_DRAFT1));
	TEST_ASSERT (t != NULL);
	TEST_CHECK (t->size == (int32_t)sizeof(kp_entity_draft1_t));
	HasBefore (t, ENTITY_CALLS + 1);
	TEST_CHECK (t->DirectionSet && t->DirectionClear);
	TEST_CHECK (t->ShapeSetBox && t->ShapeSetBall && t->ShapeClear && t->ShapeTouching && t->ShapeSweep);
	TEST_CHECK (t->LayoutDefine && t->LayoutSet);
	TEST_CHECK (t->LightDefine && t->LightSet);
	TEST_CHECK (t->ShapeSetCapsule);
}

// call k lies at k pointers from the table's start: a size that ends inside it, or just before it, has every call
// before it and none from it on
static void test_cut_short (void)
{
	kp_entity_draft1_t	t = *Table ();
	int					k;

	for (k = 1; k <= ENTITY_CALLS; k++)
	{
		t.size = (int32_t)((k + 1) * sizeof(void *)) - 1;
		HasBefore (&t, k);
		t.size = (int32_t)(k * sizeof(void *));
		HasBefore (&t, k);
	}
	t.size = 0;
	HasBefore (&t, 1);
	t.size = -1;
	HasBefore (&t, 1);
	HasBefore (NULL, 1);
}

// each direction and shape member of the table calls its own function (a stand-in here) once, with its arguments, and
// returns its status
static void test_members (void)
{
	const kp_entity_draft1_t	*t = Table ();
	const float					a[3] = { 1, 2, 3 }, b[3] = { 4, 5, 6 };
	int32_t						touching;
	kp_trace_draft1_t			out;

	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->DirectionSet (3, 30.5f, -10) == 11);
	TEST_CHECK (called.calls == 1 && called.entity == 3 && called.yaw == 30.5f && called.pitch == -10);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->DirectionClear (4) == 12);
	TEST_CHECK (called.calls == 1 && called.entity == 4);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->ShapeSetBox (5, a, b) == 13);
	TEST_CHECK (called.calls == 1 && called.entity == 5 && called.first == a && called.second == b);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->ShapeSetBall (6, b, 2.5f) == 14);
	TEST_CHECK (called.calls == 1 && called.entity == 6 && called.first == b && called.radius == 2.5f);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->ShapeClear (7) == 15);
	TEST_CHECK (called.calls == 1 && called.entity == 7);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->ShapeTouching (8, 9, &touching) == 16);
	TEST_CHECK (called.calls == 1 && called.entity == 8 && called.other == 9 && called.touching == &touching);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->ShapeSweep (10, a, MASK_SHOT, &out) == 17);
	TEST_CHECK (called.calls == 1 && called.entity == 10 && called.first == a && called.contentmask == MASK_SHOT
		&& called.out == &out);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->ShapeSetCapsule (17, a, b, 1.5f) == 22);
	TEST_CHECK (called.calls == 1 && called.entity == 17 && called.first == a && called.second == b
		&& called.radius == 1.5f);
}

// the layout and light members, as test_members
static void test_members_layout_light (void)
{
	const kp_entity_draft1_t	*t = Table ();
	kp_entity_layout_group_t	groups[2];
	const char					*text = "{ kind spot }";

	memset (groups, 0, sizeof(groups));
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->LayoutDefine (11, groups, 2) == 18);
	TEST_CHECK (called.calls == 1 && called.layout == 11 && called.groups == groups && called.count == 2);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->LayoutSet (12, 13) == 19);
	TEST_CHECK (called.calls == 1 && called.entity == 12 && called.layout == 13);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->LightDefine (14, text) == 20);
	TEST_CHECK (called.calls == 1 && called.light == 14 && called.text == text);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->LightSet (15, 16) == 21);
	TEST_CHECK (called.calls == 1 && called.entity == 15 && called.light == 16);
}

// SV_EntityUsed answers whether the library has looked KP_DRAFT_ENTITY_1 up
static void test_used (void)
{
	requested = false;
	requested_name = NULL;
	TEST_CHECK (!SV_EntityUsed ());
	TEST_CHECK (requested_name && !strcmp (requested_name, KP_ENTITY_DRAFT1));
	requested = true;
	requested_name = NULL;
	TEST_CHECK (SV_EntityUsed ());
	TEST_CHECK (requested_name && !strcmp (requested_name, KP_ENTITY_DRAFT1));
}

// SV_EntityShutdown clears each store once
static void test_shutdown (void)
{
	int		s;

	memset (cleared, 0, sizeof(cleared));
	SV_EntityShutdown ();
	for (s = 0; s < STORES; s++)
		TEST_CHECK_ (cleared[s] == 1, "store %d", s);
}

// whether entity e was dropped from every store count times
static qboolean DroppedFromAll (int e, int count)
{
	int		s;

	for (s = 0; s < STORES; s++)
		if (dropped[s][e] != count)
			return false;
	return true;
}

// after the library's frame each entity from 1 to MAX_EDICTS - 1 that is not in use or at/past num_edicts is dropped
// from every store without reading past num_edicts or MAX_EDICTS; nothing is read while the library has not looked the
// extension up, or has no edicts
static void test_frame_end (void)
{
	edict_t	*edicts = calloc (MAX_EDICTS, sizeof(edict_t));	// exactly MAX_EDICTS: a sanitizer sees a read past them
	int		e;

	TEST_ASSERT (edicts != NULL);
	for (e = 0; e < MAX_EDICTS; e++)
		edicts[e].inuse = e != 3 && e != 7;
	edicts[0].inuse = false;
	test_ge.edicts = edicts;
	test_ge.edict_size = (int)sizeof(edict_t);
	test_ge.num_edicts = 7;
	ge = &test_ge;
	memset (dropped, 0, sizeof(dropped));
	requested = false;
	SV_EntityFrameEnd ();
	TEST_CHECK (DroppedFromAll (3, 0));
	requested = true;
	SV_EntityFrameEnd ();
	for (e = 0; e < MAX_EDICTS; e++)
		TEST_CHECK_ (DroppedFromAll (e, e == 3 || e >= 7), "entity %d", e);
	test_ge.num_edicts = MAX_EDICTS + 2;
	edicts[MAX_EDICTS - 1].inuse = false;
	SV_EntityFrameEnd ();
	TEST_CHECK (DroppedFromAll (3, 2) && DroppedFromAll (7, 2) && DroppedFromAll (8, 1)
		&& DroppedFromAll (MAX_EDICTS - 1, 2));
	TEST_CHECK (DroppedFromAll (0, 0));
	test_ge.edicts = NULL;
	SV_EntityFrameEnd ();
	ge = NULL;
	SV_EntityFrameEnd ();
	TEST_CHECK (DroppedFromAll (3, 2));
	requested = false;
	free (edicts);
}

TEST_LIST = {
	{ "registered", test_registered },
	{ "cut_short", test_cut_short },
	{ "members", test_members },
	{ "members_layout_light", test_members_layout_light },
	{ "used", test_used },
	{ "shutdown", test_shutdown },
	{ "frame_end", test_frame_end },
	{ NULL, NULL }
};
