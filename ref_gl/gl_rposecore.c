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

/*
 * gl_rposecore.c: the entity pose data's checks and posing (gl_rposecore.h): pure functions over plain arrays, no GL,
 * no host calls, no allocation.
 */
#include "gl_rposecore.h"

const char *RP_ReasonText (rp_reason_t reason)
{
	return "";
}

rp_reason_t RP_SetCheck (const rposes_t *set)
{
	return RP_SET_NULL;
}

rp_reason_t RP_SetCheckPose (const rpose_t *pose, const rpose_piece_t *pieces, int num_pieces)
{
	return RP_POSE_RUN;
}

rp_reason_t RP_SetCheckPiece (const rpose_piece_t *piece)
{
	return RP_PIECE_NUMBER;
}

rp_reason_t RP_CheckRef (const rposes_t *set, const unsigned char *pose_ok, int ref, const rp_model_t *model, int points_used)
{
	return RP_REF_INDEX;
}

rp_reason_t RP_CheckBinding (const rpose_binding_t *binding, const rp_model_t *model, unsigned char (*weights)[4], int *top)
{
	return RP_BIND_NULL;
}

rp_reason_t RP_Pose (const rp_job_t *job, rp_out_t *out)
{
	return RP_BOUNDS;
}
