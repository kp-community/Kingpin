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
 * rpose.h: the entity pose data's types (refexport_t.SetEntityPoses, SetModelPoseBinding, ModelPosePoints).
 *
 * Plain data only, no engine types, so that the renderer (ref_gl.dll) and the client (kingpin.exe) include this one
 * file (ref_gl/rpose.h; the engine's ref.h includes it by relative path). The client sends the scene's poses before each
 * RenderFrame, and a posed entity refers to its reference by entity_t.anim = RPOSE_HANDLE + reference index. Frozen
 * with the slots that carry it: members are only ever appended, after a size member. The sizes are asserted in
 * ref_ex.h.
 */
#ifndef RPOSE_H
#define RPOSE_H

#define RPOSE_HANDLE			0x8000		// entity_t.anim = RPOSE_HANDLE + reference index (animation requests are below 256)
#define RPOSE_MAX_PIECES		64			// in one pose (bones as pieces later fit the 128 of a palette)
#define RPOSE_MAX_POSES			64			// in one scene
#define RPOSE_MAX_SCENE_PIECES	1024		// in one scene
#define RPOSE_MAX_REFS			256			// one per scene entry (MAX_ENTITIES)
#define RPOSE_MAX_COORD			65536.0f	// the largest translation a piece may have
#define RPOSE_MAX_SCALE			16.0f		// the longest row of a piece's 3x3 part
#define RPOSE_LIGHTORIGIN		0x00000001

typedef struct { float m[3][4]; } rpose_piece_t;	// rows: a point of the source frame -> the entity's space

typedef struct
{
	int		first_piece, num_pieces;	// the run in rposes_t.pieces
	int		frame, oldframe;
	float	backlerp;
	int		flags;					// RPOSE_*
	float	lightorigin[3];			// RPOSE_LIGHTORIGIN: in the world
} rpose_t;

typedef struct
{
	int		pose;					// index into rposes_t.poses
	int		first;					// the piece of the pose the entity's model starts at
} rpose_ref_t;

typedef struct
{
	int						size;		// sizeof as the host built it; members past it are absent
	int						num_pieces;	const rpose_piece_t	*pieces;
	int						num_poses;	const rpose_t		*poses;
	int						num_refs;	const rpose_ref_t	*refs;
} rposes_t;

// a model's binding (SetModelPoseBinding): for each of its points, up to four pieces and byte weights
typedef struct
{
	int						size;
	unsigned				handle;		// ModelPosePoints' handle of the model it was made for
	int						num_points;	// ModelPosePoints' count
	const unsigned char		(*pieces)[4];	// [num_points], counted from the entity's first piece
	const unsigned char		(*weights)[4];	// [num_points]; the four sum above 0 for every point that is drawn
} rpose_binding_t;

#define RPOSE_MAX_WITH			7			// other models of one body a query names (a body of eight parts: body, head, legs, hat, cigar, weapon, ...)
#define RPOSE_MAX_JOINS			64			// joins one query gives

// where two pieces join: two pieces that share a seam, and the seam's centre at the frame asked
typedef struct
{
	short					a, b;		// pieces, a < b, numbered over the body: the asked model's, then each with[i]'s after it
	int						pairs;		// a measure of the seam's size (this renderer's count of seam points; not comparable between renderers)
	float					centre[3];	// in the asked model's space (the models of a body share it)
} rpose_join_t;

// what ModelPosePoints is asked: set by the caller, read by the renderer within size; a later input is a member at the end
typedef struct
{
	int						size;
	struct model_s			*model;
	int						frame, oldframe;
	float					backlerp;
	int						num_with;	struct model_s *const	*with;	// the other models of the body (0 to RPOSE_MAX_WITH; their frame counts may differ, the joins are found over the frames every model of the body has, and there are none when frame or oldframe is outside one of them); 0 / NULL: this one alone; no joins when a model is named twice or is the asked model
} rpose_query_t;

// the model as a frame shows it (ModelPosePoints): filled by the renderer within size (the members it knows; a caller built with a later,
// longer record zeroes it before the call). The pointers are the
// renderer's, valid until its next call, a map registration or the renderer's shutdown. It comes from a model file a
// server can have sent: the counts and pieces are within the limits stated here, but the points are the file's,
// unchecked (they can be huge or not finite), and a join's centre is only known to be finite
typedef struct
{
	int						size;
	unsigned				handle;		// changes when the model is loaded again or its replacement changes; never 0
	int						num_points;	const float	(*points)[3];	// in the model's space at the frame asked for
	const signed char		*piece;		// [num_points]: the piece (sub-object) of each point, -1 when no triangle uses it
	int						num_pieces;	// the model's pieces: its highest sub-object + 1, 1 for a model without (at most RPOSE_MAX_PIECES)
	int						num_frames;
	int						num_joins;	const rpose_join_t	*joins;	// 0 when there are none, a with model cannot be used, a model is named twice or is the asked model, the points of the body's models together pass 32768, or the search gives up
} rpose_points_t;

#endif	// RPOSE_H
