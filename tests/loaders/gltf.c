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
// the glTF replacement loader on a file, in kploader (tests/README.md, "The loader tests"): `gltf` calls RM_LoadGltf
// the way Mod_LoadAliasModelEx does (a sizing pass, then the real one) on a .glb or .gltf with the original model made
// by RM_Load, and writes what it refused with or what it built; `gltffn` calls the plain functions of the loader
// (Skel_ParseMapping, Gltf_NameSubobject, Gltf_EmitterNodeNumber) on lines of text. A value is text without spaces:
// names and messages as %XX where a byte is not a letter, a digit or one of _ . / -, lists joined with ';', the parts of
// an item with ':'.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../ref_gl/gl_local.h"
#include "../../ref_gl/gl_rmodel.h"
#include "../../ref_gl/gl_rmshare.h"
#include "gltf.h"
#include "sidecar.h"

static FILE	*out;

static void Put (const char *s)
{
	Side_PutName (out, s);
}

// the lines the loader prints through RM_Diag: severity and text
#define MAX_DIAG	64
static struct { int severity; char text[256]; }	diag[MAX_DIAG];
static int	num_diag;

static void Diag_Hook (int severity, const char *file, int line, const char *msg)
{
	if (num_diag < MAX_DIAG)
	{
		diag[num_diag].severity = severity;
		snprintf (diag[num_diag].text, sizeof (diag[0].text), "%s", msg);
		num_diag++;
	}
}

static void PutDiag (void)
{
	int		i;

	fprintf (out, " diag=");
	for (i = 0; i < num_diag; i++)
	{
		fprintf (out, "%s%d:", i ? ";" : "", diag[i].severity);
		Put (diag[i].text);
	}
	if (!num_diag)
		fputc ('-', out);
}

// the file image each slot of each material will be read from (base colour, metallic-roughness, emissive, normal, occlusion)
static void PutImageFiles (const rmodel_t *rm)
{
	int	i, t;

	fprintf (out, " imgfiles=");
	for (i = 0; i < rm->num_materials; i++)
	{
		fputs (i ? ";" : "", out);
		for (t = 0; t < RM_TEX_SLOTS; t++)
		{
			const char	*path = rm->materials[i].src_path[t];

			fputs (t ? "," : "", out);
			if (path[0])
				Put (path);
			else
				fputc ('-', out);
		}
	}
	if (!rm->num_materials)
		fputc ('-', out);
}

