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
 * gl_rmgpu.c: GPU posing and lighting of MD2 / MDX models and morph-target glTF replacements.
 *
 * Buffers per model (static, built at load):
 *   stat  per render vertex: float s, t, shadow_z                         (12 bytes)
 *   pos   per frame, per render vertex: x, y, z, normal index            (Q8: 4 unsigned bytes; glTF: 4 floats = 16 bytes)
 *   ibo   rmodel_t.indexes (GL_TRIANGLES, unsigned short)
 *   nrm   per frame, per render vertex: the normal as 4 normalised shorts (8 bytes), built when a draw first needs normals
 *         (directional lighting, reflection, shell); a model never drawn that way never pays for it
 * The frame and the old frame are the same buffer bound twice at two offsets (GLA_POSITION / GLA_POSITION_OLD).
 *
 * One vertex shader source, variants by #define (no run-time branching on the entity, no dynamic loops; the only non-constant
 * indexing is of uniform arrays): lighting BASE (shadedots row), CONST (one colour), DIR (12 lights); SHELL; REFL (reflection
 * texcoords, per-entity or per-vertex line of sight); SHADOW_MD2 / SHADOW_MDX / SHADOW_MDX_DIR. Every variant computes the
 * posed position with the same expression and declares gl_Position invariant: the reflection pass and the skin pass of a
 * reflective model draw at equal depth (GL_LEQUAL) and must agree to the bit.
 * Fog (GL_EXP) and texenv MODULATE are done in the fragment shader (fixed-function fog and texturing do not apply to a
 * program); alpha test, blending and depth state stay fixed-function.
 */
#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_glstate.h"
#include "gl_core.h"
#include "ref_shaders.h"
#include "gl_prof.h"
#include "gl_rmodel.h"
#include "gl_rmgpu.h"

typedef struct rm_gpu_s
{
	glbuf_t		stat, pos, nrm, ibo;
	glbuf_t		tan;				// tangents (4 normalised shorts: xyz, w) per render vertex, tan_frames sets; only for a pbr normal map
	int			tan_frames;			// 0: no tangent stream; 1: static (skeletal, or morph without tangent deltas); frames: per frame
	int			pos_stride;			// 4 (Q8) or 16 (float)
	int			bytes;				// allocated for the model, normal stream included
	int			frames, verts;
	int			skin;				// skeletal replacement: pos holds the bind-pose skin stream (28 bytes per vertex), no per-frame positions
} rm_gpu_t;

int				rmg_check_errors, rmg_errors_seen;
int				rmg_late_progs, rmg_late_bufs;		// built / created at a draw (not at a model's load) since the map load
static int		rmg_loading;
static glbuf_t	rmg_shellstream;			// (defined with the draw below)
static void RMG_Late (const char *what, const char *name)
{
	if (rmg_loading)
		return;
	if (*what == 'p')
		rmg_late_progs++;
	else
		rmg_late_bufs++;
	R_Printf (PRINT_ALL, "model %s %s made at a draw (frame %d)\n", what, name, r_framecount);
}

void RMG_Loading (int on)
{
	rmg_loading = on;
}

void RMG_LateReset (void)
{
	rmg_late_progs = rmg_late_bufs = 0;
}
static int		rmg_total_bytes, rmg_total_nrm_bytes, rmg_models, rmg_total_tan_bytes;

//=============================================================================
// the model program (shaders/model.vert.glsl, model.frag.glsl)

typedef struct
{
	glprog_t	prog;
	int			built, failed;
	int			thirdv, nw;
	int			pfloor, pdl, popt;
	int			frontv, backv, move, shade, alpha, dots, lvec, lcol, frac, rot, trans, vieworg, los, shadevec, lheight, height;
	int			fogon, tex, usetex;
	int			ldir, sdir, scol, eye, mat, env, mrtex, rf, bones;
	int			props, penv, dlpos, dlcol;
	int			bxf, mxf, exf, emis, emuse, emtex, ffront, shadeb;
	const float	*dots_loaded;		// the shadedots row last uploaded (rows are static arrays)
} rmg_prog_t;

#define RMG_NUM_VARIANTS	32768
static rmg_prog_t	*rmg_progs[RMG_NUM_VARIANTS];
static char			*rmg_vs, *rmg_fs;

// variant key: bits 0-1 light, 2 shell, 3 refl, 4 refl_vlos, 5-6 shadow, 7 spec, 8 env, 9 metallicRoughness texture, 10 skin, 11 blend3 (third frame stream),
// 12 props (property values that differ from the compiled-in literals, as uniforms), 13 per-vertex dynamic lights (with props),
// 14 glTF material extras (double-sided lighting, emission, texture transforms; lit pass-0 draws only)
static int RMG_Key (const rmg_draw_t *d)
{
	return (d->light & 3) | (d->shell ? 4 : 0) | (d->refl ? 8 : 0) | (d->refl_vlos ? 16 : 0) | ((d->shadow & 3) << 5) | ((d->spec && !d->shadow) ? 128 : 0) | ((d->spec == 2 && !d->shadow) ? 256 : 0) | ((d->spec && d->mr && !d->shadow) ? 512 : 0) | (d->skin ? 1024 : 0) | ((d->blend3 && !d->skin) ? 2048 : 0)
		| ((d->props && !d->shadow) ? 4096 : 0) | ((d->props && d->dlights && !d->shadow && !d->shell) ? 8192 : 0) | ((d->matx && !d->shadow && !d->shell && !d->refl) ? 16384 : 0);
}

