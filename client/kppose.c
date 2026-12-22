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
static int				kpp_num_pieces, kpp_num_poses, kpp_num_refs;

// each reason for a refusal is printed once in a scene
enum
{
	KPP_OUTSIDE, KPP_NULL, KPP_SIZE, KPP_PIECES, KPP_FLAGS, KPP_FULL, KPP_NO_SLOT, KPP_INDEX, KPP_HANDLE, KPP_FIRST,
	KPP_REASONS
};

static const char	*kpp_reason_text[KPP_REASONS] =
{
	"outside the scene events", "no pose", "bad pose size", "bad piece count or no pieces", "undefined flag",
	"the scene's pose, piece or reference table is full", "the renderer has no SetEntityPoses", "entry index out of range",
	"pose not of this scene", "first piece outside the pose"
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

#define END_OF(type, member)	(offsetof (type, member) + sizeof (((type *)0)->member))

// the record's flags: members past its size are absent
static int KPP_Flags (const kppose_t *pose)
{
	return pose->size >= (int)END_OF (kppose_t, flags) ? pose->flags : 0;
}

// the reason the record is refused, or -1
static int KPP_CheckPose (const kppose_t *pose)
{
	int		flags;

	if (pose->size > (int)sizeof (kppose_t) || pose->size < (int)END_OF (kppose_t, backlerp))
		return KPP_SIZE;
	if (pose->num_pieces < 1 || pose->num_pieces > KP_POSE_MAX_PIECES || !pose->pieces)
		return KPP_PIECES;
	flags = KPP_Flags (pose);
	if (flags & ~KP_POSE_LIGHTORIGIN)
		return KPP_FLAGS;
	if ((flags & KP_POSE_LIGHTORIGIN) && pose->size < (int)END_OF (kppose_t, lightorigin))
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
		return KPP_Refuse ("KP_ScenePoseAdd", KPP_OUTSIDE);
	if (!pose)
		return KPP_Refuse ("KP_ScenePoseAdd", KPP_NULL);
	reason = KPP_CheckPose (pose);
	if (reason >= 0)
		return KPP_Refuse ("KP_ScenePoseAdd", reason);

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

// the entry's reference: the one its anim already is, else a new one (-1 when the table is full)
static int KPP_EntryReference (const entity_t *ent)
{
	int		ref = (int)ent->anim - RPOSE_HANDLE;

	if (ref >= 0 && ref < kpp_num_refs)
		return ref;
	if (kpp_num_refs >= RPOSE_MAX_REFS)
		return -1;
	return kpp_num_refs++;
}

int KP_SceneEntityPose (int index, int pose, int first)
{
	entity_t	*ent;
	int			ref;

	if (!KP_FrameEventsInScene ())
		return KPP_Refuse ("KP_SceneEntityPose", KPP_OUTSIDE);
	if (!re.SetEntityPoses)
		return KPP_Refuse ("KP_SceneEntityPose", KPP_NO_SLOT);
	if (index < 0 || index >= KP_SceneEntityCount ())
		return KPP_Refuse ("KP_SceneEntityPose", KPP_INDEX);
	if (pose < 1 || pose > kpp_num_poses)
		return KPP_Refuse ("KP_SceneEntityPose", KPP_HANDLE);
	if (first < 0 || first >= kpp_poses[pose - 1].num_pieces)
		return KPP_Refuse ("KP_SceneEntityPose", KPP_FIRST);
	ent = KP_SceneEntity (index, NULL);
	if (!ent)
		return KPP_Refuse ("KP_SceneEntityPose", KPP_INDEX);
	ref = KPP_EntryReference (ent);
	if (ref < 0)
		return KPP_Refuse ("KP_SceneEntityPose", KPP_FULL);
	kpp_refs[ref].pose = pose - 1;
	kpp_refs[ref].first = first;
	ent->anim = (unsigned short)(RPOSE_HANDLE + ref);
	return 1;
}

void KP_ScenePosesClear (void)
{
	if (!(kpp_num_poses | kpp_num_refs | (int)kpp_told))
		return;
	kpp_num_pieces = kpp_num_poses = kpp_num_refs = 0;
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
