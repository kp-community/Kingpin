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
#include <float.h>
#include <math.h>
#include <string.h>
#include "q_shared.h"
#include "qfiles.h"
#include "gl_rposecore.h"

static const char *const rp_reason_text[] =
{
	"",
	"no set, or an array NULL with its count above 0",
	"the set's size is below the end of refs",
	"a count is negative or above its limit",
	"a pose's run of pieces is outside the set's pieces",
	"a pose has a flag that is not defined",
	"a pose's backlerp is not in 0..1",
	"a pose's lighting origin is not finite or too far",
	"a piece has a number that is not finite",
	"a piece's translation is too far",
	"a piece's row is too long",
	"a piece is mirrored or flattened",
	"a reference is outside the set's",
	"a reference's pose is outside the set's or was refused",
	"a reference's first piece is outside its pose's",
	"the model is not a vertex model with render data",
	"a frame is outside the model's",
	"the pose's run is shorter than the model's pieces",
	"the model has too many points",
	"the frame's budget of posed points is used up",
	"no memory",
	"the posed bounds are not finite or not ordered",
	"no binding, or its pieces or weights are NULL",
	"the binding's size is below the end of weights",
	"the binding was made for another handle",
	"the binding's point count is not the model's",
	"a binding piece is 64 or more",
	"a drawn point's weights sum to 0"
};

_Static_assert (sizeof (rp_reason_text) / sizeof (rp_reason_text[0]) == RP_NUM_REASONS, "one text for each reason");

const char *RP_ReasonText (rp_reason_t reason)
{
	if ((unsigned)reason >= (unsigned)RP_NUM_REASONS)
		return "";
	return rp_reason_text[reason];
}

// ---- the whole set ----

rp_reason_t RP_SetCheck (const rposes_t *set)
{
	if (!set)
		return RP_SET_NULL;
	if (set->size < (int)sizeof (rposes_t))
		return RP_SET_SIZE;
	if (set->num_pieces < 0 || set->num_pieces > RPOSE_MAX_SCENE_PIECES
		|| set->num_poses < 0 || set->num_poses > RPOSE_MAX_POSES
		|| set->num_refs < 0 || set->num_refs > RPOSE_MAX_REFS)
		return RP_SET_COUNT;
	if ((set->num_pieces > 0 && !set->pieces) || (set->num_poses > 0 && !set->poses) || (set->num_refs > 0 && !set->refs))
		return RP_SET_NULL;
	return RP_OK;
}

// false for NaN
static int RP_FiniteWithin (float x, float limit)
{
	return fabsf (x) <= limit;
}

rp_reason_t RP_SetCheckPiece (const rpose_piece_t *piece)
{
	double	det;
	int		i, j;

	if (!piece)
		return RP_PIECE_NUMBER;
	for (i = 0; i < 3; i++)
		for (j = 0; j < 4; j++)
			if (!isfinite (piece->m[i][j]))
				return RP_PIECE_NUMBER;
	for (i = 0; i < 3; i++)
		if (!RP_FiniteWithin (piece->m[i][3], RPOSE_MAX_COORD))
			return RP_PIECE_COORD;
	for (i = 0; i < 3; i++)
	{
		double	len2 = (double)piece->m[i][0] * piece->m[i][0] + (double)piece->m[i][1] * piece->m[i][1] + (double)piece->m[i][2] * piece->m[i][2];

		if (!(len2 <= (double)RPOSE_MAX_SCALE * RPOSE_MAX_SCALE))
			return RP_PIECE_SCALE;
	}
	det = (double)piece->m[0][0] * ((double)piece->m[1][1] * piece->m[2][2] - (double)piece->m[1][2] * piece->m[2][1])
		- (double)piece->m[0][1] * ((double)piece->m[1][0] * piece->m[2][2] - (double)piece->m[1][2] * piece->m[2][0])
		+ (double)piece->m[0][2] * ((double)piece->m[1][0] * piece->m[2][1] - (double)piece->m[1][1] * piece->m[2][0]);
	if (!(det > 0))
		return RP_PIECE_MIRROR;
	return RP_OK;
}