static rmg_prog_t *RMG_Program (int key)
{
	rmg_prog_t	*p = rmg_progs[key];
	char		defs[512], name[48];
	unsigned	prev_prog = GLP_Current ();
	static const char *lightname[] = { "LIGHT_BASE", "LIGHT_CONST", "LIGHT_DIR", "LIGHT_SMOOTH" };
	static const char *shadowname[] = { NULL, "SHADOW_MD2", "SHADOW_MDX", "SHADOW_MDX_DIR" };

	if (!p)
		p = rmg_progs[key] = (rmg_prog_t *)R_Calloc (1, sizeof (*p), "RMG_Program");
	if (p->built)
		return p;
	if (p->failed)
		return NULL;
	if (!rmg_vs)
	{
		size_t	nv = strlen (glsl_fog_vertex) + strlen (glsl_model_vert) + 1, nf = strlen (glsl_fog_fragment) + strlen (glsl_model_frag) + 1;

		rmg_vs = (char *)R_Malloc (nv, "RMG_Program");
		rmg_fs = (char *)R_Malloc (nf, "RMG_Program");
		sprintf (rmg_vs, "%s%s", glsl_fog_vertex, glsl_model_vert);
		sprintf (rmg_fs, "%s%s", glsl_fog_fragment, glsl_model_frag);
	}
	defs[0] = 0;
	if (((key >> 5) & 3))
		sprintf (defs + strlen (defs), "#define %s\n", shadowname[(key >> 5) & 3]);
	else
		sprintf (defs + strlen (defs), "#define %s\n", lightname[key & 3]);
	if (key & 4)
		strcat (defs, "#define SHELL\n");
	if (key & 8)
		strcat (defs, "#define REFL\n");
	if (key & 16)
		strcat (defs, "#define REFL_VLOS\n");
	if (key & 128)
		strcat (defs, "#define SPEC\n");
	if (key & 256)
		strcat (defs, "#define ENV\n");
	if (key & 512)
		strcat (defs, "#define MR\n");
	if (key & 1024)
		sprintf (defs + strlen (defs), "#define SKIN\n#define PAL %d\n", RM_PaletteSize ());
	if (key & 2048)
		strcat (defs, "#define BLEND3\n");
	if (key & 4096)
		strcat (defs, "#define PROPS\n");
	if (key & 8192)
		strcat (defs, "#define DLIGHTS\n");
	if (key & 16384)
		strcat (defs, "#define MATX\n");
	sprintf (name, "rm_%02x", key);
	RMG_Late ("program", name);
	if (!GLP_Build (&p->prog, name, rmg_vs, rmg_fs, defs, glp_attrib_names, GLA_COUNT))
	{
		p->failed = 1;
		ri.Sys_Error (ERR_FATAL, "model shader variant %s failed to build (see the log above)", name);
		return NULL;
	}
	p->frontv = GLP_Uniform (&p->prog, "u_frontv");
	p->backv = GLP_Uniform (&p->prog, "u_backv");
	p->thirdv = GLP_Uniform (&p->prog, "u_thirdv");
	p->nw = GLP_Uniform (&p->prog, "u_nw");
	p->move = GLP_Uniform (&p->prog, "u_move");
	p->shade = GLP_Uniform (&p->prog, "u_shade");
	p->alpha = GLP_Uniform (&p->prog, "u_alpha");
	p->dots = GLP_Uniform (&p->prog, "u_dots");
	p->lvec = GLP_Uniform (&p->prog, "u_lvec");
	p->lcol = GLP_Uniform (&p->prog, "u_lcol");
	p->pfloor = GLP_Uniform (&p->prog, "u_pfloor");
	p->pdl = GLP_Uniform (&p->prog, "u_pdl");
	p->popt = GLP_Uniform (&p->prog, "u_popt");
	p->frac = GLP_Uniform (&p->prog, "u_frac");
	p->rot = GLP_Uniform (&p->prog, "u_rot");
	p->trans = GLP_Uniform (&p->prog, "u_trans");
	p->vieworg = GLP_Uniform (&p->prog, "u_vieworg");
	p->los = GLP_Uniform (&p->prog, "u_los");
	p->shadevec = GLP_Uniform (&p->prog, "u_shadevec");
	p->lheight = GLP_Uniform (&p->prog, "u_lheight");
	p->height = GLP_Uniform (&p->prog, "u_height");
	p->fogon = GLP_Uniform (&p->prog, "u_fogon");
	p->tex = GLP_Uniform (&p->prog, "u_tex");
	p->usetex = GLP_Uniform (&p->prog, "u_usetex");
	p->ldir = GLP_Uniform (&p->prog, "u_ldir");
	p->sdir = GLP_Uniform (&p->prog, "u_sdir");
	p->scol = GLP_Uniform (&p->prog, "u_scol");
	p->eye = GLP_Uniform (&p->prog, "u_eye");
	p->mat = GLP_Uniform (&p->prog, "u_mat");
	p->env = GLP_Uniform (&p->prog, "u_env");
	GLP_Set1i (&p->prog, p->tex, 0);
	p->mrtex = GLP_Uniform (&p->prog, "u_mr");
	p->rf = GLP_Uniform (&p->prog, "u_rf");
	p->bones = GLP_Uniform (&p->prog, "u_bones");
	p->props = GLP_Uniform (&p->prog, "u_props");
	p->penv = GLP_Uniform (&p->prog, "u_penv");
	p->dlpos = GLP_Uniform (&p->prog, "u_dlpos");
	p->dlcol = GLP_Uniform (&p->prog, "u_dlcol");
	p->bxf = GLP_Uniform (&p->prog, "u_bxf");
	p->mxf = GLP_Uniform (&p->prog, "u_mxf");
	p->exf = GLP_Uniform (&p->prog, "u_exf");
	p->emis = GLP_Uniform (&p->prog, "u_emis");
	p->emuse = GLP_Uniform (&p->prog, "u_emuse");
	p->emtex = GLP_Uniform (&p->prog, "u_emtex");
	p->ffront = GLP_Uniform (&p->prog, "u_ffront");
	p->shadeb = GLP_Uniform (&p->prog, "u_shadeb");
	GLP_Set1i (&p->prog, p->env, 1);
	GLP_Set1i (&p->prog, p->mrtex, 2);
	GLP_Set1i (&p->prog, p->emtex, 3);
	GLP_UseId (prev_prog);		// the sampler setup bound it; a build at load must not leave it bound for the loading screen
	p->dots_loaded = NULL;
	p->built = 1;
	return p;
}

//=============================================================================
// per-model buffers

typedef struct { float s, t, z; } rmg_svert_t;

static void RMG_Normal16 (const float *n, short *out)
{
	out[0] = (short)(n[0] * 32767.0f + (n[0] < 0 ? -0.5f : 0.5f));
	out[1] = (short)(n[1] * 32767.0f + (n[1] < 0 ? -0.5f : 0.5f));
	out[2] = (short)(n[2] * 32767.0f + (n[2] < 0 ? -0.5f : 0.5f));
	out[3] = 0;
}

int RMG_HasTangents (const rmodel_t *rm)
{
	return rm->gpu && rm->gpu->tan.id;
}

int RMG_Bytes (const rmodel_t *rm)
{
	return rm->gpu ? rm->gpu->bytes : 0;
}

static void RMG_EnsureNormals (rmodel_t *rm);

// The variants an ordinary scene draws (the four lights, shells and the three shadow styles, each with and without the third frame stream) are built at
// the first model registration, not at the first draw (it was a 0.6-1 ms hitch per variant in the middle of a frame). Others (reflection,
// specular, props, skin) still build on first use: their keys depend on the entity and its properties.
static void RMG_WarmPrograms (void)
{
	static int	done;
	static const int	keys[] = { 0, 1, 2, 3, 4, 5, 6, 7, 0x20, 0x40, 0x60 };
	int			i;

	if (done)
		return;
	done = 1;
	for (i = 0; i < (int)(sizeof(keys) / sizeof(keys[0])); i++)
	{
		RMG_Program (keys[i]);
		RMG_Program (keys[i] | 2048);
	}
}

