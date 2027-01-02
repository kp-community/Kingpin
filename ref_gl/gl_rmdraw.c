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
 * gl_rmdraw.c: drawing MD2 and MDX models (rmodel_t).
 *
 * R_DrawMeshModel culls the entity, picks its skins, lights it and draws it: the vertex shader poses the vertices
 * (gl_rmgpu.c), and each run of consecutive meshes with the same image and material is one glDrawElements. It then draws the
 * shell and the shadow and spawns the emitters and muzzle flash from the few vertices the CPU poses itself (RM_PoseVert).
 *
 * The picture is Kingpin 1.21's, including its lighting: directional MD2 models take the colour of vertex 3, the light
 * vectors are those of the last static light, and the normal index is the current frame's only. One difference: a muzzle
 * flash of type 0x66 picks its type on every flash, where Kingpin 1.21 kept its first pick of 0x6b or 0x6c.
 */
#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_glstate.h"
#include "gl_prof.h"
#include "gl_rmodel.h"
#include "gl_core.h"
#include "gl_rmgpu.h"

static const rlframe_t	*rm_light_frame;			// the frame's prepared lights (RM_LightsUse); NULL: none
static float	s_lerped[RM_MAX_POSEVERTS][4];		// RM_PoseVert's output (the few vertices the CPU still needs posed)
static int			rm_dl_vertex;					// dlight response = vertex / world for this draw: the dynamic lights go to the shader

//=============================================================================
// culling

// a frame number outside 0..num_frames-1: wrapped with RF2_MODULUS_FRAME (negative ones into range too), else reported with the model's name and 0
static int RM_CullFrame (const char *caller, const char *model, const char *what, int frame, int num_frames, int renderfx2)
{
	if (frame >= 0 && frame < num_frames)
		return frame;
	if (renderfx2 & RF2_MODULUS_FRAME)
	{
		frame %= num_frames;
		if (frame < 0)
			frame += num_frames;
		return frame;
	}
	R_Printf (PRINT_ALL, "%s %s: no such %s %d\n", caller, model, what, frame);
	return 0;
}

// the point the entity is lit from, and its shadow's ground found under: the lighting origin of its pose, else its origin
static const float *RM_LightPoint (const entity_t *ent, const rm_posed_t *posed)
{
	return posed && posed->lightorigin ? posed->lightorigin : ent->origin;
}

// the entity's pose of this frame, when the model draws can stream it; NULL: it is drawn from its frames
static const rm_posed_t *RM_EntityPose (const entity_t *ent, rmodel_t *rm)
{
	if (!RM_EntityHasPose (ent) || !RMG_PosedStream ())
		return NULL;
	return RM_PosedEntity (ent, rm);
}

// grows mins / maxs to take in the box of a frame
static void RM_BoxUnion (const rm_frame_t *frame, float *mins, float *maxs)
{
	int		axis;

	for (axis = 0; axis < 3; axis++)
	{
		if (frame->mins[axis] < mins[axis])
			mins[axis] = frame->mins[axis];
		if (frame->maxs[axis] > maxs[axis])
			maxs[axis] = frame->maxs[axis];
	}
}

// the box of the entity's frame and old frame, and of every frame an animation request poses from
static void RM_FrameBox (const rmodel_t *rm, const entity_t *ent, float *mins, float *maxs)
{
	const ranim_req_t	*req;

	VectorCopy (rm->frames[ent->frame].mins, mins);
	VectorCopy (rm->frames[ent->frame].maxs, maxs);
	if (ent->oldframe != ent->frame)
		RM_BoxUnion (&rm->frames[ent->oldframe], mins, maxs);
	req = RM_AnimRequest (ent);
	if (req && req->num_samples > 0)
	{
		int		touched[2 * RANIM_MAX_SAMPLES + 2], num_touched, i;

		num_touched = RM_AnimTouched (rm, req, touched, 2 * RANIM_MAX_SAMPLES + 2);
		for (i = 0; i < num_touched; i++)
			RM_BoxUnion (&rm->frames[touched[i]], mins, maxs);
	}
}

// A frame or old frame number outside the model's frames is wrapped (RF2_MODULUS_FRAME), or printed and set to 0.
static void RM_CheckFrames (const rmodel_t *rm, entity_t *ent, const char *name)
{
	const char	*caller = rm->source == RM_SRC_MDX ? "R_CullAliasModel_MDX" : "R_CullAliasModel";

	if (rm->num_frames <= 0)
		return;
	ent->frame = RM_CullFrame (caller, name, "frame", ent->frame, rm->num_frames, ent->renderfx2);
	ent->oldframe = RM_CullFrame (caller, name, "oldframe", ent->oldframe, rm->num_frames, ent->renderfx2);
}

// The eight corners of the entity's box in the world. posed: the entity's pose of this frame (NULL: it is drawn from its
// frames); its box replaces the frames'.
static void RM_WorldCorners (const rmodel_t *rm, const entity_t *ent, const rm_posed_t *posed, float corners[8][3])
{
	float	mins[3], maxs[3], axes[3][3], angles[3];
	int		corner;

	if (posed)
	{
		VectorCopy (posed->mins, mins);
		VectorCopy (posed->maxs, maxs);
	}
	else
		RM_FrameBox (rm, ent, mins, maxs);

	for (corner = 0; corner < 8; corner++)
	{
		corners[corner][0] = (corner & 1) ? mins[0] : maxs[0];
		corners[corner][1] = (corner & 2) ? mins[1] : maxs[1];
		corners[corner][2] = (corner & 4) ? mins[2] : maxs[2];
	}

	// into the world: the entity's axes (yaw negated) and origin
	VectorCopy (ent->angles, angles);
	angles[YAW] = -angles[YAW];
	AngleVectors (angles, axes[0], axes[1], axes[2]);
	for (corner = 0; corner < 8; corner++)
	{
		vec3_t	local;

		VectorCopy (corners[corner], local);
		corners[corner][0] = DotProduct (axes[0], local);
		corners[corner][1] = -DotProduct (axes[1], local);
		corners[corner][2] = DotProduct (axes[2], local);
		VectorAdd (ent->origin, corners[corner], corners[corner]);
	}
}

// whether the entity's box is outside the view
static qboolean RM_Cull (const rmodel_t *rm, const entity_t *ent, const rm_posed_t *posed)
{
	float	corners[8][3];
	int		corner, plane, aggregatemask = ~0;

	if (rm->num_frames <= 0)
		return true;				// nothing to draw
	RM_WorldCorners (rm, ent, posed, corners);

	// culled when every corner is behind the same side plane
	for (corner = 0; corner < 8; corner++)
	{
		int		outside = 0;

		for (plane = 0; plane < 4; plane++)
			if (DotProduct (frustum[plane].normal, corners[corner]) - frustum[plane].dist < 0)
				outside |= 1 << plane;
		aggregatemask &= outside;
	}
	return aggregatemask != 0;
}

// the entity's box in the world, along the world's axes, matching R_RotateForEntity's rotation order
static void RM_WorldBox (const rmodel_t *rm, const entity_t *ent, const rm_posed_t *posed, float *mins, float *maxs)
{
	float	local_mins[3], local_maxs[3], angles[3], forward[3], right[3], up[3];
	int		corner, axis;

	if (posed)
	{
		VectorCopy (posed->mins, local_mins);
		VectorCopy (posed->maxs, local_maxs);
	}
	else
		RM_FrameBox (rm, ent, local_mins, local_maxs);
	angles[PITCH] = -ent->angles[PITCH];
	angles[YAW] = ent->angles[YAW];
	angles[ROLL] = -ent->angles[ROLL];
	AngleVectors (angles, forward, right, up);
	for (corner = 0; corner < 8; corner++)
	{
		float	lx = (corner & 1) ? local_mins[0] : local_maxs[0];
		float	ly = (corner & 2) ? local_mins[1] : local_maxs[1];
		float	lz = (corner & 4) ? local_mins[2] : local_maxs[2];

		for (axis = 0; axis < 3; axis++)
		{
			float	w = ent->origin[axis] + forward[axis] * lx - right[axis] * ly + up[axis] * lz;

			if (!corner || w < mins[axis])
				mins[axis] = w;
			if (!corner || w > maxs[axis])
				maxs[axis] = w;
		}
	}
}

//=============================================================================
// rigid layers: a translation and rotation of the whole model, applied to the model matrix after the entity's own (so the
// light sample point and with it r_lightlevel, which the client reports to the server, do not move). The same transform is kept as a point
// transform for the emitters that are not attached through the matrix. Lighting (directional lights, reflection) is computed for the unoffset
// model: the offsets are a few units and a fraction of a degree.

static int		rm_rg_on;
static float	rm_rg_r[9], rm_rg_t[3];			// model-space point p goes to r * p + t

static void RM_RigidApply (const ranim_req_t *rq)
{
	float	yaw, pitch, roll, cy, sy, cp, sp, cr, sr;

	rm_rg_on = 0;
	if (!rq || !rq->has_rigid)
		return;
	GLM_FixedTranslate (GLM_MODEL, rq->offset[0], rq->offset[1], rq->offset[2]);
	if (rq->angles[0] != 0 || rq->angles[1] != 0 || rq->angles[2] != 0)
	{
		// the sequence R_RotateForEntity ends up with (net of the pitch sign flip of its call site): yaw about z, pitch about y, minus roll about x
		GLM_FixedRotate (GLM_MODEL, rq->angles[YAW], 0, 0, 1);
		GLM_FixedRotate (GLM_MODEL, rq->angles[PITCH], 0, 1, 0);
		GLM_FixedRotate (GLM_MODEL, -rq->angles[ROLL], 1, 0, 0);
	}
	yaw = rq->angles[YAW] * (float)(M_PI / 180.0);
	pitch = rq->angles[PITCH] * (float)(M_PI / 180.0);
	roll = -rq->angles[ROLL] * (float)(M_PI / 180.0);
	cy = (float)cos (yaw);  sy = (float)sin (yaw);
	cp = (float)cos (pitch); sp = (float)sin (pitch);
	cr = (float)cos (roll);  sr = (float)sin (roll);
	// R = Rz (yaw) * Ry (pitch) * Rx (-roll), row-major
	rm_rg_r[0] = cy * cp;	rm_rg_r[1] = cy * sp * sr - sy * cr;	rm_rg_r[2] = cy * sp * cr + sy * sr;
	rm_rg_r[3] = sy * cp;	rm_rg_r[4] = sy * sp * sr + cy * cr;	rm_rg_r[5] = sy * sp * cr - cy * sr;
	rm_rg_r[6] = -sp;		rm_rg_r[7] = cp * sr;					rm_rg_r[8] = cp * cr;
	VectorCopy (rq->offset, rm_rg_t);
	rm_rg_on = 1;
}

// the point as the matrix puts it: for emitters positioned in model space (the muzzle flash reads the matrix itself)
static const float *RM_RigidPoint (const float *p, float *tmp)
{
	if (!rm_rg_on)
		return p;
	tmp[0] = rm_rg_r[0] * p[0] + rm_rg_r[1] * p[1] + rm_rg_r[2] * p[2] + rm_rg_t[0];
	tmp[1] = rm_rg_r[3] * p[0] + rm_rg_r[4] * p[1] + rm_rg_r[5] * p[2] + rm_rg_t[1];
	tmp[2] = rm_rg_r[6] * p[0] + rm_rg_r[7] * p[1] + rm_rg_r[8] * p[2] + rm_rg_t[2];
	return tmp;
}

//=============================================================================
// the pose parameters of the current model draw. The vertex shader poses every vertex (gl_rmgpu.c); the CPU poses only the few
// vertices it still needs, with the same expressions GL_LerpVerts / GL_LerpVerts_SameFrame / the float pose used for all of them.

typedef struct
{
	rmodel_t	*rm;
	entity_t	*e;
	int			frame, oldframe;				// the frames the pose is made of: the entity's, or what an animation request resolved to (gl_rmanim.c)
	int			three_frames, frame3;				// a third frame (a pose fading into two others) and its scale
	float		sc[3];
	int			same;						// current frame only: v*sa + move (sa = frame scale), else v*sa + ov*sb + move
	float		move[3], sa[3], sb[3];
	const rm_posed_t	*posed;				// the entity's pose of this frame: its points are the vertices; NULL: the frames
} rmpose_t;

static rmpose_t		rm_pose;
static const ranim_req_t	*rm_cur_req;		// the animation request of the model draw in progress (r_animdebug)
static rmg_draw_t	rm_gd;					// the pose and set-up of the last model draw: the shadow of the same entity reuses it
static float		rm_mats[RM_MAX_JOINTS * 12];	// skeletal replacements: the joint matrices of the last model draw (RM_SkelPose)
static float		*rm_shellnormals;		// [num_verts][3] scratch for RM_SameFrameShellNormals
static int			rm_shellcap;

// r_modeltest record mode (gl_rmtest.c): when set, the draws are reported here instead of going to the GPU.
// what: 0 = model draw begins (g valid), 1 = shadow draw begins (g valid), 2 = run of indexes (a = first, b = count), 3 = draw ends
void		(*rm_test_hook) (int what, const rmg_draw_t *g, int a, int b);

static const float	zero_normal[3] = {0, 0, 0};

// RM_PoseVert of a skeletal replacement: the same skinning the shader does, on the matrices of the current draw
static float *RM_SkelPoseVert (int pv)
{
	const rmodel_t	*rm = rm_pose.rm;
	const int		shell = (rm_pose.e->flags & RF_SHELL_MASK) != 0;
	const float		so = rm->props.shell_offset;
	float			p[3], nn[3], l, *dst = s_lerped[pv];
	int				k;

	RM_SkelSkinVert (&rm->skel->verts[pv], rm_mats, p, shell ? nn : NULL);
	for (k = 0; k < 3; k++)
		dst[k] = p[k] + rm_pose.move[k];
	if (shell)
	{
		l = (float)sqrt ((double)nn[0] * nn[0] + (double)nn[1] * nn[1] + (double)nn[2] * nn[2]);
		if (l > 1e-12f)
			for (k = 0; k < 3; k++)
				dst[k] += nn[k] / l * so;
	}
	return dst;
}

