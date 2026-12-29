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
 * gl_rposecore.h: the entity pose data's checks, posing and join search, as pure functions over plain arrays (no GL, no
 * host calls, no allocation: every buffer is the caller's). gl_rposecore.c holds the checks and the posing,
 * gl_rposejoin.c the join search; gl_rpose.c is their caller in the renderer, and the unit tests and the fuzz harness
 * call them directly.
 *
 * A check returns RP_OK when what it is given passes, else the reason it refuses (RP_ReasonText names it for the
 * caller's line at the debug level). Nothing is clamped: a refused set, pose, reference or binding is not used.
 */
#ifndef GL_RPOSECORE_H
#define GL_RPOSECORE_H

#include <stddef.h>
#include "rpose.h"

#define RM_MAX_POSEVERTS	32768	// pose vertices of a replacement (glTF) model; the MD2/MDX loaders still enforce MAX_VERTS. Sizes s_lerped and the reflection-map per-vertex caches
#define RP_FRAME_POINTS		262144		// posed points in one frame, all entities together (about 10 MB at 40 bytes each)

// a coordinate within -RPOSE_MAX_COORD..RPOSE_MAX_COORD (NaN fails the comparisons)
static inline int RP_CoordWithin (float x)
{
	return x >= -RPOSE_MAX_COORD && x <= RPOSE_MAX_COORD;
}

typedef enum
{
	RP_OK,
	RP_SET_NULL,			// no set, or an array NULL with its count above 0
	RP_SET_SIZE,			// rposes_t.size below the end of refs
	RP_SET_COUNT,			// a count negative or above its RPOSE_MAX_* limit
	RP_POSE_RUN,			// num_pieces outside 1..RPOSE_MAX_PIECES, or the run outside the set's pieces
	RP_POSE_FLAGS,			// a flag rpose.h does not define
	RP_POSE_BACKLERP,		// backlerp not finite or outside 0..1
	RP_POSE_LIGHTORIGIN,	// the lighting origin not finite or beyond RPOSE_MAX_COORD
	RP_PIECE_NUMBER,		// a piece's number not finite
	RP_PIECE_COORD,			// a piece's translation beyond RPOSE_MAX_COORD
	RP_PIECE_SCALE,			// a row of a piece's 3x3 part longer than RPOSE_MAX_SCALE
	RP_PIECE_MIRROR,		// a piece's 3x3 part with a determinant not above 0
	RP_REF_INDEX,			// a reference outside the set's
	RP_REF_POSE,			// a reference to a pose outside the set's, or to a refused one
	RP_REF_FIRST,			// first outside the pose's pieces
	RP_MODEL_KIND,			// not a vertex model with render data (a skeletal replacement among them)
	RP_MODEL_FRAME,			// frame or oldframe outside the model's frames
	RP_MODEL_PIECES,		// the run from first shorter than the model's pieces (or the binding's highest piece)
	RP_MODEL_POINTS,		// more points than RM_MAX_POSEVERTS
	RP_FRAME_BUDGET,		// the frame's posed points would pass RP_FRAME_POINTS
	RP_NO_MEMORY,			// the caller's allocation failed
	RP_BOUNDS,				// the posed bounds not finite or not ordered
	RP_BIND_NULL,			// no binding, or its pieces or weights NULL
	RP_BIND_SIZE,			// rpose_binding_t.size below the end of weights
	RP_BIND_HANDLE,			// made for another handle than the model's
	RP_BIND_POINTS,			// a point count not the model's
	RP_BIND_PIECE,			// a piece of RPOSE_MAX_PIECES or more
	RP_BIND_WEIGHT,			// a point that is drawn whose four weights sum to 0
	RP_NUM_REASONS
} rp_reason_t;

const char	*RP_ReasonText (rp_reason_t reason);	// a few words for the debug line; "" for RP_OK or a value out of range

// ---- the whole set, at SetEntityPoses (the host's REFEX_HOST_ENTITY_ANIM is the caller's test) ----

// set itself: NULL, size, counts within 0..RPOSE_MAX_*, no NULL array with a count above 0. When it refuses, nothing
// of the set is used this frame
rp_reason_t	RP_SetCheck (const rposes_t *set);
// one pose of a set that passed RP_SetCheck: its run within pieces[0..num_pieces) tested without overflow
// (first_piece >= 0, num_pieces 1..RPOSE_MAX_PIECES, first_piece <= num_pieces - pose->num_pieces), its flags,
// backlerp, lighting origin (when RPOSE_LIGHTORIGIN is set) and every piece of its run (RP_SetCheckPiece). A refused
// pose is marked by the caller; the references to it draw unposed
rp_reason_t	RP_SetCheckPose (const rpose_t *pose, const rpose_piece_t *pieces, int num_pieces);
// one piece: 12 finite numbers, the translation (column 3) within RPOSE_MAX_COORD, each row of the 3x3 part no longer
// than RPOSE_MAX_SCALE, its determinant above 0
rp_reason_t	RP_SetCheckPiece (const rpose_piece_t *piece);

// ---- against the model, at an entity's first use in the frame ----

// a model as the checks and the posing see it (gl_rpose.c fills it from the rmodel_t and its pose data)
typedef struct
{
	int						vertex;		// 1: a vertex model with render data; 0: anything else (a skeletal replacement)
	int						num_frames;
	int						num_points;	// pose vertices
	const signed char		*piece;		// [num_points]: the piece (sub-object) of each point, -1 when no triangle uses it
	int						num_pieces;	// its highest sub-object + 1, 1 for a model without (at most RPOSE_MAX_PIECES)
	unsigned				handle;		// its pose handle (ModelPosePoints'), never 0 once given
	const rpose_binding_t	*binding;	// the kept binding (weights normalised to sum 255), NULL: none
	int						bind_top;	// the binding's highest piece (counted from first); -1 without a binding
} rp_model_t;

// reference ref of a set that passed RP_SetCheck, for a model: the reference within the set, its pose within the set
// and marked usable in pose_ok[set->num_poses] (1 for a pose RP_SetCheckPose passed), first within the pose's pieces;
// the model a vertex model, frame and oldframe inside its frames, the run long enough from first (tested as
// count <= run - first: the model's piece count, or the binding's highest piece + 1), its points within
// RM_MAX_POSEVERTS and within what is left of RP_FRAME_POINTS after points_used, the points this frame has posed
rp_reason_t	RP_CheckRef (const rposes_t *set, const unsigned char *pose_ok, int ref, const rp_model_t *model, int points_used);

// a binding for a model (SetModelPoseBinding): NULL, size at least the end of weights, the model's handle and point
// count, neither array NULL, every piece below RPOSE_MAX_PIECES, the weights of every point that is drawn (piece >= 0)
// summing above 0. When it passes it writes the weights normalised to sum 255 into weights[model->num_points] (a point
// that is not drawn and sums to 0 gets 0, 0, 0, 0) and the highest piece a weight above 0 uses into *top
rp_reason_t	RP_CheckBinding (const rpose_binding_t *binding, const rp_model_t *model, unsigned char (*weights)[4], int *top);

// one posing: the inputs (all the caller's, and checked: RP_CheckRef passed for them)
typedef struct
{
	int						num_points;
	const float				(*pos)[3];	// [num_points]: the source frame's points as the frame path lerps them, the model's space
	const float				(*nrm)[3];	// [num_points]: their unit normals
	const float				(*tan)[4];	// [num_points]: their tangents and handedness (w); NULL when the model has none
	const signed char		*piece;		// [num_points]: the model's piece of each point, -1 none
	const rpose_binding_t	*binding;	// normalised (RP_CheckBinding), NULL: each point follows its own piece
	const rpose_piece_t		*run;		// the pose's pieces from the entity's first
	int						num_run;	// how many there are from first (a piece at or past it is not read)
	unsigned				hidden;		// bit p set: piece p is hidden (entity_t.invisible_objects), left out of the bounds
} rp_job_t;

// one posing's result: the arrays are the caller's, [num_points] each
typedef struct
{
	float					(*pos)[3], (*nrm)[3];	// the entity's space; unit normals, or zero where the blend is singular
	float					(*tan)[4];	// NULL when the job has none
	float					mins[3], maxs[3];	// of the points of the pieces not hidden
} rp_out_t;

// poses every point: the blended 3x4 of its pieces (one without a binding: piece first + p, a point with piece -1 the
// run's piece 0; up to four by their byte weights with one, the run's piece 0 when all four are 0), position = M p, normal = normalise (M3 n), tangent xyz =
// normalise (M3 t) with w kept (a zero vector left at zero). RP_OK, or RP_BOUNDS when the bounds are not finite or not
// ordered (also when no point is drawn); the result is then not to be used
rp_reason_t	RP_Pose (const rp_job_t *job, rp_out_t *out);

// ---- where the pieces join (gl_rposejoin.c) ----

#define RP_JOIN_FRAMES		8			// sampled frames
#define RP_JOIN_REACH		0.6f		// a split seam pair is this near in every sampled frame
#define RP_JOIN_LEAST		4			// seam pairs a join needs
#define RP_JOIN_CANDIDATES	16			// candidate pairs examined, in all this many times the body's points, before the search gives up
#define RP_JOIN_SCANS		256			// chain entries visited (same-piece ones too), in all this many times the body's points
#define RP_MAX_SEAM_PAIRS	4096

typedef struct { int a, b; short pa, pb; } rp_seam_t;	// body points (a == b: a welded point) and their pieces, pa < pb

typedef struct
{
	int					num_points;		// of the body
	const short			*piece;			// [num_points]: the body-numbered piece, -1 none
	int					num_frames;		// RP_JoinFrames' count
	const float			(*const *points)[3];	// [num_frames][num_points]: the body at each sampled frame
	int					num_welded;		const rp_seam_t	*welded;	// found by the caller from the meshes
} rp_join_in_t;

// RP_JoinSeams' results below 0: why it gave up (there are then no joins)
#define RP_JOIN_BAD_INPUT	-1			// an argument, a count, the work memory or a welded pair outside the body
#define RP_JOIN_CANDIDATES_SPENT	-2	// RP_JOIN_CANDIDATES ran out
#define RP_JOIN_SCANS_SPENT	-3			// RP_JOIN_SCANS ran out
#define RP_JOIN_LIST_FULL	-4			// more seam pairs than max_seams

int		RP_JoinFrames (int num_frames, int frames[RP_JOIN_FRAMES]);	// the sampled frames; returns their count
size_t	RP_JoinWorkSize (int num_points);	// bytes of work memory RP_JoinSeams needs; 0 for no points or above RM_MAX_POSEVERTS
// the seam pairs found (welded included), ordered by piece pair (pa, pb) then points (a, b); their count, or an
// RP_JOIN_ result below 0. work is aligned for int and may be NULL for a body of no points
int		RP_JoinSeams (const rp_join_in_t *in, void *work, size_t work_size, rp_seam_t *seams, int max_seams);
const char	*RP_JoinStopText (int result);	// a few words for a result of RP_JoinSeams below 0; "" otherwise
// the joins at the points at[num_points], from a seam list ordered as RP_JoinSeams gives it; a seam with a point
// outside at is left out. 0 none
int		RP_JoinCentres (const rp_seam_t *seams, int num_seams, const float (*at)[3], int num_points, rpose_join_t *joins, int max_joins);

#endif	// GL_RPOSECORE_H
