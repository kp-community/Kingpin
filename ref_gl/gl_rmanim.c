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
 * gl_rmanim.c: the renderer's half of the animation layer.
 *
 *   - RM_AnimParse: the shell round the sidecar parser (qcommon/kpframes.c): a model opts into the layer by declaring state / blend / layer lines in
 *     X.frames; the sound names the text gives are looked up here;
 *   - RM_AnimAttach: reads the sidecar of a model at load time into rm->anim (what refexport_t.ModelAnimDef hands the client);
 *   - the per-frame request table (refexport_t.SetEntityAnims) and the pose of a request (stage A1, below).
 *
 * The loaders of the replacement models read the "range" lines of the same file (FRM_ParseRanges) and ignore the lines the declaration parser
 * reads; the declaration parser ignores "range" lines. A file with none of the new lines declares nothing: the model takes today's path.
 */
#include "gl_local.h"
#include "gl_rmodel.h"

// the sound exists (sound/NAME, or the NAME.ogg beside a .wav name); without a file system (an offline test) it is not checked
static int Anim_SoundExists (const char *s)
{
	char	p[RANIM_MAX_SOUND + 16];
	int		n;

	if (!ri.FS_FileGamedir)
		return 1;
	snprintf (p, sizeof(p), "sound/%s", s);
	if (ri.FS_FileGamedir (p) >= 0)
		return 1;
	n = (int)strlen (p);
	if (n > 4 && !_stricmp (p + n - 4, ".wav"))
	{
		strcpy (p + n - 4, ".ogg");
		return ri.FS_FileGamedir (p) >= 0;
	}
	return 0;
}


// the eject events refer to the X.eject beside the X.frames they are written in (a `use`d file's own: the hands that `use tomgun.frames`
// take tomgun.eject). frames_path: the game-relative name of the declaration's own X.frames. Fills def->eject; fails when the file is not named X.frames or X.eject
// does not exist (checked through ri.FS_FileGamedir; without a file system, as in the offline test, only the name is derived), or when the events come from two files.
int RM_AnimResolveEject (ranim_def_t *def, const char *frames_path, char *msg, int msgsize)
{
	char	dir[MAX_QPATH], want[MAX_QPATH + 16];
	int		i, n;
	char	*slash;

	def->eject[0] = 0;
	snprintf (dir, sizeof(dir), "%s", frames_path);
	slash = strrchr (dir, '/');
	if (slash)
		slash[1] = 0;
	else
		dir[0] = 0;
	for (i = 0; i < def->num_events; i++)
	{
		const ranim_event_t	*e = &def->events[i];
		char				full[MAX_QPATH * 2];

		if (e->kind != RANIM_EV_EJECT)
			continue;
		if (!e->file[0])
			snprintf (full, sizeof(full), "%s", frames_path);
		else if (strchr (e->file, '/') || strchr (e->file, '\\'))
			snprintf (full, sizeof(full), "%s", e->file);
		else
			snprintf (full, sizeof(full), "%s%s", dir, e->file);
		n = (int)strlen (full);
		if (n <= 7 || _stricmp (full + n - 7, ".frames") || n - 7 + 6 >= (int)sizeof(want))
		{
			snprintf (msg, msgsize, "sidecar line %i: event eject: the line is written in '%s', which is not an X.frames file (the casing numbers are in the X.eject beside it)", e->line, full);
			return 0;
		}
		memcpy (want, full, n - 7);
		strcpy (want + n - 7, ".eject");
		if (def->eject[0] && _stricmp (def->eject, want))
		{
			snprintf (msg, msgsize, "sidecar line %i: event eject: the eject events of one declaration must come from one file (%s and %s)", e->line, def->eject, want);
			return 0;
		}
		if (!def->eject[0] && ri.FS_FileGamedir && ri.FS_FileGamedir (want) < 0)
		{
			snprintf (msg, msgsize, "sidecar line %i: event eject: %s does not exist (an eject event needs the X.eject beside the X.frames it is written in)", e->line, want);
			return 0;
		}
		strcpy (def->eject, want);
	}
	return 1;
}

