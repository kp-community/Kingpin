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
 * gl_rmgltfmorph.c: the morph targets of a glTF replacement (gl_rmgltf.c): which convention a file uses and the weights of every game
 * frame, the node transforms, and the tangents of a model with a normal map.
 */
#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_rmodel.h"
#include "gl_rmshare.h"
#include "gl_rmgltf.h"

const cgltf_accessor *Gltf_TargetAttr (const cgltf_primitive *prim, int k, cgltf_attribute_type type)
{
	cgltf_size		i;

	for (i = 0; i < prim->targets[k].attributes_count; i++)
		if (prim->targets[k].attributes[i].type == type && prim->targets[k].attributes[i].index == 0)
			return prim->targets[k].attributes[i].data;
	return NULL;
}

// returns malloc'd floats (count * comps), or NULL
float *Gltf_Unpack (const cgltf_accessor *a, int comps)
{
	cgltf_size	n = a->count * comps;
	float		*f;

	if (n == 0)
		return NULL;
	f = (float *)malloc (n * sizeof(float));
	if (!f)
		return NULL;
	if (cgltf_accessor_unpack_floats (a, f, n) != n)
	{
		free (f);
		return NULL;
	}
	return f;
}

//=============================================================================
// morph targets driven by the `weights` animation. Which convention a morph file uses, and the weights of every game frame.
//
// "frames": game frame k = base + morph target k (what tools/models/mdx2gltf.py writes; the fast path, unchanged arithmetic).
// "animation": game frame k = base + sum of target i x weight i, the weights sampled from the node's `weights` channel at the frame's clip time
//   (glTF 2.0 3.7.2.2 / 3.11), the clip time from the frame mapping (X.frames or extras.kingpin.frames, the `range` lines; default: the
//   first clip with a weights channel at k / 10 s); a clip without a weights channel for the node, or a frame in no range, uses node.weights,
//   else mesh.weights, else zeros (3.7.4).
// Which one: extras.kingpin.morph on the mesh node says it; else a file without a weights channel is "frames"; else the weights animation is
// sampled at the game frames: when it gives exactly target k at frame k (one-hot, within 1e-4: mdx2gltf output, whose "frames" clip steps through
// the targets at 10 Hz) the two agree and "frames" is used; when the file has as many targets as the original has frames but the animation is
// not one target per frame, the file is ambiguous and rejected; otherwise "animation".

// MORPH_MAX_TEXT: gl_rmshare.h

void Gltf_FreeDeltas (float ***tdp, float ***tdn, int n)
{
	int		k;

	for (k = 0; k < n; k++)
	{
		if (*tdp)
			free ((*tdp)[k]);
		if (*tdn)
			free ((*tdn)[k]);
	}
	free (*tdp);
	free (*tdn);
	*tdp = *tdn = NULL;
}

