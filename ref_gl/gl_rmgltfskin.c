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

// the tangents of a skeletal replacement, per mesh node, on the bind-pose vertices gv (Quake axes, converted back to glTF axes
// for MikkTSpace: the axes change is an exact permutation with one sign). A static node's TANGENT is turned by its bind transform like its
// positions (w flips with a negative determinant); a skinned node's vertices are in the mesh's space (glTF 2.0 3.7.3.2). Split copies are
// appended to gv (*gv, *ngv grow); pcorner[part]: the gv vertex of every triangle corner. 1 ok, else 0 (err filled).
static int Gltf_SkinTangents (const char *name, const cgltf_node *const *dnl, int ndn, const float *pbind, skel_gvert_t **gv_io, int *ngv_io,
	int ***pcorner_out, int *gen_out, rm_error_t *err)
{
	skel_gvert_t	*gv = *gv_io;
	int				ngv = *ngv_io, nparts = 0, part = 0, pb = 0, d, k, v;
	int				**pcorner;
	char			msg[200];

	*gen_out = 0;
	for (d = 0; d < ndn; d++)
		nparts += (int)dnl[d]->mesh->primitives_count;
	pcorner = (int **)calloc ((size_t)nparts + 1, sizeof(int *));
	*pcorner_out = NULL;
	if (!pcorner)
		goto nomem;
	for (d = 0; d < ndn; d++)
	{
		const cgltf_mesh	*mesh = dnl[d]->mesh;
		int					g0 = pb, nd = 0, ntri = 0, t, nx, part0 = part;
		float				*pos = NULL, *nrm = NULL, *uv = NULL, *given = NULL, *vt = NULL;
		int					*tris = NULL, *corner = NULL, *src = NULL;
		cgltf_size			ci;
		const float			*B = dnl[d]->skin ? NULL : pbind + d * 16;
		double				bdet = 1;

		if (B)
			bdet = (double)B[0] * (B[5] * B[10] - B[9] * B[6]) - (double)B[4] * (B[1] * B[10] - B[9] * B[2]) + (double)B[8] * (B[1] * B[6] - B[5] * B[2]);
		for (ci = 0; ci < mesh->primitives_count; ci++)
		{
			const cgltf_primitive	*p = &mesh->primitives[ci];
			cgltf_size				count = p->indices ? p->indices->count : cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count;

			nd += (int)cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count;
			ntri += (int)(count / 3);
		}
		pos = (float *)malloc ((size_t)(nd + 1) * 3 * sizeof(float));
		nrm = (float *)malloc ((size_t)(nd + 1) * 3 * sizeof(float));
		uv = (float *)malloc ((size_t)(nd + 1) * 2 * sizeof(float));
		given = (float *)calloc ((size_t)(nd + 1) * 4, sizeof(float));
		tris = (int *)malloc (((size_t)ntri * 3 + 1) * sizeof(int));
		corner = (int *)malloc (((size_t)ntri * 3 + 1) * sizeof(int));
		if (!pos || !nrm || !uv || !given || !tris || !corner)
		{
			free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
			goto nomem;
		}
		for (v = 0; v < nd; v++)
		{
			const skel_gvert_t	*g = &gv[g0 + v];

			// Quake (x, y, z) -> glTF (x, z, -y): exact
			pos[v * 3] = g->pos[0]; pos[v * 3 + 1] = g->pos[2]; pos[v * 3 + 2] = -g->pos[1];
			nrm[v * 3] = g->nrm[0]; nrm[v * 3 + 1] = g->nrm[2]; nrm[v * 3 + 2] = -g->nrm[1];
			uv[v * 2] = g->st[0]; uv[v * 2 + 1] = g->st[1];
		}
		// the file's TANGENT, primitive by primitive
		t = 0;
		for (ci = 0, k = 0; ci < mesh->primitives_count; ci++)
		{
			const cgltf_primitive	*p = &mesh->primitives[ci];
			const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
			const cgltf_accessor	*tg = cgltf_find_accessor (p, cgltf_attribute_type_tangent, 0);
			cgltf_size				count = p->indices ? p->indices->count : pa->count, q;

			if (tg)
			{
				if (!Gltf_TangentAttrOk (tg, pa, msg, sizeof(msg)))
					goto bad;
				for (v = 0; v < (int)pa->count; v++)
				{
					float	*o = given + (k + v) * 4, tt[3];

					cgltf_accessor_read_float (tg, v, o, 4);
					if (!Gltf_TangentValueOk (o, g0 + k + v, msg, sizeof(msg)))
						goto bad;
					if (B)
					{
						int		r;

						for (r = 0; r < 3; r++)
							tt[r] = B[r] * o[0] + B[4 + r] * o[1] + B[8 + r] * o[2];
						VectorCopy (tt, o);
						if (bdet < 0)
							o[3] = -o[3];
					}
				}
			}
			for (q = 0; q + 2 < count; q += 3, t++)
				for (v = 0; v < 3; v++)
				{
					cgltf_size	ix = p->indices ? cgltf_accessor_read_index (p->indices, q + v) : q + v;

					tris[t * 3 + v] = k + (int)(ix < pa->count ? ix : 0);
				}
			k += (int)pa->count;
		}
		for (v = 0; v < nd; v++)
			if (given[v * 4 + 3] == 0)
				*gen_out = 1;
		nx = Gltf_NodeTangents (pos, nrm, uv, given, nd, tris, ntri, &vt, &src, corner, msg, sizeof(msg));
		if (nx < 0)
			goto bad;
		if (nx)
		{
			// the copies go after every vertex of the model (gv's numbering of the file's vertices is kept)
			skel_gvert_t	*g2 = (skel_gvert_t *)realloc (gv, ((size_t)ngv + nx + 1) * sizeof(skel_gvert_t));

			if (!g2)
			{
				free (vt); free (src);
				free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
				goto nomem;
			}
			gv = g2;
			for (v = 0; v < nx; v++)
			{
				gv[ngv + v] = gv[g0 + src[nd + v]];
				memcpy (gv[ngv + v].tan, vt + (nd + v) * 4, 4 * sizeof(float));
			}
		}
		for (v = 0; v < nd; v++)
			memcpy (gv[g0 + v].tan, vt + v * 4, 4 * sizeof(float));
		t = 0;
		for (ci = 0, part = part0; ci < mesh->primitives_count; ci++, part++)
		{
			const cgltf_primitive	*p = &mesh->primitives[ci];
			cgltf_size				count = p->indices ? p->indices->count : cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count, q;

			pcorner[part] = (int *)malloc (((size_t)count + 1) * sizeof(int));
			if (!pcorner[part])
			{
				free (vt); free (src);
				free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
				goto nomem;
			}
			for (q = 0; q + 2 < count; q += 3, t++)
				for (v = 0; v < 3; v++)
				{
					int		c = corner[t * 3 + v];

					pcorner[part][q + v] = c < nd ? g0 + c : ngv + (c - nd);
				}
		}
		ngv += nx;
		pb += nd;
		free (vt); free (src);
		free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
		continue;
bad:
		free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
		Gltf_Fail (err, name, "node '%s': %s", dnl[d]->name ? dnl[d]->name : "(unnamed)", msg);
		goto fail;
	}
	// glTF axes -> Quake axes (the node transforms are in the vertices already)
	for (v = 0; v < ngv; v++)
	{
		float	q[4];

		Gltf_TangentToQuake (gv[v].tan, NULL, 0, q);
		memcpy (gv[v].tan, q, sizeof(q));
	}
	*gv_io = gv;
	*ngv_io = ngv;
	*pcorner_out = pcorner;
	return 1;

nomem:
	Gltf_Fail (err, name, "out of memory (tangents)");
fail:
	*gv_io = gv;
	Gltf_FreeCorners (pcorner, nparts);
	return 0;
}