// one pose vertex into s_lerped[pv] (16-byte stride, w untouched); returns it. This is the CPU posing of one
// vertex: the only vertices the CPU still needs posed are those an emitter or the muzzle flash reads (and r_modeltest's dump).
float *RM_PoseVert (int pv)
{
	const rmodel_t		*rm = rm_pose.rm;
	const entity_t		*e = rm_pose.e;
	const int			n = rm->num_poseverts;
	const dtrivertx_t	*cv = rm->vframes + (size_t)rm_pose.frame * n, *ov = rm->vframes + (size_t)rm_pose.oldframe * n;
	const float			*sa = rm_pose.sa, *sb = rm_pose.sb, *add = rm_pose.move;
	float				t3[3] = {0, 0, 0};
	const float			*nm = zero_normal;
	float				c[3], o[3], *dst = s_lerped[pv];
	int					shell = (e->flags & RF_SHELL_MASK) != 0, k;
	const float			so = rm->props.shell_offset;		// shell offset: 4.0f by default, the value the literal 4 had

	if (rm_pose.posed)
	{
		VectorCopy (rm_pose.posed->pos[pv], dst);
		if (shell)
			for (k = 0; k < 3; k++)
				dst[k] += rm_pose.posed->nrm[pv][k] * so;
		return dst;
	}
	if (rm->skel)
		return RM_SkelPoseVert (pv);

	if (rm->fpos)
	{
		const float	*cp = rm->fpos + ((size_t)rm_pose.frame * n + pv) * 3, *op = rm->fpos + ((size_t)rm_pose.oldframe * n + pv) * 3;

		for (k = 0; k < 3; k++) { c[k] = cp[k]; o[k] = op[k]; }
		if (rm_pose.three_frames)
		{
			const float	*tp = rm->fpos + ((size_t)rm_pose.frame3 * n + pv) * 3;

			for (k = 0; k < 3; k++)
				t3[k] = tp[k];
		}
	}
	else
	{
		for (k = 0; k < 3; k++) { c[k] = cv[pv].v[k]; o[k] = ov[pv].v[k]; }
		if (rm_pose.three_frames)
		{
			const dtrivertx_t	*tv = rm->vframes + (size_t)rm_pose.frame3 * n;

			for (k = 0; k < 3; k++)
				t3[k] = tv[pv].v[k];
		}
	}

	if (rm_pose.three_frames)
	{
		// three frames (a pose fading into two others): the weighted sum of the three, as the three-frame pose part does
		if (shell && cv[pv].lightnormalindex <= 161)
			nm = r_avertexnormals[cv[pv].lightnormalindex];
		for (k = 0; k < 3; k++)
			dst[k] = (shell ? nm[k]*so : 0) + c[k]*sa[k] + o[k]*sb[k] + t3[k]*rm_pose.sc[k] + add[k];
		return dst;
	}

	if (rm_pose.same)
	{
		if (shell)
		{
			// shell normals = own: the vertex's own normal; retail: as the original game's same-frame pose (GL_LerpVerts_SameFrame),
			// the normal of vertex 2*pv of the frame, when the frame has one
			if (rm->props.shell_normals != RMP_SHELL_RETAIL)
			{
				if (cv[pv].lightnormalindex <= 161)
					nm = r_avertexnormals[cv[pv].lightnormalindex];
			}
			else if (2 * pv < n && cv[2 * pv].lightnormalindex <= 161)
				nm = r_avertexnormals[cv[2 * pv].lightnormalindex];
			for (k = 0; k < 3; k++)
				dst[k] = c[k]*sa[k] + nm[k]*so + add[k];
		}
		else
			for (k = 0; k < 3; k++)
				dst[k] = c[k]*sa[k] + add[k];
	}
	else if (shell)
	{
		if (cv[pv].lightnormalindex <= 161)
			nm = r_avertexnormals[cv[pv].lightnormalindex];
		for (k = 0; k < 3; k++)
			dst[k] = nm[k]*so + c[k]*sa[k] + o[k]*sb[k] + add[k];
	}
	else
		for (k = 0; k < 3; k++)
			dst[k] = c[k]*sa[k] + o[k]*sb[k] + add[k];
	return dst;
}

// the normals a same-frame shell pushes out along, as the original game: each render vertex gets the normal of vertex 2*i of the frame,
// where i is its pose vertex (for the shader's normal stream)
static const float *RM_SameFrameShellNormals (const rmodel_t *rm, int frame)
{
	const int			n = rm->num_poseverts;
	const dtrivertx_t	*cv = rm->vframes + (size_t)frame * n;
	int					rv;

	if (rm_shellcap < rm->num_verts)
	{
		free (rm_shellnormals);
		rm_shellcap = rm->num_verts < 4096 ? 4096 : rm->num_verts;
		rm_shellnormals = (float *)R_Malloc ((size_t)rm_shellcap * 3 * sizeof(float), "RM_SameFrameShellNormals");
	}
	for (rv = 0; rv < rm->num_verts; rv++)
	{
		int			pv = rm->verts[rv].posevert;
		const float	*nm = zero_normal;

		if (2 * pv < n && cv[2 * pv].lightnormalindex <= 161)
			nm = r_avertexnormals[cv[2 * pv].lightnormalindex];
		rm_shellnormals[rv * 3] = nm[0]; rm_shellnormals[rv * 3 + 1] = nm[1]; rm_shellnormals[rv * 3 + 2] = nm[2];
	}
	return rm_shellnormals;
}

// R_Shutdown: the scratch memory of the model draws
void RM_DrawShutdown (void)
{
	free (rm_shellnormals);
	rm_shellnormals = NULL;
	rm_shellcap = 0;
}

// the skin of a sub-object of an entity with has_parts: skinnum_parts[object] for 0..7, the bytes
// that follow it in the entity for 8 and up (what retail reads), above 63 or outside the entity: skins[0]
// the model-space direction of the light a shadedots row was made for: (cos a, sin a, 1) / sqrt 2 with a = -row * 22.5 degrees
// (the table is 1 + dot for dot >= 0, 1 + 0.3 dot below, rounded to two decimals: checked against anormtab.h)
static void RM_RowLightDir (const float *row, float *out)
{
	int		r = (int)((row - &r_avertexnormal_dots[0][0]) / 256) & (SHADEDOT_QUANT - 1);
	float	a = -r * (2.0f * 3.14159265f / SHADEDOT_QUANT);

	out[0] = (float)cos (a) * 0.70710678f;
	out[1] = (float)sin (a) * 0.70710678f;
	out[2] = 0.70710678f;
}

static image_t	*rm_base_skin;			// the image R_DrawMeshModel bound for this draw (the entity's skin)
static int		rm_ent_skinidx;			// the skin number the entity selects (skinnum; -1 with a custom skin): skin N = PATH looks it up

// the skin number a sub-object of an entity with has_parts selects (what RM_SkinForPart indexes skins[] with; above 63: 0)
static int RM_PartSkinIndex (entity_t *e, int object)
{
	int		idx = (object >= 0 && object <= 158 && object != 9 && object != 10) ? ((const byte *)e->skinnum_parts)[object] : 0;

	return idx >= MAX_MD2SKINS ? 0 : idx;
}

// skin N = PATH of a material for skin number idx, or NULL
static image_t *RM_SkinVar (const rm_matprops_t *m, int idx)
{
	int		k;

	for (k = 0; k < m->num_skinvars; k++)
		if (m->skinvars[k].num == idx && m->skinvars[k].image)
			return m->skinvars[k].image;
	return NULL;
}

// the image of a sub-object: its skin, else the model's first skin, else the missing-texture image
static image_t *RM_SkinForPart (entity_t *ent, int object)
{
	image_t	*skin = currentmodel->skins[RM_PartSkinIndex (ent, object)];

	if (!skin)
		skin = currentmodel->skins[0];
	if (!skin)
		skin = r_notexture;
	return skin;
}


//=============================================================================
// emitters: the same Q_rand () sequence as Kingpin 1.21

// Q_rand () as about -1..1 and 0..1
static double RM_SRand (void)
{
	return Q_rand () * (2.0 / Q_RAND_MAX) - 1.0;
}

static double RM_URand (void)
{
	return Q_rand () * (1.0 / Q_RAND_MAX);
}

// base varied by up to the given fraction of itself, either way
static float RM_Varied (float base, float fraction)
{
	return (float)(RM_SRand () * (fraction * base) + base);
}

// pose vertex pose_vert of the current draw in world space (rigid layers, then the entity's rotation rot and origin)
static void RM_EmitterPoint (int pose_vert, const float *rot, float *out)
{
	float		scratch[3];
	const float	*local = RM_RigidPoint (RM_PoseVert (pose_vert), scratch);
	int			axis;

	for (axis = 0; axis < 3; axis++)
		out[axis] = rot[3 * axis] * local[0] + rot[3 * axis + 1] * local[1] + rot[3 * axis + 2] * local[2] + currententity->origin[axis];
}

// the normal at pose vertex pv an emitter of mode 1 moves along: the posed one, else the frame's (left as it is when the
// frame's index is outside the table)
static void RM_EmitNormal (int pv, const dtrivertx_t *frame_verts, float *normal)
{
	if (rm_pose.posed)
		VectorCopy (rm_pose.posed->nrm[pv], normal);
	else if (frame_verts[pv].lightnormalindex < NUMVERTEXNORMALS)
		VectorCopy (r_avertexnormals[frame_verts[pv].lightnormalindex], normal);
}

static void RM_Emit (rmodel_t *rm, unsigned hidden_mask, const dtrivertx_t *frame_verts)
{
	float	rot[9];
	int		have_rot = 0, frame = currententity->frame, index, c;

	if (frame < 0 || frame >= 8 * (int)sizeof(rm->emitters[0].framemask))
		return;

	for (index = 0; index < rm->num_emitters; index++)
	{
		const rm_emitter_t	*emitter = &rm->emitters[index];
		const sfxdef_t		*def;
		float				spawn_org[3], motion[3] = {0, 0, 0}, normal[3] = {0, 0, 0};
		float				height_end, height_start, width_end, width_start, fade_time, life;
		int					offset_bits;

		if (!(emitter->framemask[frame >> 3] & (0x80 >> (frame & 7))))
			continue;
		if (emitter->define < 0 || emitter->define >= rm->num_emitterdefs)
			continue;
		def = &rm->emitterdefs[emitter->define];
		if (emitter->hidemask & hidden_mask)
			continue;

		if (emitter->kind == 0)
		{
			// from one vertex
			int		pose_vert = emitter->posevert[0];

			if (def->type >= 99 && def->type <= 109)
			{
				// muzzle flash: armed for R_DrawViewFlash, in model space under the current modelview matrix
				static const int	flash_types[3] = {0x66, 0x6b, 0x6c};
				const float			*vert = RM_PoseVert (pose_vert);
				int					flash_type = def->type;

				VectorCopy (vert, view_flash.origin);
				view_flash.halfwidth = RM_Varied (def->h0, def->life_var);
				view_flash.halfheight = RM_Varied (def->w0, def->life_var);
				view_flash.alpha = def->alpha0;
				if ((currententity->flags & (RF_WEAPONMODEL | RF_TRANSLUCENT)) == (RF_WEAPONMODEL | RF_TRANSLUCENT))
					view_flash.alpha *= currententity->alpha;		// a see-through weapon (cl_gunalpha) has a see-through flash
				if (flash_type == 0x66)
					flash_type = flash_types[Q_rand () % 3];
				view_flash.image = spr_images[flash_type];
				memcpy (view_flash.matrix, GLM_ModelView (), sizeof(view_flash.matrix));
				VectorSet (view_flash.right, 0, 0, 1);
				VectorSet (view_flash.up, 0, -1, 0);
				view_flash.active = 1;
				view_flash_type = flash_type;
				if (rm_cur_req && RM_AnimDebug ())
					R_Printf (PRINT_ALL, "animflash vertex=%.5f,%.5f,%.5f frame=%i\n", view_flash.origin[0], view_flash.origin[1], view_flash.origin[2], frame);
				PROF_FEATURE (PROFF_MUZZLE);
				continue;
			}
			if (def->timing && !(spr_ticks & def->timing))
				continue;
			if (!(def->chance > RM_URand ()))
				continue;

			if (!have_rot)
			{
				ML_EntityMatrix (rot);
				have_rot = 1;
			}
			RM_EmitterPoint (pose_vert, rot, spawn_org);
			if (def->mode == 0)
				motion[2] = (float)def->speed;
			else if (def->mode == 1)
			{
				RM_EmitNormal (pose_vert, frame_verts, normal);
				VectorScale (normal, (float)def->speed, motion);
			}
			if (!(def->flags & SFX_FLAG_GRAVITY) && def->offset > 0)
			{
				if (def->mode == 0)
					spawn_org[2] += def->offset;
				else if (def->mode == 1)
					VectorMA (spawn_org, def->offset, normal, spawn_org);
			}
			// one draw per argument, in this order
			height_end = (float)((RM_SRand () * def->size_var * 0.3 + 1.0) * def->h1);
			height_start = (float)((RM_SRand () * def->size_var * 0.3 + 1.0) * def->h0);
			width_end = (float)((RM_SRand () * def->size_var * 0.3 + 1.0) * def->w1);
			width_start = (float)((RM_SRand () * def->size_var * 0.3 + 1.0) * def->w0);
		}
		else if (emitter->kind == 1)
		{
			// from the centre of a triangle of three vertices
			float	tri[3][3], edge_a[3], edge_b[3];

			if (def->timing && !(spr_ticks & def->timing))
				continue;
			if (!have_rot)
			{
				ML_EntityMatrix (rot);
				have_rot = 1;
			}
			for (c = 0; c < 3; c++)
				RM_EmitterPoint (emitter->posevert[c], rot, tri[c]);
			if (def->mode == 0)
				motion[2] = (float)def->speed;
			else if (def->mode == 1)
			{
				VectorSubtract (tri[1], tri[0], edge_a);
				VectorNormalize (edge_a);
				VectorSubtract (tri[2], tri[0], edge_b);
				VectorNormalize (edge_b);
				CrossProduct (edge_a, edge_b, normal);
				VectorNormalize (normal);
				VectorNegate (normal, normal);
				VectorScale (normal, (float)def->speed, motion);
			}
			for (c = 0; c < 3; c++)
				spawn_org[c] = (tri[0][c] + tri[1][c] + tri[2][c]) * 0.33333334f;
			if (!(def->flags & SFX_FLAG_GRAVITY) && def->offset > 0)
			{
				if (def->mode == 0)
					spawn_org[2] += def->offset;
				else if (def->mode == 1)
					VectorMA (spawn_org, def->offset, normal, spawn_org);
			}
			height_end = RM_Varied (def->h1, def->size_var);
			height_start = RM_Varied (def->h0, def->size_var);
			width_end = RM_Varied (def->w1, def->size_var);
			width_start = RM_Varied (def->w0, def->size_var);
		}
		else
			continue;

		fade_time = RM_Varied (def->fade, def->life_var);
		life = RM_Varied (def->life, def->life_var);
		memcpy (&offset_bits, &def->offset, sizeof(offset_bits));
		SPR_Spawn (def->type, def->flags, spawn_org, motion, offset_bits, life, def->alpha0, def->alpha1, fade_time, width_start, width_end, height_start, height_end);
		PROF_FEATURE (PROFF_EMITTER_SPAWN);
	}
}

