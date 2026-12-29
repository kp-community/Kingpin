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
// the parsers of this project's own text files on a file, in kploader (tests/README.md, "The loader tests"): `props`
// (RM_PropsParse), `frames` (RM_AnimParse), `eject` (CAS_Parse, with CAS_CheckFiles) and `sset` (SS_Parse, with
// SS_CheckFiles). Each writes what the parser returned, what it reported, and what the parsed definition holds. A value
// is text without spaces: names and messages as %XX where a byte is not a letter, a digit or one of _ . / -, lists
// joined with ';', the parts of an item with ':'. The files the parsers ask for (a sound, a model, a used file) are the
// case folder's, through the file callbacks of the program.
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../ref_gl/gl_local.h"
#include "../../ref_gl/gl_rmodel.h"
#include "../../client/cl_casingcore.h"
#include "../../client/snd_set.h"
#include "sidecar.h"

static FILE	*out;

// a name or message as a result line holds it
void Side_PutName (FILE *f, const char *s)
{
	size_t	i;

	if (!s[0])
	{
		fputc ('%', f);
		return;
	}
	for (i = 0; s[i]; i++)
	{
		unsigned char	c = (unsigned char)s[i];

		if (isalnum (c) || strchr ("_./-", c))
			fputc (c, f);
		else
			fprintf (f, "%%%02x", c);
	}
}

// ---- .props ----

static int	props_reports;

static void Props_Report (const char *msg)
{
	props_reports++;
}

void Side_Props (FILE *results, const char *name, const char *text, int kind)
{
	static rm_propset_t	set;
	int					ret, i, j;

	out = results;
	props_reports = 0;
	ret = RM_PropsParse (text, "case.props", kind, &set, Props_Report);
	fprintf (out, "result %s verdict=ok ret=%d num=%d nerr=%d reports=%d kind=%d", name, ret, set.num, set.nerr,
		props_reports, set.texture);
	fprintf (out, " keys=");
	for (i = 0; i < set.num; i++)
		fprintf (out, "%s%d@%d", i ? ";" : "", set.lines[i].key, set.lines[i].line);
	if (!set.num)
		fputc ('-', out);
	fprintf (out, " lines=");
	for (i = 0; i < set.num; i++)
	{
		const rm_propline_t	*l = &set.lines[i];

		fprintf (out, "%s%d:%d:%d:", i ? ";" : "", l->key, l->ival, l->n);
		for (j = 0; j < l->n; j++)
			fprintf (out, "%s%g", j ? "," : "", l->f[j]);
		if (!l->n)
			fputc ('-', out);
		fputc (':', out);
		Side_PutName (out, l->path);
		fprintf (out, ":%d:%d:%d:", l->line, l->block, l->mat_num);
		Side_PutName (out, l->mat_name);
	}
	if (!set.num)
		fputc ('-', out);
	fprintf (out, " findings=");
	for (i = 0; i < set.nerr; i++)
	{
		fprintf (out, "%s%d:", i ? ";" : "", set.err[i].line);
		Side_PutName (out, set.err[i].msg);
	}
	if (!set.nerr)
		fputc ('-', out);
}

// ---- .frames ----

// the file a `use` names, from the case folder (the callback of the real loader reads the game's files the same way)
static int Anim_Use (void *ctx, const char *path, char *buf, int bufsize)
{
	byte	*data;
	int		len = Side_LoadFile (path, (void **)&data);

	if (len < 0 || len > bufsize)
	{
		if (len >= 0)
			Side_FreeFile (data);
		return -1;
	}
	memcpy (buf, data, len);
	Side_FreeFile (data);
	return len;
}

