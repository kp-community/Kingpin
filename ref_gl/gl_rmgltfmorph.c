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
 * gl_rmgltfmorph.c: morph replacement models from glTF 2.0 files: mesh nodes without a skin, one model frame per game frame from their
 * morph targets (one target per frame, or a weights animation sampled at the game frames), through the node transforms, with the
 * tangents of a model with a normal map. RM_LoadGltf (gl_rmgltf.c) parses and checks the file and hands a file without a skinned mesh
 * node to Gltf_LoadMorph.
 */
#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_rmodel.h"
#include "gl_rmshare.h"
#include "gl_rmgltf.h"

static const cgltf_accessor *Gltf_TargetAttr (const cgltf_primitive *prim, int k, cgltf_attribute_type type)
{
	cgltf_size		i;

	for (i = 0; i < prim->targets[k].attributes_count; i++)
		if (prim->targets[k].attributes[i].type == type && prim->targets[k].attributes[i].index == 0)
			return prim->targets[k].attributes[i].data;
	return NULL;
}

// returns malloc'd floats (count * comps), or NULL
static float *Gltf_Unpack (const cgltf_accessor *a, int comps)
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

// a vertex set: the primitives of one drawn node that share their attribute accessors share the vertices
typedef struct
{
	const cgltf_primitive	*prim;			// representative primitive of this vertex set
	int						dn;				// the drawn mesh node it belongs to
	int						base, count;
} gvset_t;

// per drawn mesh node of a morph replacement
typedef struct
{
	int		nt;							// morph targets of the node's mesh
	float	*mw;						// "animation": [frames][nt] weights (malloc'd), NULL: target k is frame k (or a static node)
	int		manim;
	float	M[16], M3[9], N3[9];		// world matrix (column-major), its linear part [row][col], the normal matrix (inverse transpose)
	int		identity;					// the world matrix is the identity (mdx2gltf output: no arithmetic touches the values)
	int		flip;						// emit triangles (a, c, b): the file's counter-clockwise faces become the engine's clockwise ones
	int		detneg;						// the linear part has a negative determinant (a mirrored node: tangent w flips)
} gmorphnode_t;

// an "animation" plan being worked out: the clip time of every game frame and its weights
typedef struct
{
	const gltf_load_t	*in;
	const cgltf_node	*node;
	int					nf, nt;			// the frames the model must have, the morph targets of the node's mesh
	int					first;			// the first clip with a weights channel for the node
	char				*text;			// the frame mapping's text (X.frames or extras.kingpin.frames)
	skel_mapline_t		*lines;
	int					nlines;
	int					*fclip;			// [nf] the clip each game frame samples, -1: none
	float				*ft;			// [nf] its time in the clip
	float				*W;				// [nf][nt] the weights of every game frame
	float				*dflt;			// [nt] the weights where no clip applies
} gplan_t;

static void Plan_Free (gplan_t *pl)
{
	free (pl->text); free (pl->lines); free (pl->fclip); free (pl->ft); free (pl->W); free (pl->dflt);
}

static int Plan_Alloc (gplan_t *pl)
{
	pl->text = (char *)malloc (MAPPING_MAX_TEXT + 1);
	pl->lines = (skel_mapline_t *)malloc (SKEL_MAX_MAPLINES * sizeof(skel_mapline_t));
	pl->fclip = (int *)malloc ((size_t)pl->nf * sizeof(int));
	pl->ft = (float *)malloc ((size_t)pl->nf * sizeof(float));
	pl->W = (float *)malloc ((size_t)pl->nf * pl->nt * sizeof(float));
	pl->dflt = (float *)calloc ((size_t)pl->nt, sizeof(float));
	if (!pl->text || !pl->lines || !pl->fclip || !pl->ft || !pl->W || !pl->dflt)
		return Gltf_LoadFail (pl->in, "out of memory");
	return 1;
}

// the clip a frame mapping line names (its name, or clip<n> for a clip without one) into *clip, -1: none; 0 when two animations match the name
static int Plan_Clip (const gltf_load_t *in, const char *name, int *clip)
{
	int		c;

	*clip = -1;
	for (c = 0; c < (int)in->data->animations_count; c++)
	{
		char	cn[RM_CLIP_NAME];

		Gltf_ClipName (in->data, c, cn, sizeof(cn));
		if (_stricmp (cn, name))
			continue;
		if (*clip >= 0)
			return Gltf_LoadFail (in, "frame mapping: animations %i and %i both match '%s' (clip names are compared in their first %i characters, ignoring case)", *clip, c, name, RM_CLIP_NAME - 1);
		*clip = c;
	}
	return 1;
}

// one range line of the frame mapping: its frames sample its clip, evenly from t0 to t1
static int Plan_Range (gplan_t *pl, const skel_mapline_t *ml)
{
	const cgltf_data	*data = pl->in->data;
	int					c, f;
	float				dur;

	if (!Plan_Clip (pl->in, ml->clip, &c))
		return 0;
	if (c < 0)
		return Gltf_LoadFail (pl->in, "frame mapping names the clip '%s', which the file does not have", ml->clip);
	if (ml->first + ml->count > pl->nf)
		return Gltf_LoadFail (pl->in, "frame mapping: frames %i to %i, the original has %i", ml->first, ml->first + ml->count - 1, pl->nf);
	dur = Gltf_ClipDuration (&data->animations[c], NULL);
	if (ml->t0 > dur + 1e-3f || ml->t1 > dur + 1e-3f)
		return Gltf_LoadFail (pl->in, "frame mapping: '%s' ends at %.3f s, the clip is %.3f s long", ml->clip, ml->t0 > ml->t1 ? ml->t0 : ml->t1, dur);
	for (f = ml->first; f < ml->first + ml->count; f++)
	{
		if (pl->fclip[f] >= 0)
			return Gltf_LoadFail (pl->in, "frame mapping: frame %i is in two ranges", f);
		pl->fclip[f] = c;
		pl->ft[f] = ml->count > 1 ? ml->t0 + (ml->t1 - ml->t0) * (f - ml->first) / (ml->count - 1) : ml->t0;
	}
	return 1;
}

// the clip time of every game frame: from the frame mapping's range lines; without a mapping, the first clip with a weights channel at
// k / 10 s
static int Plan_FrameTimes (gplan_t *pl)
{
	char	msg[200];
	int		have, f, i;

	have = Gltf_MappingText (pl->in->name, pl->node, pl->text, MAPPING_MAX_TEXT + 1, msg, sizeof(msg));
	if (have < 0)
		return Gltf_LoadFail (pl->in, "%s", msg);
	if (have && !Skel_ParseMapping (pl->text, pl->lines, &pl->nlines, msg, sizeof(msg)))
		return Gltf_LoadFail (pl->in, "%s", msg);
	for (f = 0; f < pl->nf; f++)
	{
		pl->fclip[f] = have ? -1 : pl->first;
		pl->ft[f] = have ? 0 : f * 0.1f;
	}
	for (i = 0; i < pl->nlines; i++)
		if (!Plan_Range (pl, &pl->lines[i]))
			return 0;
	return 1;
}