// the weights of a channel at time t (clamped to the keys; LINEAR, STEP, CUBICSPLINE: glTF 2.0 Appendix C). 0 when the accessors do not fit (msg)
static int Gltf_SampleWeights (const cgltf_animation_sampler *sm, float t, int n, float *out, char *msg, int msgsize)
{
	int			nk = (int)sm->input->count, cubic = sm->interpolation == cgltf_interpolation_type_cubic_spline, per = cubic ? 3 : 1;
	int			k, a, b, i;
	float		ta, tb, u;
	float		*times, *vals;

	if (sm->input->type != cgltf_type_scalar || sm->output->type != cgltf_type_scalar || nk < 1 || n < 1
		|| sm->output->count % ((cgltf_size)per * n) || sm->output->count / per / n != (cgltf_size)nk)
	{
		_snprintf (msg, msgsize, "a weights animation does not fit the %i morph targets (keys and values disagree)", n);
		return 0;
	}
	times = (float *)malloc ((size_t)nk * sizeof(float));
	vals = (float *)malloc ((size_t)nk * per * n * sizeof(float));
	if (!times || !vals || cgltf_accessor_unpack_floats (sm->input, times, nk) != (cgltf_size)nk
		|| cgltf_accessor_unpack_floats (sm->output, vals, (cgltf_size)nk * per * n) != (cgltf_size)nk * per * n)
	{
		free (times); free (vals);
		_snprintf (msg, msgsize, "a weights animation is unreadable");
		return 0;
	}
	for (k = 0; k < nk; k++)
		if (!(times[k] >= 0 && times[k] < 1e6f) || (k && times[k] < times[k - 1]))
		{
			free (times); free (vals);
			_snprintf (msg, msgsize, "a weights animation's key times are not increasing");
			return 0;
		}
	for (k = 0; k < nk * per * n; k++)
		if (!(fabs (vals[k]) < 1e6f))
		{
			free (times); free (vals);
			_snprintf (msg, msgsize, "a weights animation has a value that is not finite");
			return 0;
		}
	// the key interval
	if (t <= times[0] || nk == 1)
		a = b = 0, u = 0;
	else if (t >= times[nk - 1])
		a = b = nk - 1, u = 0;
	else
	{
		for (a = 0; a + 1 < nk && times[a + 1] <= t; a++)
			;
		b = a + 1;
		ta = times[a];
		tb = times[b];
		u = tb > ta ? (t - ta) / (tb - ta) : 0;
	}
	for (i = 0; i < n; i++)
	{
		if (a == b || sm->interpolation == cgltf_interpolation_type_step)
			out[i] = vals[(a * per + (cubic ? 1 : 0)) * n + i];
		else if (cubic)
		{
			float	d = times[b] - times[a], u2 = u * u, u3 = u2 * u;
			float	p0 = vals[(a * 3 + 1) * n + i], m0 = vals[(a * 3 + 2) * n + i], p1 = vals[(b * 3 + 1) * n + i], m1 = vals[(b * 3) * n + i];

			out[i] = (2 * u3 - 3 * u2 + 1) * p0 + (u3 - 2 * u2 + u) * d * m0 + (-2 * u3 + 3 * u2) * p1 + (u3 - u2) * d * m1;
		}
		else
			out[i] = vals[a * n + i] + (vals[b * n + i] - vals[a * n + i]) * u;
	}
	free (times);
	free (vals);
	return 1;
}

