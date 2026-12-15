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
 * gl_rmgltfskin.c: skeletal replacement models from glTF 2.0 (.glb) files: a mesh with a skin (JOINTS_0 / WEIGHTS_0, joints, inverse bind
 * matrices) and animation clips. RM_LoadGltf (gl_rmgltf.c) parses and checks the file and hands a file with a skinned mesh node to
 * Gltf_LoadSkinned; the game frames are poses of the clips (gl_rmskel.c), mapped by X.frames.
 */
#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_rmodel.h"
#include "gl_rmshare.h"
#include "gl_rmgltf.h"

//=============================================================================
// skeletal replacements: a skin (JOINTS_0 / WEIGHTS_0 + joints + inverse bind matrices) and animation clips.
// The frame mapping (which clip time a game frame stands for) comes from X.frames or the mesh node's extras.kingpin_frames.

#define SKEL_MAX_KEYS		(1 << 21)
#define SKEL_MAX_TEXT		65536

static const float skel_cinv[16] = { 1, 0, 0, 0,   0, 0, -1, 0,   0, 1, 0, 0,   0, 0, 0, 1 };		// Quake axes -> glTF axes (column-major)

static int Skel_JointIndex (const cgltf_skin *skin, const cgltf_node *n)
{
	cgltf_size	i;

	for (i = 0; i < skin->joints_count; i++)
		if (skin->joints[i] == n)
			return (int)i;
	return -1;
}

// the value of extras.kingpin.frames, a JSON string (escapes resolved)
static int Skel_ExtrasText (const cgltf_extras *x, char *out, int size)
{
	return Gltf_KpString (x, GK_FRAMES, out, size) > 0;
}

static void Skel_MeshBounds (const rm_skel_t *sk, int nv, const float *mats, float *mins, float *maxs)
{
	int		v, k;

	for (v = 0; v < nv; v++)
	{
		float	p[3];

		RM_SkelSkinVert (&sk->verts[v], mats, p, NULL);
		for (k = 0; k < 3; k++)
		{
			if (p[k] < mins[k]) mins[k] = p[k];
			if (p[k] > maxs[k]) maxs[k] = p[k];
		}
	}
}

typedef struct
{
	float	pos[3], nrm[3], st[2];
	byte	gj[4], w[4];
	float	tan[4];						// tangent (models with a normal map)
}	skel_gvert_t;

// a general 4 x 4 inverse (column-major; Gauss-Jordan in double). 0 when singular
static int Gltf_Mat4Inverse (const float *m, float *out)
{
	double	a[4][8];
	int		r, c, k;

	for (r = 0; r < 4; r++)
		for (c = 0; c < 4; c++)
		{
			a[r][c] = m[c * 4 + r];
			a[r][4 + c] = r == c;
		}
	for (c = 0; c < 4; c++)
	{
		int		piv = c;
		double	t;

		for (r = c + 1; r < 4; r++)
			if (fabs (a[r][c]) > fabs (a[piv][c]))
				piv = r;
		if (fabs (a[piv][c]) < 1e-20)
			return 0;
		for (k = 0; k < 8; k++)
		{
			t = a[c][k];
			a[c][k] = a[piv][k];
			a[piv][k] = t;
		}
		t = a[c][c];
		for (k = 0; k < 8; k++)
			a[c][k] /= t;
		for (r = 0; r < 4; r++)
			if (r != c)
			{
				t = a[r][c];
				for (k = 0; k < 8; k++)
					a[r][k] -= t * a[c][k];
			}
	}
	for (r = 0; r < 4; r++)
		for (c = 0; c < 4; c++)
			out[c * 4 + r] = (float)a[r][4 + c];
	return 1;
}

// a static mesh node in a skeletal model hangs under joint J (nearest joint ancestor): its vertices get weight 1 on J and the bind
// position inverse(IBM_J) * inverse(G_J at rest) * G_node at rest * v, so that the pose C * G_J(t) * IBM_J * bind = C * G_J(t) * (G_J^-1 G_node) * v follows
// the joint rigidly; a static node under no joint gets the extra "static" joint (identity in every pose) and its world position. *joint: the joint
static int Gltf_StaticBind (const cgltf_skin *skin, const cgltf_node *n, int static_joint, float *B, int *joint)
{
	const cgltf_node	*a;
	int					depth = 0, j = -1;
	float				gn[16], gj[16], ibm[16], t1[16], t2[16];

	for (a = n->parent; a && depth < 64; a = a->parent, depth++)
		if ((j = Skel_JointIndex (skin, a)) >= 0)
			break;
	cgltf_node_transform_world (n, gn);
	if (j < 0)
	{
		memcpy (B, gn, sizeof(gn));
		*joint = static_joint;
		return 1;
	}
	cgltf_node_transform_world (skin->joints[j], gj);
	if (!skin->inverse_bind_matrices || !cgltf_accessor_read_float (skin->inverse_bind_matrices, j, ibm, 16))
		return 0;
	if (!Gltf_Mat4Inverse (gj, t1))
		return 0;
	RM_Mat4Mul (t1, gn, t2);				// G_J^-1 G_node
	if (!Gltf_Mat4Inverse (ibm, t1))
		return 0;
	RM_Mat4Mul (t1, t2, B);
	*joint = j;
	return 1;
}

//=============================================================================
// one skeletal load: Gltf_LoadSkinned runs the steps below in order on one gskin_t. Each step returns 1, or 0 with err filled
// (Skin_Fail); Skin_Free releases the scratch buffers either way. What outlives the load is allocated from the arena.

typedef struct
{
	gltf_load_t			in;

	// the skin (Skin_Check)
	const cgltf_node	*node;				// the first skinned node: its skin is the model's, its extras may hold the frame mapping
	const cgltf_skin	*skin;
	int					nskin;				// the skin's joints
	int					has_static_free;	// some static node hangs under no joint: it gets the extra "static" joint
	int					nj;					// nskin, plus the static joint
	int					nf;					// frames (the original's)
	int					nparts;				// primitives of all drawn nodes
	int					*pjoint;			// per drawn node: the joint a static node follows
	float				*pbind;				// per drawn node: the static bind transform (Gltf_StaticBind), unused for skinned nodes

	// the file's vertices, bind pose, Quake axes (Skin_Vertices), then the copies the tangent split appends (Skin_Tangents)
	skel_gvert_t		*gv;
	int					ngv;
	int					ngv0;				// before the tangent split
	size_t				total_idx;			// indices of all primitives
	int					badn, zuv;			// rmodel_t.bad_normals, zero_uv_tris
	char				badmsg[96];
	int					need_tan, tan_gen;
	int					**pcs;				// [nparts] the gv vertex of every triangle corner after the tangent split

	// palettes, meshes and render vertices (Skin_Triangles)
	int					P;					// joints per palette
	int					npal, palcap, curpal, curcount, pjn;
	int					*palfirst, *palcount;	// [npal] into palj
	unsigned char		*palj;				// [pjn] the joints of every palette
	int					slot[256];			// a joint's place in the current palette, -1: not in it
	int					*vmap;				// [ngv] the render vertex of a gv vertex in the current palette, -1: none yet
	rm_skinvert_t		*fv;				// [nfv] the render vertices
	int					*fsrc;				// [nfv] the gv vertex of each
	int					nfv, nfvcap;
	unsigned short		*indexes;
	int					nidx, ntri;
	rm_mesh_t			*meshes;
	int					nmesh, maxobj;

	// the model (Skin_Model and the steps after it)
	rmodel_t			*rm;
	rm_skel_t			*sk;
	char				*text;				// the frame mapping's text
	skel_mapline_t		*maplines;
	int					nmap;
	float				*fmats;				// [nf][nj * 12] the pose of every frame
	float				*tpos;				// [nf][nfv][3] the posed positions
} gskin_t;

// one primitive of a drawn node, as the vertex and triangle steps read it
typedef struct
{
	int						d;				// its node, dnl[d]
	int						index;			// its number in the node's mesh
	const cgltf_primitive	*p;
	const cgltf_accessor	*pa, *na, *ta, *ja, *wa;	// POSITION, NORMAL, the TEXCOORD set, JOINTS_0, WEIGHTS_0
	int						base;			// the gv number of its first vertex
	int						part;			// its number among the primitives of all drawn nodes
	int						obj, mat, flip;
} gskinprim_t;

static int Skin_Fail (const gskin_t *gs, const char *fmt, ...) KP_PRINTF (2, 3);

static int Skin_Fail (const gskin_t *gs, const char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	Gltf_VFail (gs->in.err, gs->in.name, fmt, ap);
	va_end (ap);
	return 0;
}