// the weights of every game frame (glTF 2.0 3.7.4: where no clip applies, node.weights, else mesh.weights, else zeros); *onehot: they
// step through the targets one per frame (target k at frame k, within 1e-4)
static int Plan_Weights (gplan_t *pl, int *onehot)
{
	const cgltf_node	*node = pl->node;
	const int			nt = pl->nt;
	char				msg[200];
	int					f, k;

	if (node->weights_count == (cgltf_size)nt)
		for (k = 0; k < nt; k++)
			pl->dflt[k] = node->weights[k];
	else if (node->mesh->weights_count == (cgltf_size)nt)
		for (k = 0; k < nt; k++)
			pl->dflt[k] = node->mesh->weights[k];
	*onehot = nt == pl->nf;
	for (f = 0; f < pl->nf; f++)
	{
		const cgltf_animation_channel	*ch = pl->fclip[f] >= 0 ? Gltf_WeightsChannel (&pl->in->data->animations[pl->fclip[f]], node) : NULL;
		float							*w = pl->W + (size_t)f * nt;

		if (!ch)
			memcpy (w, pl->dflt, (size_t)nt * sizeof(float));
		else if (!Gltf_SampleWeights (ch->sampler, pl->ft[f], nt, w, msg, sizeof(msg)))
			return Gltf_LoadFail (pl->in, "%s", msg);
		for (k = 0; k < nt && *onehot; k++)
			if (fabs (w[k] - (k == f ? 1.0f : 0.0f)) > 1e-4f)
				*onehot = 0;
	}
	return 1;
}

// the plan for a morph node (P->nt set): P->mw NULL = "frames" (target k is frame k); else P->mw holds [nf][nt] weights (malloc'd) and
// P->manim is set. Returns 0 after Gltf_LoadFail.
static int Gltf_MorphPlan (const gltf_load_t *in, const cgltf_node *node, gmorphnode_t *P)
{
	gplan_t		pl;
	char		mode[32];
	int			i, explicit, onehot = 0, ok;

	P->mw = NULL;
	P->manim = 0;
	mode[0] = 0;
	explicit = Gltf_KpString (&node->extras, GK_MORPH, mode, sizeof(mode)) > 0;
	memset (&pl, 0, sizeof(pl));
	pl.in = in;
	pl.node = node;
	pl.nf = in->orig->num_frames;
	pl.nt = P->nt;
	pl.first = -1;
	for (i = 0; i < (int)in->data->animations_count && pl.first < 0; i++)
		if (Gltf_WeightsChannel (&in->data->animations[i], node))
			pl.first = i;
	if (explicit ? !strcmp (mode, "frames") : pl.first < 0)
		return 1;			// target k is frame k (without a weights animation, or as extras.kingpin.morph says)
	if (pl.nt < 1)
		return Gltf_LoadFail (in, "extras.kingpin.morph is \"animation\" but the mesh has no morph targets");
	if (pl.first < 0)
		return Gltf_LoadFail (in, "extras.kingpin.morph is \"animation\" but no animation has a weights channel for node '%s'", node->name ? node->name : "(unnamed)");
	// one weight per target per frame: more than the loader's memory cap is refused
	if ((double)pl.nf * pl.nt * sizeof(float) > (double)GLTF_MAX_BYTES)
		return Gltf_LoadFail (in, "model too large (%i frames x %i morph targets)", pl.nf, pl.nt);
	ok = Plan_Alloc (&pl) && Plan_FrameTimes (&pl) && Plan_Weights (&pl, &onehot);
	if (ok && !explicit && !onehot && pl.nt == pl.nf)
		ok = Gltf_LoadFail (in, "the mesh has %i morph targets and the original %i frames, and its weights animation is not one target per frame: set extras.kingpin.morph to \"frames\" (target k is frame k) or \"animation\" (the weights animation is sampled)", pl.nt, pl.nf);
	else if (ok && (explicit || !onehot))
	{
		// the weights animation is sampled (when it steps through the targets one per frame, the two conventions agree: "frames")
		P->mw = pl.W;
		P->manim = 1;
		pl.W = NULL;
	}
	Plan_Free (&pl);
	return ok;
}

// the node's world matrix, normal matrix and winding (glTF 2.0 3.7.4: a negative determinant reverses the winding)
static void Gltf_NodeXform (const cgltf_node *node, gmorphnode_t *P)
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

//=============================================================================
// the morph replacement: one model frame per game frame, from the base vertices and the morph targets of the drawn mesh nodes, through
// each node's transform. Gltf_LoadMorph is a sequence of steps over one gmorph_t; each returns 0 after Gltf_LoadFail, and Morph_Free
// releases the scratch buffers on success and failure alike (what outlives the load comes from the caller's arena).

// one vertex set's scratch arrays while its frames are built
typedef struct
{
	float	*bpos, *bnrm, *buv;			// the base attributes (glTF node space)
	float	*tpos, *tnrm;				// one frame's positions and normals
	float	*prev_n;					// the previous frame's normals (glTF node space) ...
	byte	*prev_i;					// ... and their table normals (the real pass only)
	float	**tdp, **tdn;				// "animation": every target's position and normal deltas
	int		nt;							// the targets tdp and tdn have room for
} gmorphset_t;

typedef struct
{
	gltf_load_t		in;
	int				nframes;
	gmorphnode_t	*pl;				// [ndn] per drawn node: the morph plan and the transform
	int				nparts;				// the primitives of all drawn nodes
	int				manim;				// some node's frames are sampled from its weights animation
	gvset_t			*vsets;				// primitives that share their attribute accessors share the vertices
	int				nvsets;
	int				*pset;				// [nparts] the vertex set of each primitive
	int				nv;					// render vertices (with the tangent split copies)

	// tangents (a model whose materials have a normal map)
	int				need_tan;
	int				nv0;				// render vertices before the split copies (the copies are numbered after them)
	int				nextra;				// split copies
	int				tan_gen;			// some tangent is generated
	int				tan_deltas;			// some morph target has TANGENT deltas
	int				tan_nd;				// none has, but some has NORMAL deltas (the tangents keep the base pose)
	float			*btan;				// [nv][4] the base tangent of every vertex (glTF node space)
	int				*xsrc;				// [nextra] the vertex each copy duplicates
	int				**pcorner;			// [nparts] the vertex of every triangle corner after the split (NULL: no tangents)

	// the model
	rmodel_t		*rm;
	gmorphset_t		set;				// the vertex set being built
	int				bad_value;			// a position is not finite or out of range (the file is refused after the frames)
	int				smooth;				// a normal is not (nearly) a table normal
	int				badn, zuv;			// rmodel_t.bad_normals, zero_uv_tris
	char			badmsg[96];
	unsigned short	*indexes;
	rm_mesh_t		*meshes;
	int				ntri, nidx, nmesh, maxobj;
} gmorph_t;