// the plan for a morph node: *wout NULL = "frames" (target k is frame k); else [nf][nt] weights (malloc'd). nf: the frames the model must have.
// Returns 0 after Gltf_Fail.
int Gltf_MorphPlan (const char *name, const cgltf_data *data, const cgltf_node *node, int nf, int nt, float **wout, int *animated, rm_error_t *err)
{
	char			mode[32], msg[200];
	char			*text = NULL;
	skel_mapline_t	*lines = NULL;
	int				nlines = 0, have, f, i, k, first = -1, explicit = 0, agree;
	int				*fclip = NULL;
	float			*ft = NULL, *W = NULL, *dflt = NULL;
	const cgltf_mesh	*mesh = node->mesh;

#define MP_FAIL(...)	do { Gltf_Fail (err, name, __VA_ARGS__); goto fail; } while (0)

	*wout = NULL;
	*animated = 0;
	mode[0] = 0;
	if (Gltf_KpString (&node->extras, GK_MORPH, mode, sizeof(mode)) > 0)
		explicit = 1;
	for (i = 0; i < (int)data->animations_count; i++)
		if (Gltf_WeightsChannel (&data->animations[i], node))
		{
			first = i;
			break;
		}
	if (explicit && !strcmp (mode, "frames"))
		return 1;
	if (!explicit && first < 0)
		return 1;			// no weights animation: one target per frame
	if (nt < 1)
		MP_FAIL ("extras.kingpin.morph is \"animation\" but the mesh has no morph targets");
	if (first < 0)
		MP_FAIL ("extras.kingpin.morph is \"animation\" but no animation has a weights channel for node '%s'", node->name ? node->name : "(unnamed)");

	// the frame times
	text = (char *)malloc (MORPH_MAX_TEXT);
	lines = (skel_mapline_t *)malloc (SKEL_MAX_MAPLINES * sizeof(skel_mapline_t));
	fclip = (int *)malloc ((size_t)nf * sizeof(int));
	ft = (float *)malloc ((size_t)nf * sizeof(float));
	W = (float *)malloc ((size_t)nf * nt * sizeof(float));
	dflt = (float *)calloc ((size_t)nt, sizeof(float));
	if (!text || !lines || !fclip || !ft || !W || !dflt)
		MP_FAIL ("out of memory");
	have = Gltf_MappingText (name, node, text, MORPH_MAX_TEXT, msg, sizeof(msg));
	if (have < 0)
		MP_FAIL ("%s", msg);
	if (have && !Skel_ParseMapping (text, lines, &nlines, msg, sizeof(msg)))
		MP_FAIL ("%s", msg);
	for (f = 0; f < nf; f++)
	{
		fclip[f] = have ? -1 : first;
		ft[f] = have ? 0 : f * 0.1f;
	}
	for (i = 0; i < nlines; i++)
	{
		const skel_mapline_t	*m = &lines[i];
		int						c;
		float					dur = 0;

		for (c = 0; c < (int)data->animations_count; c++)
		{
			char	cn[32];

			if (data->animations[c].name && data->animations[c].name[0])
				strncpy (cn, data->animations[c].name, sizeof(cn) - 1), cn[sizeof(cn) - 1] = 0;
			else
				_snprintf (cn, sizeof(cn) - 1, "clip%d", c), cn[sizeof(cn) - 1] = 0;
			if (!_stricmp (cn, m->clip))
				break;
		}
		if (c == (int)data->animations_count)
			MP_FAIL ("frame mapping names the clip '%s', which the file does not have", m->clip);
		if (m->first + m->count > nf)
			MP_FAIL ("frame mapping: frames %i to %i, the original has %i", m->first, m->first + m->count - 1, nf);
		{
			cgltf_size	ci;

			for (ci = 0; ci < data->animations[c].channels_count; ci++)
			{
				const cgltf_animation_sampler	*sm = data->animations[c].channels[ci].sampler;

				if (sm && sm->input && sm->input->count > 0)
				{
					float	last = 0;

					cgltf_accessor_read_float (sm->input, sm->input->count - 1, &last, 1);
					if (last > dur)
						dur = last;
				}
			}
		}
		if (m->t0 > dur + 1e-3f || m->t1 > dur + 1e-3f)
			MP_FAIL ("frame mapping: '%s' ends at %.3f s, the clip is %.3f s long", m->clip, m->t0 > m->t1 ? m->t0 : m->t1, dur);
		for (f = m->first; f < m->first + m->count; f++)
		{
			if (fclip[f] >= 0 && have)
				MP_FAIL ("frame mapping: frame %i is in two ranges", f);
			fclip[f] = c;
			ft[f] = m->count > 1 ? m->t0 + (m->t1 - m->t0) * (f - m->first) / (m->count - 1) : m->t0;
		}
	}

	// the default weights (glTF 2.0 3.7.4: node.weights, else mesh.weights, else zeros)
	if (node->weights_count == (cgltf_size)nt)
		for (k = 0; k < nt; k++)
			dflt[k] = node->weights[k];
	else if (mesh->weights_count == (cgltf_size)nt)
		for (k = 0; k < nt; k++)
			dflt[k] = mesh->weights[k];

	agree = nt == nf;
	for (f = 0; f < nf; f++)
	{
		const cgltf_animation_channel	*ch = fclip[f] >= 0 ? Gltf_WeightsChannel (&data->animations[fclip[f]], node) : NULL;
		float							*w = W + (size_t)f * nt;

		if (ch)
		{
			if (!Gltf_SampleWeights (ch->sampler, ft[f], nt, w, msg, sizeof(msg)))
				MP_FAIL ("%s", msg);
		}
		else
			memcpy (w, dflt, (size_t)nt * sizeof(float));
		for (k = 0; k < nt && agree; k++)
			if (fabs (w[k] - (k == f ? 1.0f : 0.0f)) > 1e-4f)
				agree = 0;
	}
	if (!explicit)
	{
		if (agree)
			goto frames;		// the animation steps through the targets one per frame: the two conventions agree
		if (nt == nf)
			MP_FAIL ("the mesh has %i morph targets and the original %i frames, and its weights animation is not one target per frame: set extras.kingpin.morph to \"frames\" (target k is frame k) or \"animation\" (the weights animation is sampled)", nt, nf);
	}
	*wout = W;
	*animated = 1;
	W = NULL;
frames:
	free (text); free (lines); free (fclip); free (ft); free (W); free (dflt);
	return 1;
fail:
	free (text); free (lines); free (fclip); free (ft); free (W); free (dflt);
	return 0;
#undef MP_FAIL
}