static void PutModel (const rmodel_t *rm)
{
	int		i, j;

	fprintf (out, " numframes=%d numposeverts=%d numverts=%d numindexes=%d numtris=%d nummeshes=%d nummaterials=%d",
		rm->num_frames, rm->num_poseverts, rm->num_verts, rm->num_indexes, rm->num_tris, rm->num_meshes, rm->num_materials);
	fprintf (out, " numemitters=%d droppedemitters=%d maxobj=%d groups=%d badnormals=%d smooth=%d numobjects=%d skeletal=%d",
		rm->num_emitters, rm->report.dropped_emitters, rm->maxobj, rm->report.groups, rm->bad_normals, rm->smooth,
		rm->num_objects, rm->skel != NULL);
	fprintf (out, " pos0=");
	for (i = 0; i < rm->num_poseverts && i < 8; i++)
	{
		float	p[3];

		if (rm->skel)
			memcpy (p, rm->skel->verts[i].pos, sizeof (p));
		else if (rm->fpos)
			memcpy (p, rm->fpos + i * 3, sizeof (p));
		else
			p[0] = p[1] = p[2] = 0;
		fprintf (out, "%s%g:%g:%g", i ? ";" : "", p[0], p[1], p[2]);
	}
	if (!rm->num_poseverts)
		fputc ('-', out);
	fprintf (out, " indexes=");
	for (i = 0; i < rm->num_indexes && i < 96; i++)
		fprintf (out, "%s%d", i ? "," : "", rm->indexes[i]);
	if (!rm->num_indexes)
		fputc ('-', out);
	fprintf (out, " meshes=");
	for (i = 0; i < rm->num_meshes; i++)
		fprintf (out, "%s%d:%d:%d:%d", i ? ";" : "", rm->meshes[i].object, rm->meshes[i].first_index,
			rm->meshes[i].num_indexes, rm->meshes[i].material);
	if (!rm->num_meshes)
		fputc ('-', out);
	fprintf (out, " framenames=");
	for (i = 0; i < rm->num_frames && i < 32; i++)
	{
		char	n[17];

		memcpy (n, rm->frames[i].name, 16);
		n[16] = 0;
		if (i)
			fputc (';', out);
		Put (n);
	}
	fprintf (out, " mats=");
	for (i = 0; i < rm->num_materials; i++)
	{
		const rm_material_t	*m = &rm->materials[i];

		if (i)
			fputc (';', out);
		Put (m->name);
		fprintf (out, ":%d:%d:%d:%d:%g,%g,%g,%g", m->alpha_mode, m->double_sided, m->uvset, m->spec, m->base[0], m->base[1],
			m->base[2], m->base[3]);
	}
	if (!rm->num_materials)
		fputc ('-', out);
	PutImageFiles (rm);
	fprintf (out, " emitters=");
	for (i = 0; i < rm->num_emitters; i++)
	{
		const rm_emitter_t	*e = &rm->emitters[i];

		fprintf (out, "%s%d:%d:%d,%d,%d:%d", i ? ";" : "", e->entry, e->kind, e->posevert[0], e->posevert[1], e->posevert[2],
			e->define);
	}
	if (!rm->num_emitters)
		fputc ('-', out);
	if (rm->skel)
	{
		const rm_skel_t	*s = rm->skel;

		fprintf (out, " joints=%d clips=%d ranges=%d palettes=%d frame_range=", s->num_joints, s->num_clips, s->num_ranges,
			s->num_palettes);
		for (i = 0; i < rm->num_frames && i < 32; i++)
			fprintf (out, "%s%d", i ? "," : "", s->frame_range[i]);
		fprintf (out, " frame_t=");
		for (i = 0; i < rm->num_frames && i < 32; i++)
			fprintf (out, "%s%g", i ? "," : "", s->frame_t[i]);
		fprintf (out, " clipnames=");
		for (j = 0; j < s->num_clips; j++)
		{
			if (j)
				fputc (';', out);
			Put (s->clips[j].name);
			fprintf (out, ":%g", s->clips[j].duration);
		}
		if (!s->num_clips)
			fputc ('-', out);
	}
}

void Gltf_Case (FILE *results, const char *name, const char *model_name, const unsigned char *glb, int glblen,
	const unsigned char *orig_file, int orig_len, int verbose)
{
	rm_arena_t	oa, sa, ra;
	rm_error_t	err;
	rmodel_t	*orig, *rm;
	char		quoted[256];

	out = results;
	num_diag = 0;
	RM_ArenaInit (&oa, 0);
	orig = RM_Load (&oa, model_name, orig_file, orig_len, 0, &err);
	if (!orig)
	{
		fprintf (out, "result %s verdict=none msg=\"the original: %s\"", name, err.drop_msg);
		RM_ArenaFree (&oa);
		return;
	}
	// the engine's two passes: one that sizes (silent), one that builds
	RM_ArenaInit (&sa, 0);
	sa.sizing = 1;
	rm = RM_LoadGltf (&sa, model_name, orig, glb, glblen, verbose, &err);
	RM_ArenaFree (&sa);
	if (rm)
	{
		rm_diag = Diag_Hook;
		RM_ArenaInit (&ra, 0);
		memset (&err, 0, sizeof (err));
		rm = RM_LoadGltf (&ra, model_name, orig, glb, glblen, verbose, &err);
		rm_diag = NULL;
		if (rm)
		{
			fprintf (out, "result %s verdict=ok", name);
			PutModel (rm);
			PutDiag ();
		}
	}
	if (!rm)
	{
		size_t	i, n = 0;

		for (i = 0; err.drop_msg[i] && n + 1 < sizeof (quoted); i++)
			quoted[n++] = (err.drop_msg[i] == '"' || err.drop_msg[i] == '\\' || (unsigned char)err.drop_msg[i] < 32 ||
				(unsigned char)err.drop_msg[i] > 126) ? ' ' : err.drop_msg[i];
		quoted[n] = 0;
		fprintf (out, "result %s verdict=none msg=\"%s\"", name, quoted);
	}
	RM_ArenaFree (&oa);
}