// files 0: the renderer has no file system, so the sounds the text names are not looked for
void Side_Frames (FILE *results, const char *name, const char *text, int num_frames, const char *frame_names, int use, int files)
{
	char				msg[160];
	const ranim_def_t	*d;
	int					i, j;
	int					(*file_gamedir) (char *name) = ri.FS_FileGamedir;

	out = results;
	if (!files)
		ri.FS_FileGamedir = NULL;
	d = RM_AnimParse (text, num_frames, frame_names, use ? Anim_Use : NULL, NULL, msg, sizeof (msg));
	ri.FS_FileGamedir = file_gamedir;
	if (!d)
	{
		if (!msg[0])
		{
			fprintf (out, "result %s verdict=ok declared=0", name);
			return;
		}
		for (i = 0; msg[i]; i++)
			if (msg[i] == '"' || msg[i] == '\\' || (unsigned char)msg[i] < 32 || (unsigned char)msg[i] > 126)
				msg[i] = ' ';
		fprintf (out, "result %s verdict=none msg=\"%s\"", name, msg);
		return;
	}
	fprintf (out, "result %s verdict=ok declared=1 hashnz=%d samples=%d blendmode=%d", name, d->hash != 0, d->max_samples,
		d->blendmode);
	fprintf (out, " states=");
	for (i = 0; i < d->num_states; i++)
	{
		const ranim_state_t	*s = &d->states[i];

		fprintf (out, "%s", i ? ";" : "");
		Side_PutName (out, s->name);
		fprintf (out, ":%d:%d:%d:%g", s->first, s->count, s->flags, s->period);
	}
	if (!d->num_states)
		fputc ('-', out);
	fprintf (out, " blends=");
	for (i = 0; i < d->num_blends; i++)
		fprintf (out, "%s%d:%d:%g:%d", i ? ";" : "", d->blends[i].from, d->blends[i].to, d->blends[i].seconds,
			d->blends[i].curve);
	if (!d->num_blends)
		fputc ('-', out);
	fprintf (out, " layers=");
	for (i = 0; i < d->num_layers; i++)
	{
		const ranim_layer_t	*l = &d->layers[i];

		fprintf (out, "%s", i ? ";" : "");
		Side_PutName (out, l->name);
		fprintf (out, ":%d:%d:%g,%g,%g:%g,%g,%g:%d:%d:", l->payload, l->control, l->offset[0], l->offset[1], l->offset[2],
			l->angles[0], l->angles[1], l->angles[2], l->trigger, l->enter_state);
		for (j = 0; j < l->num_frames; j++)
			fprintf (out, "%s%d", j ? "," : "", l->frames[j]);
		if (!l->num_frames)
			fputc ('-', out);
		fprintf (out, ":%g,%g,%g:%d:%d:%x", l->in, l->out, l->jitter, l->curve, l->max_instances, l->statemask[0]);
	}
	if (!d->num_layers)
		fputc ('-', out);
	fprintf (out, " events=");
	for (i = 0; i < d->num_events; i++)
	{
		const ranim_event_t	*e = &d->events[i];

		fprintf (out, "%s%g:%g:", i ? ";" : "", e->pos, e->volume);
		Side_PutName (out, e->sound);
		fputc (':', out);
		Side_PutName (out, e->clip);
		fprintf (out, ":%g:%d:%d:", e->seconds, e->line, e->kind);
		Side_PutName (out, e->file);
	}
	if (!d->num_events)
		fputc ('-', out);
	fprintf (out, " mutes=");
	for (i = 0; i < d->num_mutes; i++)
	{
		if (i)
			fputc (';', out);
		Side_PutName (out, d->mutes[i].sound);
	}
	if (!d->num_mutes)
		fputc ('-', out);
}

// ---- .eject ----

static void Findings (const char *key, int n, int (*line) (int), int (*warn) (int), const char *(*text) (int))
{
	int		i;

	fprintf (out, " %s=", key);
	for (i = 0; i < n; i++)
	{
		fprintf (out, "%s%d:%d:", i ? ";" : "", line (i), warn (i));
		Side_PutName (out, text (i));
	}
	if (!n)
		fputc ('-', out);
}

static const cas_def_t	*cdef;
static const ss_set_t	*sset;

static int CasLine (int i) { return cdef->msg[i].line; }
static int CasWarn (int i) { return cdef->msg[i].warn; }
static const char *CasText (int i) { return cdef->msg[i].text; }
static int SsLine (int i) { return sset->msg[i].line; }
static int SsWarn (int i) { return sset->msg[i].warn; }
static const char *SsText (int i) { return sset->msg[i].text; }

static int	reports;

static void Cas_Report (void *ctx, int warn, const char *file, int line, const char *text)
{
	reports++;
}

static int Cas_Exists (void *ctx, int kind, const char *name)
{
	char	path[160];

	snprintf (path, sizeof (path), "%s%s", kind ? "sound/" : "", name);
	return Side_FileExists (path);
}