void RMG_Upload (rmodel_t *rm)
{
	rm_gpu_t	*g;
	int			nv = rm->num_verts, nf = rm->num_frames, np = rm->num_poseverts, f, v;
	size_t		stride = rm->fpos ? 16 : 4, bytes;
	byte		*buf;
	rmg_svert_t	*sv;

	if (rm->gpu || nv <= 0 || rm->num_indexes <= 0)
		return;
	bytes = rm->skel ? (size_t)nv * 28 : (size_t)nf * nv * stride;
	if (bytes > (size_t)256 << 20)
	{
		R_Printf (PRINT_ALL, "RMG_Upload: model too large for the GPU path (%u MB), not drawn\n", (unsigned)(bytes >> 20));
		return;
	}
	g = (rm_gpu_t *)R_Calloc (1, sizeof (*g), "RMG_Upload");
	g->pos_stride = rm->skel ? 28 : (int)stride;
	g->skin = rm->skel != NULL;
	g->frames = nf;
	g->verts = nv;

	sv = (rmg_svert_t *)R_Malloc ((size_t)nv * sizeof (*sv), "RMG_Upload");
	for (v = 0; v < nv; v++)
	{
		sv[v].s = rm->verts[v].st[0];
		sv[v].t = rm->verts[v].st[1];
		sv[v].z = (float)rm->verts[v].shadow_z;
	}
	GLB_CreateStatic (&g->stat, GLC_ARRAY_BUFFER, sv, nv * (int)sizeof (*sv));
	free (sv);

	buf = (byte *)R_Malloc (bytes, "RMG_Upload");
	if (rm->skel)
	{
		// the bind pose, normal, palette-local joints and weights of every vertex; the pose is in the joint matrices of each draw
		for (v = 0; v < nv; v++)
		{
			const rm_skinvert_t	*sv2 = &rm->skel->verts[rm->verts[v].posevert];
			byte				*o = buf + (size_t)v * 28;

			memcpy (o, sv2->pos, 12);
			RMG_Normal16 (sv2->nrm, (short *)(o + 12));
			memcpy (o + 20, sv2->lj, 4);
			memcpy (o + 24, sv2->w, 4);
		}
	}
	else if (!rm->fpos)
	{
		for (f = 0; f < nf; f++)
		{
			const dtrivertx_t	*fr = rm->vframes + (size_t)f * np;
			byte				*o = buf + (size_t)f * nv * 4;

			for (v = 0; v < nv; v++, o += 4)
			{
				const dtrivertx_t *t = &fr[rm->verts[v].posevert];

				o[0] = t->v[0]; o[1] = t->v[1]; o[2] = t->v[2]; o[3] = t->lightnormalindex;
			}
		}
	}
	else
	{
		for (f = 0; f < nf; f++)
		{
			const dtrivertx_t	*fr = rm->vframes + (size_t)f * np;
			const float			*fp = rm->fpos + (size_t)f * np * 3;
			float				*o = (float *)(buf + (size_t)f * nv * 16);

			for (v = 0; v < nv; v++, o += 4)
			{
				int pv = rm->verts[v].posevert;

				o[0] = fp[pv * 3]; o[1] = fp[pv * 3 + 1]; o[2] = fp[pv * 3 + 2];
				o[3] = (float)fr[pv].lightnormalindex;
			}
		}
	}
	GLB_CreateStatic (&g->pos, GLC_ARRAY_BUFFER, buf, (int)bytes);
	free (buf);
	GLB_CreateStatic (&g->ibo, GLC_ELEMENT_ARRAY_BUFFER, rm->indexes, rm->num_indexes * (int)sizeof (unsigned short));
	g->bytes = g->stat.size + g->pos.size + g->ibo.size;
	rm->gpu = g;
	rmg_loading = 1;
	if (!rmg_shellstream.id)
		GLB_CreateStream (&rmg_shellstream, GLC_ARRAY_BUFFER, 1 << 20);		// the shell stream at the first model's load, not at the first shell
	rmg_total_bytes += g->bytes;
	rmg_models++;
	RMG_WarmPrograms ();
	if (!g->skin)
		RMG_EnsureNormals (rm);		// the normal stream at load, not at the model's first lit draw (a 7-8 ms hitch for a large model)
	if (rm->ftan && RM_PbrNeedsTangents (rm))
	{
		// the tangent stream of a model with a pbr normal map (no stream, no memory, no attribute for any other model)
		int		tf = rm->tan_frames > 0 ? rm->tan_frames : 1;
		size_t	tb = (size_t)tf * nv * 8;
		short	*tbuf = (short *)malloc (tb);

		if (tbuf)
		{
			for (f = 0; f < tf; f++)
				for (v = 0; v < nv; v++)
				{
					const float	*t = rm->ftan + ((size_t)f * np + rm->verts[v].posevert) * 4;
					short		*o = tbuf + ((size_t)f * nv + v) * 4;

					RMG_Normal16 (t, o);
					o[3] = t[3] < 0 ? -32767 : 32767;
				}
			GLB_CreateStatic (&g->tan, GLC_ARRAY_BUFFER, tbuf, (int)tb);
			free (tbuf);
			g->tan_frames = tf;
			g->bytes += g->tan.size;
			rmg_total_bytes += g->tan.size;
			rmg_total_tan_bytes += g->tan.size;
		}
	}
	rmg_loading = 0;
	R_Printf (PRINT_DEVELOPER, "model buffers: %d vertices x %d frames, %.2f MB (%d bytes, tangent stream %d bytes)%s\n", nv, nf, g->bytes / 1048576.0,
		g->bytes, g->tan.size, rm->skel ?" (skinned: bind pose, joints, weights)" : (rm->fpos ? " (float positions)" : ""));
}

static void RMG_EnsureNormals_ (rmodel_t *rm);
static void RMG_EnsureNormals (rmodel_t *rm)
{
	PROF_BEGIN (PROF_AL_NORMALS);
	RMG_EnsureNormals_ (rm);
	PROF_END (PROF_AL_NORMALS);
}

static void RMG_EnsureNormals_ (rmodel_t *rm)
{
	rm_gpu_t	*g = rm->gpu;
	int			nv = g->verts, nf = g->frames, np = rm->num_poseverts, f, v;
	short		*buf;
	size_t		bytes = (size_t)nf * nv * 8;

	if (g->nrm.id)
		return;
	RMG_Late ("buffer", "normal stream");
	buf = (short *)R_Malloc (bytes, "RMG_EnsureNormals_");
	for (f = 0; f < nf; f++)
	{
		const dtrivertx_t	*fr = rm->vframes + (size_t)f * np;
		short				*o = buf + (size_t)f * nv * 4;

		for (v = 0; v < nv; v++, o += 4)
		{
			if (rm->fnorm && rm->props.normals != RMP_NORMALS_TABLE)
			{
				// normals = file / smooth: the real ones (a glTF replacement's, or computed at load)
				RMG_Normal16 (rm->fnorm + ((size_t)f * np + rm->verts[v].posevert) * 3, o);
			}
			else
			{
				int idx = fr[rm->verts[v].posevert].lightnormalindex;

				if (idx < NUMVERTEXNORMALS)
					RMG_Normal16 (r_avertexnormals[idx], o);
				else
					o[0] = o[1] = o[2] = o[3] = 0;
			}
		}
	}
	GLB_CreateStatic (&g->nrm, GLC_ARRAY_BUFFER, buf, (int)bytes);
	free (buf);
	g->bytes += g->nrm.size;
	rmg_total_bytes += g->nrm.size;
	rmg_total_nrm_bytes += g->nrm.size;
}

void RMG_Free (rmodel_t *rm)
{
	rm_gpu_t	*g = rm->gpu;

	if (!g)
		return;
	rmg_total_bytes -= g->bytes;
	if (g->nrm.id)
		rmg_total_nrm_bytes -= g->nrm.size;
	if (g->tan.id)
		rmg_total_tan_bytes -= g->tan.size;
	rmg_models--;
	GLB_Free (&g->stat);
	GLB_Free (&g->pos);
	GLB_Free (&g->nrm);
	GLB_Free (&g->tan);
	GLB_Free (&g->ibo);
	free (g);
	rm->gpu = NULL;
}

