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
// the entity pose data (client/kppose.h) as the scenes see them: host_pose registers a recording pose registrant, as
// a module's would be, which poses the scene's server entries at each SceneAssembled from the mode the command gave,
// and prints what happened since the last print. The noslot switch, which takes the slot out of the renderer's table,
// is the host's own (a module never writes to re). Nothing registers until the command says so, so the other scenes
// run as they did.
#include "../../client/client.h"
#include "host.h"

enum { MODE_ONE, MODE_SHARED, MODE_BAD, MODE_UNPOSE, MODE_LIGHT };

static int		handle;
static int		mode;
static int		scenes, eyes, added, posed, refused, wrong, outside;
static const float	pieces[2][3][4] =
{
	{ { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } },
	{ { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 4 } }
};
static void	(*saved_slot) (const rposes_t *poses);

// a call that must be refused, and a call that must be taken
static void Refused (int result)
{
	if (result)
		wrong++;
	else
		refused++;
}

static int Take (kppose_t *pose)
{
	int		h = KP_ScenePoseAdd (pose);

	if (h > 0)
		added++;
	else
		wrong++;
	return h;
}

static void Pose (kppose_t *pose, int light)
{
	memset (pose, 0, sizeof (*pose));
	pose->size = (int)sizeof (*pose);
	pose->num_pieces = 2;
	pose->pieces = pieces;
	if (light)
	{
		pose->flags = KP_POSE_LIGHTORIGIN;
		pose->lightorigin[2] = 128;
	}
}

// the first server entity a scene spawns: 1 is the player and 2 the map's door, a brush model, which has no pieces to pose
#define FIRST_SCENE_ENTITY	3

// the server entries a module would pose: the whole models of the scene's server entities
static int ServerEntries (int *list, int max)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };
	int				i, n = 0;

	for (i = 0; i < KP_SceneEntityCount () && n < max; i++)
		if (KP_SceneEntity (i, &info) && info.kind == KP_SCENE_SERVER && info.part == KP_SCENE_PART_WHOLE
			&& info.number >= FIRST_SCENE_ENTITY)
			list[n++] = i;
	return n;
}

// the calls that must be refused: no pose, a bad size, piece count, pieces or flag, and an entry, pose or first piece that is
// not there
static void BadCalls (int pose, int first_entry)
{
	kppose_t	bad;

	Refused (KP_ScenePoseAdd (NULL));
	Pose (&bad, 0);
	bad.size = 0;
	Refused (KP_ScenePoseAdd (&bad));
	Pose (&bad, 0);
	bad.num_pieces = 0;
	Refused (KP_ScenePoseAdd (&bad));
	Pose (&bad, 0);
	bad.num_pieces = KP_POSE_MAX_PIECES + 1;
	Refused (KP_ScenePoseAdd (&bad));
	Pose (&bad, 0);
	bad.pieces = NULL;
	Refused (KP_ScenePoseAdd (&bad));
	Pose (&bad, 0);
	bad.flags = KP_POSE_LIGHTORIGIN << 8;
	Refused (KP_ScenePoseAdd (&bad));
	Refused (KP_SceneEntityPose (-1, pose, 0));
	Refused (KP_SceneEntityPose (KP_SceneEntityCount (), pose, 0));
	Refused (KP_SceneEntityPose (first_entry, 0, 0));
	Refused (KP_SceneEntityPose (first_entry, pose + 1, 0));
	Refused (KP_SceneEntityPose (first_entry, pose, -1));
	Refused (KP_SceneEntityPose (first_entry, pose, 2));
}

// bad also adds a pose in SceneAssembling, where the calls work as in SceneAssembled
static void SceneAssembling_Pose (void *user, const kpframe_t *frame)
{
	kppose_t	pose;

	if (mode != MODE_BAD)
		return;
	Pose (&pose, 0);
	Take (&pose);
}

// the calls from outside the scene events, which must be refused: counted in outside when one is taken
static void OutsideCalls (void)
{
	kppose_t	pose;

	Pose (&pose, 0);
	if (KP_ScenePoseAdd (&pose))
		outside++;
	if (KP_SceneEntityPose (0, 1, 0))
		outside++;
}

