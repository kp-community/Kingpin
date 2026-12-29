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
// unit tests of the client's table of the scene's poses (client/kppose.c)
#include "acutest.h"
#include "../../client/client.h"
#include "fakes.h"

// the engine services kppose.c calls, as the test controls them
refexport_t	re;

static int				in_scene;
static entity_t			scene_ents[8];
static int				scene_count;
static int				sent_calls;
static int				sent_poses, sent_refs, sent_pieces;
static rpose_t			sent_pose0;
static rpose_ref_t		sent_ref[8];
static float			sent_piece0[3][4];

int KP_FrameEventsInScene (void)
{
	return in_scene;
}

entity_t *KP_SceneEntity (int index, kpsceneentity_t *info)
{
	return in_scene && index >= 0 && index < scene_count ? &scene_ents[index] : NULL;
}

static void Fake_SetEntityPoses (const rposes_t *set)
{
	sent_calls++;
	sent_poses = set->num_poses;
	sent_refs = set->num_refs;
	sent_pieces = set->num_pieces;
	if (set->num_poses)
		sent_pose0 = set->poses[0];
	if (set->num_refs)
		memcpy (sent_ref, set->refs, set->num_refs * sizeof (sent_ref[0]));
	if (set->num_pieces)
		memcpy (sent_piece0, set->pieces[0].m, sizeof (sent_piece0));
}

// a fresh scene with the slot present and count entries
static void begin (int count)
{
	Fake_Reset ();
	KP_ScenePosesClear ();
	memset (scene_ents, 0, sizeof (scene_ents));
	scene_count = count;
	in_scene = 1;
	sent_calls = 0;
	re.SetEntityPoses = Fake_SetEntityPoses;
}

static const float	identity[2][3][4] =
{
	{ { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } },
	{ { 1, 0, 0, 5 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } }
};

static kppose_t make_pose (int pieces)
{
	kppose_t	pose = { KPPOSE_INIT };

	pose.num_pieces = pieces;
	pose.pieces = identity;
	return pose;
}

// outside the scene events every call is refused
static void test_refused_outside_scene (void)
{
	kppose_t	pose = make_pose (2);

	begin (2);
	in_scene = 0;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 0);
	in_scene = 1;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 1);
}

static void test_pose_add_refusals (void)
{
	kppose_t	pose;
	static float	many[RPOSE_MAX_PIECES + 1][3][4];
	int			i;

	begin (1);
	TEST_CHECK (KP_ScenePoseAdd (NULL) == 0);
	pose = make_pose (2);
	pose.size = (int)sizeof (kppose_t) + 4;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	pose.size = (int)offsetof (kppose_t, backlerp);
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	pose = make_pose (0);
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	pose = make_pose (RPOSE_MAX_PIECES + 1);
	pose.pieces = many;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	pose = make_pose (2);
	pose.pieces = NULL;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	pose = make_pose (2);
	pose.flags = 0x80;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	pose = make_pose (2);
	pose.flags = KP_POSE_LIGHTORIGIN;
	pose.size = (int)offsetof (kppose_t, lightorigin) + 4;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	// a record that ends at backlerp is accepted, with no flags
	pose = make_pose (2);
	pose.size = (int)(offsetof (kppose_t, backlerp) + sizeof (float));
	pose.flags = KP_POSE_LIGHTORIGIN;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 1);
	// the pose table fills
	pose = make_pose (1);
	for (i = 1; i < RPOSE_MAX_POSES; i++)
		TEST_CHECK (KP_ScenePoseAdd (&pose) == i + 1);
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
}

static void test_piece_table_full (void)
{
	static float	big[RPOSE_MAX_PIECES][3][4];
	kppose_t		pose = make_pose (RPOSE_MAX_PIECES);
	int				i;

	begin (1);
	pose.pieces = big;
	for (i = 0; i < RPOSE_MAX_SCENE_PIECES / RPOSE_MAX_PIECES && i < RPOSE_MAX_POSES; i++)
		TEST_CHECK (KP_ScenePoseAdd (&pose) == i + 1);
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	pose.num_pieces = 1;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
}

