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
 * gl_rposejoin.c: where the pieces of a body join (gl_rposecore.h): the sampled frames, the seam pairs and the joins'
 * centres, over plain arrays and the caller's memory; no GL, no host calls, no allocation.
 */
#include "gl_rposecore.h"

int RP_JoinFrames (int num_frames, int frames[RP_JOIN_FRAMES])
{
	return 0;
}

size_t RP_JoinWorkSize (int num_points)
{
	return 0;
}

int RP_JoinSeams (const rp_join_in_t *in, void *work, size_t work_size, rp_seam_t *seams, int max_seams)
{
	return -1;
}

int RP_JoinCentres (const rp_seam_t *seams, int num_seams, const float (*at)[3], rpose_join_t *joins, int max_joins)
{
	return 0;
}