//=============================================================================
// the mesh draw

// One glDrawElements (GL_TRIANGLES) per run of consecutive visible meshes that use the same image; the index buffer is in the
// file's order of strips and fans (translucent models draw without depth writes, so the order shows). has_parts: each run binds
// the skin of its sub-object. shadow: no skins, one run per stretch of visible meshes.
static void RM_DrawRun (const rmodel_t *rm, int first, int n)
{
	if (rm_test_hook)
		rm_test_hook (2, NULL, first, n);
	else
		RMG_DrawRun (rm, first, n);
}

static int		rm_skin_missing;		// the engine found no skin for this draw (the fallback image was chosen): a glTF material's image takes over
static image_t	*rm_env_engine;			// env = engine: the engine's reflection map when the draw can bind it (set per specular draw)
static float	rm_highlight_light_color[3], rm_highlight_light_peak;	// the dominant light's colour and its strongest component (the highlight colour is made per material)
static int		rm_props_base;			// the model draw needs the property-uniform variant whatever the material (RM_PropsDraw)

// sets the base draw's environment image and highlight colour (scene-lights-only mode 2 leaves both clear)
static void RM_SetBaseHighlight (const rm_matprops_t *m, rmg_draw_t *g, int has_highlight_light)
{
	float	mx = rm_highlight_light_peak, floor_v;
	int		i;

	if (has_highlight_light == 2)
	{
		g->env = NULL;
		VectorClear (g->highlight_color);
		return;
	}
	if (m->env == RMP_ENV_ENGINE)
		g->env = rm_env_engine;
	else if (m->env == RMP_ENV_PATH && m->env_image && !rm_test_hook)
		g->env = m->env_image;
	else
		g->env = NULL;
	// the highlight shows the light source, not the (dim) irradiance of the spot: the colour is kept but never darker than
	// `specular floor` (0.35) at its strongest component
	floor_v = (m->differs & RMP_MD_SPECFLOOR) ? m->spec_floor : 0.35f;
	for (i = 0; i < 3; i++)
		g->highlight_color[i] = mx > 1e-4f ? rm_highlight_light_color[i] * (floor_v + (1.0f - floor_v) * (mx > 1.0f ? 1.0f : mx)) / mx : floor_v;
}

// the highlight of material mat (index into rm->mats, -1: none) into the draw, with its environment and metal-roughness images
static void RM_SetHighlight (const rmodel_t *rm, rmg_draw_t *g, int mat, int has_highlight_light)
{
	g->props = rm_props_base;
	g->env_gain = 1.4f;
	if (mat < 0 || !has_highlight_light || !rm->mats[mat].spec)
	{
		g->highlight = 0;
		return;
	}
	{
		const rm_matprops_t	*m = &rm->mats[mat];
		float				a = m->roughness < 0.05f ? 0.05f : m->roughness;
		float				n;

		RM_SetBaseHighlight (m, g, has_highlight_light);
		a *= a;
		n = 2.0f / (a * a) - 2.0f;			// Blinn-Phong exponent of roughness^2 (the usual mapping)
		if (n < 2.0f)
			n = 2.0f;
		if (n > 1024.0f)
			n = 1024.0f;
		g->highlight = g->env ? 2 : 1;
		g->material[0] = m->metallic;
		g->material[1] = n;
		g->material[2] = 1.0f;
		g->material[3] = g->env ? m->env_strength * m->metallic : 0;		// env strength: how much of the environment replaces the lit skin
		g->mr = m->mr_image;
		g->roughness_factor = m->roughness;
		if (g->mr)
			g->material[3] = g->env ? m->env_strength : 0;				// the shader multiplies by the pixel's metallic
		if (g->env && (m->differs & RMP_MD_ENVGAIN))
		{
			g->props = 1;					// env gain: a uniform in the property-uniform variant (the default keeps the literal 1.4)
			g->env_gain = m->env_gain;
		}
	}
}

// the model's property values the shader would otherwise have as literals; the property-uniform variant is used only by a model whose
// values differ (rm_props_base), so an unmodified model runs the identical programs
static void RM_PropsDraw (const rmodel_t *rm, rmg_draw_t *g, rm_pass_t pass)
{
	const rm_props_t	*p = &rm->props;
	const rm_matprops_t	*first = rm->num_mats > 0 ? rm->mats : NULL;
	int					i, need = 0;

	for (i = 0; i < 3; i++)
		g->prop_values[i] = p->ambient * p->rgb[i];
	g->prop_values[3] = 0;
	g->prop_values[4] = p->shell_offset;
	g->prop_values[5] = first ? first->refl_strength : 1.0f;
	g->prop_values[6] = p->dlight_scale;
	g->prop_values[7] = 0;
	g->env_gain = 1.4f;
	if ((p->differs & (RMP_D_AMBIENT | RMP_D_RGB)) && g->light == RMG_LIGHT_DIR)
		need = 1;
	if ((p->differs & RMP_D_SHELLOFS) && g->shell)
		need = 1;
	if (pass == RM_PASS_REFLECTION && first && (first->differs & RMP_MD_REFLSTR))
		need = 1;
	g->dlights = 0;
	if (rm_dl_vertex && !g->shell)
	{
		// dlight response = vertex / world: up to 8 dynamic lights in model space for the shader (DLIGHTS), colour as R_LightPoint adds it
		const dlight_t	*dl = r_newrefdef.dlights;
		int				j, n = 0;

		for (j = 0; j < r_newrefdef.num_dlights && n < 8; j++, dl++)
		{
			float	d[3];

			VectorSubtract (dl->origin, em_trans, d);
			for (i = 0; i < 3; i++)
			{
				g->dlight_position[n][i] = em_rot[i] * d[0] + em_rot[3 + i] * d[1] + em_rot[6 + i] * d[2];
				g->dlight_color[n][i] = dl->color[i] * gl_modulate->value * p->rgb[i];
			}
			g->dlight_position[n][3] = dl->intensity;
			g->dlight_color[n][3] = p->dlight == RMP_DLIGHT_WORLD ? 2.0f : 1.0f;
			n++;
		}
		g->dlights = 1;
		need = 1;
	}
	rm_props_base = need;
	g->props = need;
}


//=============================================================================
// materials with shading = pbr

static int		rm_pbr_draw;			// this model draw has pbr materials to draw (the base draw, not a shell): RM_PbrLights ran for it
static int		rm_warm;				// a dry draw at load (RM_WarmModel): programs are built, nothing is drawn
rm_lightforce_t	rm_lightforce;			// development (r_pbrtest, gl_rmtest.c): the light point and the light set forced for a test tile

static float RM_Lin (float x)
{
	return RM_SrgbToLinear (x);			// the sRGB decode, continued above 1 by its power segment
}

/*
The light mapping: the 1999 light values of this draw, decoded to linear light, anchored so a white
rough dielectric shows the 1999 value where 1999 is defined unambiguously. Everything in model space. s = shadelight after every entity flag,
gl_modulate, lighting rgb, minlight and glow, without dynamic lights (RM_DrawEntity_ took them out: r_lp_dlights = 0).
- table lighting (1999: s (1 + n.l) facing, s (1 + 0.3 n.l) behind, clamped at 1): peak = min (2 s, 1); ambient per pixel A (n) = lin (0.5 peak
  (1 + 0.3 min (n.l, 0))) (the shader); one light from the world direction (1, 0, 1) / sqrt 2 turned into model space with the entity's exact
  angles, radiance R = lin (peak) - lin (0.5 peak); A_side = lin (0.5 peak);
- directional lighting (up to 12, ML_Gather): A = A_side = lin (ambient), R_j = lin (min (ambient + c_j, 1)) - lin (ambient);
- lighting = flat: A = A_side = lin (min (s, 1)), no light.
*/
static cvar_t	*r_pbrlightalt;			// development: 1 = "decode every light and add", no ceiling

static void RM_PbrLights (const rmodel_t *rm, rmg_draw_t *g)
{
	int		i, k, alt;
	float	d[3];

	if (!r_pbrlightalt)
		r_pbrlightalt = ri.Cvar_Get ("r_pbrlightalt", "0", 0);
	alt = r_pbrlightalt->value != 0;
	g->pbr_noceil = alt;

	memset (g->pbr_light_directions, 0, sizeof(g->pbr_light_directions));
	memset (g->pbr_light_radiances, 0, sizeof(g->pbr_light_radiances));
	VectorClear (g->pbr_peak);
	VectorClear (g->pbr_ambient);
	VectorClear (g->pbr_table_light_direction);
	if (g->light == RMG_LIGHT_DIR)
	{
		float	amb[3];

		g->pbr_light_mode = 1;
		for (k = 0; k < 3; k++)
		{
			amb[k] = (rm->props.differs & (RMP_D_AMBIENT | RMP_D_RGB)) ? rm->props.ambient * rm->props.rgb[k] : 0.05f;
			g->pbr_ambient[k] = g->pbr_terminator_ambient[k] = RM_Lin (amb[k]);
		}
		for (i = 0; i < ml_count && i < RMG_NUM_LIGHTS; i++)
		{
			VectorCopy (g->light_vectors[i], g->pbr_light_directions[i]);
			for (k = 0; k < 3; k++)
			{
				float	c = amb[k] + g->light_colors[i][k];

				g->pbr_light_radiances[i][k] = alt ? RM_Lin (g->light_colors[i][k]) : RM_Lin (c > 1 ? 1 : c) - g->pbr_ambient[k];
			}
		}
	}
	else if (rm->props.lighting == RMP_LIGHT_FLAT && !ml_directional)
	{
		g->pbr_light_mode = 2;
		for (k = 0; k < 3; k++)
			g->pbr_ambient[k] = g->pbr_terminator_ambient[k] = RM_Lin (shadelight[k] > 1 ? 1 : shadelight[k]);
	}
	else
	{
		static const float	w[3] = { 0.70710678f, 0, 0.70710678f };

		g->pbr_light_mode = 0;
		for (k = 0; k < 3; k++)
		{
			g->pbr_peak[k] = 2 * shadelight[k] > 1 ? 1 : 2 * shadelight[k];
			g->pbr_terminator_ambient[k] = RM_Lin (0.5f * g->pbr_peak[k]);
			g->pbr_light_radiances[0][k] = RM_Lin (g->pbr_peak[k]) - g->pbr_terminator_ambient[k];
			g->pbr_table_light_direction[k] = em_rot[k] * w[0] + em_rot[3 + k] * w[1] + em_rot[6 + k] * w[2];		// world -> model
			if (alt)
			{
				// development: A = lin (s) everywhere, one light R = lin (s) from the same direction
				g->pbr_ambient[k] = g->pbr_terminator_ambient[k] = g->pbr_light_radiances[0][k] = RM_Lin (shadelight[k] > 1 ? 1 : shadelight[k]);
			}
		}
		if (alt)
			g->pbr_light_mode = 1;
		VectorCopy (g->pbr_table_light_direction, g->pbr_light_directions[0]);
	}
	memcpy (g->rotation, em_rot, sizeof(g->rotation));		// model -> world (the reflection vector of the environment term)
	// the eye in model space (the entity transform is orthonormal)
	VectorSubtract (em_vieworg, em_trans, d);
	for (i = 0; i < 3; i++)
		g->eye[i] = em_rot[i] * d[0] + em_rot[3 + i] * d[1] + em_rot[6 + i] * d[2];
}

// a colour factor of a pbr material: the vid_gamma curve in display space, then linear; above 1 (emissive strength) scaled
static float RM_PbrColour (float f)
{
	float	c = f > 1 ? 1 : f < 0 ? 0 : f;

	if (c <= 0)
		return 0;			// a factor of 0 stays 0 (the curve lifts black to 6 / 255: no emission must not glow)
	return RM_Lin (GL_GammaCurve (RM_LinearToSrgb (c))) * (f > 1 ? f : 1);
}

// the material uniforms of a pbr run (material index `mat` into rm->mats)
static void RM_SetPbr (const rmodel_t *rm, rmg_draw_t *g, int mat, int cull_mode)
{
	static const float	ident[6] = { 1, 0, 0, 0, 1, 0 };
	const rm_matprops_t	*m = &rm->mats[mat];
	const rm_material_t	*gm = (mat > 0 && mat <= rm->num_materials) ? &rm->materials[mat - 1] : NULL;
	int					k, own = gm && m->skin != RMP_SKIN_PATH;

	g->pbr = 1;
	g->highlight = 0;
	g->gltf_material = 0;
	g->props = 0;
	for (k = 0; k < 3; k++)
		g->pbr_base_factor[k] = own ? RM_PbrColour (gm->base[k]) : 1.0f;		// skin = PATH: that image is the base colour, no factor (as the retail rule)
	g->pbr_base_factor[3] = own ? gm->base[3] : 1.0f;
	g->pbr_factors[0] = m->metallic;
	g->pbr_factors[1] = m->roughness;
	g->pbr_factors[2] = gm ? gm->nrm_scale : 1.0f;
	g->pbr_mr = m->pbr_mr;
	g->pbr_nrm = gm && gm->has_nrm ? gm->pbr_nrm : NULL;
	g->pbr_normal_map = g->pbr_nrm && rm->ftan && RMG_HasTangents (rm);
	g->pbr_emission_map = gm ? gm->pbr_emis : NULL;
	for (k = 0; k < 3; k++)
		g->pbr_emission[k] = gm ? RM_PbrColour (gm->emis[k]) : 0.0f;
	// own implies gm; the test repeats it so GCC's fortified memcpy does not see a path through a NULL gm (-Warray-bounds)
	memcpy (g->pbr_transforms[0], own && gm ? gm->xf[RM_TEX_BASE] : ident, sizeof(ident));
	memcpy (g->pbr_transforms[1], gm && m->mr == RMP_MR_EMBEDDED ? gm->xf[RM_TEX_MR] : ident, sizeof(ident));
	memcpy (g->pbr_transforms[2], gm ? gm->xf[RM_TEX_NORMAL] : ident, sizeof(ident));
	memcpy (g->pbr_transforms[3], gm ? gm->xf[RM_TEX_EMIS] : ident, sizeof(ident));
	memcpy (g->pbr_transforms[4], gm ? gm->xf[RM_TEX_OCCL] : ident, sizeof(ident));
	// the ambient terms: occlusion, the environment (env = engine / PATH: its image and mean; none: uniform)
	g->pbr_occ = gm && gm->has_occ ? gm->pbr_occ : NULL;
	g->pbr_env = m->pbr_env ? m->pbr_env : m->pbr_base;
	g->pbr_env_params[0] = m->env_strength;
	g->pbr_env_params[1] = m->pbr_env && m->pbr_env->lin_mean > 0 ? 1.0f / m->pbr_env->lin_mean : 0.0f;
	g->pbr_env_params[2] = m->pbr_env ? (float)(m->pbr_env->levels - 1) : 0.0f;
	g->pbr_env_params[3] = gm ? gm->occ_strength : 1.0f;
	g->front_face = cull_mode < 0 ? 2 : cull_mode == GL_BACK;		// 2: a single-sided run, every drawn face is a front face
}