static void test_entity_pose_refusals (void)
{
	kppose_t	pose = make_pose (2);

	begin (2);
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 1);
	TEST_CHECK (KP_SceneEntityPose (-1, 1, 0) == 0);
	TEST_CHECK (KP_SceneEntityPose (2, 1, 0) == 0);
	TEST_CHECK (KP_SceneEntityPose (0, 0, 0) == 0);
	TEST_CHECK (KP_SceneEntityPose (0, 2, 0) == 0);
	TEST_CHECK (KP_SceneEntityPose (0, 1, -1) == 0);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 2) == 0);
	TEST_CHECK (scene_ents[0].anim == 0);
	// no slot: refused, anim untouched
	re.SetEntityPoses = NULL;
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 0);
	TEST_CHECK (scene_ents[0].anim == 0);
	re.SetEntityPoses = Fake_SetEntityPoses;
	TEST_CHECK (KP_SceneEntityPose (0, 1, 1) == 1);
	TEST_CHECK (scene_ents[0].anim == RPOSE_HANDLE);
}

// the refusal line is printed once for each reason in a scene
static void test_refusal_printed_once (void)
{
	begin (1);
	KP_ScenePoseAdd (NULL);
	KP_ScenePoseAdd (NULL);
	TEST_CHECK (strstr (fake_log, "no pose") != NULL);
	TEST_CHECK (strstr (strstr (fake_log, "no pose") + 1, "no pose") == NULL);
	KP_ScenePosesClear ();
	Fake_Reset ();
	KP_ScenePoseAdd (NULL);
	TEST_CHECK (strstr (fake_log, "no pose") != NULL);
}

// the caller's arrays changed after the call change nothing
static void test_copy_semantics (void)
{
	float		pieces[2][3][4];
	kppose_t	pose = make_pose (2);

	begin (1);
	memcpy (pieces, identity, sizeof (pieces));
	pose.pieces = pieces;
	pose.frame = 3;
	pose.oldframe = 2;
	pose.backlerp = 0.25f;
	pose.flags = KP_POSE_LIGHTORIGIN;
	pose.lightorigin[0] = 1;
	pose.lightorigin[1] = 2;
	pose.lightorigin[2] = 3;
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 1);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 1);
	memset (pieces, 0, sizeof (pieces));
	pose.frame = 99;
	pose.lightorigin[0] = 99;
	KP_ScenePosesSend ();
	TEST_CHECK (sent_calls == 1);
	TEST_CHECK (sent_pieces == 2);
	TEST_CHECK (sent_piece0[0][0] == 1 && sent_piece0[1][1] == 1);
	TEST_CHECK (sent_pose0.frame == 3 && sent_pose0.oldframe == 2 && sent_pose0.backlerp == 0.25f);
	TEST_CHECK (sent_pose0.flags == RPOSE_LIGHTORIGIN && sent_pose0.lightorigin[0] == 1 && sent_pose0.lightorigin[2] == 3);
	TEST_CHECK (sent_pose0.first_piece == 0 && sent_pose0.num_pieces == 2);
}

// one pose serves two entries; each has its own reference and first piece
static void test_shared_pose (void)
{
	kppose_t	a = make_pose (2), b = make_pose (1);

	begin (3);
	TEST_CHECK (KP_ScenePoseAdd (&a) == 1);
	TEST_CHECK (KP_ScenePoseAdd (&b) == 2);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 1);
	TEST_CHECK (KP_SceneEntityPose (2, 1, 1) == 1);
	TEST_CHECK (scene_ents[0].anim == RPOSE_HANDLE && scene_ents[2].anim == RPOSE_HANDLE + 1);
	TEST_CHECK (scene_ents[1].anim == 0);
	KP_ScenePosesSend ();
	TEST_CHECK (sent_poses == 2 && sent_refs == 2);
	TEST_CHECK (sent_ref[0].pose == 0 && sent_ref[0].first == 0);
	TEST_CHECK (sent_ref[1].pose == 0 && sent_ref[1].first == 1);
}

