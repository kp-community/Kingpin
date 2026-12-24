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
 * gl_rpose.c: entity pose data in the renderer: this frame's poses (refexport_t.SetEntityPoses), each model's pose data
 * (piece map, handle, binding: refexport_t.SetModelPoseBinding), the model as a frame shows it with where its pieces
 * join (refexport_t.ModelPosePoints), and the posed result of an entity, once per frame (RM_PosedEntity). The checks,
 * the posing and the join search are gl_rposecore.h's.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gl_local.h"
#include "gl_rmodel.h"
#include "gl_rposecore.h"

// ---- a model's pose data (rmodel_t.pose) ----

typedef struct rm_pose_s
{
	unsigned		handle;				// never 0
	int				num_pieces;			// the highest sub-object of the meshes + 1
	unsigned		objects;			// the sub-objects the meshes use, a bit each (the numbering of RM_ObjectHidden)
	signed char		*piece;				// [num_poseverts]: the object of the first mesh that uses the point, -1 for none

	int				has_binding, bind_top;
	rpose_binding_t	binding;			// the kept copy (RP_CheckBinding's weights); its arrays are in bind_mem
	unsigned char	*bind_mem;			// [num_poseverts][4] pieces, then [num_poseverts][4] weights

	unsigned		seam_key[1 + RPOSE_MAX_WITH];	// the handles of the body the cached seams were found for, the asked model first
	int				seam_keys, num_seams;			// seam_keys 0: no cache
	rp_seam_t		*seams;				// NULL: the search found none or gave up
} rm_pose_data_t;

static unsigned		s_handle_counter;

// what is said once per reason until the models are freed (a map registration), at the debug level: the reasons of
// rp_reason_t, these, and one for each way the join search gives up (RP_JOIN_ results -1 down to RP_JOIN_LIST_FULL)
enum { POSE_LOG_HOST = RP_NUM_REASONS, POSE_LOG_BODY, POSE_LOG_POINTS, POSE_LOG_MEMORY, POSE_LOG_JOINS };
#define POSE_LOG_COUNT	(POSE_LOG_JOINS - RP_JOIN_LIST_FULL)
_Static_assert (POSE_LOG_COUNT <= 64, "one bit of s_logged for each line");
static uint64_t		s_logged;

static void Pose_Say (int which, const char *what, const char *why)
{
	if (s_logged & ((uint64_t)1 << which))
		return;
	s_logged |= (uint64_t)1 << which;
	RLOGF (LA_MODEL, LL_DEBUG, "pose: %s: %s\n", what, why);
}

static void Pose_SayAgain (void)
{
	s_logged = 0;
}

static void Pose_Refuse (rp_reason_t why, const char *what)
{
	Pose_Say ((int)why, what, RP_ReasonText (why));
}

static rmodel_t *Pose_ModelOf (const struct model_s *model)
{
	return (model && model->type == mod_alias) ? model->rm : NULL;
}

// a vertex model with render data: not a skeletal replacement, a frame table and points
static int Pose_Usable (const rmodel_t *rm)
{
	return rm && !rm->skel && rm->num_frames > 0 && rm->frames && rm->num_poseverts > 0 && rm->num_poseverts <= RM_MAX_POSEVERTS
		&& (rm->fpos || rm->vframes) && rm->verts && rm->indexes;
}

// the piece of each point and the pieces' count, from the meshes; 0 when a mesh is not one a pose can address
static int Pose_BuildPieces (const rmodel_t *rm, rm_pose_data_t *pd)
{
	const int	n = rm->num_poseverts;
	int			m, ix, top = 0;

	memset (pd->piece, -1, (size_t)n);
	pd->objects = 0;
	for (m = 0; m < rm->num_meshes; m++)
	{
		const rm_mesh_t	*mesh = &rm->meshes[m];

		if (mesh->object < 0 || mesh->object >= RPOSE_MAX_PIECES || mesh->first_index < 0 || mesh->num_indexes < 0
			|| mesh->first_index > rm->num_indexes - mesh->num_indexes)
			return 0;
		if (mesh->object >= top)
			top = mesh->object + 1;
		if (mesh->num_indexes > 0)
			pd->objects |= 1u << (mesh->object & 31);
		for (ix = mesh->first_index; ix < mesh->first_index + mesh->num_indexes; ix++)
		{
			const int	rv = rm->indexes[ix];

			if (rv >= rm->num_verts || rm->verts[rv].posevert >= n)
				return 0;
			if (pd->piece[rm->verts[rv].posevert] < 0)
				pd->piece[rm->verts[rv].posevert] = (signed char)mesh->object;
		}
	}
	pd->num_pieces = top > 0 ? top : 1;
	return 1;
}