// One glDrawElements (GL_TRIANGLES) per run of consecutive visible meshes that use the same image and the same specular
// material; the index buffer is in the file's order of strips and fans (translucent models draw without depth writes, so the
// order shows). has_parts: each run binds the skin of its sub-object. use_mat: glTF materials (specular term; their image as the
// skin when the engine has none). shadow draws: no skins, no materials. The program is set up (RMG_Begin) when the first run
// comes and again whenever the material's specular state changes.
typedef struct
{
	const rmodel_t	*rm;
	rmg_draw_t		*g;
	int				has_highlight_light, begun, begun_mat, ok;
	int				first, n, mat, pal, pal_set;
	image_t			*skin;
	int				rebind;					// a run bound another image than the entity's skin: a later run without one binds rm_base_skin again
	float			am;						// alpha = mask: the run's cutoff (-1: no alpha test)
	int				gx, begun_gx;			// the glTF material whose extras the run draws with (the glTF material variant): 1 + index, 0 none
	int				own;					// the run shows the material's own base colour image (its texture transform applies)
	int				ds, ds_set;				// the run is double-sided (no culling) / the culling state set for it
	int				cull_was, cull_mode;	// GL_CULL_FACE and its mode before the first double-sided run
	int				cull_known;				// the two above were read
	int				begun_ds;				// the double-sidedness the program was set up for
	int				pbr, begun_pbr;			// the run is a pbr material's (the pbr program)
} rm_runs_t;

static float	rm_default_cutoff = -1;	// the alpha test cutoff of a run whose material sets none (-1: no alpha test)

// the glTF material variant's values of material gx (1 + index) for the run; gx 0: the variant is not used
static void RM_SetGltfMaterial (const rmodel_t *rm, rmg_draw_t *g, int gx, int own, int cull_mode)
{
	static const float	ident[6] = { 1, 0, 0, 0, 1, 0 };
	const rm_material_t	*gm;
	int					k;

	g->gltf_material = gx > 0;
	if (!g->gltf_material)
		return;
	gm = &rm->materials[gx - 1];
	memcpy (g->transforms[0], own ? gm->xf[RM_TEX_BASE] : ident, sizeof(ident));
	memcpy (g->transforms[1], gm->xf[RM_TEX_MR], sizeof(ident));
	memcpy (g->transforms[2], gm->xf[RM_TEX_EMIS], sizeof(ident));
	// emission: the image holds texture x factor x strength (Mod_PropsImages)
	g->emission_map = (gm->emis_image && !rm_test_hook) ? gm->emis_image : NULL;
	for (k = 0; k < 3; k++)
		g->emission[k] = g->emission_map ? 1.0f : 0.0f;
	g->front_face = cull_mode < 0 ? 2 : cull_mode == GL_BACK;		// 2: a single-sided run, every drawn face is a front face
}

static void RM_FlushRun (rm_runs_t *r)
{
	if (!r->n)
		return;
	if (r->ds != r->ds_set && !r->g->shadow && !rm_test_hook)
	{
		// doubleSided (glTF 2.0 3.9.5): no back-face culling for the run. The cull state is read once per draw, and only by a draw that has a
		// double-sided run (a model without one makes no query: no pipeline stall, the state as it was)
		if (!r->cull_known)
		{
			r->cull_was = qglIsEnabled (GL_CULL_FACE);
			qglGetIntegerv (GL_CULL_FACE_MODE, &r->cull_mode);
			r->cull_known = 1;
		}
		if (r->ds)
			qglDisable (GL_CULL_FACE);
		else if (r->cull_was)
			qglEnable (GL_CULL_FACE);
		r->ds_set = r->ds;
	}
	if (!r->begun || r->begun_mat != r->mat || r->begun_gx != r->gx || (r->gx && r->begun_ds != r->ds) || r->begun_pbr != r->pbr || (r->pbr && r->begun_ds != r->ds))
	{
		if (r->pbr)
			RM_SetPbr (r->rm, r->g, r->mat, r->ds ? r->cull_mode : -1);
		else
		{
			r->g->pbr = 0;
			RM_SetHighlight (r->rm, r->g, r->mat, r->has_highlight_light);
			RM_SetGltfMaterial (r->rm, r->g, r->gx, r->own, r->ds ? r->cull_mode : -1);
		}
		r->begun_gx = r->gx;
		r->begun_ds = r->ds;
		r->begun_pbr = r->pbr;
		if (rm_test_hook)
			rm_test_hook (r->g->shadow ? 1 : 0, r->g, 0, 0);
		else if (rm_warm)
		{
			RMG_Warm (r->g);			// the program this run selects, built at load; nothing drawn
			r->ok = 0;
		}
		else
			r->ok = RMG_Begin (r->g);
		r->begun = 1;
		r->begun_mat = r->mat;
		r->pal_set = -1;
	}
	if (!r->g->shadow)
		RMG_SetAlphaMask (r->am);
	if (r->ok && r->g->skin && !rm_test_hook && r->pal_set != r->pal)
	{
		RMG_SetPalette (r->g, r->pal);
		r->pal_set = r->pal;
	}
	if (r->ok)
		RM_DrawRun (r->rm, r->first, r->n);
	r->n = 0;
}

// whether a glTF material needs the glTF-material shader variant on this pass
static int RM_NeedsGltfVariant (const rm_material_t *gm, const rmg_draw_t *g, int use_mat)
{
	if (!use_mat || g->shell || g->shadow || g->refl)
		return 0;
	if (g->pass == RMG_PASS_DEPTH)
		return gm->has_xf;
	return gm->double_sided || gm->emis[0] > 0 || gm->emis[1] > 0 || gm->emis[2] > 0 || gm->has_xf;
}

// picks a pbr material's base colour texture (and pbr flag when not depth-only) for mesh
static int RM_MeshPbrSkin (const rmodel_t *rm, entity_t *e, const rm_mesh_t *mesh, int has_parts, image_t **skin)
{
	const rm_matprops_t	*m = &rm->mats[mesh->mat];
	image_t				*v;

	if (m->shading != RMP_SHADING_PBR || !m->pbr_done)
		return 0;
	v = m->num_skinvars ? RM_SkinVar (m, has_parts ? RM_PartSkinIndex (e, mesh->object) : rm_ent_skinidx) : NULL;
	*skin = v ? v : m->pbr_base;
	return 1;
}

static void RM_SubmitRuns (const rmodel_t *rm, entity_t *e, rmg_draw_t *g, int has_parts, int objects, unsigned mask, int use_mat, int has_highlight_light)
{
	rm_runs_t	r;
	int			c;

	memset (&r, 0, sizeof(r));
	r.rm = rm;
	r.g = g;
	r.has_highlight_light = has_highlight_light;
	r.ok = 1;
	r.begun_mat = -2;
	r.pal_set = -1;
	r.am = -1;
	r.ds_set = 0;				// 0: culling as the draw found it
	r.begun_ds = -1;
	r.cull_mode = GL_FRONT;

	for (c = 0; c < rm->num_meshes; c++)
	{
		const rm_mesh_t	*mesh = &rm->meshes[c];
		image_t			*skin = NULL;
		int				mat = -1, own_img = 0, gx = 0, ds = 0, own = 0, pbr = 0;
		float			am = rm_default_cutoff;
		const rm_material_t	*gm = mesh->material > 0 ? &rm->materials[mesh->material - 1] : NULL;

		if (objects && RM_ObjectHidden (mesh->object, mask))
		{
			// sub-object hidden: ends the run
			RM_FlushRun (&r);
			continue;
		}
		if (use_mat)
		{
			const rm_matprops_t	*m = &rm->mats[mesh->mat];

			if (m->spec && g->pass != RMG_PASS_DEPTH)
				mat = mesh->mat;
			own_img = m->image && m->skin != RMP_SKIN_ENGINE;
			if (m->image && (rm_skin_missing || own_img))
				skin = m->image;				// skin = embedded / PATH: the model's own image wins over the original's skin, entity skins and part skins
			if (m->num_skinvars)
			{
				// skin N = PATH: the image for skin number N (the entity's skinnum, or the part skin of the sub-object, pain-skin slots included)
				image_t	*v = RM_SkinVar (m, has_parts ? RM_PartSkinIndex (e, mesh->object) : rm_ent_skinidx);

				if (v)
				{
					skin = v;
					own_img = 1;
				}
			}
			if (m->alpha == RMP_ALPHA_MASK)
				am = m->alpha_value;
		}
		if (use_mat && (rm_pbr_draw || g->pass == RMG_PASS_DEPTH) && !g->shell && !g->shadow && !g->refl && !g->notex
			&& RM_MeshPbrSkin (rm, e, mesh, has_parts, &skin))
		{
			pbr = rm_pbr_draw;
			if (pbr)
				mat = mesh->mat;
			own_img = 1;
		}
		if (has_parts && !own_img)
			skin = RM_SkinForPart (e, mesh->object);
		if (pbr)
			ds = gm ? gm->double_sided : 0;
		else if (gm)
		{
			ds = g->pass == RMG_PASS_DEPTH ? 0 : gm->double_sided;
			own = skin && skin == gm->image;
			if (RM_NeedsGltfVariant (gm, g, use_mat))
				gx = mesh->material;
		}
		if (r.n && (skin != r.skin || mat != r.mat || mesh->palette != r.pal || am != r.am || gx != r.gx || ds != r.ds || own != r.own || pbr != r.pbr))
			RM_FlushRun (&r);
		if (!r.n)
		{
			r.first = mesh->first_index;
			r.skin = skin;
			r.mat = mat;
			r.pal = mesh->palette;
			r.am = am;
			r.gx = gx;
			r.ds = ds;
			r.own = own;
			r.pbr = pbr;
			if (skin)
			{
				GL_Bind (skin->texnum);
				r.rebind = skin != rm_base_skin;
			}
			else if (r.rebind && rm_base_skin)
			{
				GL_Bind (rm_base_skin->texnum);
				r.rebind = 0;
			}
		}
		r.n += mesh->num_indexes;
	}
	RM_FlushRun (&r);
	if (r.ds_set > 0 && r.cull_was)
		qglEnable (GL_CULL_FACE);			// (a later single-sided run already put it back otherwise)
	RMG_SetAlphaMask (-1);
	if (r.begun)
	{
		if (rm_test_hook)
			rm_test_hook (3, g, 0, 0);
		else if (!rm_warm)
			RMG_End ();
	}
}

// a normal of the table, or a zero vector for an index past it
static const float *RM_TableNormal (int normal_index)
{
	return normal_index < NUMVERTEXNORMALS ? r_avertexnormals[normal_index] : zero_normal;
}

// a pose vertex of a frame as stored (floats of a replacement, else the compressed bytes)
static void RM_FrameVert (const rmodel_t *rm, int frame, int pose_vert, float *out)
{
	const size_t	offset = (size_t)frame * rm->num_poseverts + pose_vert;
	int				axis;

	for (axis = 0; axis < 3; axis++)
		out[axis] = rm->fpos ? rm->fpos[offset * 3 + axis] : rm->vframes[offset].v[axis];
}

// r_animdebug 2: the three-frame pose of the first vertices from the shader's streams, the CPU pose and the frame data, compared
static void RM_ThreeFramesCheck (const rmodel_t *rm, const entity_t *ent, const int *frames, const float *weights, float ent_backlerp, const float *move_delta)
{
	const rmg_draw_t	*draw = &rm_gd;
	int					count = rm->num_poseverts < 16 ? rm->num_poseverts : 16, cpu_posed = !(ent->flags & RF_SHELL_MASK), pose_vert, axis, f;
	double				max_diff = 0;

	for (pose_vert = 0; pose_vert < count; pose_vert++)
	{
		float		stored[3][3], shader_pos[3], expected[3];
		const float	*cpu_pos = cpu_posed ? RM_PoseVert (pose_vert) : NULL;

		for (f = 0; f < 3; f++)
			RM_FrameVert (rm, frames[f], pose_vert, stored[f]);
		for (axis = 0; axis < 3; axis++)
		{
			shader_pos[axis] = stored[0][axis] * draw->frame_scale[axis] + stored[1][axis] * draw->old_frame_scale[axis] + stored[2][axis] * draw->third_frame_scale[axis] + draw->frame_offset[axis];
			expected[axis] = ent_backlerp * move_delta[axis];
			for (f = 0; f < 3; f++)
				expected[axis] += weights[f] * (stored[f][axis] * rm->frames[frames[f]].scale[axis] + rm->frames[frames[f]].translate[axis]);
			if (fabs (shader_pos[axis] - expected[axis]) > max_diff)
				max_diff = fabs (shader_pos[axis] - expected[axis]);
			if (cpu_pos)
			{
				if (fabs (shader_pos[axis] - cpu_pos[axis]) > max_diff)
					max_diff = fabs (shader_pos[axis] - cpu_pos[axis]);
				if (fabs (cpu_pos[axis] - expected[axis]) > max_diff)
					max_diff = fabs (cpu_pos[axis] - expected[axis]);
			}
		}
	}
	R_Printf (PRINT_ALL, "animcheck h=%i frames=%i,%i,%i weights=%.5f,%.5f,%.5f: pose of the first %i vertices (streams / CPU / frame data) differs by at most %g\n",
		ent->anim, frames[0], frames[1], frames[2], weights[0], weights[1], weights[2], count, max_diff);
}

// Draws the quad queue, then turns the depth test on and sets the depth mask to depth_write: the queue leaves both as
// 2D drawing wants them.
void RM_QueueEnd (qboolean depth_write)
{
	GLQ_Flush ();
	qglEnable (GL_DEPTH_TEST);
	qglDepthMask (depth_write ? GL_TRUE : GL_FALSE);
}