void RMG_PrintTotals (void)
{
	char	tan[64] = "";

	r_logstats.map.model_buffers = rmg_models;		// gl_logstats.c
	r_logstats.map.model_bytes = rmg_total_bytes;
	if (rmg_total_tan_bytes)
		Com_sprintf (tan, sizeof(tan), ", tangent streams %.2f MB", rmg_total_tan_bytes / 1048576.0);		// only when a model has one
	R_Printf (PRINT_DEVELOPER, "model buffers: %d models, %.2f MB (normal streams %.2f MB%s), vertex uniform limit %d components, %d joints per draw (skeletal models); made at a draw since the map load: %d programs, %d buffers\n",
		rmg_models, rmg_total_bytes / 1048576.0, rmg_total_nrm_bytes / 1048576.0, tan, glcaps.max_vertex_uniform_components, RM_PaletteSize (), rmg_late_progs, rmg_late_bufs);
}

//=============================================================================
// the draw

static const glvattr_t rmg_a_stat[] = { { GLA_TEXCOORD0, 2, GL_FLOAT, 0, 0 }, { GLA_MISC, 1, GL_FLOAT, 0, 8 } };
static const glvformat_t rmg_f_stat = { rmg_a_stat, 2, 12 };
static const glvattr_t rmg_a_pos_q8[] = { { GLA_POSITION, 4, GL_UNSIGNED_BYTE, 0, 0 } };
static const glvattr_t rmg_a_old_q8[] = { { GLA_POSITION_OLD, 4, GL_UNSIGNED_BYTE, 0, 0 } };
static const glvformat_t rmg_f_pos_q8 = { rmg_a_pos_q8, 1, 4 }, rmg_f_old_q8 = { rmg_a_old_q8, 1, 4 };
static const glvattr_t rmg_a_pos_f[] = { { GLA_POSITION, 4, GL_FLOAT, 0, 0 } };
static const glvattr_t rmg_a_old_f[] = { { GLA_POSITION_OLD, 4, GL_FLOAT, 0, 0 } };
static const glvformat_t rmg_f_pos_f = { rmg_a_pos_f, 1, 16 }, rmg_f_old_f = { rmg_a_old_f, 1, 16 };
static const glvattr_t rmg_a_nrm[] = { { GLA_NORMAL, 4, GL_SHORT, 1, 0 } };
static const glvattr_t rmg_a_nrm_old[] = { { GLA_NORMAL_OLD, 4, GL_SHORT, 1, 0 } };
static const glvformat_t rmg_f_nrm = { rmg_a_nrm, 1, 8 }, rmg_f_nrm_old = { rmg_a_nrm_old, 1, 8 };
static const glvattr_t rmg_a_3_q8[] = { { GLA_POSITION_3, 4, GL_UNSIGNED_BYTE, 0, 0 } };
static const glvattr_t rmg_a_3_f[] = { { GLA_POSITION_3, 4, GL_FLOAT, 0, 0 } };
static const glvattr_t rmg_a_nrm_3[] = { { GLA_NORMAL_3, 4, GL_SHORT, 1, 0 } };
static const glvformat_t rmg_f_3_q8 = { rmg_a_3_q8, 1, 4 }, rmg_f_3_f = { rmg_a_3_f, 1, 16 }, rmg_f_nrm_3 = { rmg_a_nrm_3, 1, 8 };
static const glvattr_t rmg_a_skin[] = { { GLA_POSITION, 3, GL_FLOAT, 0, 0 }, { GLA_NORMAL, 4, GL_SHORT, 1, 12 }, { GLA_JOINTS, 4, GL_UNSIGNED_BYTE, 0, 20 }, { GLA_WEIGHTS, 4, GL_UNSIGNED_BYTE, 1, 24 } };
static const glvformat_t rmg_f_skin = { rmg_a_skin, 4, 28 };
static const glvattr_t rmg_a_snrm[] = { { GLA_NORMAL, 3, GL_FLOAT, 0, 0 } };
static const glvformat_t rmg_f_snrm = { rmg_a_snrm, 1, 12 };

static const glvattr_t rmg_a_tan[] = { { GLA_TANGENT, 4, GL_SHORT, 1, 0 } };
static const glvattr_t rmg_a_tan_old[] = { { GLA_TANGENT_OLD, 4, GL_SHORT, 1, 0 } };
static const glvattr_t rmg_a_tan_3[] = { { GLA_TANGENT_3, 4, GL_SHORT, 1, 0 } };
static const glvformat_t rmg_f_tan = { rmg_a_tan, 1, 8 }, rmg_f_tan_old = { rmg_a_tan_old, 1, 8 }, rmg_f_tan_3 = { rmg_a_tan_3, 1, 8 };

static glbuf_t	rmg_shellstream;

#define RMG_POSEDSTREAM_BYTES	(4 << 20)	// a draw needs at most RM_MAX_RENDERVERTS x 32 bytes

static glbuf_t	rmg_posedstream;			// the posed points of the entities' draws (made at the first posed entity)
static int		rmg_posedtried;				// rmg_posedstream was asked for: it is not asked for again after a failure

// the posed points last streamed: the entity's later runs and passes of the same frame draw from them again
static struct
{
	const rm_posed_t	*posed;
	int					framecount, orphans;
	int					pos, nrm, tan;		// offsets in rmg_posedstream; tan -1 without tangents
} rmg_posedlast;

// what the current draw's streams are (GLV_Draw consumes the recorded streams, so every run records them again)
static struct
{
	rm_gpu_t	*g;
	rmg_prog_t	*prog;
	struct rmg_pbrprog_s	*pbrprog;		// a pbr run (prog NULL then)
	int			frame, oldframe, frame3, blend3;
	int			use_nrm, use_snrm, snrm_off;
	int			use_tan;					// the tangent streams (a pbr normal map)
	int			posed;						// the positions, normals and tangents come from rmg_posedstream (rmg_posedlast)
} rmg_cur;

int RMG_PosedStream (void)
{
	if (!rmg_posedtried)
	{
		rmg_posedtried = 1;
		RMG_Late ("buffer", "posed stream");
		GLB_CreateStream (&rmg_posedstream, GLC_ARRAY_BUFFER, RMG_POSEDSTREAM_BYTES);
		if (!rmg_posedstream.id)
			R_Printf (PRINT_DEVELOPER, "no posed stream: posed entities are drawn from their frames\n");
	}
	return rmg_posedstream.id != 0;
}