static void Skin_Free (gskin_t *gs)
{
	free (gs->pjoint); free (gs->pbind); free (gs->gv); Gltf_FreeCorners (gs->pcs, gs->nparts);
	free (gs->palfirst); free (gs->palcount); free (gs->palj); free (gs->vmap); free (gs->fv); free (gs->fsrc);
	free (gs->indexes); free (gs->meshes); free (gs->text); free (gs->maplines); free (gs->fmats); free (gs->tpos);
}

static void Skin_Prim (const gskin_t *gs, int d, cgltf_size ci, int base, gskinprim_t *pr)
{
	const cgltf_primitive	*p = &gs->in.dnl[d]->mesh->primitives[ci];

	memset (pr, 0, sizeof(*pr));
	pr->d = d;
	pr->index = (int)ci;
	pr->p = p;
	pr->pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
	pr->na = cgltf_find_accessor (p, cgltf_attribute_type_normal, 0);
	pr->ta = Gltf_PrimUv (p);
	pr->ja = cgltf_find_accessor (p, cgltf_attribute_type_joints, 0);
	pr->wa = cgltf_find_accessor (p, cgltf_attribute_type_weights, 0);
	pr->base = base;
}

//=============================================================================
// the skin

static int Skin_CheckNode (gskin_t *gs, int d)
{
	const cgltf_node	*n = gs->in.dnl[d];

	gs->nparts += (int)n->mesh->primitives_count;
	if (n->skin && n->skin != gs->skin)
		return Skin_Fail (gs, "mesh nodes '%s' and '%s' use different skins: one skeleton per model", gs->node->name ? gs->node->name : "(unnamed)", n->name ? n->name : "(unnamed)");
	if (n->skin)
		return 1;
	if (!Gltf_StaticBind (gs->skin, n, gs->nskin, gs->pbind + d * 16, &gs->pjoint[d]))
		return Skin_Fail (gs, "static mesh node '%s': its joint's transform cannot be inverted", n->name ? n->name : "(unnamed)");
	if (gs->pjoint[d] == gs->nskin)
		gs->has_static_free = 1;
	return 1;
}

static int Skin_Check (gskin_t *gs)
{
	const cgltf_accessor	*ibm;
	int						d;

	for (d = 0; d < gs->in.ndn; d++)
		if (gs->in.dnl[d]->skin && !gs->node)
			gs->node = gs->in.dnl[d];
	if (!gs->node)
		return Skin_Fail (gs, "no skinned node");
	gs->skin = gs->node->skin;
	gs->nskin = (int)gs->skin->joints_count;
	gs->pjoint = (int *)calloc (gs->in.ndn, sizeof(int));
	gs->pbind = (float *)calloc ((size_t)gs->in.ndn * 16, sizeof(float));
	if (!gs->pjoint || !gs->pbind)
		return Skin_Fail (gs, "out of memory");
	for (d = 0; d < gs->in.ndn; d++)
		if (!Skin_CheckNode (gs, d))
			return 0;
	gs->nj = gs->nskin + gs->has_static_free;		// one more joint (identity in every pose) for static nodes under no joint
	if (gs->nskin < 1 || gs->nj > RM_MAX_JOINTS)
		return Skin_Fail (gs, "the skin has %i joints (1 to %i supported%s)", gs->nskin, RM_MAX_JOINTS, gs->has_static_free ? ", one used by the static mesh nodes" : "");
	ibm = gs->skin->inverse_bind_matrices;
	if (!ibm || ibm->type != cgltf_type_mat4 || (int)ibm->count < gs->nskin)
		return Skin_Fail (gs, "the skin has no inverse bind matrices (export the armature with its bind pose; identity binds are not supported)");
	if (gs->nf > RM_MAX_FRAMES || gs->nf < 1)
		return Skin_Fail (gs, "bad frame count %i", gs->nf);
	for (d = 0; d < gs->in.ndn; d++)
		if (gs->in.dnl[d]->mesh->primitives_count == 0)
			return Skin_Fail (gs, "node '%s': mesh without primitives", gs->in.dnl[d]->name ? gs->in.dnl[d]->name : "(unnamed)");
	return 1;
}

//=============================================================================
// vertices of all primitives (bind pose, Quake axes)

// JOINTS_0 / WEIGHTS_0: one set of four influences per vertex of a skinned node, none on a static node
static int Skin_CheckInfluences (const gskin_t *gs, const gskinprim_t *pr)
{
	const cgltf_node	*n = gs->in.dnl[pr->d];

	if (!n->skin && (pr->ja || pr->wa))
		return Skin_Fail (gs, "node '%s' has JOINTS_0 / WEIGHTS_0 but no skin: skin it, or remove the weights", n->name ? n->name : "(unnamed)");
	if (n->skin && (!pr->ja || !pr->wa))
		return Skin_Fail (gs, "primitive %i of a skinned mesh has no JOINTS_0 / WEIGHTS_0", pr->index);
	if (n->skin && (pr->ja->type != cgltf_type_vec4 || pr->wa->type != cgltf_type_vec4))
		return Skin_Fail (gs, "primitive %i: JOINTS_0 / WEIGHTS_0 are not vec4", pr->index);
	if (n->skin && pr->ja->component_type != cgltf_component_type_r_8u && pr->ja->component_type != cgltf_component_type_r_16u)
		return Skin_Fail (gs, "primitive %i: JOINTS_0 is not unsigned byte or short", pr->index);
	if (cgltf_find_accessor (pr->p, cgltf_attribute_type_joints, 1) || cgltf_find_accessor (pr->p, cgltf_attribute_type_weights, 1))
		return Skin_Fail (gs, "more than %i joint influences per vertex (JOINTS_1) are not supported", RM_MAX_INFLUENCE);
	return 1;
}

static int Skin_CheckPrim (gskin_t *gs, const gskinprim_t *pr)
{
	const cgltf_node		*n = gs->in.dnl[pr->d];
	const cgltf_primitive	*p = pr->p;
	const cgltf_accessor	*pa = pr->pa, *ja, *wa;
	const int				ci = pr->index;

	if (p->type != cgltf_primitive_type_triangles)
		return Skin_Fail (gs, "primitive %i is not a triangle list", ci);
	if (p->has_draco_mesh_compression)
		return Skin_Fail (gs, "Draco compression is not supported");
	if (!pa || pa->type != cgltf_type_vec3)
		return Skin_Fail (gs, "primitive %i has no POSITION (vec3)", ci);
	if (!pr->na || pr->na->type != cgltf_type_vec3)
		return Skin_Fail (gs, "primitive %i has no NORMAL (vec3)", ci);
	if (pr->ta && pr->ta->type != cgltf_type_vec2)
		return Skin_Fail (gs, "primitive %i: its TEXCOORD set is not a vec2", ci);
	if (!Skin_CheckInfluences (gs, pr))
		return 0;
	ja = n->skin ? pr->ja : pa;		// (a static node has none: only the counts below)
	wa = n->skin ? pr->wa : pa;
	if (p->targets_count > 0)
		return Skin_Fail (gs, "a skinned mesh with morph targets is not supported");
	if (pa->count != pr->na->count || pa->count != ja->count || pa->count != wa->count || (pr->ta && pa->count != pr->ta->count))
		return Skin_Fail (gs, "primitive %i: attribute counts differ", ci);
	if ((int64_t)gs->ngv + (int64_t)pa->count > RM_MAX_POSEVERTS)
		return Skin_Fail (gs, "too many vertices (limit %i)", RM_MAX_POSEVERTS);
	gs->ngv += (int)pa->count;
	gs->total_idx += p->indices ? p->indices->count : pa->count;
	return 1;
}

// a static node's vertex: its bind position and normal (Gltf_StaticBind's B)
static void Skin_StaticVertex (const float *B, float *gp, float *gn)
{
	float	bp[3], bn[3], inv[16], nm[16];
	int		r;

	for (r = 0; r < 3; r++)
		bp[r] = B[r] * gp[0] + B[4 + r] * gp[1] + B[8 + r] * gp[2] + B[12 + r];
	if (!Gltf_Mat4Inverse (B, inv))
		memcpy (inv, B, sizeof(inv));
	for (r = 0; r < 16; r++)
		nm[r] = inv[(r % 4) * 4 + r / 4];		// transpose
	for (r = 0; r < 3; r++)
		bn[r] = nm[r] * gn[0] + nm[4 + r] * gn[1] + nm[8 + r] * gn[2];
	VectorCopy (bp, gp);
	VectorCopy (bn, gn);
}