// the node's world matrix, normal matrix and winding (glTF 2.0 3.7.4: a negative determinant reverses the winding)
void Gltf_NodeXform (const cgltf_node *node, gmorph_t *P)
{
	float	*M = P->M, *M3 = P->M3, *N3 = P->N3;
	int		i, j, have_flag, flag_value = 0;
	double	det;

	cgltf_node_transform_world (node, M);
	P->identity = 1;
	for (i = 0; i < 16; i++)
		if (M[i] != ((i % 5) == 0 ? 1.0f : 0.0f))
			P->identity = 0;
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			M3[i * 3 + j] = M[j * 4 + i];		// M3[row][col], from column-major
	// the normal matrix is the inverse transpose of the linear part: it differs from M3 when the node scale is not uniform.
	// cofactor / determinant; a singular matrix keeps M3 (the geometry has collapsed anyway)
	det = (double)M3[0] * (M3[4] * M3[8] - M3[5] * M3[7]) - (double)M3[1] * (M3[3] * M3[8] - M3[5] * M3[6]) + (double)M3[2] * (M3[3] * M3[7] - M3[4] * M3[6]);
	if (fabs (det) > 1e-20)
	{
		N3[0] = (float)((M3[4] * M3[8] - M3[5] * M3[7]) / det);
		N3[1] = (float)(-(M3[3] * M3[8] - M3[5] * M3[6]) / det);
		N3[2] = (float)((M3[3] * M3[7] - M3[4] * M3[6]) / det);
		N3[3] = (float)(-(M3[1] * M3[8] - M3[2] * M3[7]) / det);
		N3[4] = (float)((M3[0] * M3[8] - M3[2] * M3[6]) / det);
		N3[5] = (float)(-(M3[0] * M3[7] - M3[1] * M3[6]) / det);
		N3[6] = (float)((M3[1] * M3[5] - M3[2] * M3[4]) / det);
		N3[7] = (float)(-(M3[0] * M3[5] - M3[2] * M3[3]) / det);
		N3[8] = (float)((M3[0] * M3[4] - M3[1] * M3[3]) / det);
	}
	else
		memcpy (N3, M3, sizeof(P->N3));
	have_flag = Gltf_KpBool (&node->extras, GK_WINDING, &flag_value) > 0;
	P->flip = !(have_flag && !flag_value);
	if (det < 0)
		P->flip = !P->flip;
	P->detneg = det < 0;
}

void Gltf_FreePlans (gmorph_t *pl, int n)
{
	int		d;

	if (!pl)
		return;
	for (d = 0; d < n; d++)
		free (pl[d].mw);
	free (pl);
}