void Side_Eject (FILE *results, const char *name, const unsigned char *text, int len, int files)
{
	static cas_def_t	def;
	int					ret, i;

	out = results;
	reports = 0;
	memset (&def, 0, sizeof (def));
	ret = CAS_Parse ((const char *)text, len, "case.eject", &def, Cas_Report, NULL);
	if (files && !ret)
		ret += CAS_CheckFiles (&def, "case.eject", Cas_Exists, NULL, Cas_Report, NULL);
	cdef = &def;
	fprintf (out, "result %s verdict=ok ret=%d errors=%d warnings=%d reports=%d keys=%x", name, ret, def.errors, def.warnings,
		reports, def.keys);
	Findings ("findings", def.nmsg, CasLine, CasWarn, CasText);
	fprintf (out, " model=");
	Side_PutName (out, def.model);
	fprintf (out, " hide=");
	Side_PutName (out, def.hide_model);
	fprintf (out, " port=%g,%g,%g speed=%g,%g yaw=%g,%g pitch=%g,%g", def.port[0], def.port[1], def.port[2], def.speed.mean,
		def.speed.sd, def.yaw.mean, def.yaw.sd, def.pitch.mean, def.pitch.sd);
	fprintf (out, " spin=%g,%g;%g,%g;%g,%g", def.spin[0].mean, def.spin[0].sd, def.spin[1].mean, def.spin[1].sd,
		def.spin[2].mean, def.spin[2].sd);
	fprintf (out, " inherit=%g gravity=%g restitution=%g friction=%g scatter=%g radius=%g life=%g fade=%g max=%d", def.inherit,
		def.gravity_scale, def.restitution, def.friction, def.scatter, def.radius, def.life, def.fade, def.max);
	fprintf (out, " sounds=");
	for (i = 0; i < CAS_NSURF; i++)
	{
		if (i)
			fputc (';', out);
		Side_PutName (out, def.sound[i]);
	}
	fprintf (out, " soundspeed=%g,%g soundvolume=%g soundbounces=%d", def.sound_min, def.sound_full, def.sound_volume,
		def.sound_bounces);
}

// ---- sound sets ----

static void Ss_Report (void *ctx, int warn, const char *file, int line, const char *text)
{
	reports++;
}

static int Ss_Info (void *ctx, const char *name, ss_file_t *info)
{
	return Side_SoundInfo (name, info);
}

void Side_Sset (FILE *results, const char *name, const unsigned char *text, int len, const char *self, int files, int strict)
{
	static ss_set_t	set;
	int				ret, i, j;

	out = results;
	reports = 0;
	memset (&set, 0, sizeof (set));
	ret = SS_Parse ((const char *)text, len, "case.props", self[0] ? self : NULL, &set, Ss_Report, NULL);
	if (files && !ret && !set.use[0])
		ret += SS_CheckFiles (&set, "case.props", Ss_Info, NULL, strict, Ss_Report, NULL);
	sset = &set;
	fprintf (out, "result %s verdict=ok ret=%d errors=%d warnings=%d reports=%d keys=%x", name, ret, set.errors, set.warnings,
		reports, set.keys);
	Findings ("findings", set.nmsg, SsLine, SsWarn, SsText);
	fprintf (out, " use=");
	Side_PutName (out, set.use);
	fprintf (out, " useline=%d variation=%d layers=", set.use_line, set.variation);
	for (i = 0; i < set.nlayers; i++)
	{
		const ss_layer_t	*l = &set.layers[i];

		fprintf (out, "%s", i ? ";" : "");
		Side_PutName (out, l->name);
		fprintf (out, ":%d:", l->line);
		for (j = 0; j < l->nfiles; j++)
		{
			if (j)
				fputc (',', out);
			Side_PutName (out, l->files[j]);
		}
		if (!l->nfiles)
			fputc ('-', out);
		fprintf (out, ":%d:%g,%g:%g,%g:%d:%d:%d:%g:%g:%d,%d:%g,%g:%g,%g:%d:%x", l->pick, l->vol[0], l->vol[1], l->cents[0],
			l->cents[1], l->listener, l->channel, l->voices, l->cut_fade_ms, l->delay_ms, l->has_fade_in, l->has_fade_out,
			l->fade_in[0], l->fade_in[1], l->fade_out[0], l->fade_out[1], l->env, l->keys);
	}
	if (!set.nlayers)
		fputc ('-', out);
}