static void Morph_SetFree (gmorphset_t *s)
{
	int		k;

	for (k = 0; k < s->nt; k++)
	{
		if (s->tdp)
			free (s->tdp[k]);
		if (s->tdn)
			free (s->tdn[k]);
	}
	free (s->tdp); free (s->tdn);
	free (s->bpos); free (s->bnrm); free (s->buv); free (s->tpos); free (s->tnrm); free (s->prev_n); free (s->prev_i);
	memset (s, 0, sizeof(*s));
}

static void Morph_Free (gmorph_t *m)
{
	int		d;

	Morph_SetFree (&m->set);
	if (m->pl)
		for (d = 0; d < m->in.ndn; d++)
			free (m->pl[d].mw);
	free (m->pl); free (m->vsets); free (m->pset); free (m->btan); free (m->xsrc); Gltf_FreeCorners (m->pcorner, m->nparts);
	free (m->indexes); free (m->meshes);
}

//=============================================================================
// the plans and the vertex sets

// per node: the morph plan and the node transform; the frame count
static int Morph_Plans (gmorph_t *m)
{
	const gltf_load_t	*in = &m->in;
	int					d, any_frames = 0;

	m->pl = (gmorphnode_t *)calloc ((unsigned)in->ndn, sizeof(gmorphnode_t));		// ndn > 0 here
	if (!m->pl)
		return Gltf_LoadFail (in, "out of memory");
	m->nframes = in->orig->num_frames;
	for (d = 0; d < in->ndn; d++)
	{
		const cgltf_node	*node = in->dnl[d];
		gmorphnode_t		*P = &m->pl[d];

		if (node->mesh->primitives_count == 0)
			return Gltf_LoadFail (in, "node '%s': mesh without primitives", node->name ? node->name : "(unnamed)");
		P->nt = (int)node->mesh->primitives[0].targets_count;
		if (!Gltf_MorphPlan (in, node, P))
			return 0;
		if (!P->manim && P->nt > 0 && P->nt != m->nframes)
			return Gltf_LoadFail (in, "node '%s' has %i morph targets (one per frame), the original %i frames: give one target per frame, or a weights animation",
				node->name ? node->name : "(unnamed)", P->nt, m->nframes);
		if (P->manim || P->nt > 0)
			any_frames = 1;
		if (P->manim)
			m->manim = 1;
		Gltf_NodeXform (node, P);
		m->nparts += (int)node->mesh->primitives_count;
	}
	if (!any_frames && m->nframes != 1)
		return Gltf_LoadFail (in, "the replacement has 1 frame (no morph targets, no weights animation), the original %i", m->nframes);
	if (m->nframes > RM_MAX_FRAMES)
		return Gltf_LoadFail (in, "too many frames (%i)", m->nframes);
	return 1;
}

// primitive ci of a morph node's mesh (first: the mesh's first primitive): what the loader reads
static int Morph_CheckPrim (const gmorph_t *m, const cgltf_primitive *p, int ci, const cgltf_primitive *first)
{
	const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
	const cgltf_accessor	*na = cgltf_find_accessor (p, cgltf_attribute_type_normal, 0);
	const cgltf_accessor	*ta = Gltf_PrimUv (p);
	int						k;

	if (p->type != cgltf_primitive_type_triangles)
		return Gltf_LoadFail (&m->in, "primitive %i is not a triangle list", ci);
	if (p->has_draco_mesh_compression)
		return Gltf_LoadFail (&m->in, "Draco compression is not supported");
	if (cgltf_find_accessor (p, cgltf_attribute_type_joints, 0) || cgltf_find_accessor (p, cgltf_attribute_type_weights, 0))
		return Gltf_LoadFail (&m->in, "the primitive has JOINTS_0 / WEIGHTS_0 but its mesh node has no skin: a skeletal replacement needs the node to use a skin (in Blender, parent the mesh to the armature with an Armature modifier); a morph replacement must not have joint weights");
	if (!pa || pa->type != cgltf_type_vec3)
		return Gltf_LoadFail (&m->in, "primitive %i has no POSITION (vec3)", ci);
	if (!na || na->type != cgltf_type_vec3)
		return Gltf_LoadFail (&m->in, "primitive %i has no NORMAL (vec3)", ci);
	if (ta && ta->type != cgltf_type_vec2)
		return Gltf_LoadFail (&m->in, "primitive %i: its TEXCOORD set is not a vec2", ci);
	if (p->targets_count != first->targets_count)
		return Gltf_LoadFail (&m->in, "primitives disagree on the number of morph targets");
	for (k = 0; k < (int)p->targets_count; k++)
	{
		const cgltf_accessor	*tp = Gltf_TargetAttr (p, k, cgltf_attribute_type_position);
		const cgltf_accessor	*tn = Gltf_TargetAttr (p, k, cgltf_attribute_type_normal);

		if ((tp && tp->type != cgltf_type_vec3) || (tn && tn->type != cgltf_type_vec3))
			return Gltf_LoadFail (&m->in, "morph target %i: POSITION / NORMAL are not vec3", k);
	}
	return 1;
}

// do primitives p and q read the same vertices (the same accessors for every attribute the loader reads)
static int Morph_SameVertices (const cgltf_primitive *p, const cgltf_primitive *q)
{
	int		k;

	if (cgltf_find_accessor (q, cgltf_attribute_type_position, 0) != cgltf_find_accessor (p, cgltf_attribute_type_position, 0)
		|| cgltf_find_accessor (q, cgltf_attribute_type_normal, 0) != cgltf_find_accessor (p, cgltf_attribute_type_normal, 0)
		|| Gltf_PrimUv (q) != Gltf_PrimUv (p))
		return 0;
	for (k = 0; k < (int)p->targets_count; k++)
		if (Gltf_TargetAttr (q, k, cgltf_attribute_type_position) != Gltf_TargetAttr (p, k, cgltf_attribute_type_position)
			|| Gltf_TargetAttr (q, k, cgltf_attribute_type_normal) != Gltf_TargetAttr (p, k, cgltf_attribute_type_normal))
			return 0;
	return 1;
}