// RM_GltfOrigin: the original a glTF-only model gets (frames and sub-objects)
void Gltf_Origin (FILE *results, const char *name, const char *model_name, const unsigned char *glb, int glblen)
{
	rm_arena_t	a;
	rm_error_t	err;
	rmodel_t	*o;
	char		quoted[256];

	out = results;
	RM_ArenaInit (&a, 0);
	memset (&err, 0, sizeof (err));
	o = RM_GltfOrigin (&a, model_name, glb, glblen, &err);
	if (o)
		fprintf (out, "result %s verdict=ok frames=%d objects=%d emitters=%d", name, o->num_frames, o->num_objects, o->num_emitters);
	else
	{
		size_t	i, n = 0;

		for (i = 0; err.drop_msg[i] && n + 1 < sizeof (quoted); i++)
			quoted[n++] = (err.drop_msg[i] == '"' || (unsigned char)err.drop_msg[i] < 32 || (unsigned char)err.drop_msg[i] > 126) ? ' ' : err.drop_msg[i];
		quoted[n] = 0;
		fprintf (out, "result %s verdict=none msg=\"%s\"", name, quoted);
	}
	RM_ArenaFree (&a);
}

// ---- the plain functions ----

void Gltf_Functions (FILE *results, const char *name, const char *fn, const char *text)
{
	char	line[256];
	int		i = 0;
	size_t	len;

	out = results;
	if (!strcmp (fn, "mapping"))
	{
		static skel_mapline_t	lines[SKEL_MAX_MAPLINES];
		int						n = 0;
		char					msg[160];

		if (!Skel_ParseMapping (text, lines, &n, msg, sizeof (msg)))
		{
			size_t	k;

			for (k = 0; msg[k]; k++)
				if (msg[k] == '"' || (unsigned char)msg[k] < 32 || (unsigned char)msg[k] > 126)
					msg[k] = ' ';
			fprintf (out, "result %s verdict=none msg=\"%s\"", name, msg);
			return;
		}
		fprintf (out, "result %s verdict=ok n=%d ranges=", name, n);
		for (i = 0; i < n; i++)
		{
			fprintf (out, "%s%d:%d:", i ? ";" : "", lines[i].first, lines[i].count);
			Put (lines[i].clip);
			fprintf (out, ":%g:%g", lines[i].t0, lines[i].t1);
		}
		if (!n)
			fputc ('-', out);
		return;
	}
	// one name a line
	fprintf (out, "result %s verdict=ok values=", name);
	while (*text)
	{
		len = strcspn (text, "\n");
		if (len >= sizeof (line))
			len = sizeof (line) - 1;
		memcpy (line, text, len);
		line[len] = 0;
		if (len && line[len - 1] == '\r')
			line[len - 1] = 0;
		if (i++)
			fputc (';', out);
		if (!strcmp (fn, "subobject"))
		{
			int		obj = -1, ok = Gltf_NameSubobject (line, &obj);

			fprintf (out, "%d", ok ? obj : -1);
		}
		else
			fprintf (out, "%d", Gltf_EmitterNodeNumber (line));
		text += strcspn (text, "\n");
		if (*text)
			text++;
	}
}