// r_showbbox: one box, as translucent quads
static void RM_DrawBox (const float *mins, const float *maxs, qboolean depth_write)
{
	float			x0 = mins[0], y0 = mins[1], z0 = mins[2], x1 = maxs[0], y1 = maxs[1], z1 = maxs[2];
	glqstate_t		state = { .env = GLE_TEXTURE | GLE_FOG, .blend_src = GL_SRC_ALPHA, .blend_dst = GL_ONE_MINUS_SRC_ALPHA, .depth_test = 1 };
	glqvert_t		*v;
	int				i;
	const float		corners[24][3] = {
		{ x0, y0, z0 }, { x1, y0, z0 }, { x1, y0, z1 }, { x0, y0, z1 },
		{ x0, y1, z0 }, { x0, y0, z0 }, { x0, y0, z1 }, { x0, y1, z1 },
		{ x1, y1, z0 }, { x0, y1, z0 }, { x0, y1, z1 }, { x1, y1, z1 },
		{ x1, y0, z0 }, { x1, y1, z0 }, { x1, y1, z1 }, { x1, y0, z1 },
		{ x0, y0, z1 }, { x1, y0, z1 }, { x1, y1, z1 }, { x0, y1, z1 },
		{ x0, y0, z0 }, { x0, y1, z0 }, { x1, y1, z0 }, { x1, y0, z0 } };

	state.texnum = r_particletexture->texnum;
	state.depth_write = depth_write;
	v = GLQ_Quads (&state, 6);
	for (i = 0; i < 24; i++, v++)
	{
		VectorCopy (corners[i], v->xyz);
		v->st[0] = v->st[1] = 0.4f;
		v->rgba[0] = v->rgba[1] = v->rgba[2] = 0.5f;
		v->rgba[3] = 0.3f;
	}
}

// r_showbbox: the box of the entity's pose, else the boxes of the sub-objects in this frame
static void RM_ShowBoxes (const rmodel_t *rm, const entity_t *ent, const rm_posed_t *posed)
{
	GLboolean	depth_write;
	int			object;

	if (!posed && !rm->object_bounds)
		return;
	qglGetBooleanv (GL_DEPTH_WRITEMASK, &depth_write);
	if (posed)
		RM_DrawBox (posed->mins, posed->maxs, depth_write);
	else
		for (object = 0; object < rm->num_objects; object++)
		{
			const dmdxbbox_t	*box = &rm->object_bounds[(size_t)rm->num_frames * object + ent->frame];

			RM_DrawBox (box->mins, box->maxs, depth_write);
		}
	RM_QueueEnd (depth_write);
}

// the pose of the draw for the vertices the CPU reads (RM_PoseVert)
static void RM_SetCpuPose (rmodel_t *rm, entity_t *ent, const rmg_draw_t *draw, int same)
{
	memset (&rm_pose, 0, sizeof(rm_pose));
	rm_pose.rm = rm;
	rm_pose.e = ent;
	rm_pose.posed = draw->posed;
	rm_pose.frame = draw->frame;
	rm_pose.oldframe = draw->oldframe;
	rm_pose.same = same;
	rm_pose.three_frames = draw->three_frames;
	rm_pose.frame3 = draw->frame3;
	VectorCopy (draw->frame_offset, rm_pose.move);
	if (same && !draw->three_frames)
	{
		VectorCopy (rm->frames[draw->frame].scale, rm_pose.sa);
		VectorCopy (rm->frames[draw->oldframe].scale, rm_pose.sb);
	}
	else
	{
		VectorCopy (draw->frame_scale, rm_pose.sa);
		VectorCopy (draw->old_frame_scale, rm_pose.sb);
		if (draw->three_frames)
			VectorCopy (draw->third_frame_scale, rm_pose.sc);
	}
}

// the back faces of double-sided materials: RM_ShadeOneColour's vertex with the normal reversed, into draw->back_shade
static void RM_ShadeBackFaces (const rm_props_t *props, rmg_draw_t *draw, const float *normal)
{
	float	back_normal[3];
	int		light, c;

	for (c = 0; c < 3; c++)
	{
		back_normal[c] = -normal[c];
		draw->back_shade[c] = rm_lfv_ambient;
	}
	for (light = 0; light < ml_count && light < 12; light++)
	{
		float	facing = DotProduct (ml_dirs[light], back_normal);

		if (facing < 0)
			continue;
		if (facing > 1)
			facing = 1;
		for (c = 0; c < 3; c++)
			draw->back_shade[c] += facing * ml_shade[light][c];
	}
	ML_PostFloor (draw->back_shade, back_normal[2]);
	for (c = 0; c < 3; c++)
		if (draw->back_shade[c] > 1)
			draw->back_shade[c] = 1;
	ML_PostFinish (draw->back_shade);
	for (c = 0; c < 3; c++)
		if (props->differs & RMP_D_RGB)
			draw->back_shade[c] *= props->rgb[c];
}

// one colour for the whole model: pose vertex 3 lit by the model lights (its posed normal, else the blend of its frames'
// table normals by backlerp); for the back faces of double-sided materials the same vertex with the normal reversed
static void RM_ShadeOneColour (const rmodel_t *rm, const entity_t *ent, rmg_draw_t *draw, float backlerp)
{
	const rm_props_t	*props = &rm->props;
	const int			n = rm->num_poseverts, lit_vert = n > 3 ? 3 : 0;
	float				normal[3];
	int					c;

	if (draw->posed)
		VectorCopy (draw->posed->nrm[lit_vert], normal);
	else
	{
		const float	*dir_a = RM_TableNormal (rm->vframes[(size_t)ent->frame * n + lit_vert].lightnormalindex);
		const float	*dir_b = RM_TableNormal (rm->vframes[(size_t)ent->oldframe * n + lit_vert].lightnormalindex);

		for (c = 0; c < 3; c++)
			normal[c] = dir_a[c] * (1.0f - backlerp) + dir_b[c] * backlerp;
		VectorNormalize (normal);
	}
	ML_VertexLightNormal (lit_vert, normal);
	VectorCopy (OutVertexColors[lit_vert], shadelight);
	if (props->differs & RMP_D_RGB)
		for (c = 0; c < 3; c++)
			shadelight[c] *= props->rgb[c];
	draw->light = RMG_LIGHT_CONST;
	VectorCopy (shadelight, draw->shade);
	if (rm->num_materials > 0)
		RM_ShadeBackFaces (props, draw, normal);
}

// An RF2_SURF_ALPHA model with an alpha skin (RF_REFL_MAP) is blended without depth writes, so its far faces could draw over
// its near ones. Drawing its depth first prevents that. A fading entity (RF_TRANSLUCENT) is left out: what is behind it must show.
static int RM_DrawsDepthFirst (const entity_t *ent, rm_pass_t pass)
{
	return pass == RM_PASS_BASE && (ent->renderfx2 & RF2_SURF_ALPHA) && (ent->flags & RF_REFL_MAP) && !(ent->flags & RF_TRANSLUCENT);
}

// the target an entity's model is drawn to: the frame's, with the nearest 30 percent of its depth range for a
// depth-hack entity
static void RM_EntityTarget (const entity_t *ent, glvtarget_t *target)
{
	GLV_FrameTarget (target);
	if (ent->flags & RF_DEPTHHACK)
		target->depth_far = target->depth_near + 0.3 * (target->depth_far - target->depth_near);
}

// draws only the model's depth, where its skin is at least as opaque as alpha = mask's default cutoff
static void RM_SubmitDepthFirst (const rmodel_t *rm, entity_t *ent, rmg_draw_t *draw, int has_parts, int has_highlight_light)
{
	GLboolean	depth_write;
	glvtarget_t	target;

	qglGetBooleanv (GL_DEPTH_WRITEMASK, &depth_write);
	RM_EntityTarget (ent, &target);
	target.color_write = false;
	GLV_SetTarget (&target);
	qglDepthMask (GL_TRUE);
	rm_default_cutoff = RMP_MASK_CUTOFF;
	RM_SubmitRuns (rm, ent, draw, has_parts, rm->has_objects, ent->invisible_objects, 1, has_highlight_light);
	rm_default_cutoff = -1;
	GL_Bind (rm_base_skin->texnum);		// a run may have bound a material's image: the colour pass expects the entity's skin
	target.color_write = true;
	GLV_SetTarget (&target);
	qglDepthMask (depth_write);
}

// Whether an entity's model takes scene lights and can cast a shadow: opaque, neither fading (RF_TRANSLUCENT) nor a
// shell or beam.
static int RM_DrawsOpaque (const entity_t *ent)
{
	if (ent->flags & (RF_TRANSLUCENT | RF_SHELL_MASK | RF_BEAM))
		return 0;
	if (ent->renderfx2 & (RF2_SURF_ALPHA | RF2_PASSALPHA))
		return 0;
	return !RM_ModelBlends (ent->model);
}

// whether any light pass of the frame reaches the box
static int RM_LightsReach (const rlframe_t *frame, const float *mins, const float *maxs)
{
	int		index;

	for (index = 0; index < frame->num_passes; index++)
		if (RL_BoxLit (&frame->passes[index], mins, maxs))
			return 1;
	return 0;
}

// Adds each light pass that reaches an opaque model's box over its base draw, reusing the base draw record and runs
// with the pass's lights, shadow atlas and cookies bound.
static void RM_SubmitLights (const rmodel_t *rm, entity_t *ent, rmg_draw_t *draw, int has_parts, int has_highlight_light)
{
	const rlframe_t	*frame = rm_light_frame;
	const int		blended = (ent->flags & RF_REFL_MAP) != 0;
	rlpassstate_t	state;
	float			mins[3], maxs[3];
	int				index;

	if (!frame || RMG_LightsFailed () || draw->pass != RMG_PASS_BASE || draw->refl || rm_warm || rm_test_hook || !RM_DrawsOpaque (ent))
		return;
	RM_WorldBox (rm, ent, draw->posed, mins, maxs);
	if (!RM_LightsReach (frame, mins, maxs))
		return;
	if (rm->props.spec_any && !has_highlight_light)
	{
		float	eye_delta[3];
		int		c;

		VectorSubtract (em_vieworg, em_trans, eye_delta);
		for (c = 0; c < 3; c++)
			draw->eye[c] = em_rot[c] * eye_delta[0] + em_rot[3 + c] * eye_delta[1] + em_rot[6 + c] * eye_delta[2];
		draw->highlight_direction[0] = 0;
		draw->highlight_direction[1] = 0;
		draw->highlight_direction[2] = 1;
		has_highlight_light = 2;
	}
	draw->pass = RMG_PASS_LIGHT;
	RL_PassStateBegin (&state, blended, GL_EQUAL);
	for (index = 0; index < frame->num_passes; index++)
	{
		const rlpass_t	*light_pass = &frame->passes[index];

		if (!RL_BoxLit (light_pass, mins, maxs))
			continue;
		GLF_UseBlock (GLF_LIGHTS_BINDING, index);
		GL_BindUnits (RL_FIRST_UNIT, light_pass->units, 1 + light_pass->num_cookies);
		if (rm_base_skin)
			GL_Bind (rm_base_skin->texnum);		// the entity's skin again: the submission before may have ended on a material's image
		RM_SubmitRuns (rm, ent, draw, has_parts, rm->has_objects, ent->invisible_objects, 1, has_highlight_light);
	}
	RL_PassStateEnd (&state);
	draw->pass = RMG_PASS_BASE;
}

// how the draw is lit: the entity's directional lights, the colour of one vertex, or the shadedots row
static void RM_LightMode (const rmodel_t *rm, const entity_t *ent, rmg_draw_t *draw, const rm_posed_t *posed)
{
	const rm_props_t	*props = &rm->props;
	const int			num_verts = rm->num_poseverts;
	const int			num_lights = ml_count < RMG_NUM_LIGHTS ? ml_count : RMG_NUM_LIGHTS;
	int					i, c;

	if (ml_directional)
	{
		if (props->directional == RMP_DIR_LIGHTS)
		{
			draw->light = RMG_LIGHT_DIR;
			for (i = 0; i < num_lights; i++)
			{
				VectorCopy (ml_dirs[i], draw->light_vectors[i]);
				VectorCopy (ml_shade[i], draw->light_colors[i]);
				if (props->differs & RMP_D_RGB)
					for (c = 0; c < 3; c++)
						draw->light_colors[i][c] *= props->rgb[c];
			}
			VectorCopy (ml_post.floor_color, draw->post_floor);
			draw->post_floor[3] = ml_post.floor_k;
			VectorCopy (ml_post.dlight, draw->post_dlight);
			draw->post_options[0] = ml_post.keep_hue ? 1.0f : 0.0f;
			draw->post_options[1] = ml_post.glow ? 1.0f : 0.0f;
			draw->post_options[2] = ml_post.glow_pulse;
			draw->post_options[3] = ml_post.glow_floor;
		}
		else if (num_verts > 0)
			RM_ShadeOneColour (rm, ent, draw, draw->backlerp);
		else
		{
			draw->light = RMG_LIGHT_CONST;
			VectorCopy (shadelight, draw->shade);
		}
	}
	else
	{
		draw->light = RMG_LIGHT_BASE;
		VectorCopy (shadelight, draw->shade);
		draw->shadedots = shadedots;
		if (rm->num_materials > 0)
			RM_RowLightDir (shadedots, draw->smooth_light_direction);
		if (props->lighting == RMP_LIGHT_FLAT)
			draw->light = RMG_LIGHT_CONST;
		if (draw->light == RMG_LIGHT_BASE && (props->normals != RMP_NORMALS_TABLE || posed))
		{
			draw->light = RMG_LIGHT_SMOOTH;
			RM_RowLightDir (shadedots, draw->smooth_light_direction);
		}
	}
}

// The dominant light in model space, its colour and the eye, for a specular highlight. 0: no light to highlight.
static int RM_SpecularLight (rmg_draw_t *draw)
{
	const int	num_lights = ml_count < RMG_NUM_LIGHTS ? ml_count : RMG_NUM_LIGHTS;
	float		light_dir[3] = {0, 0, 0}, light_col[3] = {0, 0, 0}, eye_delta[3], length;
	int			i, c;

	if (draw->light == RMG_LIGHT_DIR)
	{
		for (i = 0; i < num_lights; i++)
		{
			float	luma = 0.299f * draw->light_colors[i][0] + 0.587f * draw->light_colors[i][1] + 0.114f * draw->light_colors[i][2];

			VectorMA (light_dir, luma, draw->light_vectors[i], light_dir);
			VectorAdd (light_col, draw->light_colors[i], light_col);
		}
	}
	else
	{
		RM_RowLightDir (shadedots, light_dir);
		VectorCopy (shadelight, light_col);
	}
	length = VectorLength (light_dir);
	if (length <= 1e-6f)
		return 0;
	VectorScale (light_dir, 1.0f / length, draw->highlight_direction);
	VectorCopy (light_col, rm_highlight_light_color);
	rm_highlight_light_peak = light_col[0];
	if (light_col[1] > rm_highlight_light_peak)
		rm_highlight_light_peak = light_col[1];
	if (light_col[2] > rm_highlight_light_peak)
		rm_highlight_light_peak = light_col[2];
	rm_env_engine = (env_refl_image && !rm_test_hook) ? env_refl_image : NULL;
	if (rm_warm && !rm_env_engine)
		rm_env_engine = r_notexture;		// so the program with the environment is the one built
	draw->env = rm_env_engine;
	VectorSubtract (em_vieworg, em_trans, eye_delta);
	for (c = 0; c < 3; c++)
		draw->eye[c] = em_rot[c] * eye_delta[0] + em_rot[3 + c] * eye_delta[1] + em_rot[6 + c] * eye_delta[2];
	return 1;
}