// the influences of vertex v: checked, and quantised to weights that sum to 255
static int Skin_Weights (const gskin_t *gs, const gskinprim_t *pr, int v, const cgltf_uint *jj, const float *w)
{
	skel_gvert_t	*g = &gs->gv[pr->base + v];
	int				q8[4], tot = 0, best = 0, k;
	float			sum = 0;

	for (k = 0; k < 4; k++)
	{
		if (jj[k] >= (cgltf_uint)(gs->in.dnl[pr->d]->skin ? gs->nskin : gs->nj))
			return Skin_Fail (gs, "vertex %i: joint index %u is outside the skin (%i joints)", pr->base + v, (unsigned)jj[k], gs->nskin);
		if (!(w[k] >= 0 && w[k] <= 1.0001f))
			return Skin_Fail (gs, "vertex %i: weight %g is not in 0..1", pr->base + v, w[k]);
		sum += w[k];
	}
	if (!(sum > 0.99f && sum < 1.01f))
		return Skin_Fail (gs, "vertex %i: the weights sum to %g, not 1", pr->base + v, sum);
	for (k = 0; k < 4; k++)
	{
		q8[k] = (int)(w[k] / sum * 255.0f + 0.5f);
		tot += q8[k];
		if (q8[k] > q8[best])
			best = k;
	}
	q8[best] += 255 - tot;		// the weights sum to 255 exactly
	if (q8[best] < 0 || q8[best] > 255)
		return Skin_Fail (gs, "vertex %i: weights cannot be quantised", pr->base + v);
	for (k = 0; k < 4; k++)
	{
		g->w[k] = (byte)q8[k];
		g->gj[k] = q8[k] ? (byte)jj[k] : 0;
	}
	return 1;
}

static int Skin_Vertex (gskin_t *gs, const gskinprim_t *pr, int v)
{
	const cgltf_node	*n = gs->in.dnl[pr->d];
	skel_gvert_t		*g = &gs->gv[pr->base + v];
	float				gp[3], gn[3], q[3], l, w[4];
	cgltf_uint			jj[4];

	if (!cgltf_accessor_read_float (pr->pa, v, gp, 3) || !cgltf_accessor_read_float (pr->na, v, gn, 3)
		|| (n->skin && (!cgltf_accessor_read_uint (pr->ja, v, jj, 4) || !cgltf_accessor_read_float (pr->wa, v, w, 4))))
		return Skin_Fail (gs, "primitive %i: unreadable vertex data", pr->index);
	Gltf_NoteNormal (gn, pr->base + v, &gs->badn, gs->badmsg, sizeof(gs->badmsg));
	if (!n->skin)
	{
		// static node: weight 1 on its joint
		Skin_StaticVertex (gs->pbind + pr->d * 16, gp, gn);
		jj[0] = (cgltf_uint)gs->pjoint[pr->d];
		jj[1] = jj[2] = jj[3] = 0;
		w[0] = 1;
		w[1] = w[2] = w[3] = 0;
	}
	if (pr->ta)
	{
		cgltf_accessor_read_float (pr->ta, v, g->st, 2);
		if (!(fabs (g->st[0]) < GLTF_MAX_COORD && fabs (g->st[1]) < GLTF_MAX_COORD))
			g->st[0] = g->st[1] = 0;
	}
	Gltf_ToQuake (gp, q);
	if (!(fabs (q[0]) < GLTF_MAX_COORD && fabs (q[1]) < GLTF_MAX_COORD && fabs (q[2]) < GLTF_MAX_COORD))
		return Skin_Fail (gs, "a vertex position is not finite or out of range");
	VectorCopy (q, g->pos);
	Gltf_ToQuake (gn, q);
	l = (float)sqrt ((double)q[0] * q[0] + (double)q[1] * q[1] + (double)q[2] * q[2]);
	if (l > 1e-6f && l < 1e6f)
	{
		g->nrm[0] = q[0] / l; g->nrm[1] = q[1] / l; g->nrm[2] = q[2] / l;
	}
	else
	{
		g->nrm[0] = 0; g->nrm[1] = 0; g->nrm[2] = 1;
	}
	return Skin_Weights (gs, pr, v, jj, w);
}

static int Skin_Vertices (gskin_t *gs)
{
	gskinprim_t	pr;
	cgltf_size	ci;
	int			d, v, base = 0;

	for (d = 0; d < gs->in.ndn; d++)
		for (ci = 0; ci < gs->in.dnl[d]->mesh->primitives_count; ci++)
		{
			Skin_Prim (gs, d, ci, 0, &pr);
			if (!Skin_CheckPrim (gs, &pr))
				return 0;
		}
	gs->gv = (skel_gvert_t *)calloc ((size_t)gs->ngv + 1, sizeof(skel_gvert_t));
	gs->indexes = (unsigned short *)calloc (gs->total_idx + 3, sizeof(unsigned short));
	gs->meshes = (rm_mesh_t *)calloc (gs->total_idx / 3 + gs->nparts + 2, sizeof(rm_mesh_t));		// a palette split starts a mesh in the middle of a primitive
	gs->vmap = (int *)malloc (((size_t)gs->ngv + 1) * sizeof(int));
	gs->nfvcap = gs->ngv + 16;
	gs->fv = (rm_skinvert_t *)malloc ((size_t)gs->nfvcap * sizeof(rm_skinvert_t));
	gs->fsrc = (int *)calloc ((size_t)gs->nfvcap, sizeof(int));
	if (!gs->gv || !gs->indexes || !gs->meshes || !gs->vmap || !gs->fv || !gs->fsrc)
		return Skin_Fail (gs, "out of memory");
	for (d = 0; d < gs->in.ndn; d++)
		for (ci = 0; ci < gs->in.dnl[d]->mesh->primitives_count; ci++)
		{
			Skin_Prim (gs, d, ci, base, &pr);
			for (v = 0; v < (int)pr.pa->count; v++)
				if (!Skin_Vertex (gs, &pr, v))
					return 0;
			base += (int)pr.pa->count;
		}
	return 1;
}

//=============================================================================
// tangents. Per mesh node, on the bind-pose vertices gv (Quake axes, converted back to glTF axes for MikkTSpace: the axes change is an
// exact permutation with one sign). A static node's TANGENT is turned by its bind transform like its positions (w flips with a negative
// determinant); a skinned node's vertices are in the mesh's space (glTF 2.0 3.7.3.2). Split copies are appended to gv; pcs[part]: the gv
// vertex of every triangle corner.

// one node's arrays for Gltf_NodeTangents (glTF axes)
typedef struct
{
	int				d;					// the node, dnl[d]
	int				g0;					// the gv number of its first vertex
	int				nd, ntri;			// its vertices and triangles
	const float		*B;					// a static node's bind transform (NULL: skinned)
	double			bdet;				// its determinant
	float			*pos, *nrm, *uv, *given, *vt;
	int				*tris, *corner, *src;
	char			*msg;				// [SKIN_TANMSG] why the node's tangents are refused
} gskintan_t;

#define SKIN_TANMSG		200

static void Skin_TanFree (gskintan_t *tn)
{
	free (tn->vt); free (tn->src);
	free (tn->pos); free (tn->nrm); free (tn->uv); free (tn->given); free (tn->tris); free (tn->corner);
}

static cgltf_size Skin_PrimIndices (const cgltf_primitive *p)
{
	return p->indices ? p->indices->count : cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count;
}

// the node's vertices and triangles, the arrays for them, and the vertices in glTF axes
static int Skin_TanInput (const gskin_t *gs, gskintan_t *tn)
{
	const cgltf_mesh	*mesh = gs->in.dnl[tn->d]->mesh;
	cgltf_size			ci;
	int					v, nd;

	for (ci = 0; ci < mesh->primitives_count; ci++)
	{
		tn->nd += (int)cgltf_find_accessor (&mesh->primitives[ci], cgltf_attribute_type_position, 0)->count;
		tn->ntri += (int)(Skin_PrimIndices (&mesh->primitives[ci]) / 3);
	}
	nd = tn->nd;
	tn->pos = (float *)malloc ((size_t)(nd + 1) * 3 * sizeof(float));
	tn->nrm = (float *)malloc ((size_t)(nd + 1) * 3 * sizeof(float));
	tn->uv = (float *)malloc ((size_t)(nd + 1) * 2 * sizeof(float));
	tn->given = (float *)calloc ((size_t)(nd + 1) * 4, sizeof(float));
	tn->tris = (int *)malloc (((size_t)tn->ntri * 3 + 1) * sizeof(int));
	tn->corner = (int *)malloc (((size_t)tn->ntri * 3 + 1) * sizeof(int));
	if (!tn->pos || !tn->nrm || !tn->uv || !tn->given || !tn->tris || !tn->corner)
		return 0;
	for (v = 0; v < nd; v++)
	{
		const skel_gvert_t	*g = &gs->gv[tn->g0 + v];

		// Quake (x, y, z) -> glTF (x, z, -y): exact
		tn->pos[v * 3] = g->pos[0]; tn->pos[v * 3 + 1] = g->pos[2]; tn->pos[v * 3 + 2] = -g->pos[1];
		tn->nrm[v * 3] = g->nrm[0]; tn->nrm[v * 3 + 1] = g->nrm[2]; tn->nrm[v * 3 + 2] = -g->nrm[1];
		tn->uv[v * 2] = g->st[0]; tn->uv[v * 2 + 1] = g->st[1];
	}
	return 1;
}