// `event clip` -> a position on the frame line, through the skeletal replacement's range lines (the clip time of frame f is linear in the range)
int RM_AnimResolveEvents (ranim_def_t *def, const rm_skel_t *s, char *msg, int msgsize)
{
	int		i, c, r;

	for (i = 0; i < def->num_events; i++)
	{
		ranim_event_t	*e = (ranim_event_t *)&def->events[i];

		if (!e->clip[0])
			continue;
		if (!s)
		{
			snprintf (msg, msgsize, "sidecar line %i: event clip '%s': this model has no clips (an original MD2 / MDX, or a replacement that is not skeletal): use 'event frame'",
				e->line, e->clip);
			return 0;
		}
		for (c = 0; c < s->num_clips; c++)
			if (!_stricmp (s->clips[c].name, e->clip))
				break;
		if (c == s->num_clips)
		{
			snprintf (msg, msgsize, "sidecar line %i: event clip: unknown clip '%s'", e->line, e->clip);
			return 0;
		}
		for (r = 0; r < s->num_ranges; r++)
		{
			const rm_range_t	*R = &s->ranges[r];
			float				lo = R->t0 < R->t1 ? R->t0 : R->t1, hi = R->t0 < R->t1 ? R->t1 : R->t0;

			if (R->clip != c || e->seconds < lo - 1e-4f || e->seconds > hi + 1e-4f)
				continue;
			e->pos = (R->count <= 1 || R->t1 == R->t0) ? (float)R->first : R->first + (e->seconds - R->t0) / (R->t1 - R->t0) * (R->count - 1);
			break;
		}
		if (r == s->num_ranges)
		{
			snprintf (msg, msgsize, "sidecar line %i: event clip '%s' %g s: no range line maps that time", e->line, e->clip, e->seconds);
			return 0;
		}
	}
	return 1;
}

// the first sound of the declaration that does not exist, worded as the refusal in msg: 1 when there is one (without a file system none is missing)
static int Anim_SoundMissing (const frm_sounds_t *sounds, char *msg, int msgsize)
{
	int		i;

	for (i = 0; i < sounds->count; i++)
		if (!Anim_SoundExists (sounds->list[i].name))
		{
			FRM_SoundMissing (&sounds->list[i], msg, msgsize);
			return 1;
		}
	return 0;
}

// the declaration of a sidecar's text (the parser is qcommon/kpframes.c, which does no I/O): the sounds it names are looked up here, in the
// order of the lines, and the first missing one is the refusal; else the parser's own verdict stands. One block, released with free
ranim_def_t *RM_AnimParse (const char *text, int num_frames, const char *frame_names, frm_read_t use, void *ctx, char *msg, int msgsize)
{
	frm_work_t		*w = (frm_work_t *)malloc (FRM_WorkSize ());
	frm_sounds_t	*sounds = (frm_sounds_t *)malloc (sizeof(*sounds));
	frm_input_t		in = {text, num_frames, frame_names, use, ctx};
	ranim_def_t		*def = NULL;
	int				r;

	if (msgsize > 0)
		msg[0] = 0;
	if (!w || !sounds)
	{
		snprintf (msg, msgsize, "out of memory");
		goto done;
	}
	r = FRM_Parse (w, &in, sounds, msg, msgsize);
	if (Anim_SoundMissing (sounds, msg, msgsize) || r < 1)
		goto done;
	def = (ranim_def_t *)malloc (FRM_DefSize (w));
	if (!def)
	{
		snprintf (msg, msgsize, "out of memory");
		goto done;
	}
	FRM_DefWrite (w, def);
	def->max_samples = 3;				// vertex models (RM_AnimAttach: skeletal ones 4)
done:
	free (w);
	free (sounds);
	return def;
}

//=============================================================================
// loading