static void Pose_DropBinding (rm_pose_data_t *pd)
{
	free (pd->bind_mem);
	pd->bind_mem = NULL;
	pd->has_binding = 0;
	pd->bind_top = -1;
}

static void Pose_FreeData (rm_pose_data_t *pd)
{
	Pose_DropBinding (pd);
	free (pd->piece);
	free (pd->seams);
	free (pd);
}

// the model's pose data, made at first need; NULL for a model that cannot be posed or when there is no memory
static rm_pose_data_t *Pose_Data (rmodel_t *rm)
{
	rm_pose_data_t	*pd;

	if (!Pose_Usable (rm))
		return NULL;
	if (rm->pose)
		return rm->pose->piece ? rm->pose : NULL;
	pd = (rm_pose_data_t *)calloc (1, sizeof (*pd));
	if (pd)
		pd->piece = (signed char *)malloc ((size_t)rm->num_poseverts);
	if (!pd || !pd->piece)
	{
		if (pd)
			Pose_FreeData (pd);
		Pose_Say (POSE_LOG_MEMORY, "model", "no memory");
		return NULL;
	}
	pd->bind_top = -1;
	rm->pose = pd;
	if (!Pose_BuildPieces (rm, pd))
	{
		// kept, so that it is not built again: a model with no pieces to pose
		free (pd->piece);
		pd->piece = NULL;
		return NULL;
	}
	if (++s_handle_counter == 0)
		s_handle_counter = 1;
	pd->handle = s_handle_counter;
	return pd;
}

static void Pose_ModelView (const rmodel_t *rm, const rm_pose_data_t *pd, rp_model_t *view)
{
	view->vertex = 1;
	view->num_frames = rm->num_frames;
	view->num_points = rm->num_poseverts;
	view->piece = pd->piece;
	view->num_pieces = pd->num_pieces;
	view->handle = pd->handle;
	view->binding = pd->has_binding ? &pd->binding : NULL;
	view->bind_top = pd->has_binding ? pd->bind_top : -1;
}

// ---- a model's points as a frame shows them ----

static int Pose_HasTan (const rmodel_t *rm)
{
	return rm->ftan && (rm->tan_frames == 1 || rm->tan_frames == rm->num_frames);
}

// frame, oldframe and backlerp as the frame path lerps them (a frame's point is its stored point times the frame's scale
// plus its translate), into dst[num_poseverts]; the frames are inside the model's (checked by the callers)
static void Pose_LerpPoints (const rmodel_t *rm, int frame, int oldframe, float backlerp, float (*dst)[3])
{
	const int			n = rm->num_poseverts;
	const rm_frame_t	*fa = &rm->frames[frame], *fb = &rm->frames[oldframe];
	const float			front = 1.0f - backlerp;
	int					i, k;

	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
		{
			float	a, b;

			if (rm->fpos)
			{
				a = rm->fpos[((size_t)frame * n + i) * 3 + k];
				b = rm->fpos[((size_t)oldframe * n + i) * 3 + k];
			}
			else
			{
				a = rm->vframes[(size_t)frame * n + i].v[k];
				b = rm->vframes[(size_t)oldframe * n + i].v[k];
			}
			dst[i][k] = front * (a * fa->scale[k] + fa->translate[k]) + backlerp * (b * fb->scale[k] + fb->translate[k]);
		}
}