// an entry posed twice keeps its reference; the last call wins
static void test_entry_posed_twice (void)
{
	kppose_t	a = make_pose (2), b = make_pose (2);

	begin (1);
	TEST_CHECK (KP_ScenePoseAdd (&a) == 1);
	TEST_CHECK (KP_ScenePoseAdd (&b) == 2);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 1);
	TEST_CHECK (KP_SceneEntityPose (0, 2, 1) == 1);
	TEST_CHECK (scene_ents[0].anim == RPOSE_HANDLE);
	KP_ScenePosesSend ();
	TEST_CHECK (sent_refs == 1 && sent_ref[0].pose == 1 && sent_ref[0].first == 1);
}

// an entry unposed (its anim set to 0) and posed again keeps its reference
static void test_entry_unposed_and_posed_again (void)
{
	kppose_t	a = make_pose (2), b = make_pose (2);
	int			i;

	begin (2);
	TEST_CHECK (KP_ScenePoseAdd (&a) == 1);
	TEST_CHECK (KP_ScenePoseAdd (&b) == 2);
	for (i = 0; i < 300; i++)
	{
		scene_ents[0].anim = 0;
		TEST_CHECK (KP_SceneEntityPose (0, 1 + (i == 299), 1) == 1);
	}
	KP_ScenePosesSend ();
	TEST_CHECK (sent_refs == 1 && sent_ref[0].pose == 1 && sent_ref[0].first == 1);

	begin (2);
	TEST_CHECK (KP_ScenePoseAdd (&a) == 1);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 1);
	TEST_CHECK (KP_SceneEntityPose (1, 1, 1) == 1);
	scene_ents[0].anim = 0;
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 1);
	KP_ScenePosesSend ();
	TEST_CHECK (sent_refs == 2);
	TEST_CHECK (scene_ents[0].anim == RPOSE_HANDLE && scene_ents[1].anim == RPOSE_HANDLE + 1);
}

static void test_clear (void)
{
	kppose_t	pose = make_pose (2);

	begin (1);
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 1);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 1);
	KP_ScenePosesClear ();
	KP_ScenePosesSend ();
	TEST_CHECK (sent_calls == 0);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 0);
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 1);
}

// Send needs references and the slot; a pause sends the same set again
static void test_send (void)
{
	kppose_t	pose = make_pose (2);

	begin (1);
	KP_ScenePosesSend ();
	TEST_CHECK (sent_calls == 0);
	TEST_CHECK (KP_ScenePoseAdd (&pose) == 1);
	KP_ScenePosesSend ();
	TEST_CHECK (sent_calls == 0);			// a pose with no entry sends nothing
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 1);
	in_scene = 0;
	KP_ScenePosesSend ();
	KP_ScenePosesSend ();					// a paused redraw
	TEST_CHECK (sent_calls == 2);
	TEST_CHECK (sent_refs == 1);
	re.SetEntityPoses = NULL;
	KP_ScenePosesSend ();
	TEST_CHECK (sent_calls == 2);
}

TEST_LIST = {
	{ "refused_outside_scene", test_refused_outside_scene },
	{ "pose_add_refusals", test_pose_add_refusals },
	{ "piece_table_full", test_piece_table_full },
	{ "entity_pose_refusals", test_entity_pose_refusals },
	{ "refusal_printed_once", test_refusal_printed_once },
	{ "copy_semantics", test_copy_semantics },
	{ "shared_pose", test_shared_pose },
	{ "entry_posed_twice", test_entry_posed_twice },
	{ "entry_unposed_and_posed_again", test_entry_unposed_and_posed_again },
	{ "clear", test_clear },
	{ "send", test_send },
	{ NULL, NULL }
};