typedef struct
{
	char	dir[MAX_QPATH];
} anim_usectx_t;

static int Anim_LoadUse (void *ctx, const char *path, char *buf, int bufsize)
{
	const anim_usectx_t	*c = (const anim_usectx_t *)ctx;
	char				full[MAX_QPATH * 2];
	void				*data = NULL;
	int					n;

	if (strchr (path, '/') || strchr (path, '\\'))
		snprintf (full, sizeof(full), "%s", path);
	else
		snprintf (full, sizeof(full), "%s%s", c->dir, path);
	if (!ri.FS_LoadFile || strstr (full, ".."))
		return -1;
	n = ri.FS_LoadFile (full, &data);
	if (n < 0 || !data)
		return -1;
	if (n > bufsize)
	{
		ri.FS_FreeFile (data);
		return -1;
	}
	memcpy (buf, data, n);
	ri.FS_FreeFile (data);
	return n;
}

// skeletal replacements: a loop state must lie in one range, with a clip that runs on through the loop point
static int Anim_CheckSkeletal (const rmodel_t *rm, const ranim_def_t *def, char *msg, int msgsize)
{
	const rm_skel_t	*s = rm->skel;
	int				i, f;

	for (i = 0; i < def->num_states; i++)
	{
		const ranim_state_t	*st = &def->states[i];
		const rm_range_t	*r;
		float				step, tend;

		if (!(st->flags & RANIM_LOOP))
			continue;
		r = s->frame_range[st->first] >= 0 ? &s->ranges[s->frame_range[st->first]] : NULL;
		for (f = st->first; f < st->first + st->count; f++)
			if (s->frame_range[f] != s->frame_range[st->first])
				r = NULL;
		if (!r)
		{
			snprintf (msg, msgsize, "loop state '%s' must lie in one range of the skeletal mapping", st->name);
			return 0;
		}
		step = r->count > 1 ? (r->t1 - r->t0) / (r->count - 1) : 0.1f;
		tend = s->frame_t[st->first] + step * st->count;
		if (tend > s->clips[r->clip].duration + 1e-3f)
		{
			snprintf (msg, msgsize, "loop state '%s' needs the clip '%s' to run to %.3f s (the loop point), it is %.3f s long",
				st->name, s->clips[r->clip].name, tend, s->clips[r->clip].duration);
			return 0;
		}
	}
	return 1;
}

// the samples a pose of this model can blend (a capability of the data): a vertex model has 3 frame streams
// (BLEND3), a skeletal one blends any number of clip samples and takes RANIM_MAX_SAMPLES (4)
int RM_AnimMaxSamples (const rmodel_t *rm)
{
	return rm->skel ? RANIM_MAX_SAMPLES : 3;
}