static const float *Pose_FrameNormal (const rmodel_t *rm, int frame, int i)
{
	static const float	none[3] = {0, 0, 0};
	const size_t		at = (size_t)frame * rm->num_poseverts + i;

	if (rm->fnorm && rm->props.normals != RMP_NORMALS_TABLE)
		return rm->fnorm + at * 3;
	if (rm->vframes && rm->vframes[at].lightnormalindex < NUMVERTEXNORMALS)
		return r_avertexnormals[rm->vframes[at].lightnormalindex];
	return none;
}

// the lerped normals (and tangents, when the model has them): not unit length, the posing normalises them
static void Pose_LerpDirections (const rmodel_t *rm, int frame, int oldframe, float backlerp, float (*nrm)[3], float (*tan)[4])
{
	const int		n = rm->num_poseverts;
	const float		front = 1.0f - backlerp;
	int				i, k;

	for (i = 0; i < n; i++)
	{
		const float	*a = Pose_FrameNormal (rm, frame, i), *b = Pose_FrameNormal (rm, oldframe, i);

		for (k = 0; k < 3; k++)
			nrm[i][k] = front * a[k] + backlerp * b[k];
	}
	if (!tan)
		return;
	for (i = 0; i < n; i++)
	{
		const float	*a = rm->ftan + ((size_t)(rm->tan_frames == 1 ? 0 : frame) * n + i) * 4;
		const float	*b = rm->ftan + ((size_t)(rm->tan_frames == 1 ? 0 : oldframe) * n + i) * 4;

		for (k = 0; k < 3; k++)
			tan[i][k] = front * a[k] + backlerp * b[k];
		tan[i][3] = a[3];
	}
}

// ---- this frame's poses (refexport_t.SetEntityPoses) ----

static rpose_piece_t	s_pieces[RPOSE_MAX_SCENE_PIECES];
static rpose_t			s_poses[RPOSE_MAX_POSES];
static rpose_ref_t		s_refs[RPOSE_MAX_REFS];
static unsigned char	s_pose_ok[RPOSE_MAX_POSES];	// RP_SetCheckPose passed
static rposes_t			s_set;						// the copy, valid when s_active
static int				s_active;
static unsigned			s_set_serial;				// counts the sets given: the posed results are of one set

static void Pose_SetDrop (void)
{
	s_active = 0;
}

void R_SetEntityPoses (const rposes_t *poses)
{
	rp_reason_t		why;
	int				i;

	Pose_SetDrop ();
	s_set_serial++;
	if (!(ri.caps & REFEX_HOST_ENTITY_ANIM))
	{
		Pose_Say (POSE_LOG_HOST, "set", "the host does not declare entity anim");
		return;
	}
	why = RP_SetCheck (poses);
	if (why != RP_OK)
	{
		Pose_Refuse (why, "set");
		return;
	}
	if (poses->num_pieces > 0)
		memcpy (s_pieces, poses->pieces, (size_t)poses->num_pieces * sizeof (s_pieces[0]));
	if (poses->num_poses > 0)
		memcpy (s_poses, poses->poses, (size_t)poses->num_poses * sizeof (s_poses[0]));
	if (poses->num_refs > 0)
		memcpy (s_refs, poses->refs, (size_t)poses->num_refs * sizeof (s_refs[0]));
	for (i = 0; i < poses->num_poses; i++)
	{
		why = RP_SetCheckPose (&s_poses[i], s_pieces, poses->num_pieces);
		s_pose_ok[i] = (why == RP_OK);
		if (why != RP_OK)
			Pose_Refuse (why, "pose");
	}
	s_set.size = (int)sizeof (s_set);
	s_set.num_pieces = poses->num_pieces;	s_set.pieces = s_pieces;
	s_set.num_poses = poses->num_poses;		s_set.poses = s_poses;
	s_set.num_refs = poses->num_refs;		s_set.refs = s_refs;
	s_active = 1;
}

// ---- the posed results of this frame ----

// one entry for each (reference, model, hidden objects) used, chained from its reference
#define POSE_MAX_ENTRIES	512

typedef struct
{
	const rmodel_t	*rm;
	unsigned		hidden;
	int				next;			// the next entry of the same reference, -1 for none
	int				ok;
	rm_posed_t		posed;
} pose_entry_t;