rmodel_t *Gltf_LoadSkinned (rm_arena_t *arena, const char *name, const rmodel_t *orig, const cgltf_data *data, const cgltf_node *const *dnl, int ndn,
	const byte *glb, int len, int verbose, rm_error_t *err)
{
	int					badn = 0, zuv = 0;
	char				badmsg[96] = "";
	const cgltf_node	*node = NULL;
	const cgltf_skin	*skin;
	const cgltf_mesh	*mesh;
	int					d, nskin, has_static_free = 0, nparts = 0, *pjoint = NULL;
	float				*pbind = NULL;			// per drawn node: the static bind transform (Gltf_StaticBind), unused for skinned nodes
	rmodel_t			*rm = NULL;
	rm_skel_t			*sk = NULL;
	skel_gvert_t		*gv = NULL;
	rm_skinvert_t		*fv = NULL;
	int					*fsrc = NULL, *vmap = NULL;
	unsigned short		*indexes = NULL;
	rm_mesh_t			*meshes = NULL;
	unsigned char		*palj = NULL;
	int					*palfirst = NULL, *palcount = NULL;
	float				*fmats = NULL, *tpos = NULL;
	skel_mapline_t		*maplines = NULL;
	char				*text = NULL;
	int					nj, nf = orig->num_frames, ngv = 0, nfv = 0, nfvcap = 0, nidx = 0, nmesh = 0, ntri = 0, npal = 0, palcap = 0, pjn = 0;
	int					P = RM_PaletteSize (), curcount = 0, curpal = -1, slot[256], maxobj = -1, nmap = 0;
	int					i, j, k, f, flip, have_flag, flag_value, need_fpos;
	cgltf_size			ci;
	char				msg[160];
	size_t				total_idx = 0;
	int					need_tan = 0, tan_gen = 0, ngv0 = 0, nparts_all = 0, **pcs = NULL;	// tangents

#define SK_FAIL(...)	do { Gltf_Fail (err, name, __VA_ARGS__); goto fail; } while (0)

	memset (slot, 0xff, sizeof(slot));
	for (d = 0; d < ndn; d++)
		if (dnl[d]->skin && !node)
			node = dnl[d];
	if (!node)
		SK_FAIL ("no skinned node");
	skin = node->skin;
	nskin = (int)skin->joints_count;
	pjoint = (int *)calloc (ndn, sizeof(int));
	pbind = (float *)calloc ((size_t)ndn * 16, sizeof(float));
	if (!pjoint || !pbind)
		SK_FAIL ("out of memory");
	for (d = 0; d < ndn; d++)
	{
		const cgltf_node	*n = dnl[d];

		nparts += (int)n->mesh->primitives_count;
		if (n->skin && n->skin != skin)
			SK_FAIL ("mesh nodes '%s' and '%s' use different skins: one skeleton per model", node->name ? node->name : "(unnamed)", n->name ? n->name : "(unnamed)");
		if (!n->skin)
		{
			if (!Gltf_StaticBind (skin, n, nskin, pbind + d * 16, &pjoint[d]))
				SK_FAIL ("static mesh node '%s': its joint's transform cannot be inverted", n->name ? n->name : "(unnamed)");
			if (pjoint[d] == nskin)
				has_static_free = 1;
		}
	}
	nj = nskin + has_static_free;		// one more joint (identity in every pose) for static nodes under no joint
	if (nskin < 1 || nj > RM_MAX_JOINTS)
		SK_FAIL ("the skin has %i joints (1 to %i supported%s)", nskin, RM_MAX_JOINTS, has_static_free ? ", one used by the static mesh nodes" : "");
	if (!skin->inverse_bind_matrices || skin->inverse_bind_matrices->type != cgltf_type_mat4 || (int)skin->inverse_bind_matrices->count < nskin)
		SK_FAIL ("the skin has no inverse bind matrices (export the armature with its bind pose; identity binds are not supported)");
	if (nf > RM_MAX_FRAMES || nf < 1)
		SK_FAIL ("bad frame count %i", nf);
	for (d = 0; d < ndn; d++)
		if (dnl[d]->mesh->primitives_count == 0)
			SK_FAIL ("node '%s': mesh without primitives", dnl[d]->name ? dnl[d]->name : "(unnamed)");

	// ---- vertices of all primitives (bind pose, Quake axes), triangles ----
	for (d = 0; d < ndn; d++)
	for (mesh = dnl[d]->mesh, ci = 0; ci < mesh->primitives_count; ci++)
	{
		const cgltf_primitive	*p = &mesh->primitives[ci];
		const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
		const cgltf_accessor	*na = cgltf_find_accessor (p, cgltf_attribute_type_normal, 0);
		const cgltf_accessor	*ta = Gltf_PrimUv (p);
		const cgltf_accessor	*ja = cgltf_find_accessor (p, cgltf_attribute_type_joints, 0);
		const cgltf_accessor	*wa = cgltf_find_accessor (p, cgltf_attribute_type_weights, 0);

		if (p->type != cgltf_primitive_type_triangles)
			SK_FAIL ("primitive %i is not a triangle list", (int)ci);
		if (p->has_draco_mesh_compression)
			SK_FAIL ("Draco compression is not supported");
		if (!pa || pa->type != cgltf_type_vec3)
			SK_FAIL ("primitive %i has no POSITION (vec3)", (int)ci);
		if (!na || na->type != cgltf_type_vec3)
			SK_FAIL ("primitive %i has no NORMAL (vec3)", (int)ci);
		if (ta && ta->type != cgltf_type_vec2)
			SK_FAIL ("primitive %i: its TEXCOORD set is not a vec2", (int)ci);
		if (!dnl[d]->skin)
		{
			// a static node
			if (ja || wa)
				SK_FAIL ("node '%s' has JOINTS_0 / WEIGHTS_0 but no skin: skin it, or remove the weights", dnl[d]->name ? dnl[d]->name : "(unnamed)");
			ja = wa = pa;		// (only the counts below)
		}
		else
		{
		if (!ja || !wa)
			SK_FAIL ("primitive %i of a skinned mesh has no JOINTS_0 / WEIGHTS_0", (int)ci);
		if (ja->type != cgltf_type_vec4 || wa->type != cgltf_type_vec4)
			SK_FAIL ("primitive %i: JOINTS_0 / WEIGHTS_0 are not vec4", (int)ci);
		if (ja->component_type != cgltf_component_type_r_8u && ja->component_type != cgltf_component_type_r_16u)
			SK_FAIL ("primitive %i: JOINTS_0 is not unsigned byte or short", (int)ci);
		}
		if (cgltf_find_accessor (p, cgltf_attribute_type_joints, 1) || cgltf_find_accessor (p, cgltf_attribute_type_weights, 1))
			SK_FAIL ("more than %i joint influences per vertex (JOINTS_1) are not supported", RM_MAX_INFLUENCE);
		if (p->targets_count > 0)
			SK_FAIL ("a skinned mesh with morph targets is not supported");
		if (pa->count != na->count || pa->count != ja->count || pa->count != wa->count || (ta && pa->count != ta->count))
			SK_FAIL ("primitive %i: attribute counts differ", (int)ci);
		if ((int64_t)ngv + (int64_t)pa->count > RM_MAX_POSEVERTS)
			SK_FAIL ("too many vertices (limit %i)", RM_MAX_POSEVERTS);
		ngv += (int)pa->count;
		total_idx += p->indices ? p->indices->count : pa->count;
	}
	gv = (skel_gvert_t *)calloc ((size_t)ngv + 1, sizeof(skel_gvert_t));
	indexes = (unsigned short *)malloc ((total_idx + 3) * sizeof(unsigned short));
	meshes = (rm_mesh_t *)calloc (total_idx / 3 + nparts + 2, sizeof(rm_mesh_t));		// a palette split starts a mesh in the middle of a primitive
	vmap = (int *)malloc (((size_t)ngv + 1) * sizeof(int));
	nfvcap = ngv + 16;
	fv = (rm_skinvert_t *)malloc ((size_t)nfvcap * sizeof(rm_skinvert_t));
	fsrc = (int *)malloc ((size_t)nfvcap * sizeof(int));
	if (!gv || !indexes || !meshes || !vmap || !fv || !fsrc)
		SK_FAIL ("out of memory");

	{
		int		base = 0;

		for (d = 0; d < ndn; d++)
		for (mesh = dnl[d]->mesh, ci = 0; ci < mesh->primitives_count; ci++)
		{
			const cgltf_primitive	*p = &mesh->primitives[ci];
			const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
			const cgltf_accessor	*na = cgltf_find_accessor (p, cgltf_attribute_type_normal, 0);
			const cgltf_accessor	*ta = Gltf_PrimUv (p);
			const cgltf_accessor	*ja = cgltf_find_accessor (p, cgltf_attribute_type_joints, 0);
			const cgltf_accessor	*wa = cgltf_find_accessor (p, cgltf_attribute_type_weights, 0);
			int						cnt = (int)pa->count, v;

			for (v = 0; v < cnt; v++)
			{
				skel_gvert_t	*g = &gv[base + v];
				float			gp[3], gn[3], q[3], l, w[4], sum = 0;
				cgltf_uint		jj[4];
				int				best = 0;

				if (!cgltf_accessor_read_float (pa, v, gp, 3) || !cgltf_accessor_read_float (na, v, gn, 3)
					|| (dnl[d]->skin && (!cgltf_accessor_read_uint (ja, v, jj, 4) || !cgltf_accessor_read_float (wa, v, w, 4))))
					SK_FAIL ("primitive %i: unreadable vertex data", (int)ci);
				Gltf_NoteNormal (gn, base + v, &badn, badmsg, sizeof(badmsg));
				if (!dnl[d]->skin)
				{
					// static node: its bind position and normal (Gltf_StaticBind), weight 1 on its joint
					const float	*B = pbind + d * 16;
					float		bp[3], bn[3], inv[16], nm[16];
					int			r;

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
					jj[0] = (cgltf_uint)pjoint[d];
					jj[1] = jj[2] = jj[3] = 0;
					w[0] = 1;
					w[1] = w[2] = w[3] = 0;
				}
				if (ta)
				{
					cgltf_accessor_read_float (ta, v, g->st, 2);
					if (!(fabs (g->st[0]) < GLTF_MAX_COORD && fabs (g->st[1]) < GLTF_MAX_COORD))
						g->st[0] = g->st[1] = 0;
				}
				Gltf_ToQuake (gp, q);
				if (!(fabs (q[0]) < GLTF_MAX_COORD && fabs (q[1]) < GLTF_MAX_COORD && fabs (q[2]) < GLTF_MAX_COORD))
					SK_FAIL ("a vertex position is not finite or out of range");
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
				for (k = 0; k < 4; k++)
				{
					if (jj[k] >= (cgltf_uint)(dnl[d]->skin ? nskin : nj))
						SK_FAIL ("vertex %i: joint index %u is outside the skin (%i joints)", base + v, (unsigned)jj[k], nskin);
					if (!(w[k] >= 0 && w[k] <= 1.0001f))
						SK_FAIL ("vertex %i: weight %g is not in 0..1", base + v, w[k]);
					sum += w[k];
				}
				if (!(sum > 0.99f && sum < 1.01f))
					SK_FAIL ("vertex %i: the weights sum to %g, not 1", base + v, sum);
				{
					int		q8[4], tot = 0;

					for (k = 0; k < 4; k++)
					{
						q8[k] = (int)(w[k] / sum * 255.0f + 0.5f);
						tot += q8[k];
						if (q8[k] > q8[best])
							best = k;
					}
					q8[best] += 255 - tot;		// the weights sum to 255 exactly
					if (q8[best] < 0 || q8[best] > 255)
						SK_FAIL ("vertex %i: weights cannot be quantised", base + v);
					for (k = 0; k < 4; k++)
					{
						g->w[k] = (byte)q8[k];
						g->gj[k] = q8[k] ? (byte)jj[k] : 0;
					}
				}
			}
			base += cnt;
		}
	}

	// tangents for a model whose materials have a normal map (split copies of vertices are appended to gv)
	need_tan = Gltf_NeedTangents (dnl, ndn);
	ngv0 = ngv;
	nparts_all = nparts;
	if (need_tan)
	{
		if (!Gltf_SkinTangents (name, dnl, ndn, pbind, &gv, &ngv, &pcs, &tan_gen, err))
			goto fail;
		if (ngv > RM_MAX_POSEVERTS || ngv > 65535)
			SK_FAIL ("%i vertices after the tangent split (%i added where the tangents of one vertex differ): the limit is %i", ngv, ngv - ngv0, RM_MAX_POSEVERTS < 65535 ? RM_MAX_POSEVERTS : 65535);
		int	*vm = (int *)realloc (vmap, ((size_t)ngv + 1) * sizeof(int));

		if (!vm)
			SK_FAIL ("out of memory");
		vmap = vm;
	}

	// triangles in file order; a new palette (and a new mesh) whenever the joints a triangle needs do not fit the current one
	{
		int		pbase = 0, part = 0;

		for (d = 0; d < ndn; d++)
		for (mesh = dnl[d]->mesh, ci = 0; ci < mesh->primitives_count; ci++)
		{
			const cgltf_primitive	*p = &mesh->primitives[ci];
			cgltf_size				count = p->indices ? p->indices->count : cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count;
			cgltf_size				t, vcount = cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count;
			int						obj = 0, mat = Gltf_PrimMaterial (data, p);

			have_flag = Gltf_KpBool (&dnl[d]->extras, GK_WINDING, &flag_value) > 0;
			flip = !(have_flag && !flag_value);			// (the node transform of a skinned mesh is ignored: glTF 2.0 3.7.3.2)

			Gltf_PrimSubobject (data, p, &obj);
			if (obj > maxobj)
				maxobj = obj;
			if (count % 3)
				count -= count % 3;
			for (t = 0; t < count; t += 3)
			{
				cgltf_size	ix[3];
				unsigned char	uj[12];
				int			nu = 0, add = 0, a;

				for (k = 0; k < 3; k++)
				{
					ix[k] = p->indices ? cgltf_accessor_read_index (p->indices, t + k) : t + k;
					if (ix[k] >= vcount)
						SK_FAIL ("index %u outside the vertex array", (unsigned)ix[k]);
				}
				zuv += Gltf_ZeroUvTri (p, ix);
				for (k = 0; k < 3; k++)
				{
					for (a = 0; a < 4; a++)
					{
						int		u;

						if (!gv[pbase + ix[k]].w[a])
							continue;
						for (u = 0; u < nu; u++)
							if (uj[u] == gv[pbase + ix[k]].gj[a])
								break;
						if (u == nu)
							uj[nu++] = gv[pbase + ix[k]].gj[a];
					}
				}
				for (a = 0; a < nu; a++)
					if (curpal < 0 || slot[uj[a]] < 0)
						add++;
				if (curpal < 0 || curcount + add > P)
				{
					// start a palette
					if (npal >= RM_MAX_PALETTES)
						SK_FAIL ("too many joint palettes (more than %i)", RM_MAX_PALETTES);
					if (npal == palcap)
					{
						palcap = palcap ? palcap * 2 : 8;
						int	*pf = (int *)realloc (palfirst, palcap * sizeof(int)), *pc;

						if (pf)
							palfirst = pf;
						pc = (int *)realloc (palcount, palcap * sizeof(int));
						if (pc)
							palcount = pc;
						if (!pf || !pc)
							SK_FAIL ("out of memory");
					}
					curpal = npal++;
					curcount = 0;
					palfirst[curpal] = pjn;
					palcount[curpal] = 0;
					for (a = 0; a < 256; a++)
						slot[a] = -1;
					memset (vmap, 0xff, ((size_t)ngv + 1) * sizeof(int));
				}
				for (a = 0; a < nu; a++)
					if (slot[uj[a]] < 0)
					{
						unsigned char	*pj = (unsigned char *)realloc (palj, (size_t)pjn + 1);

						if (!pj)
							SK_FAIL ("out of memory");
						palj = pj;
						palj[pjn++] = uj[a];
						slot[uj[a]] = curcount++;
					}
				palcount[curpal] = curcount;
				if (nmesh == 0 || meshes[nmesh - 1].object != obj || meshes[nmesh - 1].material != mat || meshes[nmesh - 1].palette != curpal)
				{
					meshes[nmesh].object = obj;
					meshes[nmesh].first_index = nidx;
					meshes[nmesh].num_indexes = 0;
					meshes[nmesh].material = mat;
					meshes[nmesh].palette = curpal;
					nmesh++;
				}
				for (k = 0; k < 3; k++)
				{
					int		src = (pcs && pcs[part]) ? pcs[part][t + k] : pbase + (int)ix[k], id;		// (the corner's vertex after the tangent split)

					if (vmap[src] < 0)
					{
						rm_skinvert_t	*o;

						if (nfv >= RM_MAX_POSEVERTS)
							SK_FAIL ("too many vertices after splitting for palettes (limit %i)", RM_MAX_POSEVERTS);
						if (nfv == nfvcap)
						{
							nfvcap *= 2;
							rm_skinvert_t	*f2 = (rm_skinvert_t *)realloc (fv, (size_t)nfvcap * sizeof(rm_skinvert_t));
							int			*s2;

							if (f2)
								fv = f2;
							s2 = (int *)realloc (fsrc, (size_t)nfvcap * sizeof(int));
							if (s2)
								fsrc = s2;
							if (!f2 || !s2)
								SK_FAIL ("out of memory");
						}
						o = &fv[nfv];
						memset (o, 0, sizeof(*o));
						VectorCopy (gv[src].pos, o->pos);
						VectorCopy (gv[src].nrm, o->nrm);
						for (a = 0; a < 4; a++)
						{
							o->gj[a] = gv[src].gj[a];
							o->w[a] = gv[src].w[a];
							o->lj[a] = gv[src].w[a] ? (byte)slot[gv[src].gj[a]] : 0;
						}
						o->palette = curpal;
						fsrc[nfv] = src;
						vmap[src] = nfv++;
					}
					id = vmap[src];
					ix[k] = (cgltf_size)id;
				}
				if (nfv > 65535)
					SK_FAIL ("too many vertices (%i)", nfv);
				indexes[nidx++] = (unsigned short)ix[0];
				indexes[nidx++] = (unsigned short)ix[flip ? 2 : 1];
				indexes[nidx++] = (unsigned short)ix[flip ? 1 : 2];
				meshes[nmesh - 1].num_indexes += 3;
				ntri++;
			}
			pbase += (int)vcount;
			part++;
		}
	}
	if (ntri == 0)
		SK_FAIL ("no triangles");
	if (npal == 1)
	{
		// one palette: the vertices keep the file's numbering (what "vertex 3" or an emitter's vertex means does not depend on triangle order);
		// vertices no triangle uses come along, with the influences whose joint is not in the palette dropped (they are never drawn)
		rm_skinvert_t	*fv2 = (rm_skinvert_t *)calloc ((size_t)ngv + 1, sizeof(rm_skinvert_t));

		if (!fv2)
			SK_FAIL ("out of memory");
		for (i = 0; i < ngv; i++)
		{
			rm_skinvert_t	*o = &fv2[i];

			VectorCopy (gv[i].pos, o->pos);
			VectorCopy (gv[i].nrm, o->nrm);
			for (k = 0; k < 4; k++)
				if (gv[i].w[k] && slot[gv[i].gj[k]] >= 0)
				{
					o->gj[k] = gv[i].gj[k];
					o->w[k] = gv[i].w[k];
					o->lj[k] = (byte)slot[gv[i].gj[k]];
				}
			o->palette = 0;
		}
		for (i = 0; i < nidx; i++)
			indexes[i] = (unsigned short)fsrc[indexes[i]];
		for (i = 0; i < ngv; i++)
			fsrc[i] = i;
		free (fv);
		fv = fv2;
		nfv = ngv;
	}

	// ---- the model ----
	rm = (rmodel_t *)RM_Alloc (arena, sizeof(rmodel_t));
	Gltf_CopyOriginal (arena, rm, orig);
	rm->gltf = 1;
	rm->num_gltf_frames = nf;
	rm->num_frames = nf;
	rm->num_poseverts = nfv;
	rm->num_verts = nfv;
	rm->verts = (rm_vert_t *)RM_AllocArray (arena, nfv, sizeof(rm_vert_t));
	rm->frames = (rm_frame_t *)RM_AllocArray (arena, nf, sizeof(rm_frame_t));
	if ((double)nf * nfv * sizeof(dtrivertx_t) > (double)GLTF_MAX_BYTES)
		SK_FAIL ("model too large (%i frames x %i vertices)", nf, nfv);
	rm->vframes = (dtrivertx_t *)RM_AllocArray (arena, (size_t)nf * nfv, sizeof(dtrivertx_t));
	for (i = 0; i < nfv; i++)
	{
		rm->verts[i].st[0] = gv[fsrc[i]].st[0];
		rm->verts[i].st[1] = gv[fsrc[i]].st[1];
		rm->verts[i].posevert = (unsigned short)i;
		rm->verts[i].shadow_z = (byte)(i % 10);
	}
	if (need_tan)
	{
		// one static set, the bind pose (the vertex shader skins it with the normal's matrix)
		rm->tan_frames = 1;
		rm->ftan = (float *)RM_AllocArray (arena, (size_t)nfv * 4, sizeof(float));
		for (i = 0; i < nfv; i++)
			memcpy (rm->ftan + (size_t)i * 4, gv[fsrc[i]].tan, 4 * sizeof(float));
		rm->tan_generated = tan_gen;
		rm->tan_split = ngv - ngv0;
	}
	for (f = 0; f < nf; f++)
	{
		rm_frame_t	*fr = &rm->frames[f];

		fr->scale[0] = fr->scale[1] = fr->scale[2] = 1;
	}

	rm->num_tris = ntri;
	rm->maxobj = maxobj;
	rm->num_indexes = nidx;
	rm->indexes = (unsigned short *)RM_AllocArray (arena, nidx, sizeof(unsigned short));
	memcpy (rm->indexes, indexes, (size_t)nidx * sizeof(unsigned short));
	rm->num_meshes = nmesh;
	rm->meshes = (rm_mesh_t *)RM_AllocArray (arena, nmesh, sizeof(rm_mesh_t));
	memcpy (rm->meshes, meshes, (size_t)nmesh * sizeof(rm_mesh_t));
	rm->report.groups = nparts;
	rm->report.maxobj = maxobj;
	rm->smooth = 1;			// real normals: skinned in the shader, the table lighting does not apply
	rm->bad_normals = badn;
	strcpy (rm->bad_normal_msg, badmsg);
	rm->zero_uv_tris = zuv;
	Gltf_Materials (arena, rm, data, glb, len);		// (skeletal replacements carry materials too: the base-colour image for skin = embedded, the specular term)

	// ---- the skeleton ----
	sk = (rm_skel_t *)RM_Alloc (arena, sizeof(rm_skel_t));
	rm->skel = sk;
	sk->num_joints = nj;
	sk->parent = (int *)RM_AllocArray (arena, nj, sizeof(int));
	sk->order = (int *)RM_AllocArray (arena, nj, sizeof(int));
	sk->pre = (float *)RM_AllocArray (arena, (size_t)nj * 16, sizeof(float));
	sk->rest = (float *)RM_AllocArray (arena, (size_t)nj * 10, sizeof(float));
	sk->k = (float *)RM_AllocArray (arena, (size_t)nj * 16, sizeof(float));
	sk->verts = (rm_skinvert_t *)RM_AllocArray (arena, nfv, sizeof(rm_skinvert_t));
	memcpy (sk->verts, fv, (size_t)nfv * sizeof(rm_skinvert_t));
	sk->max_palette = P;
	sk->num_palettes = npal;
	sk->pal_first = (int *)RM_AllocArray (arena, npal, sizeof(int));
	sk->pal_count = (int *)RM_AllocArray (arena, npal, sizeof(int));
	sk->pal_joints = (unsigned char *)RM_Alloc (arena, (size_t)pjn);
	memcpy (sk->pal_first, palfirst, (size_t)npal * sizeof(int));
	memcpy (sk->pal_count, palcount, (size_t)npal * sizeof(int));
	memcpy (sk->pal_joints, palj, (size_t)pjn);
	sk->frame_range = (int *)RM_AllocArray (arena, nf, sizeof(int));
	sk->frame_t = (float *)RM_AllocArray (arena, nf, sizeof(float));

	if (has_static_free)
	{
		// the static joint: no parent, rest identity, k = the axes change only, so its pose matrix is the identity
		j = nskin;
		sk->parent[j] = -1;
		memset (sk->rest + j * 10, 0, 10 * sizeof(float));
		sk->rest[j * 10 + 6] = 1;
		sk->rest[j * 10 + 7] = sk->rest[j * 10 + 8] = sk->rest[j * 10 + 9] = 1;
		for (i = 0; i < 16; i++)
			sk->pre[j * 16 + i] = (i % 5) == 0 ? 1.0f : 0.0f;
		memcpy (sk->k + j * 16, skel_cinv, sizeof(skel_cinv));
	}
	for (j = 0; j < nskin; j++)
	{
		const cgltf_node	*jn = skin->joints[j];
		const cgltf_node	*a;
		float				ibm[16], pre[16], loc[16];
		int					depth = 0;

		if (jn->has_matrix)
			SK_FAIL ("joint %i (%s) is placed by a matrix (use translation / rotation / scale)", j, jn->name ? jn->name : "unnamed");
		if (!cgltf_accessor_read_float (skin->inverse_bind_matrices, j, ibm, 16))
			SK_FAIL ("unreadable inverse bind matrix %i", j);
		for (i = 0; i < 16; i++)
			if (!(fabs (ibm[i]) < 1e7f))
				SK_FAIL ("inverse bind matrix %i is not finite", j);
		RM_Mat4Mul (ibm, skel_cinv, sk->k + j * 16);
		sk->rest[j * 10 + 0] = jn->has_translation ? jn->translation[0] : 0;
		sk->rest[j * 10 + 1] = jn->has_translation ? jn->translation[1] : 0;
		sk->rest[j * 10 + 2] = jn->has_translation ? jn->translation[2] : 0;
		sk->rest[j * 10 + 3] = jn->has_rotation ? jn->rotation[0] : 0;
		sk->rest[j * 10 + 4] = jn->has_rotation ? jn->rotation[1] : 0;
		sk->rest[j * 10 + 5] = jn->has_rotation ? jn->rotation[2] : 0;
		sk->rest[j * 10 + 6] = jn->has_rotation ? jn->rotation[3] : 1;
		sk->rest[j * 10 + 7] = jn->has_scale ? jn->scale[0] : 1;
		sk->rest[j * 10 + 8] = jn->has_scale ? jn->scale[1] : 1;
		sk->rest[j * 10 + 9] = jn->has_scale ? jn->scale[2] : 1;
		{
			float	*q = sk->rest + j * 10 + 3;
			float	l = (float)sqrt ((double)q[0] * q[0] + (double)q[1] * q[1] + (double)q[2] * q[2] + (double)q[3] * q[3]);

			if (!(l > 1e-6f && l < 1e6f))
				SK_FAIL ("joint %i has a rotation that is not a quaternion", j);
			q[0] /= l; q[1] /= l; q[2] /= l; q[3] /= l;
		}
		// nearest joint ancestor, and the product of the plain nodes in between (outermost first)
		sk->parent[j] = -1;
		memcpy (pre, "\0\0\0\0", 0);
		for (i = 0; i < 16; i++)
			pre[i] = (i % 5) == 0 ? 1.0f : 0.0f;
		for (a = jn->parent; a && depth < 64; a = a->parent, depth++)
		{
			int		pj = Skel_JointIndex (skin, a);

			if (pj >= 0)
			{
				sk->parent[j] = pj;
				break;
			}
			cgltf_node_transform_local (a, loc);
			RM_Mat4Mul (loc, pre, pre);			// the node is outside what is already collected
		}
		if (depth >= 64)
			SK_FAIL ("joint %i: node hierarchy too deep", j);
		memcpy (sk->pre + j * 16, pre, sizeof(pre));
	}
	{
		// parents first: by depth in the joint tree
		int		*depth = (int *)calloc (nj, sizeof(int)), n = 0, d, any;

		if (!depth)
			SK_FAIL ("out of memory");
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
				SK_FAIL ("the joint hierarchy has a cycle");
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
	}

	// ---- animation clips ----
	{
		int		nkeys = 0;

		sk->clips = NULL;
		if (data->animations_count > 0)
		{
			sk->num_clips = (int)data->animations_count > RM_MAX_CLIPS ? RM_MAX_CLIPS : (int)data->animations_count;
			sk->clips = (rm_clip_t *)RM_AllocArray (arena, sk->num_clips, sizeof(rm_clip_t));
		}
		for (i = 0; i < sk->num_clips; i++)
		{
			const cgltf_animation	*an = &data->animations[i];
			rm_clip_t				*cl = &sk->clips[i];

			if (an->name && an->name[0])
				strncpy (cl->name, an->name, sizeof(cl->name) - 1);
			else
				_snprintf (cl->name, sizeof(cl->name) - 1, "clip%d", i);
			cl->tracks = (rm_track_t *)RM_AllocArray (arena, (size_t)nj * 3, sizeof(rm_track_t));
			for (ci = 0; ci < an->channels_count; ci++)
			{
				const cgltf_animation_channel	*ch = &an->channels[ci];
				const cgltf_animation_sampler	*sm = ch->sampler;
				int								jn, path, comps, nk, ncomp_out;
				rm_track_t						*tr;
				float							*times, *vals;
				int								cubic;

				if (!ch->target_node || !sm || !sm->input || !sm->output)
					continue;
				jn = Skel_JointIndex (skin, ch->target_node);
				if (jn < 0)
					continue;			// a channel of a node that is not a joint (or of another skin): not used
				if (ch->target_path == cgltf_animation_path_type_translation)
					path = 0;
				else if (ch->target_path == cgltf_animation_path_type_rotation)
					path = 1;
				else if (ch->target_path == cgltf_animation_path_type_scale)
					path = 2;
				else
					continue;
				comps = path == 1 ? 4 : 3;
				cubic = sm->interpolation == cgltf_interpolation_type_cubic_spline;
				nk = (int)sm->input->count;
				if (sm->input->type != cgltf_type_scalar || nk < 1 || sm->output->type != (comps == 4 ? cgltf_type_vec4 : cgltf_type_vec3))
					SK_FAIL ("animation %s: a channel has the wrong accessor types", cl->name);
				ncomp_out = (int)sm->output->count;
				if (ncomp_out != (cubic ? 3 * nk : nk))
					SK_FAIL ("animation %s: a sampler's input and output counts disagree", cl->name);
				nkeys += nk;
				if (nkeys > SKEL_MAX_KEYS)
					SK_FAIL ("too many animation keys");
				tr = &cl->tracks[jn * 3 + path];
				if (tr->count)
					continue;			// the first channel for a joint and path wins
				times = (float *)RM_AllocArray (arena, nk, sizeof(float));
				vals = (float *)RM_AllocArray (arena, (size_t)ncomp_out * comps, sizeof(float));
				if (cgltf_accessor_unpack_floats (sm->input, times, nk) != (cgltf_size)nk
					|| cgltf_accessor_unpack_floats (sm->output, vals, (cgltf_size)ncomp_out * comps) != (cgltf_size)ncomp_out * comps)
					SK_FAIL ("animation %s: unreadable keyframes", cl->name);
				for (k = 0; k < nk; k++)
					if (!(fabs (times[k]) < 1e6f) || times[k] < 0 || (k && times[k] < times[k - 1]))
						SK_FAIL ("animation %s: keyframe times are not increasing", cl->name);
				for (k = 0; k < ncomp_out * comps; k++)
					if (!(fabs (vals[k]) < 1e7f))
						SK_FAIL ("animation %s: a keyframe value is not finite", cl->name);
				if (path == 1)
					for (k = 0; k < ncomp_out; k++)
					{
						float	*q = vals + k * 4, l;

						if (cubic && (k % 3) != 1)
							continue;			// tangents are not normalised
						l = (float)sqrt ((double)q[0] * q[0] + (double)q[1] * q[1] + (double)q[2] * q[2] + (double)q[3] * q[3]);
						if (!(l > 1e-6f))
							SK_FAIL ("animation %s: a rotation key is not a quaternion", cl->name);
						q[0] /= l; q[1] /= l; q[2] /= l; q[3] /= l;
					}
				tr->count = nk;
				tr->interp = cubic ? 2 : (sm->interpolation == cgltf_interpolation_type_step ? 1 : 0);
				tr->times = times;
				tr->vals = vals;
				if (times[nk - 1] > cl->duration)
					cl->duration = times[nk - 1];
			}
		}
	}

	// ---- the frame mapping (of the first skinned node) ----
	text = (char *)malloc (SKEL_MAX_TEXT + 1);
	maplines = (skel_mapline_t *)malloc (SKEL_MAX_MAPLINES * sizeof(skel_mapline_t));
	if (!text || !maplines)
		SK_FAIL ("out of memory");
	text[0] = 0;
	{
		char	side[MAX_QPATH + 8];
		void	*buf = NULL;
		int		n = -1, have_text = 0, nl = (int)strlen (name);

		if (ri.FS_LoadFile && nl > 4 && nl + 8 < (int)sizeof(side))
		{
			memcpy (side, name, nl - 4);
			strcpy (side + nl - 4, ".frames");
			n = ri.FS_LoadFile (side, &buf);
			if (n > 0 && buf)
			{
				if (n > SKEL_MAX_TEXT)
				{
					ri.FS_FreeFile (buf);
					SK_FAIL ("%s is larger than %i bytes", side, SKEL_MAX_TEXT);
				}
				memcpy (text, buf, n);
				text[n] = 0;
				have_text = 1;
			}
			if (buf)
				ri.FS_FreeFile (buf);
		}
		if (!have_text && Skel_ExtrasText (&node->extras, text, SKEL_MAX_TEXT))
			have_text = 1;
		if (have_text && !Skel_ParseMapping (text, maplines, &nmap, msg, sizeof(msg)))
			SK_FAIL ("%s", msg);
		if (!have_text && sk->num_clips > 0)
		{
			// no mapping: frame k plays the first clip at k / 10 s
			nmap = 1;
			maplines[0].first = 0;
			maplines[0].count = nf;
			strcpy (maplines[0].clip, sk->clips[0].name);
			maplines[0].t0 = 0;
			maplines[0].t1 = (nf - 1) * 0.1f;
		}
	}
	for (f = 0; f < nf; f++)
		sk->frame_range[f] = -1;
	if (nmap > 0)
	{
		sk->num_ranges = nmap;
		sk->ranges = (rm_range_t *)RM_AllocArray (arena, nmap, sizeof(rm_range_t));
	}
	for (i = 0; i < nmap; i++)
	{
		const skel_mapline_t	*m = &maplines[i];
		rm_range_t				*r = &sk->ranges[i];
		int						c;

		for (c = 0; c < sk->num_clips; c++)
			if (!_stricmp (sk->clips[c].name, m->clip))
				break;
		if (c == sk->num_clips)
			SK_FAIL ("frame mapping names the clip '%s', which the file does not have", m->clip);
		if (m->first + m->count > nf)
			SK_FAIL ("frame mapping: frames %i to %i, the original has %i", m->first, m->first + m->count - 1, nf);
		r->first = m->first;
		r->count = m->count;
		r->clip = c;
		r->t0 = m->t0;
		r->t1 = m->t1;
		if (r->t0 > sk->clips[c].duration + 1e-3f || r->t1 > sk->clips[c].duration + 1e-3f)
			SK_FAIL ("frame mapping: '%s' ends at %.3f s, the clip is %.3f s long", m->clip, r->t0 > r->t1 ? r->t0 : r->t1, sk->clips[c].duration);
		for (f = m->first; f < m->first + m->count; f++)
		{
			if (sk->frame_range[f] >= 0)
				SK_FAIL ("frame mapping: frame %i is in two ranges", f);
			sk->frame_range[f] = i;
			sk->frame_t[f] = m->count > 1 ? m->t0 + (m->t1 - m->t0) * (f - m->first) / (m->count - 1) : m->t0;
		}
	}

	// ---- what the CPU needs of the posed vertices: emitters (nearest vertex), bounds, normal indices ----
	need_fpos = orig->num_emitters > 0 || (!arena->sizing && orig->num_poseverts > 0);
	if (need_fpos || !arena->sizing)
	{
		size_t	nm = (size_t)nf * nj * 12;

		fmats = (float *)malloc (nm * sizeof(float));
		if (!fmats)
			SK_FAIL ("out of memory");
		for (f = 0; f < nf; f++)
			RM_SkelPose (sk, f, f, 0, 1, fmats + (size_t)f * nj * 12);
	}
	if (need_fpos)
	{
		size_t	nbytes = (size_t)nf * nfv * 3 * sizeof(float);

		if (nbytes > (size_t)GLTF_MAX_BYTES)
			SK_FAIL ("model too large (%i frames x %i vertices)", nf, nfv);
		tpos = (float *)malloc (nbytes);
		if (!tpos)
			SK_FAIL ("out of memory");
		for (f = 0; f < nf; f++)
			for (i = 0; i < nfv; i++)
				RM_SkelSkinVert (&sk->verts[i], fmats + (size_t)f * nj * 12, tpos + ((size_t)f * nfv + i) * 3, NULL);
		rm->fpos = tpos;
		Gltf_FitShadowZ (rm, orig, nfv, arena->sizing);
		Gltf_AttachEmitters (arena, rm, orig, data, node, name, verbose && !arena->sizing);
		rm->fpos = NULL;
	}
	else
		Gltf_AttachEmitters (arena, rm, orig, data, node, name, 0);		// no emitters, no shadow data to fit: only the copies
	if (!arena->sizing)
	{
		// per frame bounds: the exact pose of the frame and the stretches of the clip up to its neighbours in the mapping (the cull
		// box of a frame pair is the union of two such boxes, and the pose in between must lie in it)
		for (f = 0; f < nf; f++)
		{
			rm_frame_t	*fr = &rm->frames[f];
			int			side;

			fr->mins[0] = fr->mins[1] = fr->mins[2] = 3.4e38f;
			fr->maxs[0] = fr->maxs[1] = fr->maxs[2] = -3.4e38f;
			Skel_MeshBounds (sk, nfv, fmats + (size_t)f * nj * 12, fr->mins, fr->maxs);
			for (side = -1; side <= 1; side += 2)
			{
				int		g = f + side;

				if (g < 0 || g >= nf || sk->frame_range[f] < 0 || sk->frame_range[g] != sk->frame_range[f])
					continue;
				{
					float	t0 = sk->frame_t[f], t1 = sk->frame_t[g], dt = (float)fabs (t1 - t0);
					int		nsub = (int)ceil (dt * 30.0f), s;
					float	sub[RM_MAX_JOINTS * 12];

					if (nsub < 1) nsub = 1;
					if (nsub > 8) nsub = 8;
					for (s = 1; s < nsub; s++)
					{
						RM_SkelPoseClip (sk, sk->ranges[sk->frame_range[f]].clip, t0 + (t1 - t0) * s / nsub, sub);
						Skel_MeshBounds (sk, nfv, sub, fr->mins, fr->maxs);
					}
				}
			}
			if (!(fr->mins[0] <= fr->maxs[0]))
				fr->mins[0] = fr->mins[1] = fr->mins[2] = fr->maxs[0] = fr->maxs[1] = fr->maxs[2] = 0;
		}
		// the table normal index of the vertices the CPU reads: the emitters' (effect direction) and vertices 0 and 3 (MD2 directional light)
		{
			int		*need = (int *)calloc ((size_t)nfv, sizeof(int)), e;

			if (need)
			{
				if (nfv > 0) need[0] = 1;
				if (nfv > 3) need[3] = 1;
				for (e = 0; e < rm->num_emitters; e++)
					for (k = 0; k < (rm->emitters[e].kind == 1 ? 3 : 1); k++)
						if (rm->emitters[e].posevert[k] < nfv)
							need[rm->emitters[e].posevert[k]] = 1;
				for (i = 0; i < nfv; i++)
					if (need[i])
						for (f = 0; f < nf; f++)
						{
							float	p[3], n[3], l;

							RM_SkelSkinVert (&sk->verts[i], fmats + (size_t)f * nj * 12, p, n);
							l = (float)sqrt ((double)n[0] * n[0] + (double)n[1] * n[1] + (double)n[2] * n[2]);
							if (l > 1e-6f)
							{
								n[0] /= l; n[1] /= l; n[2] /= l;
							}
							rm->vframes[(size_t)f * nfv + i].lightnormalindex = (byte)Gltf_NormalIndex (n);
						}
				free (need);
			}
		}
	}
	rm->report.dropped_emitters += 0;

	if (verbose && !arena->sizing)
		R_Printf (PRINT_DEVELOPER, "%s: skeletal glTF replacement: %i vertices (%i before palette splits), %i triangles, %i joints, %i clips, %i frame ranges, %i palette(s) of at most %i joints, %i emitters\n",
			name, nfv, ngv, ntri, nj, sk->num_clips, sk->num_ranges, npal, P, rm->num_emitters);

	free (gv); free (fv); free (fsrc); free (vmap); free (indexes); free (meshes); free (palj); free (palfirst); free (palcount);
	free (fmats); free (tpos); free (maplines); free (text); free (pjoint); free (pbind);
	Gltf_FreeCorners (pcs, nparts_all);
	return rm;

fail:
	free (gv); free (fv); free (fsrc); free (vmap); free (indexes); free (meshes); free (palj); free (palfirst); free (palcount);
	free (fmats); free (tpos); free (maplines); free (text); free (pjoint); free (pbind);
	Gltf_FreeCorners (pcs, nparts_all);
	return NULL;
#undef SK_FAIL
}