// the vertex set of a primitive of node d: an earlier set of the node with the same vertices, else a new one; -1 after Gltf_LoadFail
static int Morph_SetOf (gmorph_t *m, int d, const cgltf_primitive *p)
{
	const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
	gvset_t					*vs;
	int						s;

	for (s = 0; s < m->nvsets; s++)
		if (m->vsets[s].dn == d && Morph_SameVertices (p, m->vsets[s].prim))
			return s;
	vs = &m->vsets[s];
	vs->prim = p;
	vs->dn = d;
	vs->base = m->nv;
	vs->count = (int)pa->count;
	if ((int64_t)m->nv + (int64_t)pa->count > RM_MAX_POSEVERTS)
	{
		Gltf_LoadFail (&m->in, "too many vertices (limit %i)", RM_MAX_POSEVERTS);
		return -1;
	}
	m->nv += (int)pa->count;
	m->nvsets++;
	return s;
}

// primitives: checks, vertex sets
static int Morph_VertexSets (gmorph_t *m)
{
	const gltf_load_t	*in = &m->in;
	int					d, s, part = 0;
	cgltf_size			ci;

	m->vsets = (gvset_t *)calloc (m->nparts, sizeof(gvset_t));
	m->pset = (int *)calloc (m->nparts, sizeof(int));
	if (!m->vsets || !m->pset)
		return Gltf_LoadFail (in, "out of memory");
	for (d = 0; d < in->ndn; d++)
		for (ci = 0; ci < in->dnl[d]->mesh->primitives_count; ci++, part++)
		{
			const cgltf_mesh		*mesh = in->dnl[d]->mesh;
			const cgltf_primitive	*p = &mesh->primitives[ci];

			if (!Morph_CheckPrim (m, p, (int)ci, &mesh->primitives[0]))
				return 0;
			s = Morph_SetOf (m, d, p);
			if (s < 0)
				return 0;
			m->pset[part] = s;
		}
	return 1;
}

//=============================================================================
// tangents, per mesh node over its vertex sets (contiguous in the global numbering): the base tangent of every vertex (btan, glTF node
// space), the split copies (numbered after every vertex of the model; xsrc: the vertex each copies), per part the vertex of every
// triangle corner (pcorner), whether some tangent was generated and whether some morph target has TANGENT deltas (VEC3, glTF 2.0 3.7.2.2)

// the node's vertices (base pose, glTF node space) and the file's TANGENT, and a check of the targets' TANGENT deltas: 1, else 0 and tn->msg
static int Morph_TanInput (gmorph_t *m, int d, int g0, gltf_tan_t *tn)
{
	int		s, k, v;

	for (s = 0; s < m->nvsets; s++)
	{
		const gvset_t			*vs = &m->vsets[s];
		const cgltf_primitive	*p = vs->prim;
		const cgltf_accessor	*pa = cgltf_find_accessor (p, cgltf_attribute_type_position, 0);
		const cgltf_accessor	*na = cgltf_find_accessor (p, cgltf_attribute_type_normal, 0);
		const cgltf_accessor	*ta = Gltf_PrimUv (p);
		const cgltf_accessor	*tg = cgltf_find_accessor (p, cgltf_attribute_type_tangent, 0);
		const int				o = vs->base - g0;

		if (vs->dn != d)
			continue;
		if (tg && !Gltf_TangentAttrOk (tg, pa, tn->msg, sizeof(tn->msg)))
			return 0;
		for (v = 0; v < vs->count; v++)
		{
			cgltf_accessor_read_float (pa, v, tn->pos + (o + v) * 3, 3);
			cgltf_accessor_read_float (na, v, tn->nrm + (o + v) * 3, 3);
			if (ta)
				cgltf_accessor_read_float (ta, v, tn->uv + (o + v) * 2, 2);
			if (!tg)
				continue;
			cgltf_accessor_read_float (tg, v, tn->given + (o + v) * 4, 4);
			if (!Gltf_TangentValueOk (tn->given + (o + v) * 4, vs->base + v, tn->msg, sizeof(tn->msg)))
				return 0;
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
				_snprintf (tn->msg, sizeof(tn->msg), "morph target %i has TANGENT deltas but the primitive has no TANGENT (a target attribute adds to the "
					"primitive's own: export the tangents, or leave out the deltas)", k);
				return 0;
			}
			if (dt->type != cgltf_type_vec3 || dt->component_type != cgltf_component_type_r_32f || dt->normalized || dt->count != pa->count)
			{
				_snprintf (tn->msg, sizeof(tn->msg), "morph target %i: TANGENT is not VEC3 float with one value per vertex (glTF 2.0 3.7.2.2)", k);
				return 0;
			}
			m->tan_deltas = 1;
		}
	}
	return 1;
}

// the node's triangles (all its primitives; part0: its first primitive), in node vertex numbers
static void Morph_TanTris (const gmorph_t *m, int d, int g0, int part0, gltf_tan_t *tn)
{
	const cgltf_mesh	*mesh = m->in.dnl[d]->mesh;
	cgltf_size			ci, q;
	int					t = 0, part, k;

	for (ci = 0, part = part0; ci < mesh->primitives_count; ci++, part++)
	{
		const cgltf_primitive	*p = &mesh->primitives[ci];
		const gvset_t			*vs = &m->vsets[m->pset[part]];
		const cgltf_size		count = Gltf_PrimIndices (p);
		const int				o = vs->base - g0;

		for (q = 0; q + 2 < count; q += 3, t++)
			for (k = 0; k < 3; k++)
			{
				cgltf_size	ix = p->indices ? cgltf_accessor_read_index (p->indices, q + k) : q + k;

				tn->tris[t * 3 + k] = o + (int)(ix < (cgltf_size)vs->count ? ix : 0);		// (an index outside is refused by Morph_PrimTriangles)
			}
	}
}

// the node's tangents and its nx split copies into btan and xsrc, the global vertex of each of its corners into pcorner: 0 out of memory
static int Morph_TanOutput (gmorph_t *m, int d, int g0, int part0, const gltf_tan_t *tn, int nx)
{
	const int	nv = m->nv, nd = tn->n;
	int			k;

	if (nx)
	{
		float	*b2 = (float *)realloc (m->btan, (size_t)(nv + m->nextra + nx + 1) * 4 * sizeof(float));
		int		*x2 = (int *)realloc (m->xsrc, (size_t)(m->nextra + nx + 1) * sizeof(int));

		if (b2)
			m->btan = b2;
		if (x2)
			m->xsrc = x2;
		if (!b2 || !x2)
			return 0;
	}
	memcpy (m->btan + (size_t)g0 * 4, tn->vt, (size_t)nd * 4 * sizeof(float));
	for (k = 0; k < nx; k++)
	{
		memcpy (m->btan + (size_t)(nv + m->nextra + k) * 4, tn->vt + (size_t)(nd + k) * 4, 4 * sizeof(float));
		m->xsrc[m->nextra + k] = g0 + tn->src[nd + k];
	}
	return Gltf_TanCorners (tn, m->in.dnl[d]->mesh, g0, nv + m->nextra, m->pcorner + part0);
}