static pose_entry_t		s_ent[POSE_MAX_ENTRIES];
static int				s_num_ent;
static short			s_head[RPOSE_MAX_REFS];	// all -1 while there are no entries (after the first set's clear)
static unsigned			s_cache_serial;		// the set the entries are of
// the frame's posed points, never moved, so a result handed out stays valid for the frame: positions, normals and
// tangents of RP_FRAME_POINTS points, made at the first posed entity and kept until RM_PoseShutdown
static float			*s_points;
static int				s_points_used;		// posed this frame, against RP_FRAME_POINTS

// the source frame's points, normals and tangents of the entity being posed
static float			s_src_pos[RM_MAX_POSEVERTS][3], s_src_nrm[RM_MAX_POSEVERTS][3], s_src_tan[RM_MAX_POSEVERTS][4];

static void Pose_ClearCache (void)
{
	s_num_ent = 0;
	s_points_used = 0;
	memset (s_head, -1, sizeof (s_head));
	s_cache_serial = s_set_serial;
}

void RM_PoseFrameEnd (void)
{
	Pose_SetDrop ();
	if (s_num_ent)
		Pose_ClearCache ();
}

void RM_PoseFree (rmodel_t *rm)
{
	if (s_num_ent)
		Pose_ClearCache ();		// the results name the models
	if (!rm || !rm->pose)
		return;
	Pose_FreeData (rm->pose);
	rm->pose = NULL;
	Pose_SayAgain ();
}

// the three arrays of the frame's points [first, first + n)
static void Pose_Arrays (int first, float (**pos)[3], float (**nrm)[3], float (**tan)[4])
{
	*pos = (float (*)[3])s_points + first;
	*nrm = (float (*)[3])(s_points + (size_t)RP_FRAME_POINTS * 3) + first;
	*tan = (float (*)[4])(s_points + (size_t)RP_FRAME_POINTS * 6) + first;
}

// poses the entry's reference for its model (RP_CheckRef passed, so the frame's points have room)
static rp_reason_t Pose_Run (int ref, rmodel_t *rm, rm_pose_data_t *pd, pose_entry_t *pe)
{
	const rpose_ref_t	*r = &s_set.refs[ref];
	const rpose_t		*pose = &s_poses[r->pose];
	const int			n = rm->num_poseverts, tangents = Pose_HasTan (rm);
	rm_posed_t			*posed = &pe->posed;
	rp_reason_t			why;
	rp_job_t			job;
	rp_out_t			out;
	float				(*tan)[4];

	if (!s_points)
		s_points = (float *)malloc ((size_t)RP_FRAME_POINTS * 10 * sizeof (float));
	if (!s_points)
		return RP_NO_MEMORY;
	Pose_Arrays (s_points_used, &out.pos, &out.nrm, &tan);
	out.tan = tangents ? tan : NULL;
	Pose_LerpPoints (rm, pose->frame, pose->oldframe, pose->backlerp, s_src_pos);
	Pose_LerpDirections (rm, pose->frame, pose->oldframe, pose->backlerp, s_src_nrm, tangents ? s_src_tan : NULL);
	job.num_points = n;
	job.pos = s_src_pos;
	job.nrm = s_src_nrm;
	job.tan = tangents ? s_src_tan : NULL;
	job.piece = pd->piece;
	job.binding = pd->has_binding ? &pd->binding : NULL;
	job.run = &s_pieces[pose->first_piece + r->first];
	job.num_run = pose->num_pieces - r->first;
	job.hidden = pe->hidden;
	why = RP_Pose (&job, &out);
	if (why != RP_OK)
		return why;
	posed->num_points = n;
	posed->pos = (const float (*)[3])out.pos;
	posed->nrm = (const float (*)[3])out.nrm;
	posed->tan = (const float (*)[4])out.tan;
	VectorCopy (out.mins, posed->mins);
	VectorCopy (out.maxs, posed->maxs);
	posed->lightorigin = (pose->flags & RPOSE_LIGHTORIGIN) ? pose->lightorigin : NULL;
	s_points_used += n;
	return RP_OK;
}