// the posed points of the draw into the stream once per entity and frame, per render vertex: positions as four floats (the
// shader's float format), then normals and tangents as four normalised shorts. 0 when the stream cannot hold them.
static int RMG_StreamPosed (const rmg_draw_t *d)
{
	const rmodel_t		*rm = d->rm;
	const rm_posed_t	*p = d->posed;
	const int			nv = rm->gpu->verts, tan_bytes = p->tan ? nv * 8 : 0;
	float				*pos;
	short				*nrm, *tan;
	int					off, v;

	if (rmg_posedlast.posed == p && rmg_posedlast.framecount == r_framecount && rmg_posedlast.orphans == glb_stats.orphans)
		return 1;
	pos = (float *)GLB_StreamAlloc (&rmg_posedstream, nv * 24 + tan_bytes, 4, &off);
	if (!pos)
		return 0;
	nrm = (short *)(pos + nv * 4);
	tan = nrm + nv * 4;
	for (v = 0; v < nv; v++)
	{
		const int	pv = rm->verts[v].posevert;
		float		*at = pos + v * 4;

		VectorCopy (p->pos[pv], at);
		at[3] = 0;
		RMG_Normal16 (p->nrm[pv], nrm + v * 4);
		if (tan_bytes)
		{
			RMG_Normal16 (p->tan[pv], tan + v * 4);
			tan[v * 4 + 3] = p->tan[pv][3] < 0 ? -32767 : 32767;
		}
	}
	GLB_StreamCommit (&rmg_posedstream);
	rmg_posedlast.posed = p;
	rmg_posedlast.framecount = r_framecount;
	rmg_posedlast.orphans = glb_stats.orphans;
	rmg_posedlast.pos = off;
	rmg_posedlast.nrm = off + nv * 16;
	rmg_posedlast.tan = tan_bytes ? off + nv * 24 : -1;
	return 1;
}

// the draw's posed points, when it has some. 0 when they cannot be streamed (RMG_PosedStream said the stream is there, so
// this does not happen): the run is not drawn and nothing is left bound
static int RMG_BeginPosed (const rmg_draw_t *d)
{
	rmg_cur.posed = d->posed != NULL;
	if (!d->posed || RMG_StreamPosed (d))
		return 1;
	RMG_End ();
	return 0;
}

// the posed points as the streams of the frame path: one position, the old position the same, the normals and tangents likewise
// (a model with a tangent stream has its tangents posed: both come from the same tangents)
static void RMG_SetPosedStreams (void)
{
	GLV_SetStream (&rmg_f_pos_f, &rmg_posedstream, rmg_posedlast.pos);
	GLV_SetStream (&rmg_f_old_f, &rmg_posedstream, rmg_posedlast.pos);
	if (rmg_cur.use_nrm)
	{
		GLV_SetStream (&rmg_f_nrm, &rmg_posedstream, rmg_posedlast.nrm);
		GLV_SetStream (&rmg_f_nrm_old, &rmg_posedstream, rmg_posedlast.nrm);
	}
	if (rmg_cur.use_tan && rmg_posedlast.tan >= 0)
	{
		GLV_SetStream (&rmg_f_tan, &rmg_posedstream, rmg_posedlast.tan);
		GLV_SetStream (&rmg_f_tan_old, &rmg_posedstream, rmg_posedlast.tan);
	}
}

// the draw reads normals: the model's own (made now, if they were not made at load), or the posed ones
static void RMG_UseNormals (const rmg_draw_t *d)
{
	if (!d->posed)
		RMG_EnsureNormals (d->rm);
	rmg_cur.use_nrm = 1;
}

static void RMG_SetStreams (void)
{
	rm_gpu_t	*g = rmg_cur.g;

	GLV_SetStream (&rmg_f_stat, &g->stat, 0);
	if (rmg_cur.posed)
	{
		RMG_SetPosedStreams ();
		return;
	}
	if (rmg_cur.use_tan)
	{
		// the tangents; one static set (skeletal, morph without tangent deltas) or one per frame
		int		tf = g->tan_frames > 1;

		GLV_SetStream (&rmg_f_tan, &g->tan, tf ? rmg_cur.frame * g->verts * 8 : 0);
		if (!g->skin)
		{
			GLV_SetStream (&rmg_f_tan_old, &g->tan, tf ? rmg_cur.oldframe * g->verts * 8 : 0);
			if (rmg_cur.blend3)
				GLV_SetStream (&rmg_f_tan_3, &g->tan, tf ? rmg_cur.frame3 * g->verts * 8 : 0);
		}
	}
	if (g->skin)
	{
		GLV_SetStream (&rmg_f_skin, &g->pos, 0);
		return;
	}
	if (g->pos_stride == 4)
	{
		GLV_SetStream (&rmg_f_pos_q8, &g->pos, rmg_cur.frame * g->verts * 4);
		GLV_SetStream (&rmg_f_old_q8, &g->pos, rmg_cur.oldframe * g->verts * 4);
		if (rmg_cur.blend3)
			GLV_SetStream (&rmg_f_3_q8, &g->pos, rmg_cur.frame3 * g->verts * 4);
	}
	else
	{
		GLV_SetStream (&rmg_f_pos_f, &g->pos, rmg_cur.frame * g->verts * 16);
		GLV_SetStream (&rmg_f_old_f, &g->pos, rmg_cur.oldframe * g->verts * 16);
		if (rmg_cur.blend3)
			GLV_SetStream (&rmg_f_3_f, &g->pos, rmg_cur.frame3 * g->verts * 16);
	}
	if (rmg_cur.use_nrm)
	{
		GLV_SetStream (&rmg_f_nrm, &g->nrm, rmg_cur.frame * g->verts * 8);
		GLV_SetStream (&rmg_f_nrm_old, &g->nrm, rmg_cur.oldframe * g->verts * 8);
		if (rmg_cur.blend3)
			GLV_SetStream (&rmg_f_nrm_3, &g->nrm, rmg_cur.frame3 * g->verts * 8);
	}
	else if (rmg_cur.use_snrm)
		GLV_SetStream (&rmg_f_snrm, &rmg_shellstream, rmg_cur.snrm_off);
}

//=============================================================================
// the pbr program (materials with shading = pbr; shaders/model_pbr.vert.glsl, model_pbr.frag.glsl). Its lights arrive as
// uniforms from RM_PbrLights (gl_rmdraw.c). It shades per pixel in linear light, encodes the result to sRGB and applies
// the shared fog; blending stays fixed-function.

typedef struct rmg_pbrprog_s
{
	glprog_t	prog;
	int			built, failed;
	int			frontv, backv, move, frac, thirdv, nw, bones, fogon;
	int			tex, mr, nrm, emtex, basef, mrf, emis, emuse, bxf, mxf, nxf, exf, alpha, ffront, eye;
	int			lmode, peak, amb, ldir0, ld, lr;
	int			dlpos, dlcol, dldiv;
	int			env, occ, envp, aside, rot, oxf;
} rmg_pbrprog_t;

// the pbr variants: a table of its own (the retail table's 15 key bits are full): bit 0 SKIN, 1 BLEND3, 2 NMAP, 3 OCC
#define RMG_PBR_VARIANTS	16
static rmg_pbrprog_t	rmg_pbr_progs[RMG_PBR_VARIANTS];
static char				*rmg_pbr_vs, *rmg_pbr_fs;
int						rmg_pbr_builds;			// pbr programs built (r_profile, the model buffers line)

static int RMG_PbrKey (const rmg_draw_t *d)
{
	return (d->skin ? 1 : 0) | ((d->blend3 && !d->skin) ? 2 : 0) | (d->pbr_nmap ? 4 : 0) | (d->pbr_occ ? 8 : 0);
}