// the file's TANGENT of one primitive (its vertices from k on in the node), turned by a static node's bind transform: 1, else 0 and msg
static int Skin_PrimGiven (gskintan_t *tn, const cgltf_primitive *p, int k)
{
	const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
	const cgltf_accessor	*tg = cgltf_find_accessor (p, cgltf_attribute_type_tangent, 0);
	const float				*B = tn->B;
	int						v, r;

	if (!tg)
		return 1;
	if (!Gltf_TangentAttrOk (tg, pa, tn->msg, SKIN_TANMSG))
		return 0;
	for (v = 0; v < (int)pa->count; v++)
	{
		float	*o = tn->given + (k + v) * 4, tt[3];

		cgltf_accessor_read_float (tg, v, o, 4);
		if (!Gltf_TangentValueOk (o, tn->g0 + k + v, tn->msg, SKIN_TANMSG))
			return 0;
		if (!B)
			continue;
		for (r = 0; r < 3; r++)
			tt[r] = B[r] * o[0] + B[4 + r] * o[1] + B[8 + r] * o[2];
		VectorCopy (tt, o);
		if (tn->bdet < 0)
			o[3] = -o[3];
	}
	return 1;
}

// the file's TANGENT of the node's primitives, and the node's triangles (node vertex numbers): 1, else 0 and msg
static int Skin_TanGiven (const gskin_t *gs, gskintan_t *tn)
{
	const cgltf_mesh	*mesh = gs->in.dnl[tn->d]->mesh;
	cgltf_size			ci, q;
	int					k = 0, t = 0, v;

	for (ci = 0; ci < mesh->primitives_count; ci++)
	{
		const cgltf_primitive	*p = &mesh->primitives[ci];
		const cgltf_size		vcount = cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count, count = Skin_PrimIndices (p);

		if (!Skin_PrimGiven (tn, p, k))
			return 0;
		for (q = 0; q + 2 < count; q += 3, t++)
			for (v = 0; v < 3; v++)
			{
				cgltf_size	ix = p->indices ? cgltf_accessor_read_index (p->indices, q + v) : q + v;

				tn->tris[t * 3 + v] = k + (int)(ix < vcount ? ix : 0);
			}
		k += (int)vcount;
	}
	return 1;
}

// the node's tangents into gv (split copies appended after every vertex of the model, so gv's numbering of the file's vertices is
// kept), and the gv vertex of each of its triangle corners into pcs; *part: the node's first primitive, then the next node's
static int Skin_TanOutput (gskin_t *gs, gskintan_t *tn, int nx, int *part)
{
	const cgltf_mesh	*mesh = gs->in.dnl[tn->d]->mesh;
	cgltf_size			ci, q;
	int					v, t = 0;

	if (nx)
	{
		skel_gvert_t	*g2 = (skel_gvert_t *)realloc (gs->gv, ((size_t)gs->ngv + nx + 1) * sizeof(skel_gvert_t));

		if (!g2)
			return 0;
		gs->gv = g2;
		for (v = 0; v < nx; v++)
		{
			gs->gv[gs->ngv + v] = gs->gv[tn->g0 + tn->src[tn->nd + v]];
			memcpy (gs->gv[gs->ngv + v].tan, tn->vt + (tn->nd + v) * 4, 4 * sizeof(float));
		}
	}
	for (v = 0; v < tn->nd; v++)
		memcpy (gs->gv[tn->g0 + v].tan, tn->vt + v * 4, 4 * sizeof(float));
	for (ci = 0; ci < mesh->primitives_count; ci++, (*part)++)
	{
		const cgltf_size	count = Skin_PrimIndices (&mesh->primitives[ci]);
		int					*pc = (int *)malloc (((size_t)count + 1) * sizeof(int));

		gs->pcs[*part] = pc;
		if (!pc)
			return 0;
		for (q = 0; q + 2 < count; q += 3, t++)
			for (v = 0; v < 3; v++)
			{
				int		c = tn->corner[t * 3 + v];

				pc[q + v] = c < tn->nd ? tn->g0 + c : gs->ngv + (c - tn->nd);
			}
	}
	return 1;
}

// one node's tangents; *pb: the gv number of the node's first vertex, then the next node's
static int Skin_NodeTangents (gskin_t *gs, int d, int *pb, int *part)
{
	gskintan_t	tn;
	float		*vt;
	int			*src, nx, v;
	char		msg[SKIN_TANMSG];

	memset (&tn, 0, sizeof(tn));
	tn.msg = msg;
	tn.d = d;
	tn.g0 = *pb;
	tn.B = gs->in.dnl[d]->skin ? NULL : gs->pbind + d * 16;
	tn.bdet = 1;
	if (tn.B)
		tn.bdet = (double)tn.B[0] * (tn.B[5] * tn.B[10] - tn.B[9] * tn.B[6]) - (double)tn.B[4] * (tn.B[1] * tn.B[10] - tn.B[9] * tn.B[2]) + (double)tn.B[8] * (tn.B[1] * tn.B[6] - tn.B[5] * tn.B[2]);
	if (!Skin_TanInput (gs, &tn))
		goto nomem;
	if (!Skin_TanGiven (gs, &tn))
		goto bad;
	for (v = 0; v < tn.nd; v++)
		if (tn.given[v * 4 + 3] == 0)
			gs->tan_gen = 1;
	nx = Gltf_NodeTangents (tn.pos, tn.nrm, tn.uv, tn.given, tn.nd, tn.tris, tn.ntri, &vt, &src, tn.corner, msg, sizeof(msg));
	tn.vt = vt;
	tn.src = src;
	if (nx < 0)
		goto bad;
	if (!Skin_TanOutput (gs, &tn, nx, part))
		goto nomem;
	gs->ngv += nx;
	*pb += tn.nd;
	Skin_TanFree (&tn);
	return 1;

bad:
	Skin_TanFree (&tn);
	return Skin_Fail (gs, "node '%s': %s", gs->in.dnl[d]->name ? gs->in.dnl[d]->name : "(unnamed)", msg);
nomem:
	Skin_TanFree (&tn);
	return Skin_Fail (gs, "out of memory (tangents)");
}

// tangents for a model whose materials have a normal map (split copies of vertices are appended to gv)
static int Skin_Tangents (gskin_t *gs)
{
	int		*vm, d, v, pb = 0, part = 0;

	gs->need_tan = Gltf_NeedTangents (gs->in.dnl, gs->in.ndn);
	gs->ngv0 = gs->ngv;
	if (!gs->need_tan)
		return 1;
	gs->pcs = (int **)calloc ((size_t)gs->nparts + 1, sizeof(int *));
	if (!gs->pcs)
		return Skin_Fail (gs, "out of memory (tangents)");
	for (d = 0; d < gs->in.ndn; d++)
		if (!Skin_NodeTangents (gs, d, &pb, &part))
			return 0;
	// glTF axes -> Quake axes (the node transforms are in the vertices already)
	for (v = 0; v < gs->ngv; v++)
	{
		float	q[4];

		Gltf_TangentToQuake (gs->gv[v].tan, NULL, 0, q);
		memcpy (gs->gv[v].tan, q, sizeof(q));
	}
	if (gs->ngv > RM_MAX_POSEVERTS || gs->ngv > 65535)
		return Skin_Fail (gs, "%i vertices after the tangent split (%i added where the tangents of one vertex differ): the limit is %i", gs->ngv, gs->ngv - gs->ngv0, RM_MAX_POSEVERTS < 65535 ? RM_MAX_POSEVERTS : 65535);
	vm = (int *)realloc (gs->vmap, ((size_t)gs->ngv + 1) * sizeof(int));
	if (!vm)
		return Skin_Fail (gs, "out of memory");
	gs->vmap = vm;
	return 1;
}

//=============================================================================
// triangles in file order; a new palette (and a new mesh) whenever the joints a triangle needs do not fit the current one

static int Skin_StartPalette (gskin_t *gs)
{
	if (gs->npal >= RM_MAX_PALETTES)
		return Skin_Fail (gs, "too many joint palettes (more than %i)", RM_MAX_PALETTES);
	if (gs->npal == gs->palcap)
	{
		int		*pf, *pc;

		gs->palcap = gs->palcap ? gs->palcap * 2 : 8;
		pf = (int *)realloc (gs->palfirst, gs->palcap * sizeof(int));
		if (pf)
			gs->palfirst = pf;
		pc = (int *)realloc (gs->palcount, gs->palcap * sizeof(int));
		if (pc)
			gs->palcount = pc;
		if (!pf || !pc)
			return Skin_Fail (gs, "out of memory");
	}
	gs->curpal = gs->npal++;
	gs->curcount = 0;
	gs->palfirst[gs->curpal] = gs->pjn;
	gs->palcount[gs->curpal] = 0;
	memset (gs->slot, 0xff, sizeof(gs->slot));
	memset (gs->vmap, 0xff, ((size_t)gs->ngv + 1) * sizeof(int));
	return 1;
}