int RM_AnimAttach (rmodel_t *rm, const char *name, char *msg, int msgsize)
{
	char			side[MAX_QPATH + 8];
	anim_usectx_t	ctx;
	void			*buf = NULL;
	char			*text;
	int				n, nl = (int)strlen (name);
	ranim_def_t		*def;
	char			*slash;

	rm->anim = NULL;
	if (msgsize > 0)
		msg[0] = 0;
	if (!ri.FS_LoadFile || nl <= 4 || nl + 8 >= (int)sizeof(side))
		return 0;
	memcpy (side, name, nl - 4);
	strcpy (side + nl - 4, ".frames");
	n = ri.FS_LoadFile (side, &buf);
	if (n <= 0 || !buf)
	{
		if (buf)
			ri.FS_FreeFile (buf);
		return 0;
	}
	if (n > FRM_MAX_TEXT)
	{
		ri.FS_FreeFile (buf);
		snprintf (msg, msgsize, "%s is larger than %i bytes", side, FRM_MAX_TEXT);
		return -1;
	}
	text = (char *)malloc (n + 1);
	if (!text)
	{
		ri.FS_FreeFile (buf);
		return 0;
	}
	memcpy (text, buf, n);
	text[n] = 0;
	ri.FS_FreeFile (buf);
	strcpy (ctx.dir, side);
	slash = strrchr (ctx.dir, '/');
	if (slash)
		slash[1] = 0;
	else
		ctx.dir[0] = 0;
	{
		// the frame names of the original (a replacement's frames carry none): `states auto` groups them
		char	*names = (char *)calloc (rm->num_frames > 0 ? rm->num_frames : 1, 16);
		int		f, any = 0;

		if (names)
		{
			for (f = 0; f < rm->num_frames; f++)
			{
				memcpy (names + f * 16, rm->frames[f].name, 16);
				if (rm->frames[f].name[0])
					any = 1;
			}
		}
		def = RM_AnimParse (text, rm->num_frames, (names && any) ? names : NULL, Anim_LoadUse, &ctx, msg, msgsize);
		free (names);
	}
	free (text);
	if (!def)
		return msg[0] ? -1 : 0;
	def->max_samples = RM_AnimMaxSamples (rm);
	if ((rm->skel && !Anim_CheckSkeletal (rm, def, msg, msgsize)) || !RM_AnimResolveEvents (def, rm->skel, msg, msgsize) || !RM_AnimResolveEject (def, side, msg, msgsize))
	{
		free (def);
		return -1;
	}
	rm->anim = def;
	return 1;
}

void RM_AnimFree (rmodel_t *rm)
{
	if (rm && rm->anim)
	{
		free ((void *)rm->anim);
		rm->anim = NULL;
	}
}


//=============================================================================
// the pose of a request (stage A1): vertex models resolve it to the (frame, oldframe, backlerp) of today's two-stream shader; skeletal
// models sample the clip at the continuous time of every sample (RM_SkelPoseReq, gl_rmskel.c).

typedef struct
{
	int		f;
	float	w;
} anim_frame_t;

static int Anim_Succ (const ranim_sample_t *s, int f0)
{
	if (s->flags & RANIM_LOOP)
	{
		int		i = f0 - s->first;

		if (i >= 0 && i < s->count)
			return s->first + (i + 1) % s->count;
	}
	return f0 + 1;
}

static void Anim_Add (anim_frame_t *e, int *ne, int f, float w, int nf)
{
	int		i;

	if (f < 0)
		f = 0;
	if (f >= nf)
		f = nf - 1;
	for (i = 0; i < *ne; i++)
		if (e[i].f == f)
		{
			e[i].w += w;
			return;
		}
	e[*ne].f = f;
	e[*ne].w = w;
	(*ne)++;
}

static void Anim_Collect (const ranim_req_t *rq, int nf, anim_frame_t *e, int *ne)
{
	int		i;

	*ne = 0;
	for (i = 0; i < rq->num_samples && i < RANIM_MAX_SAMPLES; i++)
	{
		const ranim_sample_t	*s = &rq->samples[i];
		float					pos = s->pos, fr;
		int						f0;

		if (!(s->weight > 1e-6f))
			continue;
		if (!(pos >= 0))
			pos = 0;
		else if (pos > nf)
			pos = (float)nf;
		f0 = (int)floor ((double)pos);
		fr = pos - f0;
		if (fr < 1e-6f)
			Anim_Add (e, ne, f0, s->weight, nf);
		else
		{
			Anim_Add (e, ne, f0, s->weight * (1 - fr), nf);
			Anim_Add (e, ne, Anim_Succ (s, f0), s->weight * fr, nf);
		}
	}
}

static int	rm_anim_framedrops;

// frames dropped because a request touched more of them than the model's streams carry (the snap), since start-up
int RM_AnimFrameDrops (void)
{
	return rm_anim_framedrops;
}