// the tangents of a morph replacement, per mesh node over its vertex sets (contiguous in the global numbering). Out: btan, the
// base tangent of every vertex (glTF node space, [nv + extra][4]), the split copies (xsrc: the vertex each copies), per part the vertex of
// every triangle corner (pcorner[part], NULL for a part without triangles), whether some tangent was generated and whether some morph target
// has TANGENT deltas (VEC3, glTF 2.0 3.7.2.2). 1 ok, else 0 (err filled).
int Gltf_MorphTangents (const char *name, const cgltf_node *const *dnl, int ndn, const gvset_t *vsets, int nvsets, const int *pset, int nv,
	float **btan_out, int **xsrc_out, int ***pcorner_out, int *nextra_out, int *gen_out, int *deltas_out, rm_error_t *err)
{
	float		*btan = (float *)malloc ((size_t)(nv + 1) * 4 * sizeof(float));
	int			*xsrc = NULL, **pcorner, nextra = 0, part0 = 0, d, s, k, nparts = 0;
	char		msg[200];

	for (d = 0; d < ndn; d++)
		nparts += (int)dnl[d]->mesh->primitives_count;
	pcorner = (int **)calloc ((size_t)nparts + 1, sizeof(int *));
	*btan_out = NULL;
	*xsrc_out = NULL;
	*pcorner_out = NULL;
	*nextra_out = *gen_out = *deltas_out = 0;
	if (!btan || !pcorner)
		goto nomem;
	for (d = 0; d < ndn; d++)
	{
		const cgltf_mesh	*mesh = dnl[d]->mesh;
		int					g0 = -1, nd = 0, ntri = 0, t, nx, part;
		float				*pos = NULL, *nrm = NULL, *uv = NULL, *given = NULL, *vt = NULL;
		int					*tris = NULL, *corner = NULL, *src = NULL;
		cgltf_size			ci;

		for (s = 0; s < nvsets; s++)
			if (vsets[s].dn == d)
			{
				if (g0 < 0)
					g0 = vsets[s].base;
				nd += vsets[s].count;
			}
		for (ci = 0; ci < mesh->primitives_count; ci++)
		{
			const cgltf_primitive	*p = &mesh->primitives[ci];
			cgltf_size				count = p->indices ? p->indices->count : cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count;

			ntri += (int)(count / 3);
		}
		pos = (float *)malloc ((size_t)(nd + 1) * 3 * sizeof(float));
		nrm = (float *)malloc ((size_t)(nd + 1) * 3 * sizeof(float));
		uv = (float *)calloc ((size_t)(nd + 1) * 2, sizeof(float));
		given = (float *)calloc ((size_t)(nd + 1) * 4, sizeof(float));
		tris = (int *)malloc (((size_t)ntri * 3 + 1) * sizeof(int));
		corner = (int *)malloc (((size_t)ntri * 3 + 1) * sizeof(int));
		if (!pos || !nrm || !uv || !given || !tris || !corner)
		{
			free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
			goto nomem;
		}
		// the node's vertices, base pose, glTF node space
		for (s = 0; s < nvsets; s++)
		{
			const cgltf_primitive	*p = vsets[s].prim;
			const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
			const cgltf_accessor	*na = cgltf_find_accessor (p, cgltf_attribute_type_normal, 0);
			const cgltf_accessor	*ta = Gltf_PrimUv (p);
			const cgltf_accessor	*tg = cgltf_find_accessor (p, cgltf_attribute_type_tangent, 0);
			int						o = vsets[s].base - g0, v;

			if (vsets[s].dn != d)
				continue;
			if (tg && !Gltf_TangentAttrOk (tg, pa, msg, sizeof(msg)))
				goto bad;
			for (v = 0; v < vsets[s].count; v++)
			{
				cgltf_accessor_read_float (pa, v, pos + (o + v) * 3, 3);
				cgltf_accessor_read_float (na, v, nrm + (o + v) * 3, 3);
				if (ta)
					cgltf_accessor_read_float (ta, v, uv + (o + v) * 2, 2);
				if (tg)
				{
					cgltf_accessor_read_float (tg, v, given + (o + v) * 4, 4);
					if (!Gltf_TangentValueOk (given + (o + v) * 4, vsets[s].base + v, msg, sizeof(msg)))
						goto bad;
				}
			}
			// morph-target TANGENT deltas: VEC3 float, one per vertex
			for (k = 0; k < (int)p->targets_count; k++)
			{
				const cgltf_accessor	*dt = Gltf_TargetAttr (p, k, cgltf_attribute_type_tangent);

				if (!dt)
					continue;
				if (!tg)
				{
					// a target attribute adds to the primitive's own; the Khronos glTF-Validator reports this as an error
					// (MESH_PRIMITIVE_MORPH_TARGET_NO_BASE_ACCESSOR)
					_snprintf (msg, sizeof(msg), "morph target %i has TANGENT deltas but the primitive has no TANGENT (a target attribute adds to the "
						"primitive's own: export the tangents, or leave out the deltas)", k);
					goto bad;
				}
				if (dt->type != cgltf_type_vec3 || dt->component_type != cgltf_component_type_r_32f || dt->normalized || dt->count != pa->count)
				{
					_snprintf (msg, sizeof(msg), "morph target %i: TANGENT is not VEC3 float with one value per vertex (glTF 2.0 3.7.2.2)", k);
					goto bad;
				}
				*deltas_out = 1;
			}
		}
		// the node's triangles (all its primitives)
		t = 0;
		for (ci = 0, part = part0; ci < mesh->primitives_count; ci++, part++)
		{
			const cgltf_primitive	*p = &mesh->primitives[ci];
			cgltf_size				count = p->indices ? p->indices->count : cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count, q;
			int						o = vsets[pset[part]].base - g0;

			for (q = 0; q + 2 < count; q += 3, t++)
				for (k = 0; k < 3; k++)
				{
					cgltf_size	ix = p->indices ? cgltf_accessor_read_index (p->indices, q + k) : q + k;

					tris[t * 3 + k] = o + (int)(ix < (cgltf_size)vsets[pset[part]].count ? ix : 0);		// (an index outside is rejected by the loader later)
				}
		}
		for (k = 0; k < nd; k++)
			if (given[k * 4 + 3] == 0)
				*gen_out = 1;
		nx = Gltf_NodeTangents (pos, nrm, uv, given, nd, tris, ntri, &vt, &src, corner, msg, sizeof(msg));
		if (nx < 0)
			goto bad;
		if (nx)
		{
			float	*b2 = (float *)realloc (btan, (size_t)(nv + nextra + nx + 1) * 4 * sizeof(float));
			int		*x2 = (int *)realloc (xsrc, (size_t)(nextra + nx + 1) * sizeof(int));

			if (b2)
				btan = b2;
			if (x2)
				xsrc = x2;
			if (!b2 || !x2)
			{
				free (vt); free (src);
				free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
				goto nomem;
			}
			btan = b2;
			xsrc = x2;
		}
		memcpy (btan + (size_t)g0 * 4, vt, (size_t)nd * 4 * sizeof(float));
		for (k = 0; k < nx; k++)
		{
			memcpy (btan + (size_t)(nv + nextra + k) * 4, vt + (size_t)(nd + k) * 4, 4 * sizeof(float));
			xsrc[nextra + k] = g0 + src[nd + k];
		}
		// corners: node-local -> global (a copy is numbered after every vertex of the model)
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
				for (k = 0; k < 3; k++)
				{
					int		c = corner[t * 3 + k];

					pcorner[part][q + k] = c < nd ? g0 + c : nv + nextra + (c - nd);
				}
		}
		nextra += nx;
		part0 += (int)mesh->primitives_count;
		free (vt); free (src);
		free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
		continue;
bad:
		free (pos); free (nrm); free (uv); free (given); free (tris); free (corner);
		Gltf_Fail (err, name, "node '%s': %s", dnl[d]->name ? dnl[d]->name : "(unnamed)", msg);
		goto fail;
	}
	*btan_out = btan;
	*xsrc_out = xsrc;
	*pcorner_out = pcorner;
	*nextra_out = nextra;
	return 1;