// the nu joints uj a triangle needs into the current palette, or a new one when they do not fit
static int Skin_FitPalette (gskin_t *gs, const unsigned char *uj, int nu)
{
	int		a, add = 0;

	for (a = 0; a < nu; a++)
		if (gs->curpal < 0 || gs->slot[uj[a]] < 0)
			add++;
	if ((gs->curpal < 0 || gs->curcount + add > gs->P) && !Skin_StartPalette (gs))
		return 0;
	for (a = 0; a < nu; a++)
	{
		unsigned char	*pj;

		if (gs->slot[uj[a]] >= 0)
			continue;
		pj = (unsigned char *)realloc (gs->palj, (size_t)gs->pjn + 1);
		if (!pj)
			return Skin_Fail (gs, "out of memory");
		gs->palj = pj;
		gs->palj[gs->pjn++] = uj[a];
		gs->slot[uj[a]] = gs->curcount++;
	}
	gs->palcount[gs->curpal] = gs->curcount;
	return 1;
}

// the render vertex of gv vertex src in the current palette (made on first use)
static int Skin_RenderVert (gskin_t *gs, int src)
{
	const skel_gvert_t	*g = &gs->gv[src];
	rm_skinvert_t		*o;
	int					a;

	if (gs->vmap[src] >= 0)
		return 1;
	if (gs->nfv >= RM_MAX_POSEVERTS)
		return Skin_Fail (gs, "too many vertices after splitting for palettes (limit %i)", RM_MAX_POSEVERTS);
	if (gs->nfv == gs->nfvcap)
	{
		rm_skinvert_t	*f2;
		int				*s2;

		gs->nfvcap *= 2;
		f2 = (rm_skinvert_t *)realloc (gs->fv, (size_t)gs->nfvcap * sizeof(rm_skinvert_t));
		if (f2)
			gs->fv = f2;
		s2 = (int *)realloc (gs->fsrc, (size_t)gs->nfvcap * sizeof(int));
		if (s2)
			gs->fsrc = s2;
		if (!f2 || !s2)
			return Skin_Fail (gs, "out of memory");
	}
	o = &gs->fv[gs->nfv];
	memset (o, 0, sizeof(*o));
	VectorCopy (g->pos, o->pos);
	VectorCopy (g->nrm, o->nrm);
	for (a = 0; a < 4; a++)
	{
		o->gj[a] = g->gj[a];
		o->w[a] = g->w[a];
		o->lj[a] = g->w[a] ? (byte)gs->slot[g->gj[a]] : 0;
	}
	o->palette = gs->curpal;
	gs->fsrc[gs->nfv] = src;
	gs->vmap[src] = gs->nfv++;
	return 1;
}

// the joints the vertices ix of a triangle use (with a weight), each once, into uj: their number
static int Skin_TriJoints (const gskin_t *gs, const gskinprim_t *pr, const cgltf_size *ix, unsigned char *uj)
{
	int		nu = 0, k, a, u;

	for (k = 0; k < 3; k++)
		for (a = 0; a < 4; a++)
		{
			const skel_gvert_t	*g = &gs->gv[pr->base + ix[k]];

			if (!g->w[a])
				continue;
			for (u = 0; u < nu && uj[u] != g->gj[a]; u++)
				;
			if (u == nu)
				uj[nu++] = g->gj[a];
		}
	return nu;
}

// triangle t (its first index) of a primitive
static int Skin_Triangle (gskin_t *gs, const gskinprim_t *pr, cgltf_size t)
{
	cgltf_size		ix[3];
	unsigned char	uj[12];
	int				nu, k;

	for (k = 0; k < 3; k++)
	{
		ix[k] = pr->p->indices ? cgltf_accessor_read_index (pr->p->indices, t + k) : t + k;
		if (ix[k] >= pr->pa->count)
			return Skin_Fail (gs, "index %u outside the vertex array", (unsigned)ix[k]);
	}
	gs->zuv += Gltf_ZeroUvTri (pr->p, ix);
	nu = Skin_TriJoints (gs, pr, ix, uj);
	if (!Skin_FitPalette (gs, uj, nu))
		return 0;
	if (gs->nmesh == 0 || gs->meshes[gs->nmesh - 1].object != pr->obj || gs->meshes[gs->nmesh - 1].material != pr->mat
		|| gs->meshes[gs->nmesh - 1].palette != gs->curpal)
	{
		rm_mesh_t	*m = &gs->meshes[gs->nmesh++];

		m->object = pr->obj;
		m->first_index = gs->nidx;
		m->num_indexes = 0;
		m->material = pr->mat;
		m->palette = gs->curpal;
	}
	for (k = 0; k < 3; k++)
	{
		int		src = (gs->pcs && gs->pcs[pr->part]) ? gs->pcs[pr->part][t + k] : pr->base + (int)ix[k];		// (the corner's vertex after the tangent split)

		if (!Skin_RenderVert (gs, src))
			return 0;
		ix[k] = (cgltf_size)gs->vmap[src];
	}
	if (gs->nfv > 65535)
		return Skin_Fail (gs, "too many vertices (%i)", gs->nfv);
	gs->indexes[gs->nidx++] = (unsigned short)ix[0];
	gs->indexes[gs->nidx++] = (unsigned short)ix[pr->flip ? 2 : 1];
	gs->indexes[gs->nidx++] = (unsigned short)ix[pr->flip ? 1 : 2];
	gs->meshes[gs->nmesh - 1].num_indexes += 3;
	gs->ntri++;
	return 1;
}

// one palette: the vertices keep the file's numbering (what "vertex 3" or an emitter's vertex means does not depend on triangle order);
// vertices no triangle uses come along, with the influences whose joint is not in the palette dropped (they are never drawn)
static int Skin_OnePalette (gskin_t *gs)
{
	rm_skinvert_t	*fv2 = (rm_skinvert_t *)calloc ((size_t)gs->ngv + 1, sizeof(rm_skinvert_t));
	int				i, k;

	if (!fv2)
		return Skin_Fail (gs, "out of memory");
	for (i = 0; i < gs->ngv; i++)
	{
		const skel_gvert_t	*g = &gs->gv[i];
		rm_skinvert_t		*o = &fv2[i];

		VectorCopy (g->pos, o->pos);
		VectorCopy (g->nrm, o->nrm);
		for (k = 0; k < 4; k++)
			if (g->w[k] && gs->slot[g->gj[k]] >= 0)
			{
				o->gj[k] = g->gj[k];
				o->w[k] = g->w[k];
				o->lj[k] = (byte)gs->slot[g->gj[k]];
			}
		o->palette = 0;
	}
	for (i = 0; i < gs->nidx; i++)
		gs->indexes[i] = (unsigned short)gs->fsrc[gs->indexes[i]];
	for (i = 0; i < gs->ngv; i++)
		gs->fsrc[i] = i;
	free (gs->fv);
	gs->fv = fv2;
	gs->nfv = gs->ngv;
	return 1;
}

static int Skin_Triangles (gskin_t *gs)
{
	gskinprim_t	pr;
	cgltf_size	ci, t, count;
	int			d, have_flag, flag_value, base = 0, part = 0;

	for (d = 0; d < gs->in.ndn; d++)
		for (ci = 0; ci < gs->in.dnl[d]->mesh->primitives_count; ci++, part++)
		{
			Skin_Prim (gs, d, ci, base, &pr);
			pr.part = part;
			pr.mat = Gltf_PrimMaterial (gs->in.data, pr.p);
			have_flag = Gltf_KpBool (&gs->in.dnl[d]->extras, GK_WINDING, &flag_value) > 0;
			pr.flip = !(have_flag && !flag_value);			// (the node transform of a skinned mesh is ignored: glTF 2.0 3.7.3.2)
			Gltf_PrimSubobject (gs->in.data, pr.p, &pr.obj);
			if (pr.obj > gs->maxobj)
				gs->maxobj = pr.obj;
			count = Skin_PrimIndices (pr.p);
			count -= count % 3;
			for (t = 0; t < count; t += 3)
				if (!Skin_Triangle (gs, &pr, t))
					return 0;
			base += (int)pr.pa->count;
		}
	if (gs->ntri == 0)
		return Skin_Fail (gs, "no triangles");
	return gs->npal == 1 ? Skin_OnePalette (gs) : 1;
}