// What a request means to a vertex model (MD2, MDX, morph glTF): at most maxf (1..3) distinct frames and their weights (sum 1), the streams the shader
// blends: one frame and no lerp, two frames (the two-stream program of the legacy lerp), or three (BLEND3, a frozen pose fading into a moving one).
// Order: n = 2: frames[0] is the later-listed ("frame": the newer of a lerp), frames[1] the earlier one ("oldframe"); n = 3: frames[0] is the heaviest,
// then the other two in listing order. A request that touches more than maxf frames loses the lightest, the rest is renormalised: a pop no larger
// than that weight (counted, RM_AnimFrameDrops). Returns n, 0 when nothing is usable (the entity's own frames then).
int RM_AnimFrames (const rmodel_t *rm, const ranim_req_t *rq, int maxf, int *frames, float *weights)
{
	anim_frame_t	e[2 * RANIM_MAX_SAMPLES + 2];
	int				ne, i, nf = rm->num_frames;
	float			sum;

	Anim_Collect (rq, nf, e, &ne);
	if (ne == 0)
		return 0;
	while (ne > maxf)
	{
		int		lo = 0;

		for (i = 1; i < ne; i++)
			if (e[i].w < e[lo].w)
				lo = i;
		memmove (&e[lo], &e[lo + 1], (ne - lo - 1) * sizeof(e[0]));
		ne--;
		rm_anim_framedrops++;
	}
	if (ne == 1)
	{
		frames[0] = e[0].f;
		weights[0] = 1;
		return 1;
	}
	if (ne == 2)
	{
		sum = e[0].w + e[1].w;
		frames[0] = e[1].f;
		weights[0] = e[1].w / sum;
		frames[1] = e[0].f;
		weights[1] = e[0].w / sum;
		return 2;
	}
	{
		int		h = 0, k = 1;

		sum = e[0].w + e[1].w + e[2].w;
		for (i = 1; i < 3; i++)
			if (e[i].w > e[h].w)
				h = i;
		frames[0] = e[h].f;
		weights[0] = e[h].w / sum;
		for (i = 0; i < 3; i++)
			if (i != h)
			{
				frames[k] = e[i].f;
				weights[k] = e[i].w / sum;
				k++;
			}
	}
	return 3;
}

// every distinct frame the samples of a request touch (the cull box is the union of their boxes); returns the count
int RM_AnimTouched (const rmodel_t *rm, const ranim_req_t *rq, int *frames, int max)
{
	anim_frame_t	e[2 * RANIM_MAX_SAMPLES + 2];
	int				ne, i;

	Anim_Collect (rq, rm->num_frames, e, &ne);
	for (i = 0; i < ne && i < max; i++)
		frames[i] = e[i].f;
	return ne < max ? ne : max;
}

//=============================================================================
// the refexport slots

const ranim_def_t *R_ModelAnimDef (struct model_s *model)
{
	if (!model || model->type != mod_alias || !model->rm)
		return NULL;
	return model->rm->anim;
}

static ranim_req_t	r_anim_reqs[RANIM_MAX_REQS];
static int			r_anim_numreqs;

void R_SetEntityAnims (const ranim_req_t *reqs, int count)
{
	if (count < 0)
		count = 0;
	if (count > RANIM_MAX_REQS)
		count = RANIM_MAX_REQS;
	if (count)
		memcpy (r_anim_reqs, reqs, count * sizeof(ranim_req_t));
	r_anim_numreqs = count;
}

// development: r_animdebug 1 logs every draw of an entity with a request (its pose, rigid offset and model matrix) and the muzzle flash's place
static cvar_t	*r_animdebug;

int RM_AnimDebug (void)
{
	if (!r_animdebug)
		r_animdebug = ri.Cvar_Get ("r_animdebug", "0", 0);
	return (int)r_animdebug->value;
}

// the request an entity refers to, or NULL
const ranim_req_t *RM_AnimRequest (const entity_t *e)
{
	if (!(ri.caps & REFEX_HOST_ENTITY_ANIM) || !e->anim || e->anim > r_anim_numreqs)	// ref-ex: only a host that declares it
		return NULL;
	return &r_anim_reqs[e->anim - 1];
}