// Fills the lighting of a draw that is not a shell. Answers 1 when the draw can show a specular highlight.
static int RM_DrawLighting (const rmodel_t *rm, const entity_t *ent, rmg_draw_t *draw, rm_pass_t pass, const rm_posed_t *posed)
{
	int		has_highlight_light = 0;

	RM_LightMode (rm, ent, draw, posed);
	draw->refl = pass == RM_PASS_REFLECTION;
	draw->refl_vlos = em_ray_per_vertex != 0;
	if (rm->props.spec_any && pass == RM_PASS_BASE)
		has_highlight_light = RM_SpecularLight (draw);
	if (pass == RM_PASS_REFLECTION || draw->light == RMG_LIGHT_DIR)
	{
		memcpy (draw->rotation, em_rot, sizeof(draw->rotation));
		VectorCopy (em_trans, draw->origin);
		VectorCopy (em_vieworg, draw->view_origin);
		VectorCopy (em_eye_ray, draw->sight);
	}
	if (rm_pbr_draw && pass == RM_PASS_BASE)
		RM_PbrLights (rm, draw);
	return has_highlight_light;
}

// posed: the entity's pose of this frame, or NULL when it is drawn from its frames
static void RM_SubmitMesh (rmodel_t *rm, entity_t *ent, rm_pass_t pass, const rm_posed_t *posed)
{
	rmg_draw_t			*draw = &rm_gd;
	const ranim_req_t	*req = RM_AnimRequest (ent);
	const int			num_verts = rm->num_poseverts;
	const dtrivertx_t	*frame_verts = rm->vframes + (size_t)ent->frame * num_verts;
	const rm_matprops_t	*first_mat = RM_FirstMat (rm);
	const rm_props_t	*props = &rm->props;
	const rm_frame_t	*frame_data, *oldframe_data, *frame3_data;
	const unsigned		hidden_mask = ent->invisible_objects;
	const int			has_parts = rm->has_objects && pass != RM_PASS_REFLECTION && ent->has_parts;
	const float			ent_backlerp = ent->backlerp;
	float				backlerp = ent->backlerp;
	float				weights[3] = {1, 0, 0}, frontlerp, delta[3], forward[3], right[3], up[3], move_delta[3];
	int					anim_frames[3], frame = ent->frame, oldframe = ent->oldframe, frame3 = 0, three_frames = 0, same, has_highlight_light = 0, i, c;

	if ((req && req->num_samples <= 0) || posed)
		req = NULL;

	// 1. the pose: the entity's points, or its frames, or what its animation request resolves to
	same = ent->frame == ent->oldframe || (ent->renderfx2 & RF2_8);
	if (posed)
	{
		oldframe = frame;
		backlerp = 0;
		same = 1;
	}
	else if (req && !rm->skel)
	{
		int		count = RM_AnimFrames (rm, req, glcaps.max_vertex_attribs >= GLA_COUNT ? 3 : 2, anim_frames, weights);

		if (count == 1)
		{
			frame = oldframe = anim_frames[0];
			backlerp = 0;
		}
		else if (count == 2)
		{
			frame = anim_frames[0];
			oldframe = anim_frames[1];
			backlerp = weights[1];
		}
		else if (count == 3)
		{
			frame = anim_frames[0];
			oldframe = anim_frames[1];
			frame3 = anim_frames[2];
			three_frames = 1;
		}
		if (count > 0)
			same = frame == oldframe;
	}
	frontlerp = 1.0f - backlerp;
	frame_data = &rm->frames[frame];
	oldframe_data = &rm->frames[oldframe];
	frame3_data = &rm->frames[frame3];

	// 2. the entity's move in its own axes, the frame translates and the vertex scales
	VectorSubtract (ent->oldorigin, ent->origin, delta);
	AngleVectors (ent->angles, forward, right, up);
	move_delta[0] = DotProduct (delta, forward);
	move_delta[1] = -DotProduct (delta, right);
	move_delta[2] = DotProduct (delta, up);

	memset (draw, 0, sizeof(*draw));
	draw->pass = pass == RM_PASS_DEPTH ? RMG_PASS_DEPTH : RMG_PASS_BASE;
	draw->rm = rm;
	draw->frame = frame;
	draw->oldframe = oldframe;
	if (three_frames)
	{
		for (c = 0; c < 3; c++)
		{
			draw->frame_offset[c] = ent_backlerp * move_delta[c] + weights[0] * frame_data->translate[c] + weights[1] * oldframe_data->translate[c] + weights[2] * frame3_data->translate[c];
			draw->frame_scale[c] = weights[0] * frame_data->scale[c];
			draw->old_frame_scale[c] = weights[1] * oldframe_data->scale[c];
			draw->third_frame_scale[c] = weights[2] * frame3_data->scale[c];
			draw->normal_weights[c] = weights[c];
		}
		draw->three_frames = 1;
		draw->frame3 = frame3;
	}
	else if (posed)
	{
		// the points are final: the stream is taken as it is
		VectorSet (draw->frame_scale, 1, 1, 1);
		draw->posed = posed;
	}
	else
	{
		for (c = 0; c < 3; c++)
		{
			draw->frame_offset[c] = backlerp * (move_delta[c] + oldframe_data->translate[c]) + frontlerp * frame_data->translate[c];
			if (same)
				draw->frame_scale[c] = frame_data->scale[c];
			else
			{
				draw->frame_scale[c] = frontlerp * frame_data->scale[c];
				draw->old_frame_scale[c] = backlerp * oldframe_data->scale[c];
			}
		}
	}
	draw->backlerp = backlerp;
	RM_SetCpuPose (rm, ent, draw, same);

	// skeletal replacements: the joint matrices
	if (rm->skel)
	{
		if (req)
			RM_SkelPoseReq (rm->skel, rm->num_frames, req, rm_mats);
		else
			RM_SkelPose (rm->skel, ent->frame, ent->oldframe, backlerp, same, rm_mats);
		draw->skin = 1;
		draw->joints = rm_mats;
	}

	rm_cur_req = req;
	if (req && pass != RM_PASS_DEPTH && RM_AnimDebug ())
	{
		const float	*modelview = GLM_ModelView ();
		char		text[512];
		int			used = 0;

		text[0] = 0;
		for (i = 0; i < 16 && used < (int)sizeof(text) - 32; i++)
		{
			Com_sprintf (text + used, sizeof(text) - used, i ? ",%.5f" : "%.5f", modelview[i]);
			used += (int)strlen (text + used);
		}
		R_Printf (PRINT_ALL, "animdraw h=%i frames=%i,%i,%i b3=%i aw=%.5f,%.5f,%.5f bl=%.5f drops=%i samples=%i s0=%.4f/%.4f off=%.5f,%.5f,%.5f ang=%.5f,%.5f,%.5f mv=%s\n",
			ent->anim, frame, oldframe, frame3, three_frames, weights[0], weights[1], weights[2], backlerp, RM_AnimFrameDrops (), req->num_samples,
			req->samples[0].pos, req->samples[0].weight, req->offset[0], req->offset[1], req->offset[2], req->angles[0], req->angles[1], req->angles[2], text);
	}

	// 3. alpha, debug
	draw->alpha = (ent->flags & RF_TRANSLUCENT) ? ent->alpha : 1.0f;
	if (first_mat && first_mat->alpha == RMP_ALPHA_BLEND && first_mat->alpha_value != 1)
		draw->alpha *= first_mat->alpha_value;
	draw->notex = r_debug_lighting->value != 0;

	// 4. lighting
	if (ent->flags & RF_SHELL_MASK)
	{
		draw->light = RMG_LIGHT_CONST;
		VectorCopy (shadelight, draw->shade);
		draw->shell = 1;
		if (same && !posed && props->shell_normals == RMP_SHELL_RETAIL)
			draw->shell_normals = RM_SameFrameShellNormals (rm, frame);
	}
	else if (pass != RM_PASS_DEPTH)
		has_highlight_light = RM_DrawLighting (rm, ent, draw, pass, posed);

	// 5. r_animdebug 2: the three-frame pose checked
	if (three_frames && pass != RM_PASS_DEPTH && RM_AnimDebug () >= 2)
	{
		int		frames3[3];

		frames3[0] = frame;
		frames3[1] = oldframe;
		frames3[2] = frame3;
		RM_ThreeFramesCheck (rm, ent, frames3, weights, ent_backlerp, move_delta);
	}

	// 6. submission
	RM_PropsDraw (rm, draw, pass);
	if (RM_DrawsDepthFirst (ent, pass))
		RM_SubmitDepthFirst (rm, ent, draw, has_parts, has_highlight_light);
	RM_SubmitRuns (rm, ent, draw, has_parts, rm->has_objects, hidden_mask, pass != RM_PASS_REFLECTION, has_highlight_light);
	RM_SubmitLights (rm, ent, draw, has_parts, has_highlight_light);

	// 7. emitters
	if (pass == RM_PASS_BASE && rm->num_emitters > 0 && !(r_newrefdef.rdflags & RDF_PAUSED) && !r_sfx_pause->value && !rm_warm)
		RM_Emit (rm, hidden_mask, frame_verts);

	// 8. r_showbbox
	if (r_showbbox->value && pass != RM_PASS_DEPTH && !rm_warm)
		RM_ShowBoxes (rm, ent, posed);
}

//=============================================================================
// shadows: the projection is a shader variant of the pose

// The darkness of the model's shadow: at most 0.5, less 0.004 for each unit the light point (the entity's origin, or the lighting origin of its pose) is above the floor under it, times the entity's alpha
// when it is translucent. 0: no shadow (the floor is not below the eye, or the model is too high for any).
static float RM_ShadowAlpha (const entity_t *ent, const float *light_point)
{
	float	alpha;

	if (lightspot[2] >= r_origin[2])
		return 0;
	alpha = 0.7f - (light_point[2] - lightspot[2]) * 0.004f;
	if (alpha > 0.5f)
		alpha = 0.5f;
	if (ent->flags & RF_TRANSLUCENT)
		alpha *= ent->alpha;
	return alpha;
}

// The strongest light for the shadow of the model: of its static lights and the dynamic lights, the one with the largest brightest colour
// component times its radius, over its distance (more than 2 for any to count). A light more than 24 units below the model does not count,
// nor, when the model has several static lights, one more than 150 above it. dir is the horizontal part of the unit vector from the model to
// that light (the vertical part of a light below the model is 0.1), turned by the model's yaw into the frame of the shadow's transform;
// zero without a light. The shadow is cast away from it.
static void RM_ShadowDirection (const entity_t *ent, const float *light_point, float *dir)
{
	const model_lighting_t	*lighting = &ent->model_lighting;
	float					best = 2, x = 0, y = 0, yaw_rad = ent->angles[1] / 180 * M_PI, c, s;
	int						i, count = lighting->num_dir_lights < MAX_MODEL_DIR_LIGHTS ? lighting->num_dir_lights : MAX_MODEL_DIR_LIGHTS;

	for (i = 0; i < count + r_newrefdef.num_dlights; i++)
	{
		const int			is_static = i < count;
		const dlight_t		*dl = is_static ? NULL : &r_newrefdef.dlights[i - count];
		const float			*org = is_static ? lighting->light_orgs[i] : dl->origin;
		const float			*color = is_static ? lighting->light_colors[i] : dl->color;
		float				radius = is_static ? lighting->light_intensities[i] : dl->intensity;
		float				to_light[3], dist, peak, strength;

		VectorSubtract (org, light_point, to_light);
		if (to_light[2] < 0.1f)
		{
			if (to_light[2] < -24)
				continue;
			to_light[2] = 0.1f;
		}
		else if (is_static && to_light[2] > 150 && count > 1)
			continue;
		dist = VectorNormalize (to_light);
		peak = color[0] > color[1] ? color[0] : color[1];
		if (color[2] > peak)
			peak = color[2];
		strength = peak * radius / dist;
		if (strength > best)
		{
			best = strength;
			x = to_light[0];
			y = to_light[1];
		}
	}
	c = (float)cos (yaw_rad);
	s = (float)sin (yaw_rad);
	dir[0] = x * c + y * s;
	dir[1] = y * c - x * s;
	dir[2] = 0;
}

// blend: the community patch's shadow, else the one of Kingpin 1.21. light_point: the entity's origin, or the lighting origin of its pose
static void RM_SubmitShadow (rmodel_t *rm, unsigned hidden_mask, float shadow_alpha, int blend, const float *light_point)
{
	entity_t	*ent = currententity;
	rmg_draw_t	shadow;
	const int	mdx_style = rm->props.shadow == RMP_SHADOW_MDX;
	const float	height_above = ent->origin[2] - lightspot[2];		// the vertices are in the entity's space

	shadow = rm_gd;
	if (blend)
	{
		shadow.shadow = mdx_style ? 2 : 1;
		RM_ShadowDirection (ent, light_point, shadow.shadow_vector);
	}
	else
	{
		if (mdx_style)
		{
			memset (ml_shadowed, 0, sizeof(ml_shadowed));
			if (ml_directional)
			{
				// cast away from the nearest light
				float	nearest_dist = 9999;
				int		light, nearest = -1;

				for (light = 0; light < ml_count && light < 12; light++)
				{
					float	to_light[3], dist;

					if (ml_shadowed[light])
						continue;
					VectorSubtract (ml_origins[light], light_point, to_light);
					dist = VectorLength (to_light);
					if (dist < nearest_dist)
					{
						nearest_dist = dist;
						nearest = light;
					}
				}
				if (nearest < 0)
					return;
				VectorSubtract (light_point, ml_origins[nearest], shadevector);
				VectorNormalize (shadevector);
				if (shadevector[2] > -0.5f)
				{
					shadevector[2] = -0.5f;
					VectorNormalize (shadevector);
				}
				ml_shadowed[nearest] = 1;
			}
		}
		shadow.shadow = mdx_style ? (ml_directional ? 3 : 2) : 1;
		VectorCopy (shadevector, shadow.shadow_vector);
		if (shadow.shadow == 2)
			VectorNegate (shadow.shadow_vector, shadow.shadow_vector);		// the MDX shadow is projected along -shadow_vector, as the MD2 one
	}
	shadow.light = RMG_LIGHT_BASE;
	shadow.refl = 0;
	shadow.refl_vlos = 0;
	shadow.highlight = 0;
	shadow.alpha = shadow_alpha;
	shadow.height_above_floor = height_above;
	shadow.floor_z = 1 - height_above;
	memcpy (shadow.rotation, em_rot, sizeof(shadow.rotation));
	VectorCopy (em_trans, shadow.origin);
	RM_SubmitRuns (rm, ent, &shadow, 0, rm->has_objects, hidden_mask, 0, 0);
}