//=============================================================================
// the model

static int Skin_Model (gskin_t *gs)
{
	rm_arena_t	*arena = gs->in.arena;
	rmodel_t	*rm;
	int			nf = gs->nf, nfv = gs->nfv, i;

	rm = gs->rm = (rmodel_t *)RM_Alloc (arena, sizeof(rmodel_t));
	Gltf_CopyOriginal (arena, rm, gs->in.orig);
	rm->gltf = 1;
	rm->num_gltf_frames = nf;
	rm->num_frames = nf;
	rm->num_poseverts = nfv;
	rm->num_verts = nfv;
	rm->verts = (rm_vert_t *)RM_AllocArray (arena, nfv, sizeof(rm_vert_t));
	rm->frames = (rm_frame_t *)RM_AllocArray (arena, nf, sizeof(rm_frame_t));
	if ((double)nf * nfv * sizeof(dtrivertx_t) > (double)GLTF_MAX_BYTES)
		return Skin_Fail (gs, "model too large (%i frames x %i vertices)", nf, nfv);
	rm->vframes = (dtrivertx_t *)RM_AllocArray (arena, (size_t)nf * nfv, sizeof(dtrivertx_t));
	for (i = 0; i < nfv; i++)
	{
		rm->verts[i].st[0] = gs->gv[gs->fsrc[i]].st[0];
		rm->verts[i].st[1] = gs->gv[gs->fsrc[i]].st[1];
		rm->verts[i].posevert = (unsigned short)i;
		rm->verts[i].shadow_z = (byte)(i % 10);
	}
	if (gs->need_tan)
	{
		// one static set, the bind pose (the vertex shader skins it with the normal's matrix)
		rm->tan_frames = 1;
		rm->ftan = (float *)RM_AllocArray (arena, (size_t)nfv * 4, sizeof(float));
		for (i = 0; i < nfv; i++)
			memcpy (rm->ftan + (size_t)i * 4, gs->gv[gs->fsrc[i]].tan, 4 * sizeof(float));
		rm->tan_generated = gs->tan_gen;
		rm->tan_split = gs->ngv - gs->ngv0;
	}
	for (i = 0; i < nf; i++)
		rm->frames[i].scale[0] = rm->frames[i].scale[1] = rm->frames[i].scale[2] = 1;
	rm->num_tris = gs->ntri;
	rm->maxobj = gs->maxobj;
	rm->num_indexes = gs->nidx;
	rm->indexes = (unsigned short *)RM_AllocArray (arena, gs->nidx, sizeof(unsigned short));
	memcpy (rm->indexes, gs->indexes, (size_t)gs->nidx * sizeof(unsigned short));
	rm->num_meshes = gs->nmesh;
	rm->meshes = (rm_mesh_t *)RM_AllocArray (arena, gs->nmesh, sizeof(rm_mesh_t));
	memcpy (rm->meshes, gs->meshes, (size_t)gs->nmesh * sizeof(rm_mesh_t));
	rm->report.groups = gs->nparts;
	rm->report.maxobj = gs->maxobj;
	rm->smooth = 1;			// real normals: skinned in the shader, the table lighting does not apply
	rm->bad_normals = gs->badn;
	strcpy (rm->bad_normal_msg, gs->badmsg);
	rm->zero_uv_tris = gs->zuv;
	Gltf_Materials (arena, rm, gs->in.data, gs->in.glb, gs->in.len);		// (skeletal replacements carry materials too: the base-colour image for skin = embedded, the specular term)
	return 1;
}

//=============================================================================
// the skeleton

// joint j's nearest joint ancestor, and the product of the plain nodes in between (outermost first)
static int Skin_JointParent (gskin_t *gs, int j)
{
	rm_skel_t			*sk = gs->sk;
	const cgltf_node	*a;
	float				pre[16], loc[16];
	int					depth = 0, i;

	sk->parent[j] = -1;
	for (i = 0; i < 16; i++)
		pre[i] = (i % 5) == 0 ? 1.0f : 0.0f;
	for (a = gs->skin->joints[j]->parent; a && depth < 64; a = a->parent, depth++)
	{
		int		pj = Skel_JointIndex (gs->skin, a);

		if (pj >= 0)
		{
			sk->parent[j] = pj;
			break;
		}
		cgltf_node_transform_local (a, loc);
		RM_Mat4Mul (loc, pre, pre);			// the node is outside what is already collected
	}
	if (depth >= 64)
		return Skin_Fail (gs, "joint %i: node hierarchy too deep", j);
	memcpy (sk->pre + j * 16, pre, sizeof(pre));
	return 1;
}

// joint j: its inverse bind, rest transform and parent joint
static int Skin_Joint (gskin_t *gs, int j)
{
	rm_skel_t			*sk = gs->sk;
	const cgltf_node	*jn = gs->skin->joints[j];
	float				ibm[16], *rest = sk->rest + j * 10, *q = rest + 3, l;
	int					i;

	if (jn->has_matrix)
		return Skin_Fail (gs, "joint %i (%s) is placed by a matrix (use translation / rotation / scale)", j, jn->name ? jn->name : "unnamed");
	if (!cgltf_accessor_read_float (gs->skin->inverse_bind_matrices, j, ibm, 16))
		return Skin_Fail (gs, "unreadable inverse bind matrix %i", j);
	for (i = 0; i < 16; i++)
		if (!(fabs (ibm[i]) < 1e7f))
			return Skin_Fail (gs, "inverse bind matrix %i is not finite", j);
	RM_Mat4Mul (ibm, skel_cinv, sk->k + j * 16);
	for (i = 0; i < 3; i++)
	{
		rest[i] = jn->has_translation ? jn->translation[i] : 0;
		rest[7 + i] = jn->has_scale ? jn->scale[i] : 1;
	}
	for (i = 0; i < 4; i++)
		q[i] = jn->has_rotation ? jn->rotation[i] : (i == 3);
	l = (float)sqrt ((double)q[0] * q[0] + (double)q[1] * q[1] + (double)q[2] * q[2] + (double)q[3] * q[3]);
	if (!(l > 1e-6f && l < 1e6f))
		return Skin_Fail (gs, "joint %i has a rotation that is not a quaternion", j);
	q[0] /= l; q[1] /= l; q[2] /= l; q[3] /= l;
	return Skin_JointParent (gs, j);
}

// parents first: by depth in the joint tree
static int Skin_JointOrder (gskin_t *gs)
{
	rm_skel_t	*sk = gs->sk;
	int			nj = gs->nj, *depth = (int *)calloc (nj, sizeof(int)), n = 0, d, j, any;

	if (!depth)
		return Skin_Fail (gs, "out of memory");
	for (j = 0; j < nj; j++)
	{
		int		p = sk->parent[j], dd = 0;

		while (p >= 0 && dd <= nj)
		{
			dd++;
			p = sk->parent[p];
		}
		if (dd > nj)
		{
			free (depth);
			return Skin_Fail (gs, "the joint hierarchy has a cycle");
		}
		depth[j] = dd;
	}
	for (d = 0; n < nj; d++)
	{
		any = 0;
		for (j = 0; j < nj; j++)
			if (depth[j] == d)
			{
				sk->order[n++] = j;
				any = 1;
			}
		if (!any && d > nj)
			break;
	}
	free (depth);
	return 1;
}

static int Skin_Skeleton (gskin_t *gs)
{
	rm_arena_t	*arena = gs->in.arena;
	rm_skel_t	*sk;
	int			nj = gs->nj, nf = gs->nf, j, i;

	sk = gs->sk = gs->rm->skel = (rm_skel_t *)RM_Alloc (arena, sizeof(rm_skel_t));
	sk->num_joints = nj;
	sk->parent = (int *)RM_AllocArray (arena, nj, sizeof(int));
	sk->order = (int *)RM_AllocArray (arena, nj, sizeof(int));
	sk->pre = (float *)RM_AllocArray (arena, (size_t)nj * 16, sizeof(float));
	sk->rest = (float *)RM_AllocArray (arena, (size_t)nj * 10, sizeof(float));
	sk->k = (float *)RM_AllocArray (arena, (size_t)nj * 16, sizeof(float));
	sk->verts = (rm_skinvert_t *)RM_AllocArray (arena, gs->nfv, sizeof(rm_skinvert_t));
	memcpy (sk->verts, gs->fv, (size_t)gs->nfv * sizeof(rm_skinvert_t));
	sk->max_palette = gs->P;
	sk->num_palettes = gs->npal;
	sk->pal_first = (int *)RM_AllocArray (arena, gs->npal, sizeof(int));
	sk->pal_count = (int *)RM_AllocArray (arena, gs->npal, sizeof(int));
	sk->pal_joints = (unsigned char *)RM_Alloc (arena, (size_t)gs->pjn);
	memcpy (sk->pal_first, gs->palfirst, (size_t)gs->npal * sizeof(int));
	memcpy (sk->pal_count, gs->palcount, (size_t)gs->npal * sizeof(int));
	memcpy (sk->pal_joints, gs->palj, (size_t)gs->pjn);
	sk->frame_range = (int *)RM_AllocArray (arena, nf, sizeof(int));
	sk->frame_t = (float *)RM_AllocArray (arena, nf, sizeof(float));
	if (gs->has_static_free)
	{
		// the static joint: no parent, rest identity, k = the axes change only, so its pose matrix is the identity
		j = gs->nskin;
		sk->parent[j] = -1;
		memset (sk->rest + j * 10, 0, 10 * sizeof(float));
		sk->rest[j * 10 + 6] = 1;
		sk->rest[j * 10 + 7] = sk->rest[j * 10 + 8] = sk->rest[j * 10 + 9] = 1;
		for (i = 0; i < 16; i++)
			sk->pre[j * 16 + i] = (i % 5) == 0 ? 1.0f : 0.0f;
		memcpy (sk->k + j * 16, skel_cinv, sizeof(skel_cinv));
	}
	for (j = 0; j < gs->nskin; j++)
		if (!Skin_Joint (gs, j))
			return 0;
	return Skin_JointOrder (gs);
}