// node d's tangents; *part0: the node's first primitive, then the next node's
static int Morph_NodeTangents (gmorph_t *m, int d, int *part0)
{
	const cgltf_node	*node = m->in.dnl[d];
	gltf_tan_t			tn;
	int					g0 = -1, nx, s, k, ok;
	cgltf_size			ci;

	memset (&tn, 0, sizeof(tn));
	for (s = 0; s < m->nvsets; s++)
		if (m->vsets[s].dn == d)
		{
			if (g0 < 0)
				g0 = m->vsets[s].base;
			tn.n += m->vsets[s].count;
		}
	for (ci = 0; ci < node->mesh->primitives_count; ci++)
		tn.ntri += (int)(Gltf_PrimIndices (&node->mesh->primitives[ci]) / 3);
	if (!Gltf_TanAlloc (&tn))
	{
		Gltf_TanFree (&tn);
		return Gltf_LoadFail (&m->in, "out of memory (tangents)");
	}
	if (!Morph_TanInput (m, d, g0, &tn))
		goto bad;
	Morph_TanTris (m, d, g0, *part0, &tn);
	for (k = 0; k < tn.n; k++)
		if (tn.given[k * 4 + 3] == 0)
			m->tan_gen = 1;
	nx = Gltf_NodeTangents (&tn);
	if (nx < 0)
		goto bad;
	ok = Morph_TanOutput (m, d, g0, *part0, &tn, nx);
	Gltf_TanFree (&tn);
	if (!ok)
		return Gltf_LoadFail (&m->in, "out of memory (tangents)");
	m->nextra += nx;
	*part0 += (int)node->mesh->primitives_count;
	return 1;

bad:
	Gltf_TanFree (&tn);
	return Gltf_LoadFail (&m->in, "node '%s': %s", node->name ? node->name : "(unnamed)", tn.msg);
}

// does some morph target of a drawn primitive have NORMAL deltas
static int Morph_NormalDeltas (const gmorph_t *m)
{
	int			d, k;
	cgltf_size	ci;

	for (d = 0; d < m->in.ndn; d++)
		for (ci = 0; ci < m->in.dnl[d]->mesh->primitives_count; ci++)
			for (k = 0; k < (int)m->in.dnl[d]->mesh->primitives[ci].targets_count; k++)
				if (Gltf_TargetAttr (&m->in.dnl[d]->mesh->primitives[ci], k, cgltf_attribute_type_normal))
					return 1;
	return 0;
}

// tangents for a model whose materials have a normal map; split copies of vertices are numbered after the others
static int Morph_Tangents (gmorph_t *m)
{
	int		d, part0 = 0;

	m->need_tan = Gltf_NeedTangents (m->in.dnl, m->in.ndn);
	m->nv0 = m->nv;
	if (!m->need_tan)
		return 1;
	m->btan = (float *)malloc ((size_t)(m->nv + 1) * 4 * sizeof(float));
	m->pcorner = (int **)calloc ((size_t)m->nparts + 1, sizeof(int *));
	if (!m->btan || !m->pcorner)
		return Gltf_LoadFail (&m->in, "out of memory (tangents)");
	for (d = 0; d < m->in.ndn; d++)
		if (!Morph_NodeTangents (m, d, &part0))
			return 0;
	if (m->nv + m->nextra > RM_MAX_POSEVERTS || m->nv + m->nextra > 65535)
		return Gltf_LoadFail (&m->in, "%i render vertices after the tangent split (%i added where the tangents of one vertex differ): the limit is %i",
			m->nv + m->nextra, m->nextra, RM_MAX_POSEVERTS < 65535 ? RM_MAX_POSEVERTS : 65535);
	m->nv += m->nextra;
	m->tan_nd = !m->tan_deltas && Morph_NormalDeltas (m);
	return 1;
}

//=============================================================================
// the model and its frames

static int Morph_Model (gmorph_t *m)
{
	rm_arena_t			*arena = m->in.arena;
	const cgltf_mesh	*mesh = m->in.dnl[0]->mesh;		// (frame names come from the first node's mesh)
	const int			nframes = m->nframes, nv = m->nv;
	rmodel_t			*rm;
	int					f;

	if ((size_t)nframes * (size_t)nv * (sizeof(float) * 3 + sizeof(dtrivertx_t)) > GLTF_MAX_BYTES)
		return Gltf_LoadFail (&m->in, "model too large (%i frames x %i vertices)", nframes, nv);
	rm = m->rm = (rmodel_t *)RM_Alloc (arena, sizeof(rmodel_t));
	Gltf_CopyOriginal (arena, rm, m->in.orig);
	rm->gltf = 1;
	rm->num_gltf_frames = nframes;
	rm->num_frames = nframes;
	rm->num_poseverts = nv;
	rm->num_verts = nv;
	rm->verts = (rm_vert_t *)RM_AllocArray (arena, nv, sizeof(rm_vert_t));
	rm->frames = (rm_frame_t *)RM_AllocArray (arena, nframes, sizeof(rm_frame_t));
	rm->vframes = (dtrivertx_t *)RM_AllocArray (arena, (size_t)nframes * nv, sizeof(dtrivertx_t));
	rm->fpos = (float *)RM_AllocArray (arena, (size_t)nframes * nv * 3, sizeof(float));
	rm->fnorm = (float *)RM_AllocArray (arena, (size_t)nframes * nv * 3, sizeof(float));
	if (m->need_tan)
	{
		rm->tan_frames = m->tan_deltas ? nframes : 1;
		rm->ftan = (float *)RM_AllocArray (arena, (size_t)rm->tan_frames * nv * 4, sizeof(float));
		rm->tan_generated = m->tan_gen;
		rm->tan_split = m->nextra;
		rm->tan_nodelta = m->tan_nd;
	}
	for (f = 0; f < nframes; f++)
	{
		rm_frame_t	*fr = &rm->frames[f];

		fr->scale[0] = fr->scale[1] = fr->scale[2] = 1;
		fr->translate[0] = fr->translate[1] = fr->translate[2] = 0;
		fr->mins[0] = fr->mins[1] = fr->mins[2] = 3.4e38f;
		fr->maxs[0] = fr->maxs[1] = fr->maxs[2] = -3.4e38f;
		if (mesh->target_names && (cgltf_size)f < mesh->target_names_count && mesh->target_names[f])
		{
			strncpy (fr->name, mesh->target_names[f], sizeof(fr->name) - 1);
			fr->name[sizeof(fr->name) - 1] = 0;
		}
	}
	return 1;
}