rp_reason_t RP_SetCheckPose (const rpose_t *pose, const rpose_piece_t *pieces, int num_pieces)
{
	rp_reason_t	why;
	int			i;

	if (!pose || (num_pieces > 0 && !pieces))
		return RP_SET_NULL;
	// the run, tested without an addition that could overflow
	if (pose->num_pieces < 1 || pose->num_pieces > RPOSE_MAX_PIECES || pose->first_piece < 0
		|| num_pieces < pose->num_pieces || pose->first_piece > num_pieces - pose->num_pieces)
		return RP_POSE_RUN;
	if (pose->flags & ~RPOSE_LIGHTORIGIN)
		return RP_POSE_FLAGS;
	if (!(pose->backlerp >= 0.0f && pose->backlerp <= 1.0f))
		return RP_POSE_BACKLERP;
	if (pose->flags & RPOSE_LIGHTORIGIN)
		for (i = 0; i < 3; i++)
			if (!RP_FiniteWithin (pose->lightorigin[i], RPOSE_MAX_COORD))
				return RP_POSE_LIGHTORIGIN;
	for (i = 0; i < pose->num_pieces; i++)
		if ((why = RP_SetCheckPiece (&pieces[pose->first_piece + i])) != RP_OK)
			return why;
	return RP_OK;
}

// ---- against the model ----

rp_reason_t RP_CheckRef (const rposes_t *set, const unsigned char *pose_ok, int ref, const rp_model_t *model, int points_used)
{
	const rpose_ref_t	*r;
	const rpose_t		*pose;
	int					run;

	if (!set || !pose_ok)
		return RP_SET_NULL;
	if (ref < 0 || ref >= set->num_refs || !set->refs)
		return RP_REF_INDEX;
	r = &set->refs[ref];
	if (r->pose < 0 || r->pose >= set->num_poses || !set->poses || !pose_ok[r->pose])
		return RP_REF_POSE;
	pose = &set->poses[r->pose];
	if (r->first < 0 || r->first >= pose->num_pieces)
		return RP_REF_FIRST;
	if (!model || !model->vertex || !model->piece)
		return RP_MODEL_KIND;
	if (pose->frame < 0 || pose->frame >= model->num_frames || pose->oldframe < 0 || pose->oldframe >= model->num_frames)
		return RP_MODEL_FRAME;
	run = pose->num_pieces - r->first;
	// the pieces the model (or its binding, up to its highest) uses, from first: bind_top >= run is bind_top + 1 > run
	if (model->binding ? model->bind_top >= run : model->num_pieces > run)
		return RP_MODEL_PIECES;
	if (model->num_points < 1 || model->num_points > RM_MAX_POSEVERTS)
		return RP_MODEL_POINTS;
	if (points_used < 0 || model->num_points > RP_FRAME_POINTS - points_used)
		return RP_FRAME_BUDGET;
	return RP_OK;
}

// the four byte weights of a point scaled to sum 255 (the rounding's remainder goes to the largest weight)
static void RP_NormaliseWeights (const unsigned char *in, int sum, unsigned char *out)
{
	int		k, total = 0, big = 0;

	for (k = 0; k < 4; k++)
	{
		out[k] = (unsigned char)((in[k] * 255 + sum / 2) / sum);
		total += out[k];
		if (out[k] > out[big])
			big = k;
	}
	out[big] = (unsigned char)(out[big] + (255 - total));
}

// a binding is checked and written in one pass: after a refusal the caller's arrays are not to be used
rp_reason_t RP_CheckBinding (const rpose_binding_t *binding, const rp_model_t *model, unsigned char (*weights)[4], int *top)
{
	int		i, k, hi = -1;

	if (!binding)
		return RP_BIND_NULL;
	if (!model || !model->vertex || !model->piece)
		return RP_MODEL_KIND;
	if (binding->size < (int)sizeof (rpose_binding_t))
		return RP_BIND_SIZE;
	if (!model->handle || binding->handle != model->handle)
		return RP_BIND_HANDLE;
	if (binding->num_points < 0 || binding->num_points != model->num_points || model->num_points < 1)
		return RP_BIND_POINTS;
	if (!binding->pieces || !binding->weights)
		return RP_BIND_NULL;
	if (!weights || !top)
		return RP_NO_MEMORY;
	for (i = 0; i < model->num_points; i++)
	{
		int		sum = 0;

		for (k = 0; k < 4; k++)
		{
			if (binding->pieces[i][k] >= RPOSE_MAX_PIECES)
				return RP_BIND_PIECE;
			sum += binding->weights[i][k];
		}
		if (sum <= 0)
		{
			if (model->piece[i] >= 0)
				return RP_BIND_WEIGHT;
			// not drawn and not weighted: follows the run's piece 0
			memset (weights[i], 0, sizeof (weights[i]));
			continue;
		}
		RP_NormaliseWeights (binding->weights[i], sum, weights[i]);
		for (k = 0; k < 4; k++)
			if (weights[i][k] > 0 && binding->pieces[i][k] > hi)
				hi = binding->pieces[i][k];
	}
	*top = hi;
	return RP_OK;
}

// ---- posing ----

