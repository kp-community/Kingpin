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

// kppose.h writes the wire's limits again as numbers, so that it compiles alone
_Static_assert (KP_POSE_MAX_PIECES == RPOSE_MAX_PIECES, "KP_POSE_MAX_PIECES");
_Static_assert (KP_POSE_MAX_POSES == RPOSE_MAX_POSES, "KP_POSE_MAX_POSES");
_Static_assert (KP_POSE_MAX_SCENE_PIECES == RPOSE_MAX_SCENE_PIECES, "KP_POSE_MAX_SCENE_PIECES");
_Static_assert ((int)KP_POSE_MAX_COORD == (int)RPOSE_MAX_COORD, "KP_POSE_MAX_COORD");
_Static_assert ((int)KP_POSE_MAX_SCALE == (int)RPOSE_MAX_SCALE, "KP_POSE_MAX_SCALE");
_Static_assert (KP_POSE_LIGHTORIGIN == RPOSE_LIGHTORIGIN, "KP_POSE_LIGHTORIGIN");
_Static_assert (MAX_ENTITIES <= RPOSE_MAX_REFS, "one reference for each scene entry");

int KP_ScenePoseAdd (const kppose_t *pose)
{
	return 0;
}

int KP_SceneEntityPose (int index, int pose, int first)
{
	return 0;
}

void KP_ScenePosesClear (void)
{
}

void KP_ScenePosesSend (void)
{
}