nomem:
	Gltf_Fail (err, name, "out of memory (tangents)");
fail:
	free (btan);
	free (xsrc);
	if (pcorner)
		for (k = 0; k < nparts; k++)
			free (pcorner[k]);
	free (pcorner);
	return 0;
}

// the tangent of every vertex in every tangent frame (Quake model space, unit xyz, w): the base tangent plus the frame's
// TANGENT deltas (weighted as the position deltas are), through the node transform. deltas 0: the base pose only (tframes 1); a one-frame
// model whose target has tangent deltas has one set with them.
int Gltf_MorphTangentFrames (rmodel_t *rm, const gvset_t *vsets, int nvsets, const gmorph_t *pl, const float *btan, const int *xsrc,
	int nv0, int nextra, int tframes, int deltas)
{
	int		s, f, v, k, e, nv = rm->num_poseverts;

	for (s = 0; s < nvsets; s++)
	{
		const cgltf_primitive	*p = vsets[s].prim;
		const gmorph_t			*P = &pl[vsets[s].dn];
		int						base = vsets[s].base, cnt = vsets[s].count, nt = P->nt;
		float					**dt = (float **)calloc ((size_t)nt + 1, sizeof(float *));
		float					t[4];

		if (!dt)
			return 0;
		for (k = 0; k < nt && deltas; k++)
		{
			const cgltf_accessor	*a = Gltf_TargetAttr (p, k, cgltf_attribute_type_tangent);

			dt[k] = a ? Gltf_Unpack (a, 3) : NULL;
		}
		for (f = 0; f < tframes; f++)
		{
			const float	*w = P->manim ? P->mw + (size_t)f * nt : NULL;

			for (v = 0; v < cnt + nextra; v++)
			{
				int		src, dst;

				if (v < cnt)
				{
					src = v;
					dst = base + v;
				}
				else
				{
					e = v - cnt;
					if (xsrc[e] < base || xsrc[e] >= base + cnt)
						continue;
					src = xsrc[e] - base;
					dst = nv0 + e;
				}
				memcpy (t, btan + (size_t)dst * 4, 4 * sizeof(float));
				if (deltas)
				{
					if (w)
					{
						for (k = 0; k < nt; k++)
							if (w[k] != 0 && dt[k])
							{
								t[0] += w[k] * dt[k][src * 3];
								t[1] += w[k] * dt[k][src * 3 + 1];
								t[2] += w[k] * dt[k][src * 3 + 2];
							}
					}
					else if (f < nt && dt[f])
					{
						t[0] += dt[f][src * 3];
						t[1] += dt[f][src * 3 + 1];
						t[2] += dt[f][src * 3 + 2];
					}
				}
				Gltf_TangentToQuake (t, P->identity ? NULL : P->M3, P->detneg, rm->ftan + ((size_t)f * nv + dst) * 4);
			}
		}
		for (k = 0; k < nt; k++)
			free (dt[k]);
		free (dt);
	}
	return 1;
}
