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
// unit tests of the table of the entity extension (server/sv_entity.c, game/kp_entity.h). The extension list is a
// fake here: SV_RegisterExtension records each registration, and SV_ExtensionRequested answers a flag the test sets.
// The calls are stand-ins that count their calls and keep their arguments (unit.sventdir tests the real ones).
//
// Partitions (function, partition, case):
//
//   SV_EntityRegister   one name, KP_DRAFT_ENTITY_1; size the table's; every call present         registered
//                       a table cut short before a call: that call and the later ones absent;   cut_short
//                       size 0 and -1: none
//                       each member reaches its call with its arguments and returns its status  members
//   SV_EntityUsed       the flag SV_ExtensionRequested answers, asked for KP_DRAFT_ENTITY_1     used
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../server/sv_entity.h"

#define COUNT(a)	((int)(sizeof(a) / sizeof((a)[0])))

static int				registrations;		// SV_RegisterExtension's calls, and the last one's arguments
static const char		*registered_name;
static const void		*registered_table;
static qboolean			requested;			// what SV_ExtensionRequested answers
static const char		*requested_name;	// the name it was last asked for

// the last stand-in called: which, and its arguments
static struct
{
	int		calls;
	int32_t	entity;
	float	yaw, pitch;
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
	return 13;
}

int32_t KP_EXT_CALL SV_ShapeSetBall (int32_t entity, const float *centre, float radius)
{
	return 14;
}

int32_t KP_EXT_CALL SV_ShapeClear (int32_t entity)
{
	return 15;
}

int32_t KP_EXT_CALL SV_ShapeTouching (int32_t entity, int32_t other, int32_t *touching)
{
	return 16;
}

int32_t KP_EXT_CALL SV_ShapeSweep (int32_t entity, const float *end, int32_t contentmask, kp_trace_draft1_t *out)
{
	return 17;
}

// the table SV_EntityRegister gives
static const kp_entity_draft1_t *Table (void)
{
	SV_EntityRegister ();
	return registered_table;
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
	TEST_CHECK (KP_ENTITY_HAS (t, DirectionSet) && t->DirectionSet);
	TEST_CHECK (KP_ENTITY_HAS (t, DirectionClear) && t->DirectionClear);
}

// a call's place in the table: the offset of its first byte and of the byte after its last
#define CUT_AT(member)	{ offsetof (kp_entity_draft1_t, member), \
	offsetof (kp_entity_draft1_t, member) + sizeof(((kp_entity_draft1_t *)0)->member) }

// a table whose size ends inside a call, or just before it, has every call before that one and none from it on
static void test_cut_short (void)
{
	static const struct
	{
		size_t	start, end;
	} calls[] = { CUT_AT (DirectionSet), CUT_AT (DirectionClear) };
	kp_entity_draft1_t	t = *Table ();
	qboolean			has[COUNT (calls)];
	int					cut, i;

	for (cut = 0; cut < COUNT (calls); cut++)
	{
		t.size = (int32_t)calls[cut].end - 1;
		has[0] = KP_ENTITY_HAS (&t, DirectionSet);
		has[1] = KP_ENTITY_HAS (&t, DirectionClear);
		for (i = 0; i < COUNT (calls); i++)
		{
			TEST_CHECK (has[i] == (i < cut));
			TEST_MSG ("size %d: call %d", (int)t.size, i);
		}
		t.size = (int32_t)calls[cut].start;
		TEST_CHECK (!KP_ENTITY_HAS (&t, DirectionClear) && KP_ENTITY_HAS (&t, DirectionSet) == (cut > 0));
	}
	t.size = 0;
	TEST_CHECK (!KP_ENTITY_HAS (&t, DirectionSet));
	t.size = -1;
	TEST_CHECK (!KP_ENTITY_HAS (&t, DirectionSet));
}

// each member of the table calls its own function (a stand-in here) once, with its arguments, and returns its status
static void test_members (void)
{
	const kp_entity_draft1_t	*t = Table ();

	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->DirectionSet (3, 30.5f, -10) == 11);
	TEST_CHECK (called.calls == 1 && called.entity == 3 && called.yaw == 30.5f && called.pitch == -10);
	memset (&called, 0, sizeof(called));
	TEST_CHECK (t->DirectionClear (4) == 12);
	TEST_CHECK (called.calls == 1 && called.entity == 4);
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

TEST_LIST = {
	{ "registered", test_registered },
	{ "cut_short", test_cut_short },
	{ "members", test_members },
	{ "used", test_used },
	{ NULL, NULL }
};