// a vertex set's base attributes and frame buffers, and its render vertices (texture coordinates, pose vertex)
static int Morph_SetBase (gmorph_t *m, const gvset_t *vs)
{
	const cgltf_primitive	*p = vs->prim;
	const cgltf_accessor	*ta = Gltf_PrimUv (p);
	gmorphset_t				*s = &m->set;
	const int				base = vs->base, cnt = vs->count;
	int						v;

	s->bpos = Gltf_Unpack (cgltf_find_accessor (p, cgltf_attribute_type_position, 0), 3);
	s->bnrm = Gltf_Unpack (cgltf_find_accessor (p, cgltf_attribute_type_normal, 0), 3);
	s->buv = ta ? Gltf_Unpack (ta, 2) : NULL;
	s->tpos = (float *)malloc ((size_t)cnt * 3 * sizeof(float));
	s->tnrm = (float *)malloc ((size_t)cnt * 3 * sizeof(float));
	if (!s->bpos || !s->bnrm || (ta && !s->buv) || !s->tpos || !s->tnrm)
		return Gltf_LoadFail (&m->in, "out of memory or unreadable vertex data");
	if (!m->in.arena->sizing)
	{
		s->prev_n = (float *)calloc ((size_t)cnt * 3, sizeof(float));
		s->prev_i = (byte *)calloc ((size_t)cnt, 1);
	}
	for (v = 0; v < cnt; v++)
		Gltf_NoteNormal (s->bnrm + v * 3, base + v, &m->badn, m->badmsg, sizeof(m->badmsg));
	for (v = 0; v < cnt; v++)
	{
		rm_vert_t	*rv = &m->rm->verts[base + v];

		if (s->buv)
		{
			rv->st[0] = s->buv[v * 2];
			rv->st[1] = s->buv[v * 2 + 1];
			if (!Gltf_CheckTexCoord (&m->in, rv->st, m->in.dnl[vs->dn], (int)(vs->prim - m->in.dnl[vs->dn]->mesh->primitives), v))
				return 0;
		}
		rv->posevert = (unsigned short)(base + v);
		rv->shadow_z = (byte)((base + v) % 10);
	}
	return 1;
}

// "animation": every target's deltas of the vertex set, summed with the frame's weights
static int Morph_SetDeltas (gmorph_t *m, const gvset_t *vs, int nt)
{
	gmorphset_t	*s = &m->set;
	int			k;

	s->tdp = (float **)calloc ((size_t)nt, sizeof(float *));
	s->tdn = (float **)calloc ((size_t)nt, sizeof(float *));
	if (!s->tdp || !s->tdn)
		return Gltf_LoadFail (&m->in, "out of memory");
	s->nt = nt;
	for (k = 0; k < nt; k++)
	{
		const cgltf_accessor	*tp = Gltf_TargetAttr (vs->prim, k, cgltf_attribute_type_position);
		const cgltf_accessor	*tn = Gltf_TargetAttr (vs->prim, k, cgltf_attribute_type_normal);

		s->tdp[k] = tp ? Gltf_Unpack (tp, 3) : NULL;
		s->tdn[k] = tn ? Gltf_Unpack (tn, 3) : NULL;
		if ((tp && !s->tdp[k]) || (tn && !s->tdn[k]))
			return Gltf_LoadFail (&m->in, "out of memory or unreadable morph target");
	}
	return 1;
}

// the vertex set's positions and normals in frame f (glTF node space) into tpos and tnrm
static void Morph_FrameShape (gmorph_t *m, const gvset_t *vs, const gmorphnode_t *P, int f)
{
	gmorphset_t	*s = &m->set;
	const int	n3 = vs->count * 3, nt = P->nt;
	int			v, k;

	if (P->manim)
	{
		// glTF 2.0 3.7.2.2: base + sum of weight x delta
		const float	*w = P->mw + (size_t)f * nt;

		for (v = 0; v < n3; v++)
		{
			float	sp = s->bpos[v], sn = s->bnrm[v];

			for (k = 0; k < nt; k++)
				if (w[k] != 0)
				{
					if (s->tdp[k])
						sp += w[k] * s->tdp[k][v];
					if (s->tdn[k])
						sn += w[k] * s->tdn[k][v];
				}
			s->tpos[v] = sp;
			s->tnrm[v] = sn;
		}
	}
	else
	{
		const cgltf_accessor	*tp = nt > 0 ? Gltf_TargetAttr (vs->prim, f, cgltf_attribute_type_position) : NULL;
		const cgltf_accessor	*tn = nt > 0 ? Gltf_TargetAttr (vs->prim, f, cgltf_attribute_type_normal) : NULL;
		float					*dpos = tp ? Gltf_Unpack (tp, 3) : NULL;
		float					*dnrm = tn ? Gltf_Unpack (tn, 3) : NULL;

		for (v = 0; v < n3; v++)
		{
			s->tpos[v] = s->bpos[v] + (dpos ? dpos[v] : 0.0f);
			s->tnrm[v] = s->bnrm[v] + (dnrm ? dnrm[v] : 0.0f);
		}
		free (dpos);
		free (dnrm);
	}
}

// frame f's positions of the vertex set: through the node transform into Quake axes, and the frame's bounds
static void Morph_FramePositions (gmorph_t *m, const gvset_t *vs, const gmorphnode_t *P, int f)
{
	rmodel_t	*rm = m->rm;
	rm_frame_t	*fr = &rm->frames[f];
	const float	*tpos = m->set.tpos;
	int			v, j;

	for (v = 0; v < vs->count; v++)
	{
		float	g[3], q[3];
		float	*out = rm->fpos + ((size_t)f * m->nv + vs->base + v) * 3;

		if (P->identity)
		{
			g[0] = tpos[v * 3]; g[1] = tpos[v * 3 + 1]; g[2] = tpos[v * 3 + 2];
		}
		else
		{
			for (j = 0; j < 3; j++)
				g[j] = P->M3[j * 3] * tpos[v * 3] + P->M3[j * 3 + 1] * tpos[v * 3 + 1] + P->M3[j * 3 + 2] * tpos[v * 3 + 2] + P->M[12 + j];
		}
		Gltf_ToQuake (g, q);
		if (!(fabs (q[0]) < GLTF_MAX_COORD && fabs (q[1]) < GLTF_MAX_COORD && fabs (q[2]) < GLTF_MAX_COORD))
		{
			m->bad_value = 1;		// NaN, infinity or absurdly large: the file is refused after the frames
			q[0] = q[1] = q[2] = 0;
		}
		out[0] = q[0]; out[1] = q[1]; out[2] = q[2];
		for (j = 0; j < 3; j++)
		{
			if (q[j] < fr->mins[j]) fr->mins[j] = q[j];
			if (q[j] > fr->maxs[j]) fr->maxs[j] = q[j];
		}
	}
}

