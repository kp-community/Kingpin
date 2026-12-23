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
// entity pose data, the client's side: the scene's poses and the entries' references to them, sent to the renderer
// before each RenderFrame (kppose.h)
#include "client.h"

// kppose.h writes the wire's limits again as numbers, so that it compiles alone. The float limits are whole numbers,
// compared as integers (a constant expression)
#define SAME_WHOLE(a, b)	((int)(a) == (int)(b))
_Static_assert (KP_POSE_MAX_PIECES == RPOSE_MAX_PIECES, "KP_POSE_MAX_PIECES");
_Static_assert (KP_POSE_MAX_POSES == RPOSE_MAX_POSES, "KP_POSE_MAX_POSES");
_Static_assert (KP_POSE_MAX_SCENE_PIECES == RPOSE_MAX_SCENE_PIECES, "KP_POSE_MAX_SCENE_PIECES");
_Static_assert (SAME_WHOLE (KP_POSE_MAX_COORD, RPOSE_MAX_COORD), "KP_POSE_MAX_COORD");
_Static_assert (SAME_WHOLE (KP_POSE_MAX_SCALE, RPOSE_MAX_SCALE), "KP_POSE_MAX_SCALE");
_Static_assert (KP_POSE_LIGHTORIGIN == RPOSE_LIGHTORIGIN, "KP_POSE_LIGHTORIGIN");
_Static_assert (MAX_ENTITIES <= RPOSE_MAX_REFS, "one reference for each scene entry");

// the scene's poses, their pieces and the entries' references: cleared by KP_ScenePosesClear
static rpose_piece_t	kpp_pieces[RPOSE_MAX_SCENE_PIECES];
static rpose_t			kpp_poses[RPOSE_MAX_POSES];
static rpose_ref_t		kpp_refs[RPOSE_MAX_REFS];
static unsigned short	kpp_entry_ref[MAX_ENTITIES];	// each scene entry's reference plus 1, 0 for none
static int				kpp_num_pieces, kpp_num_poses, kpp_num_refs;

// each reason for a refusal is printed once in a scene
enum
{
	KPP_OUTSIDE, KPP_NULL, KPP_SIZE, KPP_PIECES, KPP_FLAGS, KPP_FULL, KPP_NO_SLOT, KPP_INDEX, KPP_HANDLE, KPP_FIRST,
	KPP_REASONS
};

static const char	*const kpp_reason_text[KPP_REASONS] =
{
	[KPP_OUTSIDE] = "outside the scene events",
	[KPP_NULL] = "no pose",
	[KPP_SIZE] = "bad pose size",
	[KPP_PIECES] = "bad piece count or no pieces",
	[KPP_FLAGS] = "undefined flag",
	[KPP_FULL] = "the scene's pose, piece or reference table is full",
	[KPP_NO_SLOT] = "the renderer has no SetEntityPoses",
	[KPP_INDEX] = "entry index out of range",
	[KPP_HANDLE] = "pose not of this scene",
	[KPP_FIRST] = "first piece outside the pose"
};

static unsigned	kpp_told;	// a bit for each reason already printed in this scene

static int KPP_Refuse (const char *call, int reason)
{
	if (!(kpp_told & (1u << reason)))
	{
		kpp_told |= 1u << reason;
		Com_DPrintf ("%s refused: %s\n", call, kpp_reason_text[reason]);
	}
	return 0;
}

// the record's flags: members past its size are absent
static int KPP_Flags (const kppose_t *pose)
{
	return pose->size >= (int)KP_MEMBER_END (kppose_t, flags) ? pose->flags : 0;
}