// checks and poses one (reference, model) for the first time this frame and keeps the answer, a refusal too
static const rm_posed_t *Pose_Compute (int ref, rmodel_t *rm, unsigned hidden)
{
	pose_entry_t	*pe;
	rm_pose_data_t	*pd;
	rp_model_t		view;
	rp_reason_t		why = RP_OK;

	if (s_num_ent == POSE_MAX_ENTRIES)
	{
		Pose_Refuse (RP_NO_MEMORY, "entity");
		return NULL;
	}
	pe = &s_ent[s_num_ent];
	memset (pe, 0, sizeof (*pe));
	pe->rm = rm;
	pe->hidden = hidden;
	pe->next = s_head[ref];
	s_head[ref] = (short)s_num_ent++;
	pd = Pose_Data (rm);
	if (!pd)
		why = RP_MODEL_KIND;
	else if (hidden && !(pd->objects & ~hidden))
		return NULL;		// every sub-object is hidden: nothing to pose or draw
	else
	{
		Pose_ModelView (rm, pd, &view);
		why = RP_CheckRef (&s_set, s_pose_ok, ref, &view, s_points_used);
		if (why == RP_OK)
			why = Pose_Run (ref, rm, pd, pe);
	}
	if (why == RP_OK)
	{
		pe->ok = 1;
		return &pe->posed;
	}
	Pose_Refuse (why, "entity");
	return NULL;
}

int RM_EntityHasPose (const entity_t *e)
{
	return s_active && e->anim >= RPOSE_HANDLE;
}

const rm_posed_t *RM_PosedEntity (const entity_t *e, rmodel_t *rm)
{
	unsigned	hidden;
	int			ref, i;

	if (!RM_EntityHasPose (e) || !rm)
		return NULL;
	if (s_cache_serial != s_set_serial)
		Pose_ClearCache ();
	ref = (int)e->anim - RPOSE_HANDLE;
	if (ref >= s_set.num_refs)
	{
		Pose_Refuse (RP_REF_INDEX, "entity");
		return NULL;
	}
	// the draw ignores the hide mask of a model without sub-objects
	hidden = rm->has_objects ? e->invisible_objects : 0;
	for (i = s_head[ref]; i >= 0; i = s_ent[i].next)
		if (s_ent[i].rm == rm && s_ent[i].hidden == hidden)
			return s_ent[i].ok ? &s_ent[i].posed : NULL;
	return Pose_Compute (ref, rm, hidden);
}

// ---- a model's binding (refexport_t.SetModelPoseBinding) ----

int R_SetModelPoseBinding (struct model_s *model, const rpose_binding_t *binding)
{
	rmodel_t		*rm = Pose_ModelOf (model);
	rm_pose_data_t	*pd = Pose_Data (rm);
	rp_model_t		view;
	rp_reason_t		why;
	unsigned char	*mem;
	size_t			n;
	int				top;

	if (!pd)
	{
		Pose_Refuse (RP_MODEL_KIND, "binding");
		return 0;
	}
	if (!binding)
	{
		Pose_DropBinding (pd);
		return 1;
	}
	n = (size_t)rm->num_poseverts * 4;
	mem = (unsigned char *)malloc (2 * n);
	if (!mem)
	{
		Pose_Refuse (RP_NO_MEMORY, "binding");
		return 0;
	}
	Pose_ModelView (rm, pd, &view);
	view.binding = NULL;
	why = RP_CheckBinding (binding, &view, (unsigned char (*)[4])(mem + n), &top);
	if (why != RP_OK)
	{
		free (mem);
		Pose_Refuse (why, "binding");
		return 0;
	}
	memcpy (mem, binding->pieces, n);
	Pose_DropBinding (pd);
	pd->bind_mem = mem;
	pd->has_binding = 1;
	pd->bind_top = top;
	pd->binding.size = (int)sizeof (pd->binding);
	pd->binding.handle = pd->handle;
	pd->binding.num_points = rm->num_poseverts;
	pd->binding.pieces = (const unsigned char (*)[4])mem;
	pd->binding.weights = (const unsigned char (*)[4])(mem + n);
	return 1;
}

// ---- the model as a frame shows it, and where its pieces join (refexport_t.ModelPosePoints) ----