// frame f's normals of the vertex set: the real normal, unit length (a zero or non-finite one becomes +z), and its table normal; a normal
// that is not (nearly) a table normal makes the model's base lighting smooth. A normal equal to the previous frame's is copied.
static void Morph_FrameNormals (gmorph_t *m, const gvset_t *vs, const gmorphnode_t *P, int f)
{
	const gmorphset_t	*s = &m->set;
	const size_t		nv = (size_t)m->nv, first = (size_t)f * nv + vs->base;
	float				*fnorm = m->rm->fnorm + first * 3;
	dtrivertx_t			*vframes = m->rm->vframes + first;
	float				*prev_n = s->prev_n;
	byte				*prev_i = s->prev_i;
	int					v, j, smooth = 0;

	for (v = 0; v < vs->count; v++)
	{
		const float	*gn = s->tnrm + v * 3;
		float		*fnp = fnorm + (size_t)v * 3;
		float		g[3], n[3], len, dev;

		if (f > 0 && gn[0] == prev_n[v * 3] && gn[1] == prev_n[v * 3 + 1] && gn[2] == prev_n[v * 3 + 2])
		{
			vframes[v].lightnormalindex = prev_i[v];
			memcpy (fnp, fnp - nv * 3, 3 * sizeof(float));
			continue;
		}
		if (P->identity)
		{
			g[0] = gn[0]; g[1] = gn[1]; g[2] = gn[2];
		}
		else
		{
			for (j = 0; j < 3; j++)
				g[j] = P->N3[j * 3] * gn[0] + P->N3[j * 3 + 1] * gn[1] + P->N3[j * 3 + 2] * gn[2];
		}
		Gltf_ToQuake (g, n);
		prev_i[v] = (byte)Gltf_NormalIndex (n);
		memcpy (prev_n + v * 3, gn, 3 * sizeof(float));
		len = (float)sqrt ((double)n[0] * n[0] + (double)n[1] * n[1] + (double)n[2] * n[2]);
		if (len > 1e-6f && len < 1e6f)
		{
			fnp[0] = n[0] / len; fnp[1] = n[1] / len; fnp[2] = n[2] / len;
		}
		else
		{
			fnp[0] = 0; fnp[1] = 0; fnp[2] = 1;
		}
		dev = 1.0f - (fnp[0] * r_avertexnormals[prev_i[v]][0] + fnp[1] * r_avertexnormals[prev_i[v]][1] + fnp[2] * r_avertexnormals[prev_i[v]][2]);
		if (dev > 2e-4f)
			smooth = 1;
		vframes[v].lightnormalindex = prev_i[v];
	}
	if (smooth)
		m->smooth = 1;
}

// vertex set i: its static attributes, then every frame (the normals in the real pass only)
static int Morph_VertexSet (gmorph_t *m, int i)
{
	const gvset_t		*vs = &m->vsets[i];
	const gmorphnode_t	*P = &m->pl[vs->dn];
	int					f;

	if (!Morph_SetBase (m, vs) || (P->manim && !Morph_SetDeltas (m, vs, P->nt)))
		return 0;
	for (f = 0; f < m->nframes; f++)
	{
		Morph_FrameShape (m, vs, P, f);
		Morph_FramePositions (m, vs, P, f);
		if (!m->in.arena->sizing)
			Morph_FrameNormals (m, vs, P, f);
	}
	return 1;
}

// the split copies take every frame of the vertex they copy
static void Morph_SplitCopies (gmorph_t *m)
{
	rmodel_t	*rm = m->rm;
	const int	nv = m->nv;
	int			e, f;

	for (e = 0; e < m->nextra; e++)
	{
		int		dst = m->nv0 + e, src = m->xsrc[e];

		rm->verts[dst] = rm->verts[src];
		rm->verts[dst].posevert = (unsigned short)dst;
		rm->verts[dst].shadow_z = (byte)(dst % 10);
		for (f = 0; f < m->nframes; f++)
		{
			memcpy (rm->fpos + ((size_t)f * nv + dst) * 3, rm->fpos + ((size_t)f * nv + src) * 3, 3 * sizeof(float));
			memcpy (rm->fnorm + ((size_t)f * nv + dst) * 3, rm->fnorm + ((size_t)f * nv + src) * 3, 3 * sizeof(float));
			rm->vframes[(size_t)f * nv + dst] = rm->vframes[(size_t)f * nv + src];
		}
	}
}

// vertex v of vertex set vs (v >= count: split copy v - count) in tangent frame f: the base tangent plus the frame's TANGENT deltas dt
// (weighted as the position deltas are), through the node transform
static void Morph_FrameTangent (gmorph_t *m, const gvset_t *vs, const gmorphnode_t *P, float **dt, int f, int v)
{
	rmodel_t	*rm = m->rm;
	const float	*w = P->manim ? P->mw + (size_t)f * P->nt : NULL;
	float		t[4];
	int			src, dst, k;

	if (v < vs->count)
	{
		src = v;
		dst = vs->base + v;
	}
	else
	{
		const int	e = v - vs->count;

		if (m->xsrc[e] < vs->base || m->xsrc[e] >= vs->base + vs->count)
			return;
		src = m->xsrc[e] - vs->base;
		dst = m->nv0 + e;
	}
	memcpy (t, m->btan + (size_t)dst * 4, 4 * sizeof(float));
	if (m->tan_deltas)
	{
		if (w)
		{
			for (k = 0; k < P->nt; k++)
				if (w[k] != 0 && dt[k])
				{
					t[0] += w[k] * dt[k][src * 3];
					t[1] += w[k] * dt[k][src * 3 + 1];
					t[2] += w[k] * dt[k][src * 3 + 2];
				}
		}
		else if (f < P->nt && dt[f])
		{
			t[0] += dt[f][src * 3];
			t[1] += dt[f][src * 3 + 1];
			t[2] += dt[f][src * 3 + 2];
		}
	}
	Gltf_TangentToQuake (t, P->identity ? NULL : P->M3, P->detneg, rm->ftan + ((size_t)f * m->nv + dst) * 4);
}

// the tangent of every vertex in every tangent frame (Quake model space, unit xyz, w). Without TANGENT deltas, the base pose only
// (one tangent frame); a one-frame model whose target has tangent deltas has one set with them. 0: out of memory
static int Morph_TangentFrames (gmorph_t *m)
{
	int		i, f, v, k;

	for (i = 0; i < m->nvsets; i++)
	{
		const gvset_t		*vs = &m->vsets[i];
		const gmorphnode_t	*P = &m->pl[vs->dn];
		float				**dt = (float **)calloc ((size_t)P->nt + 1, sizeof(float *));

		if (!dt)
			return 0;
		for (k = 0; k < P->nt && m->tan_deltas; k++)
		{
			const cgltf_accessor	*a = Gltf_TargetAttr (vs->prim, k, cgltf_attribute_type_tangent);

			dt[k] = a ? Gltf_Unpack (a, 3) : NULL;
		}
		for (f = 0; f < m->rm->tan_frames; f++)
			for (v = 0; v < vs->count + m->nextra; v++)
				Morph_FrameTangent (m, vs, P, dt, f, v);
		for (k = 0; k < P->nt; k++)
			free (dt[k]);
		free (dt);
	}
	return 1;
}