static rmg_pbrprog_t *RMG_PbrProgram (int key)
{
	rmg_pbrprog_t	*p = &rmg_pbr_progs[key & (RMG_PBR_VARIANTS - 1)];
	char			defs[256], name[48];
	unsigned		prev_prog = GLP_Current ();

	if (p->built)
		return p;
	if (p->failed)
		return NULL;
	if (!rmg_pbr_vs)
	{
		size_t	nv = strlen (glsl_fog_vertex) + strlen (glsl_model_pbr_vert) + 1, nf = strlen (glsl_fog_fragment) + strlen (glsl_model_pbr_frag) + 1;

		rmg_pbr_vs = (char *)R_Malloc (nv, "RMG_PbrProgram");
		rmg_pbr_fs = (char *)R_Malloc (nf, "RMG_PbrProgram");
		sprintf (rmg_pbr_vs, "%s%s", glsl_fog_vertex, glsl_model_pbr_vert);
		sprintf (rmg_pbr_fs, "%s%s", glsl_fog_fragment, glsl_model_pbr_frag);
	}
	defs[0] = 0;
	if (key & 1)
		sprintf (defs + strlen (defs), "#define SKIN\n#define PAL %d\n", RM_PaletteSize ());
	if (key & 2)
		strcat (defs, "#define BLEND3\n");
	if (key & 4)
		strcat (defs, "#define NMAP\n");
	if (key & 8)
		strcat (defs, "#define OCC\n");
	sprintf (name, "rm_pbr_%x", key);
	RMG_Late ("program", name);
	if (!GLP_Build (&p->prog, name, rmg_pbr_vs, rmg_pbr_fs, defs, glp_attrib_names, GLA_COUNT))
	{
		p->failed = 1;
		ri.Sys_Error (ERR_FATAL, "model shader variant %s failed to build (see the log above)", name);
		return NULL;
	}
	p->frontv = GLP_Uniform (&p->prog, "u_frontv");
	p->backv = GLP_Uniform (&p->prog, "u_backv");
	p->move = GLP_Uniform (&p->prog, "u_move");
	p->frac = GLP_Uniform (&p->prog, "u_frac");
	p->thirdv = GLP_Uniform (&p->prog, "u_thirdv");
	p->nw = GLP_Uniform (&p->prog, "u_nw");
	p->bones = GLP_Uniform (&p->prog, "u_bones");
	p->fogon = GLP_Uniform (&p->prog, "u_fogon");
	p->tex = GLP_Uniform (&p->prog, "u_tex");
	p->mr = GLP_Uniform (&p->prog, "u_mr");
	p->nrm = GLP_Uniform (&p->prog, "u_nrm");
	p->emtex = GLP_Uniform (&p->prog, "u_emtex");
	p->basef = GLP_Uniform (&p->prog, "u_basef");
	p->mrf = GLP_Uniform (&p->prog, "u_mrf");
	p->emis = GLP_Uniform (&p->prog, "u_emis");
	p->emuse = GLP_Uniform (&p->prog, "u_emuse");
	p->bxf = GLP_Uniform (&p->prog, "u_bxf");
	p->mxf = GLP_Uniform (&p->prog, "u_mxf");
	p->nxf = GLP_Uniform (&p->prog, "u_nxf");
	p->exf = GLP_Uniform (&p->prog, "u_exf");
	p->alpha = GLP_Uniform (&p->prog, "u_alpha");
	p->ffront = GLP_Uniform (&p->prog, "u_ffront");
	p->eye = GLP_Uniform (&p->prog, "u_eye");
	p->lmode = GLP_Uniform (&p->prog, "u_lmode");
	p->peak = GLP_Uniform (&p->prog, "u_peak");
	p->amb = GLP_Uniform (&p->prog, "u_amb");
	p->ldir0 = GLP_Uniform (&p->prog, "u_ldir0");
	p->ld = GLP_Uniform (&p->prog, "u_ld");
	p->lr = GLP_Uniform (&p->prog, "u_lr");
	p->dlpos = GLP_Uniform (&p->prog, "u_dlpos");
	p->dlcol = GLP_Uniform (&p->prog, "u_dlcol");
	p->dldiv = GLP_Uniform (&p->prog, "u_dldiv");
	p->env = GLP_Uniform (&p->prog, "u_env");
	p->occ = GLP_Uniform (&p->prog, "u_occ");
	p->envp = GLP_Uniform (&p->prog, "u_envp");
	p->aside = GLP_Uniform (&p->prog, "u_aside");
	p->rot = GLP_Uniform (&p->prog, "u_rot");
	p->oxf = GLP_Uniform (&p->prog, "u_oxf");
	GLP_Set1i (&p->prog, p->env, 1);
	GLP_Set1i (&p->prog, p->occ, 5);
	GLP_Set1i (&p->prog, p->tex, 0);
	GLP_Set1i (&p->prog, p->mr, 2);
	GLP_Set1i (&p->prog, p->emtex, 3);
	GLP_Set1i (&p->prog, p->nrm, 4);
	GLP_UseId (prev_prog);		// as RMG_Program
	p->built = 1;
	rmg_pbr_builds++;
	return p;
}

// texture unit u (2 and up: outside the engine's two-unit state cache, as the metallicRoughness and emissive textures of the retail program)
static void RMG_BindUnit (int u, const image_t *img)
{
	qglSelectTextureSGIS (gl_texture0 + u);
	qglBindTexture (GL_TEXTURE_2D, img->texnum);
	qglSelectTextureSGIS (gl_state.currenttmu ? GL_TEXTURE1_SGIS : GL_TEXTURE0_SGIS);
}