// the asked model and the models named with it, as one body: points and pieces numbered one after the other
typedef struct
{
	int				num_models;				// 1 + the models named
	rmodel_t		*rm[1 + RPOSE_MAX_WITH];
	rm_pose_data_t	*pd[1 + RPOSE_MAX_WITH];
	int				first_point[1 + RPOSE_MAX_WITH], first_piece[1 + RPOSE_MAX_WITH];
	int				num_points;				// in all
	int				num_frames;				// the smallest frame count of the models
} pose_body_t;

static float			(*s_qpts)[3];			// the body's points at the frame asked: the asked model's are the first
static int				s_qcap;
static rpose_join_t		s_joins[RPOSE_MAX_JOINS];

// the body of a query: 0 (and a line at the debug level) when a model named with the asked one cannot be used, the
// body then being the asked model alone
static int Pose_Body (const rpose_query_t *q, rmodel_t *rm, rm_pose_data_t *pd, pose_body_t *b)
{
	int		i, j;

	memset (b, 0, sizeof (*b));
	b->num_models = 1;
	b->rm[0] = rm;
	b->pd[0] = pd;
	b->num_points = rm->num_poseverts;
	b->num_frames = rm->num_frames;
	if (q->num_with == 0)
		return 1;
	if (q->num_with < 0 || q->num_with > RPOSE_MAX_WITH || !q->with)
		goto refused;
	for (i = 0; i < q->num_with; i++)
	{
		rmodel_t	*w = Pose_ModelOf (q->with[i]);
		rm_pose_data_t	*wd = Pose_Data (w);

		if (!wd || q->frame >= w->num_frames || q->oldframe >= w->num_frames
			|| w->num_poseverts > RM_MAX_POSEVERTS - b->num_points)
			goto refused;
		for (j = 0; j < b->num_models; j++)
			if (b->rm[j] == w)
				goto refused;
		b->rm[b->num_models] = w;
		b->pd[b->num_models] = wd;
		b->first_point[b->num_models] = b->num_points;
		b->first_piece[b->num_models] = b->first_piece[b->num_models - 1] + b->pd[b->num_models - 1]->num_pieces;
		b->num_points += w->num_poseverts;
		if (w->num_frames < b->num_frames)
			b->num_frames = w->num_frames;
		b->num_models++;
	}
	return 1;
refused:
	b->num_models = 1;
	b->num_points = rm->num_poseverts;
	b->num_frames = rm->num_frames;
	Pose_Say (POSE_LOG_BODY, "joins", "a model named with the asked one cannot be used, so there are no joins");
	return 0;
}

static void Pose_BodyPoints (const pose_body_t *b, int frame, int oldframe, float backlerp, float (*dst)[3])
{
	int		i;

	for (i = 0; i < b->num_models; i++)
		Pose_LerpPoints (b->rm[i], frame, oldframe, backlerp, dst + b->first_point[i]);
}

// memory of one search: the sampled frames' points, the seam lists, the body's pieces and the search's work memory
typedef struct
{
	void			*block;
	float			(*samples)[3];			// [num_frames][num_points]
	rp_seam_t		*welded, *seams;		// [RP_MAX_SEAM_PAIRS] each
	short			*piece, *second;		// [num_points] each
	void			*work;
	size_t			work_size;
} pose_search_t;

static int Pose_SearchAlloc (pose_search_t *s, int num_points, int num_frames, size_t work_size)
{
	const size_t	pts = (size_t)num_points, f = (size_t)num_frames;
	const size_t	samples = f * pts * sizeof (float[3]), seams = RP_MAX_SEAM_PAIRS * sizeof (rp_seam_t);
	const size_t	shorts = pts * sizeof (short), total = samples + 2 * seams + 2 * shorts + work_size + 16;
	unsigned char	*p;

	memset (s, 0, sizeof (*s));
	s->block = malloc (total);
	if (!s->block)
		return 0;
	p = (unsigned char *)s->block;
	s->samples = (float (*)[3])p;			p += samples;
	s->welded = (rp_seam_t *)p;				p += seams;
	s->seams = (rp_seam_t *)p;				p += seams;
	s->piece = (short *)p;					p += shorts;
	s->second = (short *)p;					p += shorts;
	s->work = (void *)(((uintptr_t)p + 15) & ~(uintptr_t)15);
	s->work_size = work_size;
	return 1;
}