/*
=================
RM_ModelReflects

The two-pass reflection (R_DrawEntitiesOnList sets RF_REFL_MAP: the reflection map first, then the skin blended over it by its alpha).
Decided per model by its first material (the material of the first triangles):
  reflection = none: never; a map (PATH): always;
  auto (the default): the skin has an alpha channel. The skin is the model's own image when the material has one (skin = embedded /
  PATH), else the model's first skin (retail read model->skins[0]->has_alpha). alpha = opaque / mask / blend: the skin's alpha means
  that instead, so auto gives no reflection.
Models that are not alias models keep retail's test.
=================
*/
const rm_matprops_t *RM_FirstMat (const rmodel_t *rm)
{
	if (!rm->num_mats)
		return NULL;
	return &rm->mats[rm->num_meshes > 0 ? rm->meshes[0].mat : 0];
}

int RM_ModelReflects (const model_t *mod)
{
	if (mod->type == mod_alias && mod->rm && mod->rm->num_mats > 0)
	{
		const rm_matprops_t	*m = RM_FirstMat (mod->rm);

		if (m->reflection == RMP_REFL_NONE)
			return 0;
		if (m->reflection == RMP_REFL_MAP)
			return 1;
		if (m->alpha != RMP_ALPHA_AUTO)
			return 0;
		if (m->skin != RMP_SKIN_ENGINE && m->image)
			return m->image->has_alpha;
	}
	return mod->skins[0] && mod->skins[0]->has_alpha;
}

// alpha = blend: the model is drawn in the translucent pass (after the solid world and models, no depth writes), blended by its skin's alpha
int RM_ModelBlends (const model_t *mod)
{
	const rm_matprops_t	*m;

	if (!mod || mod->type != mod_alias || !mod->rm || !mod->rm->num_mats)
		return 0;
	m = RM_FirstMat (mod->rm);
	return m->alpha == RMP_ALPHA_BLEND;
}

/*
=================
R_DrawMeshModel

pass: RM_PASS_BASE, or RM_PASS_REFLECTION for the reflection a reflecting model draws under its skin (R_DrawEntitiesOnList).
=================
*/
static void RM_DrawEntity_ (entity_t *ent, rm_pass_t pass);
void R_DrawMeshModel (entity_t *e, rm_pass_t pass)
{
	const int	reflection = pass == RM_PASS_REFLECTION;

	PROF_COUNT (PROFC_ALIAS_DRAWS, 1);
	if (reflection)
		PROF_COUNT (PROFC_ALIAS_PASS1, 1);
	PROF_BEGIN (reflection ? PROF_ALIAS_PASS1 : PROF_ALIAS);
	RM_DrawEntity_ (e, pass);
	PROF_END (reflection ? PROF_ALIAS_PASS1 : PROF_ALIAS);
}

// R_LightPoint's colour under directional lighting (scaled) and with a mono lightmap (all channels the largest)
static void RM_LightScale (const rm_props_t *props)
{
	int		c;

	if (ml_directional)
	{
		float	scale = (props->differs & RMP_D_POINTSCALE) ? props->point_scale : 0.4f;

		for (c = 0; c < 3; c++)
			shadelight[c] *= scale;
	}
}

static void RM_MonoLight (void)
{
	if (gl_monolightmap->string[0] != '0')
	{
		float	brightest = shadelight[0];

		if (brightest < shadelight[1])
			brightest = shadelight[1];
		if (brightest < shadelight[2])
			brightest = shadelight[2];
		shadelight[0] = shadelight[1] = shadelight[2] = brightest;
	}
}

// the frame checks of the draw itself: a bad frame or old frame wraps (RF2_MODULUS_FRAME) or resets both to 0
static void RM_DrawFrames (entity_t *ent, int num_frames)
{
	if (ent->frame >= num_frames || ent->frame < 0)
	{
		if (ent->renderfx2 & RF2_MODULUS_FRAME)
		{
			ent->frame %= num_frames;
			ent->oldframe %= num_frames;
		}
		else
		{
			R_Printf (PRINT_ALL, "R_DrawAliasModel: no such frame %d\n", ent->frame);
			ent->frame = ent->oldframe = 0;
		}
	}
	if (ent->oldframe >= num_frames || ent->oldframe < 0)
	{
		if (ent->renderfx2 & RF2_MODULUS_FRAME)
		{
			ent->frame %= num_frames;
			ent->oldframe %= num_frames;
		}
		else
		{
			R_Printf (PRINT_ALL, "R_DrawAliasModel: no such oldframe %d\n", ent->oldframe);
			ent->frame = ent->oldframe = 0;
		}
	}
	// a negative frame keeps a negative remainder: wrap it into range
	if (ent->frame < 0)
		ent->frame += num_frames;
	if (ent->oldframe < 0)
		ent->oldframe += num_frames;
}

static cvar_t	*r_lightlevel_log;		// file the view weapon's light level is appended to on each draw (empty: off)

// the line of sight, the entity transform and, under directional lighting, the model lights gathered at light_point.
// glow: the pulse of an RF_GLOW entity and the fraction of the colour it never goes below
static void RM_ModelLights (const rmodel_t *rm, entity_t *ent, rm_pass_t pass, const float *light_point, const float *glow)
{
	const rm_props_t	*props = &rm->props;
	float				view_dist;
	int					c;

	if (pass == RM_PASS_BASE && !ml_directional && !props->spec_any && !rm_dl_vertex && !rm_pbr_draw)
		return;
	VectorCopy (r_newrefdef.vieworg, em_vieworg);
	VectorSubtract (ent->origin, r_newrefdef.vieworg, em_eye_ray);
	view_dist = VectorLength (em_eye_ray);
	em_ray_per_vertex = view_dist < ((props->differs & RMP_D_REFLLOS) ? props->refl_los : 196.0f);
	VectorNormalize (em_eye_ray);
	memset (&ml_post, 0, sizeof(ml_post));
	if (ml_directional)
	{
		vec3_t	neg_angles;

		VectorNegate (ent->angles, neg_angles);
		EnvMap_EntityTransform (ent->origin, neg_angles);
		rm_bml_nodl = rm_dl_vertex;
		ML_Gather (light_point);
		rm_bml_nodl = 0;
		ML_PostSetup (ent, light_point, glow[0], glow[1]);
		if (rm_lightforce.on)
			memset (&ml_post, 0, sizeof(ml_post));
		if (rm_lightforce.on && rm_lightforce.mode == 1)
		{
			ml_count = rm_lightforce.nl;
			for (c = 0; c < rm_lightforce.nl && c < 12; c++)
			{
				VectorCopy (rm_lightforce.ld[c], ml_dirs[c]);
				VectorCopy (rm_lightforce.lc[c], ml_shade[c]);
			}
		}
		if (rm_warm && ml_count == 0)
		{
			// a stand-in light, so the lit program is the one built
			ml_count = 1;
			VectorSet (ml_dirs[0], 0, 0, 1);
			VectorSet (ml_shade[0], 0.5f, 0.5f, 0.5f);
		}
	}
	EnvMap_EntityTransform (ent->origin, ent->angles);
}

// Whether the entity casts a planar shadow. A shell entity casts none, as in Kingpin 1.21: it takes no light from the
// map, so no light spot lies under it. Under the blended style *alpha takes the shadow's darkness.
static qboolean RM_CastsShadow (const rmodel_t *rm, const entity_t *ent, qboolean blend, const float *light_point, float *alpha)
{
	if (rm->props.shadow == RMP_SHADOW_NONE)
		return false;
	if (rm_warm)
		return true;
	if ((ent->renderfx2 & RF2_NOSHADOW) || gl_shadows->value < 1)
		return false;
	// no light spot under the entity: no shadow (a shell entity has none)
	if (!(lightspot[0] || lightspot[1] || lightspot[2]))
		return false;
	if (ent->flags & (RF_WEAPONMODEL | (blend ? 0 : RF_TRANSLUCENT)))
		return false;
	if (!blend)
		return true;
	*alpha = RM_ShadowAlpha (ent, light_point);
	return *alpha > 0;
}

// gl_shadows 2 draws shadows only while the frame rate allows: from above 40 frames a second until it falls to 20
static qboolean RM_ShadowQualityAllows (void)
{
	if (gl_shadows->value == 1 || rm_warm)
		return true;
	if (!ml_shadows_ok)
	{
		if (framerate > 40)
			ml_shadows_ok = 1;
	}
	else if (framerate <= 20)
		ml_shadows_ok = 0;
	return ml_shadows_ok != 0;
}

// Draws the entity's planar shadow, after its model: the community patch's blended one (gl_shadowstyle), else the
// opaque one of Kingpin 1.21.
static void RM_DrawShadow (rmodel_t *rm, entity_t *ent, const float *light_point)
{
	const qboolean	blend = gl_shadowstyle->value != 0;
	float			alpha = 1;
	GLboolean		depth_write = GL_TRUE;
	glvtarget_t		target;

	if (!RM_CastsShadow (rm, ent, blend, light_point, &alpha) || !RM_ShadowQualityAllows ())
		return;
	if (blend)
	{
		// the shadow is projected in the frame of the model's position and yaw alone
		GLM_Push (GLM_MODEL);
		GLM_FixedTranslate (GLM_MODEL, ent->origin[0], ent->origin[1], ent->origin[2]);
		GLM_FixedRotate (GLM_MODEL, ent->angles[1], 0, 0, 1);
		// blended, without depth writes, and drawn once per pixel through the stencil buffer (cleared each frame in R_Clear), so
		// overlapping triangles and shadows do not darken a pixel twice
		qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		qglEnable (GL_BLEND);
		qglGetBooleanv (GL_DEPTH_WRITEMASK, &depth_write);
		qglDepthMask (GL_FALSE);
		GLV_FrameTarget (&target);
		target.stencil_once = true;
		GLV_SetTarget (&target);
	}
	else
	{
		if (!ml_directional)
		{
			GLM_Push (GLM_MODEL);
			R_RotateForEntity (ent);
		}
		qglDisable (GL_BLEND);
	}
	if (!rm_warm)
		PROF_FEATURE (PROFF_SHADOW);
	RM_SubmitShadow (rm, rm->has_objects ? ent->invisible_objects : 0, rm_warm ? 1 : alpha, blend, light_point);
	if (blend)
	{
		GLV_SetTarget (NULL);
		qglDepthMask (depth_write);
	}
	qglDisable (GL_BLEND);
	if (blend || !ml_directional)
		GLM_Pop (GLM_MODEL);
}

// the view weapon's own projection (its field of view and near plane), mirrored for the left hand
static void RM_WeaponProjectionBegin (qboolean left_handed)
{
	double	frustum[16];

	GLM_Push (GLM_PROJECTION);
	GLM_Identity (GLM_PROJECTION);
	if (left_handed)
		GLM_Scale (GLM_PROJECTION, -1, 1, 1);
	R_GunPerspective (frustum, R_GunNear ());
	GLM_MulTop (GLM_PROJECTION, frustum);
	if (left_handed)
		qglCullFace (GL_BACK);
}

static void RM_WeaponProjectionEnd (qboolean left_handed)
{
	GLM_Pop (GLM_PROJECTION);
	if (left_handed)
		qglCullFace (GL_FRONT);
}

// An entity's placement and rigid offset, pushed on the model matrix. GLM_Pop (GLM_MODEL) undoes it.
static void RM_EntityPlacementBegin (entity_t *ent, qboolean posed)
{
	GLM_Push (GLM_MODEL);
	ent->angles[PITCH] = -ent->angles[PITCH];
	R_RotateForEntity (ent);
	ent->angles[PITCH] = -ent->angles[PITCH];
	RM_RigidApply (posed ? NULL : RM_AnimRequest (ent));
}

// Begins an entity's model draw: its draw target, the view weapon's projection and its placement.
static void RM_EntityFrameBegin (entity_t *ent, qboolean posed)
{
	glvtarget_t	target;

	RM_EntityTarget (ent, &target);
	GLV_SetTarget (&target);
	if (ent->flags & RF_WEAPONMODEL)
		RM_WeaponProjectionBegin (r_lefthand->value == 1);
	RM_EntityPlacementBegin (ent, posed);
}

// Undoes RM_EntityFrameBegin: the projection first, so GL's matrix mode ends on the modelview, then the model matrix and
// the target.
static void RM_EntityFrameEnd (const entity_t *ent)
{
	if (ent->flags & RF_WEAPONMODEL)
		RM_WeaponProjectionEnd (r_lefthand->value == 1);
	GLM_Pop (GLM_MODEL);
	GLV_SetTarget (NULL);
}

// The view weapon's light level (its brightest channel, for the server), and its log line when r_lightlevel_log names a file.
static void RM_WeaponLightLevel (const rm_props_t *props)
{
	float	brightest = shadelight[0];

	if (shadelight[1] > brightest)
		brightest = shadelight[1];
	if (shadelight[2] > brightest)
		brightest = shadelight[2];
	r_lightlevel->value = 150 * brightest;
	if (!r_lightlevel_log)
		r_lightlevel_log = ri.Cvar_Get ("r_lightlevel_log", "", 0);
	if (r_lightlevel_log->string[0])
	{
		FILE	*log_file = fopen (r_lightlevel_log->string, "ab");

		if (log_file)
		{
			fprintf (log_file, "%d %s %.6f %s\n", r_framecount, currentmodel->name, r_lightlevel->value, props->pbr_any ? "pbr" : "retail");
			fclose (log_file);
		}
	}
}