// the blended 3x4 of a point: its own piece (no binding; a point that is not drawn takes the run's piece 0), or up to
// four by their weights (none: the run's piece 0). RP_OK, or RP_MODEL_PIECES when a piece it names is not in the run
static rp_reason_t RP_PointMatrix (const rp_job_t *job, int i, float m[3][4])
{
	int		k, r, c, weighted = 0;

	if (!job->binding)
	{
		int		p = job->piece[i] < 0 ? 0 : job->piece[i];

		if (p >= job->num_run)
			return RP_MODEL_PIECES;
		memcpy (m, job->run[p].m, sizeof (float[3][4]));
		return RP_OK;
	}
	memset (m, 0, sizeof (float[3][4]));
	for (k = 0; k < 4; k++)
	{
		const int	w = job->binding->weights[i][k], p = job->binding->pieces[i][k];
		float		f;

		if (!w)
			continue;
		if (p >= job->num_run)
			return RP_MODEL_PIECES;
		f = (float)w * (1.0f / 255.0f);
		for (r = 0; r < 3; r++)
			for (c = 0; c < 4; c++)
				m[r][c] += f * job->run[p].m[r][c];
		weighted = 1;
	}
	if (!weighted)
		memcpy (m, job->run[0].m, sizeof (float[3][4]));
	return RP_OK;
}

// v turned by the 3x3 part of m and made unit length; a zero or non-finite vector, or one with no direction, is zero
static void RP_TurnUnit (const float m[3][4], const float *v, float *out)
{
	double	t[3], len2;
	int		r;

	for (r = 0; r < 3; r++)
		t[r] = (double)m[r][0] * v[0] + (double)m[r][1] * v[1] + (double)m[r][2] * v[2];
	len2 = t[0] * t[0] + t[1] * t[1] + t[2] * t[2];
	if (!(isfinite (len2) && len2 > 1e-30))
	{
		out[0] = out[1] = out[2] = 0;
		return;
	}
	len2 = 1.0 / sqrt (len2);
	for (r = 0; r < 3; r++)
		out[r] = (float)(t[r] * len2);
}

static int RP_BoundsOk (const rp_out_t *out)
{
	int		k;

	for (k = 0; k < 3; k++)
		if (!(isfinite (out->mins[k]) && isfinite (out->maxs[k]) && out->mins[k] <= out->maxs[k]))
			return 0;
	return 1;
}

// the job's and the result's arrays and counts
static rp_reason_t RP_JobCheck (const rp_job_t *job, const rp_out_t *out)
{
	if (!job || !out || !job->pos || !job->nrm || !job->piece)
		return RP_MODEL_KIND;
	if (job->num_points < 1 || job->num_points > RM_MAX_POSEVERTS)
		return RP_MODEL_POINTS;
	if (!out->pos || !out->nrm || (job->tan && !out->tan))
		return RP_NO_MEMORY;
	if (!job->run || job->num_run < 1)
		return RP_POSE_RUN;
	if (job->binding && (!job->binding->pieces || !job->binding->weights || job->binding->num_points != job->num_points))
		return RP_BIND_POINTS;
	return RP_OK;
}

// p into the bounds; 0 when a coordinate is not finite
static int RP_BoundsAdd (rp_out_t *out, const float *p)
{
	int		k, finite = 1;

	for (k = 0; k < 3; k++)
	{
		if (!isfinite (p[k]))
			finite = 0;
		if (p[k] < out->mins[k])
			out->mins[k] = p[k];
		if (p[k] > out->maxs[k])
			out->maxs[k] = p[k];
	}
	return finite;
}

rp_reason_t RP_Pose (const rp_job_t *job, rp_out_t *out)
{
	rp_reason_t	why = RP_JobCheck (job, out);
	int			i, k, counted_ok = 1;

	if (why != RP_OK)
		return why;
	for (k = 0; k < 3; k++)
	{
		out->mins[k] = FLT_MAX;
		out->maxs[k] = -FLT_MAX;
	}
	for (i = 0; i < job->num_points; i++)
	{
		float			m[3][4];
		const float		*p = job->pos[i];

		if ((why = RP_PointMatrix (job, i, m)) != RP_OK)
			return why;
		for (k = 0; k < 3; k++)
			out->pos[i][k] = m[k][0] * p[0] + m[k][1] * p[1] + m[k][2] * p[2] + m[k][3];
		RP_TurnUnit (m, job->nrm[i], out->nrm[i]);
		if (job->tan)
		{
			RP_TurnUnit (m, job->tan[i], out->tan[i]);
			out->tan[i][3] = job->tan[i][3];
		}
		// the bounds: the points that are drawn and not hidden
		if (job->piece[i] >= 0 && !(((unsigned)1 << (job->piece[i] & 31)) & job->hidden) && !RP_BoundsAdd (out, out->pos[i]))
			counted_ok = 0;
	}
	return counted_ok && RP_BoundsOk (out) ? RP_OK : RP_BOUNDS;
}