// the body's points at each sampled frame and the pieces of its points (numbered over the body)
static void Pose_SearchFill (pose_search_t *s, const pose_body_t *b, const int *frames, int num_frames)
{
	int		i, k;

	for (k = 0; k < num_frames; k++)
		Pose_BodyPoints (b, frames[k], frames[k], 0.0f, s->samples + (size_t)k * b->num_points);
	for (i = 0; i < b->num_models; i++)
		for (k = 0; k < b->rm[i]->num_poseverts; k++)
		{
			const int	p = (int)b->pd[i]->piece[k];

			s->piece[b->first_point[i] + k] = (short)(p < 0 ? -1 : b->first_piece[i] + p);
			s->second[b->first_point[i] + k] = -1;
		}
}

// the welded points: used by meshes of two objects (the first one is the point's piece; a point used by meshes of
// three objects or more gives one pair, with the first other one); RP_JOIN_LIST_FULL when there are too many
static int Pose_Welded (pose_search_t *s, const pose_body_t *b)
{
	int		i, m, ix, count = 0;

	for (i = 0; i < b->num_models; i++)
	{
		const rmodel_t	*rm = b->rm[i];

		for (m = 0; m < rm->num_meshes; m++)
		{
			const rm_mesh_t	*mesh = &rm->meshes[m];

			for (ix = mesh->first_index; ix < mesh->first_index + mesh->num_indexes; ix++)
			{
				const int	pv = rm->verts[rm->indexes[ix]].posevert, at = b->first_point[i] + pv;
				const int	own = (int)b->pd[i]->piece[pv];

				if (own < 0 || own == mesh->object || s->second[at] >= 0)
					continue;
				if (count == RP_MAX_SEAM_PAIRS)
					return RP_JOIN_LIST_FULL;
				s->second[at] = (short)mesh->object;
				s->welded[count].a = s->welded[count].b = at;
				s->welded[count].pa = (short)(b->first_piece[i] + (own < mesh->object ? own : mesh->object));
				s->welded[count].pb = (short)(b->first_piece[i] + (own < mesh->object ? mesh->object : own));
				count++;
			}
		}
	}
	return count;
}

static int Pose_KeyMatches (const rm_pose_data_t *pd, const pose_body_t *b)
{
	int		i;

	if (pd->seam_keys != b->num_models)
		return 0;
	for (i = 0; i < b->num_models; i++)
		if (pd->seam_key[i] != b->pd[i]->handle)
			return 0;
	return 1;
}

// keeps the seams found for this body in the asked model's pose data (not kept when there is no memory)
static void Pose_KeepSeams (rm_pose_data_t *pd, const pose_body_t *b, const rp_seam_t *seams, int num_seams)
{
	int		i;

	free (pd->seams);
	pd->seams = NULL;
	pd->seam_keys = 0;
	if (num_seams > 0)
	{
		pd->seams = (rp_seam_t *)malloc ((size_t)num_seams * sizeof (rp_seam_t));
		if (!pd->seams)
			return;
		memcpy (pd->seams, seams, (size_t)num_seams * sizeof (rp_seam_t));
	}
	pd->num_seams = num_seams;
	pd->seam_keys = b->num_models;
	for (i = 0; i < b->num_models; i++)
		pd->seam_key[i] = b->pd[i]->handle;
}