// The entity's light colour at light_point: a shell's colour, a fixed level, or the light point's with the view weapon's
// light level.
static void RM_EntityLightColor (const entity_t *ent, const rm_props_t *props, float *light_point)
{
	if (ent->flags & RF_SHELL_MASK)
	{
		shadelight[0] = (ent->flags & RF_SHELL_RED) ? 1.0f : 0.0f;
		shadelight[1] = (ent->flags & RF_SHELL_GREEN) ? 1.0f : 0.0f;
		shadelight[2] = (ent->flags & RF_SHELL_BLUE) ? 1.0f : 0.0f;
	}
	else if (ent->flags & (RF_FULLBRIGHT | RF_DIMLIGHT) || (ent->renderfx2 & RF2_PASSLIGHT))
	{
		float	level;

		if (!(ent->renderfx2 & RF2_NOSHADOW) && gl_shadows->value)
			R_LightPoint (light_point, shadelight);		// for the shadow's ground point
		if (ent->flags & RF_FULLBRIGHT)
			level = (props->differs & RMP_D_FULLBRIGHT) ? props->fullbright : 1.0f;
		else if (ent->flags & RF_DIMLIGHT)
			level = (props->differs & RMP_D_DIM) ? props->dim : 0.8f;
		else
			level = (ent->renderfx2 & 0x1f) / 31.0f;
		shadelight[0] = shadelight[1] = shadelight[2] = level;
	}
	else
	{
		R_LightPoint (light_point, shadelight);
		RM_LightScale (props);
		if (ent->flags & RF_WEAPONMODEL)
			RM_WeaponLightLevel (props);
		RM_MonoLight ();
	}
}

// Dynamic lights per vertex (dlight response) and pbr materials: the light point sampled again, without the dynamic
// lights or with them scaled.
static void RM_EntityDlightResponse (const entity_t *ent, const rm_props_t *props, float *light_point)
{
	if (!((props->differs & RMP_D_DLIGHT) || rm_pbr_draw) || (ent->flags & (RF_SHELL_MASK | RF_FULLBRIGHT | RF_DIMLIGHT)) || (ent->renderfx2 & RF2_PASSLIGHT))
		return;
	if (props->dlight == RMP_DLIGHT_ORIGIN && !rm_pbr_draw)
		r_lp_dlscale = props->dlight_scale;
	else
	{
		r_lp_dlights = 0;
		rm_dl_vertex = 1;
	}
	R_LightPoint (light_point, shadelight);
	r_lp_dlscale = 0;
	r_lp_dlights = 1;
	RM_LightScale (props);
	RM_MonoLight ();
}

// The light colour's adjustments: the minimum light, an RF_GLOW entity's pulse (glow: the pulse and the fraction of the
// colour it never goes below), the model's colour and the light forced for a test tile.
static void RM_EntityLightAdjust (const entity_t *ent, const rm_props_t *props, float *glow)
{
	int		c;

	if (ent->flags & RF_MINLIGHT)
	{
		float	floor_level = (props->differs & RMP_D_MINLIGHT) ? props->minlight : 0.1f;

		for (c = 0; c < 3; c++)
			if (shadelight[c] > floor_level)
				break;
		if (c == 3)
			shadelight[0] = shadelight[1] = shadelight[2] = floor_level;
	}
	if (ent->flags & RF_GLOW)
	{
		// pulses with the time
		float	pulse, floor_fraction;

		if (props->differs & RMP_D_GLOW)
		{
			pulse = props->glow[0] * (float)sin (r_newrefdef.time * props->glow[1]);
			floor_fraction = props->glow[2];
		}
		else
		{
			pulse = 0.02f * (float)sin (r_newrefdef.time * 7);
			floor_fraction = 0.2f;
		}
		glow[0] = pulse;
		glow[1] = floor_fraction;
		for (c = 0; c < 3; c++)
		{
			float	lowest = shadelight[c] * floor_fraction;

			shadelight[c] += pulse;
			if (shadelight[c] < lowest)
				shadelight[c] = lowest;
		}
	}
	if ((props->differs & RMP_D_RGB) && !(ent->flags & RF_SHELL_MASK))
		for (c = 0; c < 3; c++)
			shadelight[c] *= props->rgb[c];
	if (rm_lightforce.on)
	{
		VectorCopy (rm_lightforce.s, shadelight);
		ml_directional = rm_lightforce.mode == 1;
	}
}

// The entity's light colour, sampled at light_point, and its shade vectors. glow: an RF_GLOW entity's pulse and the
// fraction of the colour it never goes below.
static void RM_EntityLighting (const entity_t *ent, const rm_posed_t *posed, float *light_point, float *glow)
{
	const rmodel_t		*rm = currentmodel->rm;
	const rm_props_t	*props = &rm->props;
	float				yaw_rad;

	// directional lighting: the cvar and the entity's flag, or the model's own `lighting` line
	if (props->differs & RMP_D_LIGHTING)
		ml_directional = props->lighting == RMP_LIGHT_DIRECTIONAL && r_directional_lighting->value != 0;
	else
		ml_directional = r_directional_lighting->value != 0 && (ent->renderfx2 & RF2_DIR_LIGHTS);
	rm_bml_max = props->lights;
	rm_bml_static = props->static_lights;
	rm_lfv_ambient = props->ambient;
	VectorClear (lightspot);
	VectorCopy (RM_LightPoint (ent, posed), light_point);

	RM_EntityLightColor (ent, props, light_point);
	RM_EntityDlightResponse (ent, props, light_point);
	RM_EntityLightAdjust (ent, props, glow);

	shadedots = r_avertexnormal_dots[((int)(ent->angles[1] * (SHADEDOT_QUANT / 360.0))) & (SHADEDOT_QUANT - 1)];
	yaw_rad = ent->angles[1] / 180 * M_PI;
	shadevector[0] = (float)cos (-yaw_rad);
	shadevector[1] = (float)sin (-yaw_rad);
	shadevector[2] = 1;
	VectorNormalize (shadevector);
}

// Binds the skin an entity's runs start with (the reflection map for the reflection pass) and notes whether the model had none.
static void RM_BindEntitySkin (const entity_t *ent, rm_pass_t pass)
{
	image_t	*skin;

	if (pass == RM_PASS_REFLECTION)
		skin = env_model_image;
	else if (ent->skin)
		skin = ent->skin;			// custom player skin
	else if (ent->skinnum >= MAX_MD2SKINS || ent->skinnum < 0)
		skin = currentmodel->skins[0];
	else
	{
		skin = currentmodel->skins[ent->skinnum];
		if (!skin)
			skin = currentmodel->skins[0];
	}
	rm_skin_missing = pass != RM_PASS_REFLECTION && !skin;
	rm_ent_skinidx = ent->skin ? -1 : (ent->skinnum >= MAX_MD2SKINS || ent->skinnum < 0) ? 0 : ent->skinnum;
	if (!skin)
		skin = r_notexture;
	GL_SelectTexture (GL_TEXTURE0_SGIS);
	GL_Bind (skin->texnum);
	rm_base_skin = skin;
}

// Submits the mesh, inside a grown and raised model matrix when the entity has a scale.
static void RM_SubmitScaled (rmodel_t *rm, entity_t *ent, rm_pass_t pass, const rm_posed_t *posed, float scale)
{
	if (scale)
	{
		float	grow = scale + 1;

		GLM_Push (GLM_MODEL);
		GLM_FixedScale (GLM_MODEL, grow, grow, grow);
		GLM_FixedTranslate (GLM_MODEL, 0, 0, scale * 24);
	}
	RM_SubmitMesh (rm, ent, pass, posed);
	if (scale)
		GLM_Pop (GLM_MODEL);
}

// The entity's depth for a shadow cell, in the cell's own target, projection and view: its pose, skins and materials as
// the base draw has them, with none of its lighting or effects.
static void RM_DrawEntityDepth (rmodel_t *rm, entity_t *ent, const rm_posed_t *posed, float scale)
{
	rm_pbr_draw = 0;
	rm_dl_vertex = 0;
	RM_EntityPlacementBegin (ent, posed != NULL);
	RM_BindEntitySkin (ent, RM_PASS_DEPTH);
	if (!r_lerpmodels->value)
		ent->backlerp = 0;
	RM_SubmitScaled (rm, ent, RM_PASS_DEPTH, posed, scale);
	GLM_Pop (GLM_MODEL);
}

static void RM_DrawEntity_ (entity_t *ent, rm_pass_t pass)
{
	rmodel_t			*rm = currentmodel->rm;
	const rm_props_t	*props = &rm->props;
	const rm_matprops_t	*first_mat = RM_FirstMat (rm);
	const int			is_weapon = (ent->flags & RF_WEAPONMODEL) != 0;
	GLenum				saved_src, saved_dst;
	float				glow[2] = {0, 0.2f};		// the pulse of an RF_GLOW entity, the fraction of the colour it never goes below
	const rm_posed_t	*posed;
	float				scale;
	vec3_t				light_point;

	if (ent->renderfx2 & RF2_PASSALPHA)
		ent->flags |= RF_TRANSLUCENT;
	if (pass == RM_PASS_REFLECTION)
		env_model_image = (first_mat && first_mat->refl_image) ? first_mat->refl_image : env_refl_image;
	if (rm->num_frames <= 0)
		return;
	if (is_weapon && r_lefthand->value == 2)
		return;
	if (pass == RM_PASS_DEPTH || (!is_weapon && !rm_warm))
		RM_CheckFrames (rm, ent, currentmodel->name);
	posed = RM_EntityPose (ent, rm);
	scale = posed ? 0 : ent->scale;		// a pose's points are final
	if (pass == RM_PASS_DEPTH)
	{
		RM_DrawEntityDepth (rm, ent, posed, scale);
		return;
	}
	if (!is_weapon && !rm_warm && RM_Cull (rm, ent, posed))
		return;

	rm_pbr_draw = pass == RM_PASS_BASE && props->pbr_any && !(ent->flags & RF_SHELL_MASK);
	rm_dl_vertex = 0;
	RM_EntityLighting (ent, posed, light_point, glow);

	c_alias_polys += rm->num_tris;

	RM_EntityFrameBegin (ent, posed != NULL);

	RM_BindEntitySkin (ent, pass);

	GLS_BlendFunc (&saved_src, &saved_dst);
	if (ent->flags & RF_REFL_MAP)
	{
		if (pass == RM_PASS_BASE)
		{
			qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			qglEnable (GL_BLEND);
		}
	}
	else if ((ent->flags & RF_TRANSLUCENT) || (pass == RM_PASS_BASE && first_mat && first_mat->alpha == RMP_ALPHA_BLEND))
	{
		qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		qglEnable (GL_BLEND);
	}

	RM_DrawFrames (ent, rm->num_frames);
	if (!r_lerpmodels->value)
		ent->backlerp = 0;

	RM_ModelLights (rm, ent, pass, light_point, glow);

	if (!rm_warm)
		PROF_MODELDRAW (ent, pass, rm, ml_directional);
	RM_SubmitScaled (rm, ent, pass, posed, scale);
	RM_EntityFrameEnd (ent);

	RM_DrawShadow (rm, ent, light_point);

	qglDisable (GL_BLEND);
	qglBlendFunc (saved_src, saved_dst);
}

/*
=================
RM_WarmModel

Builds, at the end of a model's load, the programs its materials can select, by dry draws through the real draw path
(rm_warm): both passes, both lighting modes, a shell, a frame lerp, near and far entities, the shadow styles and the
three-frame pose. Nothing is drawn, no emitter spawns, and a program not built here is built at its first draw.
=================
*/
void RM_WarmModel (model_t *mod)
{
	entity_t	e;
	refdef_t	saved = r_newrefdef;
	entity_t	*sv_ent = currententity;
	model_t		*sv_mod = currentmodel;
	float		sv_dir = r_directional_lighting->value, sv_sh = gl_shadows->value;
	int			dir, shell, lerp, farv, nf;

	if (!mod || mod->type != mod_alias || !mod->rm || !mod->rm->gpu || !r_worldmodel)
		return;
	nf = mod->rm->num_frames;
	r_newrefdef.num_dlights = 0;
	gl_shadows->value = 1;
	rm_warm = 1;
	RMG_Loading (1);
	for (dir = 0; dir < 2; dir++)
		for (shell = 0; shell < 2; shell++)
			for (lerp = 0; lerp < 2; lerp++)
				for (farv = 0; farv < 2; farv++)
				{
					memset (&e, 0, sizeof(e));
					e.model = mod;
					e.flags = shell ? RF_SHELL_RED : 0;
					e.renderfx2 = dir ? RF2_DIR_LIGHTS : 0;
					e.frame = lerp && nf > 1 ? 1 : 0;
					e.oldframe = 0;
					e.backlerp = lerp ? 0.5f : 0;
					VectorCopy (r_newrefdef.vieworg, e.origin);
					e.origin[0] += farv ? 1000 : 50;
					VectorCopy (e.origin, e.oldorigin);
					r_directional_lighting->value = (float)dir;
					currententity = &e;
					currentmodel = mod;
					if (RM_ModelReflects (mod) && !shell)
						R_DrawMeshModel (&e, RM_PASS_REFLECTION);
					R_DrawMeshModel (&e, RM_PASS_BASE);
				}
	RMG_Loading (0);
	rm_warm = 0;
	r_newrefdef = saved;
	currententity = sv_ent;
	currentmodel = sv_mod;
	r_directional_lighting->value = sv_dir;
	gl_shadows->value = sv_sh;
}

// Takes the frame's prepared lights for the model draws that follow (NULL: none). They are valid until the frame ends.
// False when a model light program failed to build.
qboolean RM_LightsUse (const rlframe_t *frame)
{
	rm_light_frame = frame && frame->num_passes > 0 ? frame : NULL;
	return !RMG_LightsFailed ();
}

qboolean RM_LightsFailed (void)
{
	return RMG_LightsFailed () != 0;
}

// Draws the mesh models on a shadow cell's list into the depth target the caller bound.
void RM_DrawLightDepth (const rlframe_t *frame, const rlcell_t *cell)
{
	entity_t	*saved_entity = currententity;
	model_t		*saved_model = currentmodel;
	int			i;

	for (i = 0; i < cell->num_entities; i++)
	{
		const int	index = frame->entities[cell->first_entity + i];
		entity_t	*ent;

		if (index < 0 || index >= r_newrefdef.num_entities)
			continue;
		ent = &r_newrefdef.entities[index];
		if (!ent->model || ent->model->type != mod_alias || !ent->model->rm)
			continue;
		currententity = ent;
		currentmodel = ent->model;
		RM_DrawEntity_ (ent, RM_PASS_DEPTH);
	}
	currententity = saved_entity;
	currentmodel = saved_model;
}

// Computes the world box of a shadow-casting alias model after checking its frame numbers. Returns false for
// non-opaque models, the view weapon and depth-hack entities.
qboolean RM_EntityShadowBox (entity_t *ent, float *mins, float *maxs)
{
	const model_t	*mod = ent->model;
	rmodel_t		*rm;

	if (!mod || mod->type != mod_alias || !mod->rm || mod->rm->num_frames <= 0)
		return false;
	if ((ent->flags & (RF_WEAPONMODEL | RF_DEPTHHACK)) || !RM_DrawsOpaque (ent))
		return false;
	rm = mod->rm;
	RM_CheckFrames (rm, ent, mod->name);
	RM_WorldBox (rm, ent, RM_EntityPose (ent, rm), mins, maxs);
	return true;
}