//=============================================================================
// animation clips

// the keys of a track just read (comps floats per value, nout values): checked, rotations normalised
static int Skin_Keys (const gskin_t *gs, const char *clip, const rm_track_t *tr, int comps, int nout)
{
	int		k;

	for (k = 0; k < tr->count; k++)
		if (!(fabs (tr->times[k]) < 1e6f) || tr->times[k] < 0 || (k && tr->times[k] < tr->times[k - 1]))
			return Skin_Fail (gs, "animation %s: keyframe times are not increasing", clip);
	for (k = 0; k < nout * comps; k++)
		if (!(fabs (tr->vals[k]) < 1e7f))
			return Skin_Fail (gs, "animation %s: a keyframe value is not finite", clip);
	if (comps != 4)
		return 1;
	for (k = 0; k < nout; k++)
	{
		float	*q = tr->vals + k * 4, l;

		if (tr->interp == 2 && (k % 3) != 1)
			continue;			// tangents are not normalised
		l = (float)sqrt ((double)q[0] * q[0] + (double)q[1] * q[1] + (double)q[2] * q[2] + (double)q[3] * q[3]);
		if (!(l > 1e-6f))
			return Skin_Fail (gs, "animation %s: a rotation key is not a quaternion", clip);
		q[0] /= l; q[1] /= l; q[2] /= l; q[3] /= l;
	}
	return 1;
}

// the track a channel animates: 0 translation, 1 rotation, 2 scale; -1 another (not used)
static int Skin_ChannelPath (cgltf_animation_path_type t)
{
	switch (t)
	{
	case cgltf_animation_path_type_translation:
		return 0;
	case cgltf_animation_path_type_rotation:
		return 1;
	case cgltf_animation_path_type_scale:
		return 2;
	default:
		return -1;
	}
}

// one channel of clip cl: the track of its joint and path (the first channel for a joint and path wins); *nkeys counts the keys of all
static int Skin_Channel (gskin_t *gs, rm_clip_t *cl, const cgltf_animation_channel *ch, int *nkeys)
{
	const cgltf_animation_sampler	*sm = ch->sampler;
	rm_track_t						*tr, read;
	int								jn, path, comps, nk, nout, cubic;

	if (!ch->target_node || !sm || !sm->input || !sm->output)
		return 1;
	jn = Skel_JointIndex (gs->skin, ch->target_node);
	if (jn < 0)
		return 1;			// a channel of a node that is not a joint (or of another skin): not used
	path = Skin_ChannelPath (ch->target_path);
	if (path < 0)
		return 1;
	comps = path == 1 ? 4 : 3;
	cubic = sm->interpolation == cgltf_interpolation_type_cubic_spline;
	nk = (int)sm->input->count;
	if (sm->input->type != cgltf_type_scalar || nk < 1 || sm->output->type != (comps == 4 ? cgltf_type_vec4 : cgltf_type_vec3))
		return Skin_Fail (gs, "animation %s: a channel has the wrong accessor types", cl->name);
	nout = (int)sm->output->count;
	if (nout != (cubic ? 3 * nk : nk))
		return Skin_Fail (gs, "animation %s: a sampler's input and output counts disagree", cl->name);
	*nkeys += nk;
	if (*nkeys > SKEL_MAX_KEYS)
		return Skin_Fail (gs, "too many animation keys");
	tr = &cl->tracks[jn * 3 + path];
	if (tr->count)
		return 1;
	read.count = nk;
	read.interp = cubic ? 2 : (sm->interpolation == cgltf_interpolation_type_step ? 1 : 0);
	read.times = (float *)RM_AllocArray (gs->in.arena, nk, sizeof(float));
	read.vals = (float *)RM_AllocArray (gs->in.arena, (size_t)nout * comps, sizeof(float));
	if (cgltf_accessor_unpack_floats (sm->input, read.times, nk) != (cgltf_size)nk
		|| cgltf_accessor_unpack_floats (sm->output, read.vals, (cgltf_size)nout * comps) != (cgltf_size)nout * comps)
		return Skin_Fail (gs, "animation %s: unreadable keyframes", cl->name);
	if (!Skin_Keys (gs, cl->name, &read, comps, nout))
		return 0;
	*tr = read;
	if (read.times[nk - 1] > cl->duration)
		cl->duration = read.times[nk - 1];
	return 1;
}

static int Skin_Clips (gskin_t *gs)
{
	rm_skel_t	*sk = gs->sk;
	cgltf_size	ci;
	int			i, nkeys = 0, nclips = 0;

	sk->clips = NULL;
	if (gs->in.data->animations_count > 0)
	{
		nclips = (int)gs->in.data->animations_count > RM_MAX_CLIPS ? RM_MAX_CLIPS : (int)gs->in.data->animations_count;
		sk->clips = (rm_clip_t *)RM_AllocArray (gs->in.arena, nclips, sizeof(rm_clip_t));
	}
	sk->num_clips = nclips;
	for (i = 0; i < nclips; i++)
	{
		const cgltf_animation	*an = &gs->in.data->animations[i];
		rm_clip_t				*cl = &sk->clips[i];

		if (an->name && an->name[0])
			strncpy (cl->name, an->name, sizeof(cl->name) - 1);
		else
			_snprintf (cl->name, sizeof(cl->name) - 1, "clip%d", i);
		cl->tracks = (rm_track_t *)RM_AllocArray (gs->in.arena, (size_t)gs->nj * 3, sizeof(rm_track_t));
		for (ci = 0; ci < an->channels_count; ci++)
			if (!Skin_Channel (gs, cl, &an->channels[ci], &nkeys))
				return 0;
	}
	return 1;
}

//=============================================================================
// the frame mapping (of the first skinned node)

// mapping line i: frames of the original to a clip's times
static int Skin_Range (gskin_t *gs, int i)
{
	rm_skel_t				*sk = gs->sk;
	const skel_mapline_t	*m = &gs->maplines[i];
	rm_range_t				*r = &sk->ranges[i];
	int						c, f;

	for (c = 0; c < sk->num_clips; c++)
		if (!_stricmp (sk->clips[c].name, m->clip))
			break;
	if (c == sk->num_clips)
		return Skin_Fail (gs, "frame mapping names the clip '%s', which the file does not have", m->clip);
	if (m->first + m->count > gs->nf)
		return Skin_Fail (gs, "frame mapping: frames %i to %i, the original has %i", m->first, m->first + m->count - 1, gs->nf);
	r->first = m->first;
	r->count = m->count;
	r->clip = c;
	r->t0 = m->t0;
	r->t1 = m->t1;
	if (r->t0 > sk->clips[c].duration + 1e-3f || r->t1 > sk->clips[c].duration + 1e-3f)
		return Skin_Fail (gs, "frame mapping: '%s' ends at %.3f s, the clip is %.3f s long", m->clip, r->t0 > r->t1 ? r->t0 : r->t1, sk->clips[c].duration);
	for (f = m->first; f < m->first + m->count; f++)
	{
		if (sk->frame_range[f] >= 0)
			return Skin_Fail (gs, "frame mapping: frame %i is in two ranges", f);
		sk->frame_range[f] = i;
		sk->frame_t[f] = m->count > 1 ? m->t0 + (m->t1 - m->t0) * (f - m->first) / (m->count - 1) : m->t0;
	}
	return 1;
}