static int Morph_Vertices (gmorph_t *m)
{
	int		i;

	for (i = 0; i < m->nvsets; i++)
	{
		if (!Morph_VertexSet (m, i))
			return 0;
		Morph_SetFree (&m->set);
	}
	Morph_SplitCopies (m);
	if (m->need_tan && !m->in.arena->sizing && !Morph_TangentFrames (m))
		return Gltf_LoadFail (&m->in, "out of memory (tangent frames)");
	Gltf_FitShadowZ (m->rm, m->in.orig, m->nv, m->in.arena->sizing);
	if (m->bad_value)
		return Gltf_LoadFail (&m->in, "a vertex position is not finite or out of range");
	return 1;
}

//=============================================================================
// triangles, per primitive in file order; consecutive primitives with the same sub-object and material form one mesh

static int Morph_PrimTriangles (gmorph_t *m, int d, cgltf_size ci, int part)
{
	const cgltf_primitive	*p = &m->in.dnl[d]->mesh->primitives[ci];
	const cgltf_size		vcount = cgltf_find_accessor (p, cgltf_attribute_type_position, 0)->count;
	const int				base = m->vsets[m->pset[part]].base, flip = m->pl[d].flip, mat = Gltf_PrimMaterial (m->in.data, p);
	const int				*pc = m->pcorner ? m->pcorner[part] : NULL;		// the corner's vertex after the tangent split
	cgltf_size				count = Gltf_PrimIndices (p), t;
	unsigned short			*out;
	int						obj = 0, k, zuv = 0, n;

	Gltf_PrimSubobject (m->in.data, p, &obj);
	if (obj > m->maxobj)
		m->maxobj = obj;
	count -= count % 3;
	if (!count)
		return 1;
	if (m->nmesh == 0 || m->meshes[m->nmesh - 1].object != obj || m->meshes[m->nmesh - 1].material != mat)
	{
		m->meshes[m->nmesh].object = obj;
		m->meshes[m->nmesh].first_index = m->nidx;
		m->meshes[m->nmesh].num_indexes = 0;
		m->meshes[m->nmesh].material = mat;
		m->nmesh++;
	}
	out = m->indexes + m->nidx;
	for (t = 0; t < count; t += 3, out += 3)
	{
		cgltf_size	ix[3];

		for (k = 0; k < 3; k++)
		{
			ix[k] = p->indices ? cgltf_accessor_read_index (p->indices, t + k) : t + k;
			if (ix[k] >= vcount)
				return Gltf_LoadFail (&m->in, "index %u outside the vertex array", (unsigned)ix[k]);
		}
		zuv += Gltf_ZeroUvTri (p, ix);
		if (pc)
		{
			out[0] = (unsigned short)pc[t];
			out[1] = (unsigned short)pc[t + (flip ? 2 : 1)];
			out[2] = (unsigned short)pc[t + (flip ? 1 : 2)];
		}
		else
		{
			out[0] = (unsigned short)(base + ix[0]);
			out[1] = (unsigned short)(base + ix[flip ? 2 : 1]);
			out[2] = (unsigned short)(base + ix[flip ? 1 : 2]);
		}
	}
	n = (int)count;
	m->meshes[m->nmesh - 1].num_indexes += n;
	m->nidx += n;
	m->ntri += n / 3;
	m->zuv += zuv;
	return 1;
}

static int Morph_Triangles (gmorph_t *m)
{
	const gltf_load_t	*in = &m->in;
	size_t				total_idx = 0;
	int					d, part = 0;
	cgltf_size			ci;

	for (d = 0; d < in->ndn; d++)
		for (ci = 0; ci < in->dnl[d]->mesh->primitives_count; ci++)
			total_idx += Gltf_PrimIndices (&in->dnl[d]->mesh->primitives[ci]);
	m->indexes = (unsigned short *)malloc ((total_idx + 3) * sizeof(unsigned short));
	m->meshes = (rm_mesh_t *)calloc (m->nparts + 1, sizeof(rm_mesh_t));
	if (!m->indexes || !m->meshes)
		return Gltf_LoadFail (in, "out of memory");
	for (d = 0; d < in->ndn; d++)
		for (ci = 0; ci < in->dnl[d]->mesh->primitives_count; ci++, part++)
			if (!Morph_PrimTriangles (m, d, ci, part))
				return 0;
	if (m->ntri == 0)
		return Gltf_LoadFail (in, "no triangles");
	return 1;
}

// the triangles and meshes into the model, the materials and the emitters
static void Morph_Finish (gmorph_t *m)
{
	const gltf_load_t	*in = &m->in;
	rm_arena_t			*arena = in->arena;
	rmodel_t			*rm = m->rm;

	rm->num_tris = m->ntri;
	rm->maxobj = m->maxobj;
	rm->num_indexes = m->nidx;
	rm->indexes = (unsigned short *)RM_AllocArray (arena, m->nidx, sizeof(unsigned short));
	memcpy (rm->indexes, m->indexes, (size_t)m->nidx * sizeof(unsigned short));
	rm->num_meshes = m->nmesh;
	rm->meshes = (rm_mesh_t *)RM_AllocArray (arena, m->nmesh, sizeof(rm_mesh_t));
	memcpy (rm->meshes, m->meshes, (size_t)m->nmesh * sizeof(rm_mesh_t));
	rm->report.groups = m->nparts;
	rm->report.maxobj = m->maxobj;
	rm->smooth = m->smooth;
	rm->bad_normals = m->badn;
	strcpy (rm->bad_normal_msg, m->badmsg);
	rm->zero_uv_tris = m->zuv;
	Gltf_Materials (in, rm);
	Gltf_AttachEmitters (arena, rm, in->orig, in->data, in->dnl[0], in->name, in->verbose && !arena->sizing);
	if (in->verbose && !arena->sizing)
		R_Printf (PRINT_DEVELOPER, "%s: glTF replacement: %i mesh node(s), %i vertices, %i triangles, %i frames (%s), %i meshes, winding %s, %i emitters\n",
			in->name, in->ndn, m->nv, m->ntri, m->nframes, m->manim ? "weights animation" : "one morph target per frame", m->nmesh, m->pl[0].flip ? "flipped" : "kept",
			rm->num_emitters);
}

//=============================================================================

rmodel_t *Gltf_LoadMorph (const gltf_load_t *in)
{
	gmorph_t	m;
	rmodel_t	*rm = NULL;

	memset (&m, 0, sizeof(m));
	m.in = *in;
	m.maxobj = -1;
	if (Morph_Plans (&m) && Morph_VertexSets (&m) && Morph_Tangents (&m) && Morph_Model (&m) && Morph_Vertices (&m) && Morph_Triangles (&m))
	{
		Morph_Finish (&m);
		rm = m.rm;
	}
	Morph_Free (&m);
	return rm;
}