// the seams of a body: the cached ones, or a search (cached, a search that gave up as none, so that a body that makes
// it give up does not pay for the search again); returns their count, -1 for no joins. *found: the list
static int Pose_Seams (const pose_body_t *b, pose_search_t *s, const rp_seam_t **found)
{
	rm_pose_data_t	*pd = b->pd[0];
	rp_join_in_t	in;
	const float		(*frames_pts[RP_JOIN_FRAMES])[3];
	int				frames[RP_JOIN_FRAMES], nf, count, k;
	size_t			work;

	if (Pose_KeyMatches (pd, b))
	{
		*found = pd->seams;
		return pd->num_seams;
	}
	nf = RP_JoinFrames (b->num_frames, frames);
	work = RP_JoinWorkSize (b->num_points);
	if (nf < 1 || nf > RP_JOIN_FRAMES || !work)
		return -1;
	if (!Pose_SearchAlloc (s, b->num_points, nf, work))
	{
		Pose_Say (POSE_LOG_MEMORY, "joins", "no memory, so there are no joins");
		return -1;
	}
	Pose_SearchFill (s, b, frames, nf);
	count = Pose_Welded (s, b);
	if (count >= 0)
	{
		memset (&in, 0, sizeof (in));
		for (k = 0; k < nf; k++)
			frames_pts[k] = (const float (*)[3])(s->samples + (size_t)k * b->num_points);
		in.num_points = b->num_points;
		in.piece = s->piece;
		in.num_frames = nf;
		in.points = frames_pts;
		in.num_welded = count;
		in.welded = s->welded;
		count = RP_JoinSeams (&in, s->work, s->work_size, s->seams, RP_MAX_SEAM_PAIRS);
	}
	if (count < 0)
	{
		Pose_Say (POSE_LOG_JOINS - 1 - count, "no joins for a body", RP_JoinStopText (count));
		count = 0;
	}
	Pose_KeepSeams (pd, b, s->seams, count);
	*found = s->seams;
	return count;
}

static void Pose_QueryJoins (const pose_body_t *b, rpose_points_t *out)
{
	pose_search_t	s;
	const rp_seam_t	*seams = NULL;
	int				count;

	memset (&s, 0, sizeof (s));
	count = Pose_Seams (b, &s, &seams);
	if (count > 0)
	{
		out->num_joins = RP_JoinCentres (seams, count, (const float (*)[3])s_qpts, b->num_points, s_joins, RPOSE_MAX_JOINS);
		if (out->num_joins > 0)
			out->joins = s_joins;
		else
			out->num_joins = 0;
	}
	free (s.block);
}

// room for count points in s_qpts
static int Pose_QueryRoom (int count)
{
	if (count > s_qcap)
	{
		float	(*grown)[3] = (float (*)[3])realloc (s_qpts, (size_t)count * sizeof (float[3]));

		if (!grown)
			return 0;
		s_qpts = grown;
		s_qcap = count;
	}
	return 1;
}

int R_ModelPosePoints (const rpose_query_t *query, rpose_points_t *out)
{
	rmodel_t		*rm;
	rm_pose_data_t	*pd;
	pose_body_t		body;
	int				with_ok;

	if (!query || !out || query->size < (int)sizeof (rpose_query_t)
		|| out->size < (int)sizeof (rpose_points_t))
		return 0;
	rm = Pose_ModelOf (query->model);
	pd = Pose_Data (rm);
	if (!pd || query->frame < 0 || query->frame >= rm->num_frames || query->oldframe < 0 || query->oldframe >= rm->num_frames
		|| !(query->backlerp >= 0.0f && query->backlerp <= 1.0f))
	{
		Pose_Say (POSE_LOG_POINTS, "points", "no pose data, or a frame or backlerp outside the model's");
		return 0;
	}
	with_ok = Pose_Body (query, rm, pd, &body);
	if (!Pose_QueryRoom (body.num_points))
	{
		Pose_Refuse (RP_NO_MEMORY, "points");
		return 0;
	}
	Pose_BodyPoints (&body, query->frame, query->oldframe, query->backlerp, s_qpts);
	out->handle = pd->handle;
	out->num_points = rm->num_poseverts;
	out->points = (const float (*)[3])s_qpts;
	out->piece = pd->piece;
	out->num_pieces = pd->num_pieces;
	out->num_frames = rm->num_frames;
	out->num_joins = 0;
	out->joins = NULL;
	if (with_ok)
		Pose_QueryJoins (&body, out);
	return 1;
}

void RM_PoseShutdown (void)
{
	RM_PoseFrameEnd ();
	free (s_points);
	s_points = NULL;
	free (s_qpts);
	s_qpts = NULL;
	s_qcap = 0;
	Pose_SayAgain ();
}