// the reason the record is refused, or -1
static int KPP_CheckPose (const kppose_t *pose)
{
	int		flags;

	if (pose->size > (int)sizeof (kppose_t) || pose->size < (int)KP_MEMBER_END (kppose_t, backlerp))
		return KPP_SIZE;
	if (pose->num_pieces < 1 || pose->num_pieces > KP_POSE_MAX_PIECES || !pose->pieces)
		return KPP_PIECES;
	flags = KPP_Flags (pose);
	if (flags & ~KP_POSE_LIGHTORIGIN)
		return KPP_FLAGS;
	if ((flags & KP_POSE_LIGHTORIGIN) && pose->size < (int)KP_MEMBER_END (kppose_t, lightorigin))
		return KPP_SIZE;
	if (kpp_num_poses >= RPOSE_MAX_POSES || pose->num_pieces > RPOSE_MAX_SCENE_PIECES - kpp_num_pieces)
		return KPP_FULL;
	return -1;
}

int KP_ScenePoseAdd (const kppose_t *pose)
{
	rpose_t	*rp;
	int		reason;

	if (!KP_FrameEventsInScene ())
		return KPP_Refuse (__func__, KPP_OUTSIDE);
	if (!pose)
		return KPP_Refuse (__func__, KPP_NULL);
	reason = KPP_CheckPose (pose);
	if (reason >= 0)
		return KPP_Refuse (__func__, reason);

	rp = &kpp_poses[kpp_num_poses];
	memset (rp, 0, sizeof (*rp));
	rp->first_piece = kpp_num_pieces;
	rp->num_pieces = pose->num_pieces;
	rp->frame = pose->frame;
	rp->oldframe = pose->oldframe;
	rp->backlerp = pose->backlerp;
	rp->flags = KPP_Flags (pose);
	if (rp->flags & KP_POSE_LIGHTORIGIN)
		VectorCopy (pose->lightorigin, rp->lightorigin);
	memcpy (&kpp_pieces[kpp_num_pieces], pose->pieces, pose->num_pieces * sizeof (kpp_pieces[0]));
	kpp_num_pieces += pose->num_pieces;
	return ++kpp_num_poses;
}

// the entry's reference: the one it already has, else a new one (-1 when the table is full)
static int KPP_EntryReference (int index)
{
	if (kpp_entry_ref[index])
		return kpp_entry_ref[index] - 1;
	if (kpp_num_refs >= RPOSE_MAX_REFS)
		return -1;
	kpp_entry_ref[index] = (unsigned short)(kpp_num_refs + 1);
	return kpp_num_refs++;
}

int KP_SceneEntityPose (int index, int pose, int first)
{
	entity_t	*ent;
	int			ref;

	if (!KP_FrameEventsInScene ())
		return KPP_Refuse (__func__, KPP_OUTSIDE);
	if (!re.SetEntityPoses)
		return KPP_Refuse (__func__, KPP_NO_SLOT);
	ent = KP_SceneEntity (index, NULL);
	if (!ent)
		return KPP_Refuse (__func__, KPP_INDEX);
	if (pose < 1 || pose > kpp_num_poses)
		return KPP_Refuse (__func__, KPP_HANDLE);
	if (first < 0 || first >= kpp_poses[pose - 1].num_pieces)
		return KPP_Refuse (__func__, KPP_FIRST);
	ref = KPP_EntryReference (index);
	if (ref < 0)
		return KPP_Refuse (__func__, KPP_FULL);
	kpp_refs[ref].pose = pose - 1;
	kpp_refs[ref].first = first;
	ent->anim = (unsigned short)(RPOSE_HANDLE + ref);
	return 1;
}

void KP_ScenePosesClear (void)
{
	if (!kpp_num_poses && !kpp_told)
		return;
	kpp_num_pieces = kpp_num_poses = kpp_num_refs = 0;
	memset (kpp_entry_ref, 0, sizeof (kpp_entry_ref));
	kpp_told = 0;
}

void KP_ScenePosesSend (void)
{
	rposes_t	set;

	if (!kpp_num_refs || !re.SetEntityPoses)
		return;
	memset (&set, 0, sizeof (set));
	set.size = (int)sizeof (set);
	set.num_pieces = kpp_num_pieces;
	set.pieces = kpp_pieces;
	set.num_poses = kpp_num_poses;
	set.poses = kpp_poses;
	set.num_refs = kpp_num_refs;
	set.refs = kpp_refs;
	re.SetEntityPoses (&set);
}