static int RMG_BeginPbr (const rmg_draw_t *d)
{
	rmodel_t		*rm = d->rm;
	rm_gpu_t		*g = rm->gpu;
	rmg_pbrprog_t	*p = RMG_PbrProgram (RMG_PbrKey (d));
	float			lmode[4] = { 0, 0, 0, 0 };

	if (!p)
		return 0;
	GLP_Use (&p->prog);
	GLP_Set3fv (&p->prog, p->frontv, d->frontv);
	GLP_Set3fv (&p->prog, p->backv, d->backv);
	GLP_Set3fv (&p->prog, p->move, d->move);
	GLP_Set1f (&p->prog, p->frac, d->backlerp);
	if (d->blend3 && !d->skin)
	{
		GLP_Set3fv (&p->prog, p->thirdv, d->thirdv);
		GLP_Set3fv (&p->prog, p->nw, d->nw);
	}
	GLP_Set1f (&p->prog, p->fogon, GLS_FogOn () ? 1.0f : 0.0f);
	GLP_Set4fv (&p->prog, p->basef, d->pbr_basef);
	GLP_Set3fv (&p->prog, p->mrf, d->pbr_mrf);
	GLP_Set3fv (&p->prog, p->emis, d->pbr_emisf);
	GLP_Set1f (&p->prog, p->emuse, d->pbr_emis ? 1.0f : 0.0f);
	GLP_Set3fvN (&p->prog, p->bxf, 2, d->pbr_xf[0]);
	GLP_Set3fvN (&p->prog, p->mxf, 2, d->pbr_xf[1]);
	GLP_Set3fvN (&p->prog, p->nxf, 2, d->pbr_xf[2]);
	GLP_Set3fvN (&p->prog, p->exf, 2, d->pbr_xf[3]);
	GLP_Set1f (&p->prog, p->alpha, d->alpha);
	GLP_Set1f (&p->prog, p->ffront, (float)d->ffront);
	GLP_Set3fv (&p->prog, p->eye, d->eye);
	lmode[0] = d->pbr_lmode == 0 ? 1.0f : 0.0f;
	lmode[1] = d->pbr_noceil ? 1.0f : 0.0f;
	GLP_Set4fv (&p->prog, p->lmode, lmode);
	GLP_Set3fv (&p->prog, p->peak, d->pbr_peak);
	GLP_Set3fv (&p->prog, p->amb, d->pbr_amb);
	GLP_Set3fv (&p->prog, p->ldir0, d->pbr_ldir0);
	GLP_Set3fvN (&p->prog, p->ld, RMG_NUM_LIGHTS, &d->pbr_ld[0][0]);
	GLP_Set3fvN (&p->prog, p->lr, RMG_NUM_LIGHTS, &d->pbr_lr[0][0]);
	{
		// the dynamic lights (RM_PropsDraw: model space, w the intensity / the formula); none: zero intensity
		static const float	zero[8][4] = { { 0 } };

		GLP_Set4fvN (&p->prog, p->dlpos, 8, d->dlights ? &d->dlpos[0][0] : &zero[0][0]);
		GLP_Set4fvN (&p->prog, p->dlcol, 8, d->dlights ? &d->dlcol[0][0] : &zero[0][0]);
		GLP_Set1f (&p->prog, p->dldiv, d->pvec[6] > 0 ? d->pvec[6] : 256.0f);
	}
	// the ambient terms
	GLP_Set4fv (&p->prog, p->envp, d->pbr_envp);
	GLP_Set3fv (&p->prog, p->aside, d->pbr_aside);
	GLP_Set3fvN (&p->prog, p->rot, 3, d->rot);
	RMG_BindUnit (2, d->pbr_mr);
	if (d->pbr_emis)
		RMG_BindUnit (3, d->pbr_emis);
	if (d->pbr_nmap)
		RMG_BindUnit (4, d->pbr_nrm);
	RMG_BindUnit (1, d->pbr_env);
	if (d->pbr_occ)
	{
		GLP_Set3fvN (&p->prog, p->oxf, 2, d->pbr_xf[4]);
		GLP_Set1i (&p->prog, p->occ, d->pbr_occ == d->pbr_mr ? 2 : 5);		// the same image as the metallic-roughness texture: its unit
		if (d->pbr_occ != d->pbr_mr)
			RMG_BindUnit (5, d->pbr_occ);
	}

	rmg_cur.g = g;
	rmg_cur.prog = NULL;
	rmg_cur.pbrprog = p;
	rmg_cur.frame = d->frame;
	rmg_cur.oldframe = d->oldframe;
	rmg_cur.frame3 = d->frame3;
	rmg_cur.blend3 = d->blend3 && !d->skin;
	rmg_cur.use_snrm = 0;
	rmg_cur.use_nrm = 0;
	rmg_cur.use_tan = d->pbr_nmap && g->tan.id;
	if (!g->skin)
		RMG_UseNormals (d);
	return RMG_BeginPosed (d);
}

// the program a run selects, built without drawing (RM_WarmModel); with an animation declaration also its third-stream twin
void RMG_Warm (const rmg_draw_t *d)
{
	if (!d->rm->gpu)
		return;
	if (d->pbr)
	{
		RMG_PbrProgram (RMG_PbrKey (d));
		if (d->rm->anim && !d->skin)
			RMG_PbrProgram (RMG_PbrKey (d) | 2);
		return;
	}
	RMG_Program (RMG_Key (d));
	if (d->rm->anim && !d->skin)
		RMG_Program (RMG_Key (d) | 2048);
}