static void FrameDrawn_Pose (void *user, const kpframe_t *frame)
{
	OutsideCalls ();
}

static void SceneAssembled_Pose (void *user, const kpframe_t *frame)
{
	kppose_t	pose;
	int			list[MAX_ENTITIES], i, n, h, ok;

	scenes++;
	eyes += frame->eye;
	n = ServerEntries (list, MAX_ENTITIES);
	if (!n)
		return;
	Pose (&pose, mode == MODE_LIGHT);
	h = Take (&pose);
	if (h <= 0)
		return;
	if (mode == MODE_BAD)
		BadCalls (h, list[0]);
	// one entry, or every server entry following the one pose
	ok = KP_SceneEntityPose (list[0], h, 0);
	for (i = 1; mode == MODE_SHARED && i < n; i++)
		ok &= KP_SceneEntityPose (list[i], h, 1);
	if (!re.SetEntityPoses)
		Refused (ok);
	else if (ok)
		posed += mode == MODE_SHARED ? n : 1;
	else
		wrong++;
	if (mode == MODE_UNPOSE)
		KP_SceneEntity (list[0], NULL)->anim = 0;
}

static const kpframeevents_t	events =
{
	KPFRAMEEVENTS_INIT, .SceneAssembling = SceneAssembling_Pose, .SceneAssembled = SceneAssembled_Pose,
	.FrameDrawn = FrameDrawn_Pose
};

static void Print (void)
{
	Com_Printf ("host_pose scenes %d eyes %d added %d posed %d refused %d wrong %d outside %d\n", scenes, eyes, added,
		posed, refused, wrong, outside);
	scenes = eyes = added = posed = refused = wrong = outside = 0;
}

// host_pose [one|shared|bad|unpose|light|off|noslot|slot]: one registers the recording registrant, which poses the
// first server entry of each scene with a pose of two pieces; shared has every server entry follow one pose (the first
// from its first piece, the others from the second); bad also adds a pose in SceneAssembling and makes calls that must
// be refused; unpose sets the posed entry's anim back to 0; light gives the pose a lighting origin; off removes the
// registrant; noslot takes SetEntityPoses out of the renderer's table (the renderer has none) and slot puts it back.
// With no argument it prints what the registrant did since the last print. Every form also calls the pose calls from
// outside the scene events (and the registrant does in each FrameDrawn), which must be refused.
static void Host_Pose_f (void)
{
	const char	*what = Cmd_Argc () > 1 ? Cmd_Argv (1) : "";
	static const struct { const char *name; int mode; } modes[] =
	{
		{ "one", MODE_ONE }, { "shared", MODE_SHARED }, { "bad", MODE_BAD }, { "unpose", MODE_UNPOSE },
		{ "light", MODE_LIGHT }
	};
	size_t		i;

	for (i = 0; i < sizeof (modes) / sizeof (modes[0]); i++)
		if (!strcmp (what, modes[i].name))
		{
			mode = modes[i].mode;
			if (!handle)
				handle = KP_FrameEventsAdd (&events, NULL);
			break;
		}
	if (i == sizeof (modes) / sizeof (modes[0]) && *what)
	{
		if (!strcmp (what, "off"))
		{
			KP_FrameEventsRemove (handle);
			handle = 0;
		}
		else if (!strcmp (what, "noslot") && re.SetEntityPoses)
		{
			saved_slot = re.SetEntityPoses;
			re.SetEntityPoses = NULL;
		}
		else if (!strcmp (what, "slot") && saved_slot)
		{
			re.SetEntityPoses = saved_slot;
			saved_slot = NULL;
		}
		else
		{
			Com_Printf ("usage: host_pose [one|shared|bad|unpose|light|off|noslot|slot]\n");
			return;
		}
	}
	OutsideCalls ();
	if (!*what)
		Print ();
}

void Host_PoseTestInit (void)
{
	Cmd_AddCommand ("host_pose", Host_Pose_f);
}