static int Skin_Mapping (gskin_t *gs)
{
	rm_skel_t	*sk = gs->sk;
	char		msg[160];
	int			have_text, i, f;

	gs->text = (char *)malloc (SKEL_MAX_TEXT + 1);
	gs->maplines = (skel_mapline_t *)malloc (SKEL_MAX_MAPLINES * sizeof(skel_mapline_t));
	if (!gs->text || !gs->maplines)
		return Skin_Fail (gs, "out of memory");
	have_text = Gltf_MappingText (gs->in.name, NULL, gs->text, SKEL_MAX_TEXT + 1, msg, sizeof(msg));
	if (have_text < 0)
		return Skin_Fail (gs, "%s", msg);
	if (!have_text && Skel_ExtrasText (&gs->node->extras, gs->text, SKEL_MAX_TEXT))
		have_text = 1;
	if (have_text && !Skel_ParseMapping (gs->text, gs->maplines, &gs->nmap, msg, sizeof(msg)))
		return Skin_Fail (gs, "%s", msg);
	if (!have_text && sk->num_clips > 0)
	{
		// no mapping: frame k plays the first clip at k / 10 s
		gs->nmap = 1;
		gs->maplines[0].first = 0;
		gs->maplines[0].count = gs->nf;
		strcpy (gs->maplines[0].clip, sk->clips[0].name);
		gs->maplines[0].t0 = 0;
		gs->maplines[0].t1 = (gs->nf - 1) * 0.1f;
	}
	for (f = 0; f < gs->nf; f++)
		sk->frame_range[f] = -1;
	if (gs->nmap > 0)
	{
		sk->num_ranges = gs->nmap;
		sk->ranges = (rm_range_t *)RM_AllocArray (gs->in.arena, gs->nmap, sizeof(rm_range_t));
	}
	for (i = 0; i < gs->nmap; i++)
		if (!Skin_Range (gs, i))
			return 0;
	return 1;
}

//=============================================================================
// what the CPU needs of the posed vertices: emitters (nearest vertex), bounds, normal indices

// frame f's bounds: the exact pose of the frame and the stretches of the clip up to its neighbours in the mapping (the cull box of a
// frame pair is the union of two such boxes, and the pose in between must lie in it)
static void Skin_FrameBounds (const gskin_t *gs, int f)
{
	const rm_skel_t	*sk = gs->sk;
	rm_frame_t		*fr = &gs->rm->frames[f];
	int				side;

	fr->mins[0] = fr->mins[1] = fr->mins[2] = 3.4e38f;
	fr->maxs[0] = fr->maxs[1] = fr->maxs[2] = -3.4e38f;
	Skel_MeshBounds (sk, gs->nfv, gs->fmats + (size_t)f * gs->nj * 12, fr->mins, fr->maxs);
	for (side = -1; side <= 1; side += 2)
	{
		int		g = f + side, nsub, s;
		float	t0, t1, dt, sub[RM_MAX_JOINTS * 12];

		if (g < 0 || g >= gs->nf || sk->frame_range[f] < 0 || sk->frame_range[g] != sk->frame_range[f])
			continue;
		t0 = sk->frame_t[f];
		t1 = sk->frame_t[g];
		dt = (float)fabs (t1 - t0);
		nsub = (int)ceil (dt * 30.0f);
		if (nsub < 1) nsub = 1;
		if (nsub > 8) nsub = 8;
		for (s = 1; s < nsub; s++)
		{
			RM_SkelPoseClip (sk, sk->ranges[sk->frame_range[f]].clip, t0 + (t1 - t0) * s / nsub, sub);
			Skel_MeshBounds (sk, gs->nfv, sub, fr->mins, fr->maxs);
		}
	}
	if (!(fr->mins[0] <= fr->maxs[0]))
		fr->mins[0] = fr->mins[1] = fr->mins[2] = fr->maxs[0] = fr->maxs[1] = fr->maxs[2] = 0;
}

// the table normal index of the vertices the CPU reads: the emitters' (effect direction) and vertices 0 and 3 (MD2 directional light)
static void Skin_NormalIndices (const gskin_t *gs)
{
	rmodel_t	*rm = gs->rm;
	int			nfv = gs->nfv, *need = (int *)calloc ((size_t)nfv, sizeof(int)), e, k, i, f;

	if (!need)
		return;
	if (nfv > 0) need[0] = 1;
	if (nfv > 3) need[3] = 1;
	for (e = 0; e < rm->num_emitters; e++)
		for (k = 0; k < (rm->emitters[e].kind == 1 ? 3 : 1); k++)
			if (rm->emitters[e].posevert[k] < nfv)
				need[rm->emitters[e].posevert[k]] = 1;
	for (i = 0; i < nfv; i++)
	{
		if (!need[i])
			continue;
		for (f = 0; f < gs->nf; f++)
		{
			float	p[3], n[3], l;

			RM_SkelSkinVert (&gs->sk->verts[i], gs->fmats + (size_t)f * gs->nj * 12, p, n);
			l = (float)sqrt ((double)n[0] * n[0] + (double)n[1] * n[1] + (double)n[2] * n[2]);
			if (l > 1e-6f)
			{
				n[0] /= l; n[1] /= l; n[2] /= l;
			}
			rm->vframes[(size_t)f * nfv + i].lightnormalindex = (byte)Gltf_NormalIndex (n);
		}
	}
	free (need);
}

static int Skin_Posed (gskin_t *gs)
{
	const rm_arena_t	*arena = gs->in.arena;
	const rmodel_t		*orig = gs->in.orig;
	rmodel_t			*rm = gs->rm;
	int					nf = gs->nf, nfv = gs->nfv, nj = gs->nj, need_fpos, f, i;

	need_fpos = orig->num_emitters > 0 || (!arena->sizing && orig->num_poseverts > 0);
	if (need_fpos || !arena->sizing)
	{
		gs->fmats = (float *)malloc ((size_t)nf * nj * 12 * sizeof(float));
		if (!gs->fmats)
			return Skin_Fail (gs, "out of memory");
		for (f = 0; f < nf; f++)
			RM_SkelPose (gs->sk, f, f, 0, 1, gs->fmats + (size_t)f * nj * 12);
	}
	if (need_fpos)
	{
		size_t	nbytes = (size_t)nf * nfv * 3 * sizeof(float);

		if (nbytes > (size_t)GLTF_MAX_BYTES)
			return Skin_Fail (gs, "model too large (%i frames x %i vertices)", nf, nfv);
		gs->tpos = (float *)malloc (nbytes);
		if (!gs->tpos)
			return Skin_Fail (gs, "out of memory");
		for (f = 0; f < nf; f++)
			for (i = 0; i < nfv; i++)
				RM_SkelSkinVert (&gs->sk->verts[i], gs->fmats + (size_t)f * nj * 12, gs->tpos + ((size_t)f * nfv + i) * 3, NULL);
		rm->fpos = gs->tpos;
		Gltf_FitShadowZ (rm, orig, nfv, arena->sizing);
		Gltf_AttachEmitters (gs->in.arena, rm, orig, gs->in.data, gs->node, gs->in.name, gs->in.verbose && !arena->sizing);
		rm->fpos = NULL;
	}
	else
		Gltf_AttachEmitters (gs->in.arena, rm, orig, gs->in.data, gs->node, gs->in.name, 0);		// no emitters, no shadow data to fit: only the copies
	if (arena->sizing)
		return 1;
	for (f = 0; f < nf; f++)
		Skin_FrameBounds (gs, f);
	Skin_NormalIndices (gs);
	return 1;
}

//=============================================================================

rmodel_t *Gltf_LoadSkinned (const gltf_load_t *in)
{
	gskin_t		gs;
	rmodel_t	*rm = NULL;

	memset (&gs, 0, sizeof(gs));
	gs.in = *in;
	gs.nf = in->orig->num_frames;
	gs.P = RM_PaletteSize ();
	gs.curpal = -1;
	gs.maxobj = -1;
	memset (gs.slot, 0xff, sizeof(gs.slot));
	if (Skin_Check (&gs) && Skin_Vertices (&gs) && Skin_Tangents (&gs) && Skin_Triangles (&gs) && Skin_Model (&gs) && Skin_Skeleton (&gs)
		&& Skin_Clips (&gs) && Skin_Mapping (&gs) && Skin_Posed (&gs))
	{
		rm = gs.rm;
		if (in->verbose && !in->arena->sizing)
			R_Printf (PRINT_DEVELOPER, "%s: skeletal glTF replacement: %i vertices (%i before palette splits), %i triangles, %i joints, %i clips, %i frame ranges, %i palette(s) of at most %i joints, %i emitters\n",
				in->name, gs.nfv, gs.ngv, gs.ntri, gs.nj, gs.sk->num_clips, gs.sk->num_ranges, gs.npal, gs.P, rm->num_emitters);
	}
	Skin_Free (&gs);
	return rm;
}