int RMG_Begin (const rmg_draw_t *d)
{
	rmodel_t	*rm = d->rm;
	rm_gpu_t	*g = rm->gpu;
	rmg_prog_t	*p;
	int			shadow = d->shadow != 0;

	if (!g)
		return 0;
	if (d->pbr)
		return RMG_BeginPbr (d);
	p = RMG_Program (RMG_Key (d));
	if (!p)
		return 0;

	GLP_Use (&p->prog);
	GLP_Set3fv (&p->prog, p->frontv, d->frontv);
	GLP_Set3fv (&p->prog, p->backv, d->backv);
	if (d->blend3 && !d->skin)
	{
		GLP_Set3fv (&p->prog, p->thirdv, d->thirdv);
		GLP_Set3fv (&p->prog, p->nw, d->nw);
	}
	GLP_Set3fv (&p->prog, p->move, d->move);
	GLP_Set1f (&p->prog, p->fogon, GLS_FogOn () ? 1.0f : 0.0f);

	if (shadow)
	{
		GLP_Set3fv (&p->prog, p->shadevec, d->shadevec);
		GLP_Set1f (&p->prog, p->lheight, d->lheight);
		GLP_Set1f (&p->prog, p->height, d->height);
		GLP_Set1f (&p->prog, p->alpha, d->alpha);
		if (d->shadow == 3)
		{
			GLP_Set3fvN (&p->prog, p->rot, 3, d->rot);
			GLP_Set3fv (&p->prog, p->trans, d->trans);
		}
	}
	else
	{
		GLP_Set3fv (&p->prog, p->shade, d->shade);
		GLP_Set1f (&p->prog, p->alpha, d->alpha);
		GLP_Set1f (&p->prog, p->usetex, (d->notex || d->shell) ? 0.0f : 1.0f);
		if (d->light == RMG_LIGHT_BASE && p->dots >= 0 && p->dots_loaded != d->dots)
		{
			GLP_Set4fvN (&p->prog, p->dots, 64, d->dots);
			p->dots_loaded = d->dots;
		}
		if (d->light == RMG_LIGHT_DIR)
		{
			GLP_Set3fvN (&p->prog, p->lvec, RMG_NUM_LIGHTS, &d->lightvec[0][0]);
			GLP_Set3fvN (&p->prog, p->lcol, RMG_NUM_LIGHTS, &d->lightcol[0][0]);
			GLP_Set4fv (&p->prog, p->pfloor, d->post_floor);
			GLP_Set3fv (&p->prog, p->pdl, d->post_dlight);
			GLP_Set4fv (&p->prog, p->popt, d->post_opt);
		}
		if (d->light == RMG_LIGHT_SMOOTH || (p->ldir >= 0 && d->matx))
			GLP_Set3fv (&p->prog, p->ldir, d->ldir);
		if (d->matx && p->bxf >= 0)
		{
			// glTF material extras: texture transforms (rows of 3), emission, which GL facing is the model's front
			GLP_Set3fvN (&p->prog, p->bxf, 2, d->xf[0]);
			GLP_Set3fvN (&p->prog, p->mxf, 2, d->xf[1]);
			GLP_Set3fvN (&p->prog, p->exf, 2, d->xf[2]);
			GLP_Set3fv (&p->prog, p->emis, d->emis);
			GLP_Set1f (&p->prog, p->emuse, d->emis_tex ? 1.0f : 0.0f);
			GLP_Set1f (&p->prog, p->ffront, (float)d->ffront);
			if (p->shadeb >= 0)
				GLP_Set3fv (&p->prog, p->shadeb, d->shade_b);
			if (d->emis_tex)
			{
				// texture unit 3, outside the engine's two-unit state cache (as the metallicRoughness texture on unit 2)
				qglSelectTextureSGIS (gl_texture0 + 3);
				qglBindTexture (GL_TEXTURE_2D, d->emis_tex->texnum);
				qglSelectTextureSGIS (gl_state.currenttmu ? GL_TEXTURE1_SGIS : GL_TEXTURE0_SGIS);
			}
		}
		if (d->light == RMG_LIGHT_DIR || d->light == RMG_LIGHT_SMOOTH || d->refl || d->spec || (d->props && d->dlights) || d->matx)
			GLP_Set1f (&p->prog, p->frac, d->backlerp);
		if (d->props)
		{
			GLP_Set4fvN (&p->prog, p->props, 2, d->pvec);
			if (p->penv >= 0)
				GLP_Set1f (&p->prog, p->penv, d->penv);
			if (d->dlights && p->dlpos >= 0)
			{
				GLP_Set4fvN (&p->prog, p->dlpos, 8, &d->dlpos[0][0]);
				GLP_Set4fvN (&p->prog, p->dlcol, 8, &d->dlcol[0][0]);
			}
		}
		if (d->spec)
		{
			GLP_Set3fv (&p->prog, p->sdir, d->sdir);
			GLP_Set3fv (&p->prog, p->scol, d->scol);
			GLP_Set3fv (&p->prog, p->eye, d->eye);
			GLP_Set4fv (&p->prog, p->mat, d->spec_mat);
			if (d->mr)
			{
				// texture unit 2 is outside the engine's two-unit state cache: bound here, unit 0 re-selected
				GLP_Set1f (&p->prog, p->rf, d->mr_rough);
				qglSelectTextureSGIS (gl_texture0 + 2);
				qglBindTexture (GL_TEXTURE_2D, d->mr->texnum);
				qglSelectTextureSGIS (gl_state.currenttmu ? GL_TEXTURE1_SGIS : GL_TEXTURE0_SGIS);
			}
			if (d->spec == 2 && d->env)
			{
				GL_SelectTexture (GL_TEXTURE1_SGIS);
				GL_Bind (d->env->texnum);
				GL_SelectTexture (GL_TEXTURE0_SGIS);
			}
		}
		if (d->refl)
		{
			GLP_Set3fvN (&p->prog, p->rot, 3, d->rot);
			GLP_Set3fv (&p->prog, p->trans, d->trans);
			GLP_Set3fv (&p->prog, p->vieworg, d->vieworg);
			GLP_Set3fv (&p->prog, p->los, d->los);
		}
	}

	rmg_cur.g = g;
	rmg_cur.prog = p;
	rmg_cur.pbrprog = NULL;
	rmg_cur.use_tan = 0;
	rmg_cur.frame = d->frame;
	rmg_cur.oldframe = d->oldframe;
	rmg_cur.frame3 = d->frame3;
	rmg_cur.blend3 = d->blend3 && !d->skin;
	rmg_cur.use_nrm = rmg_cur.use_snrm = 0;
	if (g->skin)
	{
		// normals come from the skin stream
	}
	else if (!shadow && (d->light == RMG_LIGHT_DIR || d->light == RMG_LIGHT_SMOOTH || d->refl || d->spec || (d->props && d->dlights && !d->shell) || (d->matx && !d->shell)))
		RMG_UseNormals (d);
	else if (d->shell)
	{
		if (d->shell_normals)
		{
			// retail's same-frame shell offset (U6): normals of other vertices than the drawn one, supplied per render vertex
			int		off, n = g->verts * 12;
			float	*dst;

			if (!rmg_shellstream.id)
			{
				RMG_Late ("buffer", "shell stream");
				GLB_CreateStream (&rmg_shellstream, GLC_ARRAY_BUFFER, 1 << 20);
			}
			dst = (float *)GLB_StreamAlloc (&rmg_shellstream, n, 4, &off);
			if (dst)
			{
				memcpy (dst, d->shell_normals, n);
				GLB_StreamCommit (&rmg_shellstream);
				rmg_cur.use_snrm = 1;
				rmg_cur.snrm_off = off;
			}
		}
		else
			RMG_UseNormals (d);
	}
	return RMG_BeginPosed (d);
}

// the joint matrices of one palette of the skeletal model of the current draw (d->mats: all joints; the palette picks and orders its own)
void RMG_SetPalette (const rmg_draw_t *d, int palette)
{
	const rm_skel_t	*sk = d->rm->skel;
	float			rows[128 * 12];
	int				i, n;

	glprog_t		*gp = rmg_cur.pbrprog ? &rmg_cur.pbrprog->prog : rmg_cur.prog ? &rmg_cur.prog->prog : NULL;
	int				bones = rmg_cur.pbrprog ? rmg_cur.pbrprog->bones : rmg_cur.prog ? rmg_cur.prog->bones : -1;

	if (!sk || !gp || bones < 0 || palette < 0 || palette >= sk->num_palettes)
		return;
	n = sk->pal_count[palette];
	if (n > RM_PaletteSize ())			// the size u_bones was built with
		n = RM_PaletteSize ();
	for (i = 0; i < n; i++)
		memcpy (rows + i * 12, d->mats + sk->pal_joints[sk->pal_first[palette] + i] * 12, 12 * sizeof(float));
	GLP_Set4fvN (gp, bones, n * 3, rows);
}

void RMG_DrawRun (const rmodel_t *rm, int first_index, int num_indexes)
{
	RMG_SetStreams ();
	GLV_Draw (GL_TRIANGLES, num_indexes, GL_UNSIGNED_SHORT, &rm->gpu->ibo, first_index * 2);
	if (rmg_check_errors)
	{
		GLenum e = qglGetError ();

		if (e != GL_NO_ERROR)
		{
			if (rmg_errors_seen++ < 8)
				R_Printf (PRINT_ALL, "RMG_DrawRun: glGetError 0x%x\n", e);
		}
	}
}

void RMG_End (void)
{
	rmg_cur.g = NULL;
	rmg_cur.pbrprog = NULL;
	rmg_cur.use_tan = 0;
	rmg_cur.posed = 0;
	GLV_Reset ();
}

void RMG_Shutdown (void)
{
	int i;

	for (i = 0; i < RMG_NUM_VARIANTS; i++)
	{
		if (rmg_progs[i] && rmg_progs[i]->built)
			GLP_Free (&rmg_progs[i]->prog);
		free (rmg_progs[i]);
		rmg_progs[i] = NULL;
	}
	free (rmg_vs); rmg_vs = NULL;
	free (rmg_fs); rmg_fs = NULL;
	for (i = 0; i < RMG_PBR_VARIANTS; i++)
	{
		if (rmg_pbr_progs[i].built)
			GLP_Free (&rmg_pbr_progs[i].prog);
		memset (&rmg_pbr_progs[i], 0, sizeof(rmg_pbr_progs[i]));
	}
	free (rmg_pbr_vs); rmg_pbr_vs = NULL;
	free (rmg_pbr_fs); rmg_pbr_fs = NULL;
	GLB_Free (&rmg_shellstream);
	memset (&rmg_shellstream, 0, sizeof (rmg_shellstream));
	GLB_Free (&rmg_posedstream);
	memset (&rmg_posedstream, 0, sizeof (rmg_posedstream));
	rmg_posedtried = 0;
	memset (&rmg_posedlast, 0, sizeof (rmg_posedlast));
}
