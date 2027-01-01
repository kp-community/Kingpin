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
// kpframes.c: the parser of a model's X.frames file (kpframes.h), compiled into the engine and the renderer.
//
// The text is split into items (a line, or the part of a line before a ';' that is outside a '#' comment), and each item
// into words. A keyword table gives each item's first word its handler. The parser stops at its first error, and records
// the sound names in the order of the lines, so the caller can check that the files exist in that same order.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "q_platform.h"
#include "kpframes.h"

#define FRM_MAX_LINE	512			// an item's buffer: its first 511 characters are kept
#define FRM_MAX_WORDS	64
#define FRM_MAX_DEPTH	4			// `use` lines nested in used files
#define FRM_MIN_PERIOD	0.001f		// a free state's period, seconds: event times are stepped by it
#define FRM_MAX_REASON	160			// the REASON of a message "LABEL line N: REASON", with its terminator

struct frm_work_s
{
	ranim_state_t		states[RANIM_MAX_STATES];	int ns;
	ranim_blend_t		blends[RANIM_MAX_BLENDS];	int nb;
	ranim_layer_t		layers[RANIM_MAX_LAYERS];	int nl;
	ranim_event_t		events[RANIM_MAX_EVENTS];	int ne;		// animation events
	ranim_mute_t		mutes[RANIM_MAX_MUTES];		int nm;
	int					mute_line;					// the first mute line
	int					nsound;						// sound events (a mute needs one; eject events do not count)
	char				file[RANIM_MAX_SOUND];		// the used file being read, as its `use` line names it ("" for the main text); an eject event records it
	int					blendmode;
	int					declared;					// some declaration line was seen
	const frm_input_t	*in;
	frm_sounds_t		*sounds;
	char				*msg;
	int					msgsize;
	char				used[FRM_MAX_DEPTH][FRM_MAX_TEXT + 1];	// the text of the used file of each nesting level
};

// the item being handled
typedef struct
{
	const char	*label;		// "sidecar", or the path of the used file
	int			lineno;
	int			depth;
	char		**tok;
	int			ntok;
} frm_line_t;

typedef int (*frm_handler_t) (frm_work_t *w, const frm_line_t *l);

typedef struct
{
	const char		*word;
	frm_handler_t	handler;
	int				declares;	// the line is part of the animation declaration (a text with none declares nothing)
} frm_keyword_t;

// an error's message for the caller: "<label> line N: reason"
static void Frm_Error (char *msg, int msgsize, const char *label, int lineno, const char *reason)
{
	if (msgsize > 0)
		snprintf (msg, msgsize, "%s line %i: %s", label, lineno, reason);
}

static int Frm_Fail (frm_work_t *w, const frm_line_t *l, const char *fmt, ...) KP_PRINTF (3, 4);

static int Frm_Fail (frm_work_t *w, const frm_line_t *l, const char *fmt, ...)
{
	char	reason[FRM_MAX_REASON];
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (reason, sizeof(reason), fmt, ap);
	va_end (ap);
	Frm_Error (w->msg, w->msgsize, l->label, l->lineno, reason);
	return 0;
}

static int Frm_Number (const char *s, double *v)
{
	char	*end;

	*v = strtod (s, &end);
	return end != s && !*end && *v == *v;
}

static int Frm_Int (const char *s, long *v)
{
	char	*end;

	*v = strtol (s, &end, 10);
	return end != s && !*end;
}

// time in seconds 0..limit
static int Frm_Seconds (const char *s, float limit, float *out)
{
	double	v;

	if (!Frm_Number (s, &v) || v < 0 || v > limit)
		return 0;
	*out = (float)v;
	return 1;
}

static int Frm_Curve (const char *s)
{
	if (!_stricmp (s, "linear"))
		return RANIM_LINEAR;
	if (!_stricmp (s, "smooth"))
		return RANIM_SMOOTH;
	return -1;
}

static int Frm_FindState (const frm_work_t *w, const char *name)
{
	int		i;

	for (i = 0; i < w->ns; i++)
		if (!_stricmp (w->states[i].name, name))
			return i;
	return -1;
}

// the declared state that holds frame f, or -1
static int Frm_StateAt (const frm_work_t *w, int f)
{
	int		i;

	for (i = 0; i < w->ns; i++)
		if (f >= w->states[i].first && f < w->states[i].first + w->states[i].count)
			return i;
	return -1;
}

// "a,b,c" -> mask bits; 0 on an unknown name (the failing name goes to *bad)
static int Frm_StateList (const frm_work_t *w, const char *list, unsigned *mask, char *bad, int badsize)
{
	char	buf[256], *p, *q;

	snprintf (buf, sizeof(buf), "%s", list);
	memset (mask, 0, sizeof(unsigned) * (RANIM_MAX_STATES / 32));
	for (p = buf; *p; p = q)
	{
		int		s;

		q = strchr (p, ',');
		if (q)
			*q++ = 0;
		else
			q = p + strlen (p);
		s = Frm_FindState (w, p);
		if (s < 0)
		{
			snprintf (bad, badsize, "%s", p);
			return 0;
		}
		mask[s >> 5] |= 1u << (s & 31);
	}
	return 1;
}

//=============================================================================
// the items of a text

// copies the next item of the text at *pp into line, keeping its first FRM_MAX_LINE - 1 characters, and moves *pp past the
// item. An item ends at a newline, or at a ';' outside a '#' comment; the comment is cut off.
static void Frm_CutItem (const char **pp, char *line)
{
	const char	*p = *pp;
	int			n = 0, comment = 0;
	char		*q;

	while (*p && *p != '\n' && (*p != ';' || comment))
	{
		if (*p == '#')
			comment = 1;
		if (n < FRM_MAX_LINE - 1)
			line[n++] = *p;
		p++;
	}
	if (*p)
		p++;
	*pp = p;
	line[n] = 0;
	q = strchr (line, '#');
	if (q)
		*q = 0;
}

// the words of an item (a space, a tab or a CR separates them), as pointers into line: their number, or -1 when there are
// more than FRM_MAX_WORDS
static int Frm_Words (char *line, char **tok)
{
	int		ntok = 0;
	char	*q;

	for (q = line; *q; )
	{
		while (*q == ' ' || *q == '\t' || *q == '\r')
			*q++ = 0;
		if (!*q)
			break;
		if (ntok >= FRM_MAX_WORDS)
			return -1;
		tok[ntok++] = q;
		while (*q && *q != ' ' && *q != '\t' && *q != '\r')
			q++;
	}
	return ntok;
}

// the next item of the text at *pp, split into words in line: the number of words, or -1 for more than FRM_MAX_WORDS
static int Frm_NextItem (const char **pp, char *line, char **tok)
{
	Frm_CutItem (pp, line);
	return Frm_Words (line, tok);
}

//=============================================================================
// sound names

static int Frm_IsBadNameChar (unsigned char c)
{
	return c < 32 || c > 126 || c == '"' || c == '*' || c == '?' || c == '<' || c == '>' || c == '|';
}

// is s a .wav or .ogg name below sound/: relative, shorter than RANIM_MAX_SOUND, with no "..", drive or character a file name cannot hold
static int Frm_IsSoundName (const char *s)
{
	const char	*p;
	int			n = (int)strlen (s);

	if (n >= RANIM_MAX_SOUND || strstr (s, "..") || s[0] == '/' || s[0] == '\\' || strchr (s, ':'))
		return 0;
	for (p = s; *p; p++)
		if (Frm_IsBadNameChar ((unsigned char)*p))
			return 0;
	return n > 4 && (!_stricmp (s + n - 4, ".wav") || !_stricmp (s + n - 4, ".ogg"));
}

// refuses a name that is not a sound name, and records a valid one for the caller to look up
static int Frm_CheckSound (frm_work_t *w, const frm_line_t *l, const char *what, int mute, const char *s)
{
	frm_sound_t	*r;

	if (!Frm_IsSoundName (s))
		return Frm_Fail (w, l, "%s: '%s' is not a sound name (a .wav or .ogg name below sound/, relative, no '..', drive, '*' or '#', under %i characters)",
			what, s, RANIM_MAX_SOUND);
	r = &w->sounds->list[w->sounds->count++];
	r->mute = mute;
	r->line = l->lineno;
	snprintf (r->label, sizeof(r->label), "%s", l->label);
	snprintf (r->name, sizeof(r->name), "%s", s);
	return 1;
}

void FRM_SoundMissing (const frm_sound_t *s, char *msg, int msgsize)
{
	char	reason[FRM_MAX_REASON];

	snprintf (reason, sizeof(reason), "%s: sound/%s does not exist", s->mute ? "mute sound" : "event", s->name);
	Frm_Error (msg, msgsize, s->label, s->line, reason);
}

//=============================================================================
// events and mutes

// the words after `event frame POS` or `event clip CLIP SECONDS`: the index of the next word, or 0 after a message
static int Frm_EventHead (frm_work_t *w, const frm_line_t *l, ranim_event_t *e)
{
	char	**tok = l->tok;
	double	v;

	if (l->ntok >= 3 && !_stricmp (tok[1], "frame"))
	{
		if (!Frm_Number (tok[2], &v))
			return Frm_Fail (w, l, "event frame: '%s' is not a position (a frame number, decimals allowed)", tok[2]);
		if (v < 0 || v >= w->in->num_frames)
			return Frm_Fail (w, l, "event frame: position %s is outside the model's %i frames (0 to below %i)", tok[2], w->in->num_frames, w->in->num_frames);
		e->pos = (float)v;
		return 3;
	}
	if (l->ntok >= 4 && !_stricmp (tok[1], "clip"))
	{
		if (strlen (tok[2]) >= sizeof(e->clip))
			return Frm_Fail (w, l, "event clip: the clip name is too long");
		if (!Frm_Number (tok[3], &v) || v < 0 || v > 3600)
			return Frm_Fail (w, l, "event clip: '%s' is not a time in seconds (0 or more)", tok[3]);
		strcpy (e->clip, tok[2]);
		e->seconds = (float)v;
		e->pos = -1;			// resolved by the loader through the range lines
		return 4;
	}
	return Frm_Fail (w, l, "expected 'event frame POS sound NAME [volume DB]' or 'event clip CLIP SECONDS sound NAME [volume DB]' (or 'eject' in place of the sound)");
}

// event ... eject: a casing leaves the ejection port. Its numbers are in the X.eject beside the file the line is in; the caller checks that file.
static int Frm_EventEject (frm_work_t *w, const frm_line_t *l, ranim_event_t *e, int k)
{
	if (k + 1 < l->ntok)
		return Frm_Fail (w, l, "event eject: unexpected '%s' (an eject event takes no sound and no volume)", l->tok[k + 1]);
	e->kind = RANIM_EV_EJECT;
	snprintf (e->file, sizeof(e->file), "%s", w->file);
	e->volume = 0;
	w->ne++;
	return 1;
}

// volume DB at word *k: the linear volume into e, *k after it
static int Frm_EventVolume (frm_work_t *w, const frm_line_t *l, ranim_event_t *e, int *k)
{
	char	**tok = l->tok;
	double	v;

	if (_stricmp (tok[*k], "volume"))
		return Frm_Fail (w, l, "event: expected 'volume DB' (-60 to 6) after the sound, not '%s'", tok[*k]);
	if (*k + 1 >= l->ntok)
		return Frm_Fail (w, l, "event: volume needs a number of dB between -60 and 6");
	if (!Frm_Number (tok[*k + 1], &v) || v < -60 || v > 6)
		return Frm_Fail (w, l, "event: '%s' is not a volume between -60 and 6 dB", tok[*k + 1]);
	e->volume = v == 0 ? 1.0f : (float)pow (10.0, v / 20.0);
	*k += 2;
	return 1;
}

static int Frm_EventSound (frm_work_t *w, const frm_line_t *l, ranim_event_t *e, int k)
{
	if (k + 1 >= l->ntok || _stricmp (l->tok[k], "sound"))
		return Frm_Fail (w, l, "event: expected 'sound NAME' after the position (or 'eject')");
	if (!Frm_CheckSound (w, l, "event", 0, l->tok[k + 1]))
		return 0;
	snprintf (e->sound, sizeof(e->sound), "%s", l->tok[k + 1]);
	k += 2;
	if (k < l->ntok && !Frm_EventVolume (w, l, e, &k))
		return 0;
	if (k < l->ntok)
		return Frm_Fail (w, l, "event: unexpected '%s'", l->tok[k]);
	w->nsound++;
	w->ne++;
	return 1;
}

// event frame POS sound NAME [volume DB]  |  event clip CLIP SECONDS sound NAME [volume DB]  |  event frame POS eject  |  event clip CLIP SECONDS eject
static int Frm_Event (frm_work_t *w, const frm_line_t *l)
{
	ranim_event_t	*e;
	int				k;

	if (w->ne >= RANIM_MAX_EVENTS)
		return Frm_Fail (w, l, "more than %i events", RANIM_MAX_EVENTS);
	e = &w->events[w->ne];
	memset (e, 0, sizeof(*e));
	e->volume = 1.0f;
	e->line = l->lineno;
	k = Frm_EventHead (w, l, e);
	if (!k)
		return 0;
	if (k < l->ntok && !_stricmp (l->tok[k], "eject"))
		return Frm_EventEject (w, l, e, k);
	return Frm_EventSound (w, l, e, k);
}

// mute sound NAME
static int Frm_Mute (frm_work_t *w, const frm_line_t *l)
{
	if (l->ntok != 3 || _stricmp (l->tok[1], "sound"))
		return Frm_Fail (w, l, "expected 'mute sound NAME'");
	if (w->nm >= RANIM_MAX_MUTES)
		return Frm_Fail (w, l, "more than %i mute lines", RANIM_MAX_MUTES);
	if (!Frm_CheckSound (w, l, "mute sound", 1, l->tok[2]))
		return 0;
	memset (&w->mutes[w->nm], 0, sizeof(w->mutes[0]));
	snprintf (w->mutes[w->nm++].sound, sizeof(w->mutes[0].sound), "%s", l->tok[2]);
	if (!w->mute_line)
		w->mute_line = l->lineno;
	return 1;
}

//=============================================================================
// layers

// the checks of a layer line's first words, before the layer is started
static int Frm_LayerHead (frm_work_t *w, const frm_line_t *l)
{
	char	**tok = l->tok;
	int		i;

	if (l->ntok < 4)
		return Frm_Fail (w, l, "layer: expected 'layer NAME rigid ... hold|shot ...'");
	if (w->nl >= RANIM_MAX_LAYERS)
		return Frm_Fail (w, l, "more than %i layers", RANIM_MAX_LAYERS);
	if (strlen (tok[1]) >= sizeof(w->layers[0].name))
		return Frm_Fail (w, l, "layer name too long");
	for (i = 0; i < w->nl; i++)
		if (!_stricmp (w->layers[i].name, tok[1]))
			return Frm_Fail (w, l, "layer '%s' is declared twice", tok[1]);
	if (!_stricmp (tok[2], "add"))
		return Frm_Fail (w, l, "additive clip layers are not supported");
	if (_stricmp (tok[2], "rigid"))
		return Frm_Fail (w, l, "layer '%s': expected 'rigid', not '%s'", tok[1], tok[2]);
	return 1;
}

// offset X Y Z | angles P Y R at word k
static int Frm_LayerVector (frm_work_t *w, const frm_line_t *l, ranim_layer_t *layer, int k)
{
	char	**tok = l->tok;
	float	*dst = !_stricmp (tok[k], "offset") ? layer->offset : layer->angles;
	float	limit = dst == layer->offset ? 64.0f : 45.0f;
	int		c;

	if (k + 3 >= l->ntok)
		return Frm_Fail (w, l, "layer '%s': %s needs three numbers", tok[1], tok[k]);
	for (c = 0; c < 3; c++)
	{
		double	v;

		if (!Frm_Number (tok[k + 1 + c], &v) || fabs (v) > limit)
			return Frm_Fail (w, l, "layer '%s': '%s' is not a valid %s (at most %g)", tok[1], tok[k + 1 + c], tok[k], limit);
		dst[c] = (float)v;
	}
	return 1;
}

// the offset and angles words from word 3 on: the index of the word after them, or 0 after a message
static int Frm_LayerPlacement (frm_work_t *w, const frm_line_t *l, ranim_layer_t *layer)
{
	char	**tok = l->tok;
	int		k = 3;

	while (k < l->ntok && (!_stricmp (tok[k], "offset") || !_stricmp (tok[k], "angles")))
	{
		if (!Frm_LayerVector (w, l, layer, k))
			return 0;
		k += 4;
	}
	if (k >= l->ntok)
		return Frm_Fail (w, l, "layer '%s': expected 'hold' or 'shot'", tok[1]);
	return k;
}

// hold STATES at word k: the index of the next word, or 0
static int Frm_LayerHold (frm_work_t *w, const frm_line_t *l, ranim_layer_t *layer, int k)
{
	char	bad[64];

	layer->control = RANIM_HOLD;
	layer->in = layer->out = 0.1f;
	if (k + 1 >= l->ntok)
		return Frm_Fail (w, l, "layer '%s': hold needs a state list", l->tok[1]);
	if (!Frm_StateList (w, l->tok[k + 1], layer->statemask, bad, sizeof(bad)))
		return Frm_Fail (w, l, "layer '%s': unknown state '%s'", l->tok[1], bad);
	return k + 2;
}

// frame N [N ...] at word k + 1: the index of the word after the numbers, or 0
static int Frm_ShotFrames (frm_work_t *w, const frm_line_t *l, ranim_layer_t *layer, int k)
{
	layer->trigger = RANIM_ON_FRAME;
	for (k += 2; k < l->ntok; k++)
	{
		long	v;

		if (!Frm_Int (l->tok[k], &v))
			break;
		if (v < 0 || v >= w->in->num_frames)
			return Frm_Fail (w, l, "layer '%s': frame %ld is outside the model's %i frames", l->tok[1], v, w->in->num_frames);
		if (layer->num_frames >= 8)
			return Frm_Fail (w, l, "layer '%s': at most 8 frame numbers", l->tok[1]);
		layer->frames[layer->num_frames++] = (short)v;
	}
	if (!layer->num_frames)
		return Frm_Fail (w, l, "layer '%s': frame needs at least one number", l->tok[1]);
	return k;
}

// shot TRIGGER at word k: the index of the next word, or 0
static int Frm_LayerShot (frm_work_t *w, const frm_line_t *l, ranim_layer_t *layer, int k)
{
	char	**tok = l->tok;
	int		s;

	layer->control = RANIM_SHOT;
	layer->in = 0.02f;
	layer->out = 0.1f;
	memset (layer->statemask, 0xFF, sizeof(layer->statemask));
	if (k + 1 >= l->ntok)
		return Frm_Fail (w, l, "layer '%s': shot needs a trigger", tok[1]);
	if (!_stricmp (tok[k + 1], "frame"))
		return Frm_ShotFrames (w, l, layer, k);
	if (!_stricmp (tok[k + 1], "enter"))
	{
		if (k + 2 >= l->ntok || (s = Frm_FindState (w, tok[k + 2])) < 0)
			return Frm_Fail (w, l, "layer '%s': enter needs a known state", tok[1]);
		layer->trigger = RANIM_ON_ENTER;
		layer->enter_state = s;
		return k + 3;
	}
	if (!_stricmp (tok[k + 1], "muzzleflash"))
		return Frm_Fail (w, l, "layer '%s': the muzzleflash trigger is not supported", tok[1]);
	return Frm_Fail (w, l, "layer '%s': unknown trigger '%s'", tok[1], tok[k + 1]);
}

// in S | out S at word k
static int Frm_LayerFade (frm_work_t *w, const frm_line_t *l, ranim_layer_t *layer, int k)
{
	float	*dst = !_stricmp (l->tok[k], "in") ? &layer->in : &layer->out;

	if (k + 1 >= l->ntok || !Frm_Seconds (l->tok[k + 1], 10, dst))
		return Frm_Fail (w, l, "layer '%s': %s needs seconds between 0 and 10", l->tok[1], l->tok[k]);
	return k + 2;
}

// the option of a shot layer at word k, which is jitter J, max N or while STATES: the index of the next word, or 0 after a message
static int Frm_ShotOption (frm_work_t *w, const frm_line_t *l, ranim_layer_t *layer, int k)
{
	char	**tok = l->tok;
	char	bad[64];
	long	v;

	if (!_stricmp (tok[k], "jitter"))
	{
		if (k + 1 >= l->ntok || !Frm_Seconds (tok[k + 1], 1, &layer->jitter))
			return Frm_Fail (w, l, "layer '%s': jitter needs a number between 0 and 1", tok[1]);
		return k + 2;
	}
	if (!_stricmp (tok[k], "max"))
	{
		if (k + 1 >= l->ntok || !Frm_Int (tok[k + 1], &v) || v < 1 || v > RANIM_MAX_INST)
			return Frm_Fail (w, l, "layer '%s': max needs a number between 1 and %i", tok[1], RANIM_MAX_INST);
		layer->max_instances = (int)v;
		return k + 2;
	}
	if (k + 1 >= l->ntok)
		return Frm_Fail (w, l, "layer '%s': while needs a state list", tok[1]);
	if (!Frm_StateList (w, tok[k + 1], layer->statemask, bad, sizeof(bad)))
		return Frm_Fail (w, l, "layer '%s': unknown state '%s'", tok[1], bad);
	return k + 2;
}

// the option at word k, for both controls: the index of the next word, or 0 after a message
static int Frm_LayerOption (frm_work_t *w, const frm_line_t *l, ranim_layer_t *layer, int k)
{
	int		curve = Frm_Curve (l->tok[k]);

	if (curve >= 0)
	{
		layer->curve = curve;
		return k + 1;
	}
	if (!_stricmp (l->tok[k], "in") || !_stricmp (l->tok[k], "out"))
		return Frm_LayerFade (w, l, layer, k);
	if (layer->control == RANIM_SHOT && (!_stricmp (l->tok[k], "jitter") || !_stricmp (l->tok[k], "max") || !_stricmp (l->tok[k], "while")))
		return Frm_ShotOption (w, l, layer, k);
	return Frm_Fail (w, l, "layer '%s': unexpected '%s'", l->tok[1], l->tok[k]);
}

// layer NAME rigid [offset X Y Z] [angles P Y R] hold STATES [in S] [out S] [linear|smooth]
//                                                 shot TRIGGER [in S] [out S] [jitter J] [max N] [while STATES] [linear|smooth]
static int Frm_Layer (frm_work_t *w, const frm_line_t *l)
{
	ranim_layer_t	*layer;
	int				k;

	if (!Frm_LayerHead (w, l))
		return 0;
	layer = &w->layers[w->nl];
	memset (layer, 0, sizeof(*layer));
	strcpy (layer->name, l->tok[1]);
	layer->payload = RANIM_RIGID;
	layer->max_instances = 4;
	k = Frm_LayerPlacement (w, l, layer);
	if (!k)
		return 0;
	if (!_stricmp (l->tok[k], "hold"))
		k = Frm_LayerHold (w, l, layer, k);
	else if (!_stricmp (l->tok[k], "shot"))
		k = Frm_LayerShot (w, l, layer, k);
	else
		return Frm_Fail (w, l, "layer '%s': expected 'hold' or 'shot', not '%s'", l->tok[1], l->tok[k]);
	while (k && k < l->ntok)
		k = Frm_LayerOption (w, l, layer, k);
	if (!k)
		return 0;
	if (layer->control == RANIM_SHOT && layer->in + layer->out <= 0)
		return Frm_Fail (w, l, "layer '%s': in + out must be above 0", l->tok[1]);
	w->nl++;
	return 1;
}

//=============================================================================
// states

// the frame name f without its trailing digits, into key (17 bytes): its length
static int Frm_RunKey (const char *names, int f, char *key)
{
	int		len;

	memcpy (key, names + f * 16, 16);
	key[16] = 0;
	len = (int)strlen (key);
	while (len > 0 && key[len - 1] >= '0' && key[len - 1] <= '9')
		len--;
	key[len] = 0;
	return len;
}

// the end of the run of frames from f that are in no declared state and whose names have the key
static int Frm_RunEnd (const frm_work_t *w, const char *key, int f)
{
	char	end_key[17];
	int		end = f + 1;

	while (end < w->in->num_frames && Frm_StateAt (w, end) < 0)
	{
		Frm_RunKey (w->in->frame_names, end, end_key);
		if (strcmp (end_key, key))
			break;
		end++;
	}
	return end;
}

static int Frm_IsBadStateChar (unsigned char c)
{
	return c == ',' || c == ' ' || c == '\t' || c == '#' || c == ';' || c == '*' || c < 32;
}

// a state name from a run's key: without trailing underscores and spaces, only plain characters, "state" when nothing is left
static void Frm_CleanName (const char *key, char *name)
{
	int		i, n;

	strcpy (name, key);
	for (n = (int)strlen (name); n > 0 && (name[n - 1] == '_' || name[n - 1] == ' '); n--)
		name[n - 1] = 0;
	if (!name[0])
		strcpy (name, "state");
	for (i = 0; name[i]; i++)
		if (Frm_IsBadStateChar ((unsigned char)name[i]))
			name[i] = '_';
}

// the state name of a run: its clean name, "~2", "~3" ... after a name that is taken (the same animation name used in two places)
static void Frm_AutoName (const frm_work_t *w, const char *key, char *name)
{
	char	base[17];
	int		i;

	Frm_CleanName (key, name);
	if (Frm_FindState (w, name) < 0)
		return;
	strcpy (base, name);
	i = 1;
	do		// at most RANIM_MAX_STATES names are taken, so a free one is found by ~129
		snprintf (name, sizeof(w->states[0].name), "%s~%d", base, ++i);
	while (Frm_FindState (w, name) >= 0);
}

// states auto [loop]: a state for each run of frames whose names match once their trailing digits are removed (stand01, stand02 -> "stand").
// A frame already in a state ends a run, so `state` lines before this one take precedence. `loop` makes every new state loop; for one
// that never wraps (a death), that changes nothing.
static int Frm_AutoStates (frm_work_t *w, const frm_line_t *l, int loop)
{
	int		f = 0, made = 0;

	if (!w->in->frame_names)
		return Frm_Fail (w, l, "'states auto' needs frame names, and this model has none (an original MD2 / MDX has them, a replacement does not)");
	while (f < w->in->num_frames)
	{
		char			key[17], name[32];
		int				end;
		ranim_state_t	*s;

		if (!Frm_RunKey (w->in->frame_names, f, key) || Frm_StateAt (w, f) >= 0)
		{
			f++;
			continue;
		}
		end = Frm_RunEnd (w, key, f);
		Frm_AutoName (w, key, name);
		if (w->ns >= RANIM_MAX_STATES)
			return Frm_Fail (w, l, "'states auto' makes more than %i states (the frame names have more distinct runs than that)", RANIM_MAX_STATES);
		s = &w->states[w->ns++];
		memset (s, 0, sizeof(*s));
		strcpy (s->name, name);
		s->first = (short)f;
		s->count = (short)(end - f);
		if (loop)
			s->flags |= RANIM_LOOP;
		made++;
		f = end;
	}
	if (!made)
		return Frm_Fail (w, l, "'states auto' found no frame names to group");
	return 1;
}

// states auto [loop]
static int Frm_States (frm_work_t *w, const frm_line_t *l)
{
	if (l->ntok < 2 || l->ntok > 3 || _stricmp (l->tok[1], "auto") || (l->ntok == 3 && _stricmp (l->tok[2], "loop")))
		return Frm_Fail (w, l, "expected 'states auto [loop]'");
	return Frm_AutoStates (w, l, l->ntok == 3);
}

// the words after the numbers of a state line: loop, free SECONDS
static int Frm_StateFlags (frm_work_t *w, const frm_line_t *l, ranim_state_t *s)
{
	char	**tok = l->tok;
	int		k;

	for (k = 4; k < l->ntok; k++)
	{
		if (!_stricmp (tok[k], "loop"))
			s->flags |= RANIM_LOOP;
		else if (!_stricmp (tok[k], "free"))
		{
			if (k + 1 >= l->ntok || !Frm_Seconds (tok[k + 1], 60, &s->period) || s->period <= 0)
				return Frm_Fail (w, l, "state '%s': free needs seconds above 0", tok[1]);
			if (s->period < FRM_MIN_PERIOD)
				return Frm_Fail (w, l, "state '%s': free period %s is below the minimum of %g seconds", tok[1], tok[k + 1], (double)FRM_MIN_PERIOD);
			s->flags |= RANIM_FREE;
			k++;
		}
		else
			return Frm_Fail (w, l, "state '%s': unexpected '%s'", tok[1], tok[k]);
	}
	return 1;
}

// the frames FIRST COUNT of a state line: they lie inside the model and in no declared state
static int Frm_StateFrames (frm_work_t *w, const frm_line_t *l, long *first, long *count)
{
	char	**tok = l->tok;
	int		i;

	if (!Frm_Int (tok[2], first) || !Frm_Int (tok[3], count))
		return Frm_Fail (w, l, "state '%s': FIRST and COUNT must be numbers", tok[1]);
	if (*first < 0 || *count < 1 || *first > w->in->num_frames || *count > w->in->num_frames - *first)
		return Frm_Fail (w, l, "state '%s': frames %ld + %ld do not fit the model's %i frames", tok[1], *first, *count, w->in->num_frames);
	for (i = 0; i < w->ns; i++)
		if (*first < w->states[i].first + w->states[i].count && w->states[i].first < *first + *count)
			return Frm_Fail (w, l, "state '%s' overlaps state '%s'", tok[1], w->states[i].name);
	return 1;
}

// state NAME FIRST COUNT [loop] [free SECONDS]
static int Frm_State (frm_work_t *w, const frm_line_t *l)
{
	char			**tok = l->tok;
	ranim_state_t	*s;
	long			first = 0, count = 0;

	if (l->ntok < 4)
		return Frm_Fail (w, l, "expected 'state NAME FIRST COUNT [loop] [free SECONDS]'");
	if (w->ns >= RANIM_MAX_STATES)
		return Frm_Fail (w, l, "more than %i states", RANIM_MAX_STATES);
	if (strlen (tok[1]) >= sizeof(w->states[0].name) || strchr (tok[1], ',') || !strcmp (tok[1], "*"))
		return Frm_Fail (w, l, "'%s' is not a valid state name", tok[1]);
	if (Frm_FindState (w, tok[1]) >= 0)
		return Frm_Fail (w, l, "state '%s' is declared twice", tok[1]);
	if (!Frm_StateFrames (w, l, &first, &count))
		return 0;
	s = &w->states[w->ns];
	memset (s, 0, sizeof(*s));
	strcpy (s->name, tok[1]);
	s->first = (short)first;
	s->count = (short)count;
	if (!Frm_StateFlags (w, l, s))
		return 0;
	w->ns++;
	return 1;
}

//=============================================================================
// blends

// blend FROM TO SECONDS [linear|smooth]
static int Frm_Blend (frm_work_t *w, const frm_line_t *l)
{
	ranim_blend_t	*b;
	short			*end[2];
	int				e, s;

	if (l->ntok < 4 || l->ntok > 5)
		return Frm_Fail (w, l, "expected 'blend FROM TO SECONDS [linear|smooth]'");
	if (w->nb >= RANIM_MAX_BLENDS)
		return Frm_Fail (w, l, "more than %i blend lines", RANIM_MAX_BLENDS);
	b = &w->blends[w->nb];
	memset (b, 0, sizeof(*b));
	end[0] = &b->from;
	end[1] = &b->to;
	for (e = 0; e < 2; e++)
	{
		const char	*name = l->tok[1 + e];

		s = !strcmp (name, "*") ? RANIM_ANY : Frm_FindState (w, name);
		if (s < 0 && strcmp (name, "*"))
			return Frm_Fail (w, l, "blend: unknown state '%s'", name);
		*end[e] = (short)s;
	}
	if (!Frm_Seconds (l->tok[3], 10, &b->seconds))
		return Frm_Fail (w, l, "blend: '%s' is not a time between 0 and 10 seconds", l->tok[3]);
	if (l->ntok == 5)
	{
		b->curve = Frm_Curve (l->tok[4]);
		if (b->curve < 0)
			return Frm_Fail (w, l, "blend: expected linear or smooth, not '%s'", l->tok[4]);
	}
	w->nb++;
	return 1;
}

// blendmode local|linear
static int Frm_Blendmode (frm_work_t *w, const frm_line_t *l)
{
	if (l->ntok != 2 || (_stricmp (l->tok[1], "local") && _stricmp (l->tok[1], "linear")))
		return Frm_Fail (w, l, "expected 'blendmode local|linear'");
	w->blendmode = !_stricmp (l->tok[1], "linear") ? RANIM_BLEND_LINEAR : RANIM_BLEND_LOCAL;
	return 1;
}

//=============================================================================
// the keyword table, and the text

static int Frm_ParseText (frm_work_t *w, const char *text, const char *label, int depth);

// use PATH: the lines of another file, in place
static int Frm_Use (frm_work_t *w, const frm_line_t *l)
{
	char	saved[RANIM_MAX_SOUND];
	char	*buf;
	int		len, ok;

	if (l->ntok != 2)
		return Frm_Fail (w, l, "expected 'use PATH'");
	if (!w->in->read)
		return Frm_Fail (w, l, "use is not available here");
	if (l->depth >= FRM_MAX_DEPTH)
		return Frm_Fail (w, l, "use nested more than %i deep", FRM_MAX_DEPTH);
	if (strlen (l->tok[1]) >= sizeof(w->file))
		return Frm_Fail (w, l, "use: the path is %i characters or more", (int)sizeof(w->file));
	buf = w->used[l->depth];
	len = w->in->read (w->in->ctx, l->tok[1], buf, FRM_MAX_TEXT);
	if (len < 0 || len > FRM_MAX_TEXT)
		return Frm_Fail (w, l, "cannot read '%s'", l->tok[1]);
	buf[len] = 0;
	strcpy (saved, w->file);
	snprintf (w->file, sizeof(w->file), "%s", l->tok[1]);
	ok = Frm_ParseText (w, buf, l->tok[1], l->depth + 1);
	strcpy (w->file, saved);
	return ok;
}

static int Frm_Skin (frm_work_t *w, const frm_line_t *l)
{
	return Frm_Fail (w, l, "the 'skin' line was removed (format version 1): write 'skin = embedded' (or 'skin = PATH', 'skin = engine') in the model's X.mdx.props");
}

// range lines are read by FRM_ParseRanges
static int Frm_SkipRange (frm_work_t *w, const frm_line_t *l)
{
	(void)w;
	(void)l;
	return 1;
}

static const frm_keyword_t frm_keywords[] =
{
	{"skin",		Frm_Skin,		0},
	{"range",		Frm_SkipRange,	0},
	{"use",			Frm_Use,		1},
	{"states",		Frm_States,		1},
	{"state",		Frm_State,		1},
	{"blend",		Frm_Blend,		1},
	{"blendmode",	Frm_Blendmode,	1},
	{"layer",		Frm_Layer,		1},
	{"event",		Frm_Event,		1},
	{"mute",		Frm_Mute,		1},
};

static const frm_keyword_t *Frm_Keyword (const char *word)
{
	size_t	i;

	for (i = 0; i < sizeof(frm_keywords) / sizeof(frm_keywords[0]); i++)
		if (!_stricmp (word, frm_keywords[i].word))
			return &frm_keywords[i];
	return NULL;
}

static int Frm_ParseText (frm_work_t *w, const char *text, const char *label, int depth)
{
	const char			*p = text;
	char				line[FRM_MAX_LINE], *tok[FRM_MAX_WORDS];
	frm_line_t			l = {label, 0, depth, tok, 0};
	const frm_keyword_t	*kw;

	if (!depth && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
		p += 3;		// a UTF-8 byte order mark (an editor's) is not part of the first line
	while (*p)
	{
		l.lineno++;
		l.ntok = Frm_NextItem (&p, line, tok);
		if (l.ntok < 0)
			return Frm_Fail (w, &l, "too many items");
		if (!l.ntok)
			continue;
		kw = Frm_Keyword (tok[0]);
		if (!kw)
			return Frm_Fail (w, &l, "unknown keyword '%s'", tok[0]);
		w->declared |= kw->declares;
		if (!kw->handler (w, &l))
			return 0;
	}
	return 1;
}

//=============================================================================
// the entry points

size_t FRM_WorkSize (void)
{
	return sizeof(frm_work_t);
}

int FRM_Parse (frm_work_t *w, const frm_input_t *in, frm_sounds_t *sounds, char *msg, int msgsize)
{
	if (msgsize > 0)
		msg[0] = 0;
	w->ns = w->nb = w->nl = w->ne = w->nm = 0;
	w->mute_line = w->nsound = w->blendmode = w->declared = 0;
	w->file[0] = 0;
	w->in = in;
	w->sounds = sounds;
	w->msg = msg;
	w->msgsize = msgsize;
	sounds->count = 0;
	if (!Frm_ParseText (w, in->text, "sidecar", 0))
		return -1;
	if (!w->declared)
		return 0;
	if (w->nm && !w->nsound)
	{
		// a mute with no sound event would only silence the model: the events are what replace the muted sound
		frm_line_t	l = {"sidecar", w->mute_line, 0, NULL, 0};

		Frm_Fail (w, &l, "'mute sound' needs at least one 'event' in the same declaration (the events replace the muted sound)");
		return -1;
	}
	return 1;
}

size_t FRM_DefSize (const frm_work_t *w)
{
	return sizeof(ranim_def_t) + w->ns * sizeof(ranim_state_t) + w->nb * sizeof(ranim_blend_t) + w->nl * sizeof(ranim_layer_t)
		+ w->ne * sizeof(ranim_event_t) + w->nm * sizeof(ranim_mute_t);
}

static unsigned Frm_HashBytes (unsigned h, const void *data, size_t n)
{
	const unsigned char	*p = (const unsigned char *)data;

	while (n-- > 0)
		h = (h ^ *p++) * 16777619u;
	return h;
}

// copies n bytes of src to *at and moves *at on: where the copy is
static const void *Frm_Append (char **at, const void *src, size_t n)
{
	const void	*here = *at;

	memcpy (*at, src, n);
	*at += n;
	return here;
}

ranim_def_t *FRM_DefWrite (const frm_work_t *w, void *mem)
{
	ranim_def_t	*def = (ranim_def_t *)mem;
	char		*at = (char *)mem + sizeof(ranim_def_t);
	unsigned	h;

	memset (mem, 0, FRM_DefSize (w));
	def->num_states = w->ns;
	def->states = (const ranim_state_t *)Frm_Append (&at, w->states, w->ns * sizeof(ranim_state_t));
	def->num_blends = w->nb;
	def->blends = (const ranim_blend_t *)Frm_Append (&at, w->blends, w->nb * sizeof(ranim_blend_t));
	def->num_layers = w->nl;
	def->layers = (const ranim_layer_t *)Frm_Append (&at, w->layers, w->nl * sizeof(ranim_layer_t));
	def->num_events = w->ne;
	def->events = (const ranim_event_t *)Frm_Append (&at, w->events, w->ne * sizeof(ranim_event_t));
	def->num_mutes = w->nm;
	def->mutes = (const ranim_mute_t *)Frm_Append (&at, w->mutes, w->nm * sizeof(ranim_mute_t));
	def->blendmode = w->blendmode;
	h = RANIM_HASH_INIT;
	h = Frm_HashBytes (h, w->states, w->ns * sizeof(ranim_state_t));
	h = Frm_HashBytes (h, w->blends, w->nb * sizeof(ranim_blend_t));
	h = Frm_HashBytes (h, w->layers, w->nl * sizeof(ranim_layer_t));
	h = Frm_HashBytes (h, &w->blendmode, sizeof(w->blendmode));
	def->hash = h ? h : 1;
	return def;
}

//=============================================================================
// the range lines

static int Frm_RangeFail (char *msg, int msgsize, int lineno, const char *reason)
{
	if (msgsize > 0)
		snprintf (msg, msgsize, "frame mapping line %i: %s", lineno, reason);
	return 0;
}

// a time in seconds from 0 to below 1e6 (a float)
static int Frm_RangeTime (const char *s, float *t)
{
	char	*end;

	*t = (float)strtod (s, &end);
	return end != s && !*end && *t >= 0 && *t < 1e6f;
}

// range FIRST COUNT CLIP START [END]: one line's words into *m
static int Frm_RangeLine (frm_range_t *m, const frm_line_t *l, char *msg, int msgsize)
{
	char	**tok = l->tok;
	char	*end, reason[FRM_MAX_REASON];
	long	first, count;

	first = strtol (tok[1], &end, 10);
	if (end == tok[1] || *end)
		return Frm_RangeFail (msg, msgsize, l->lineno, "a number is not valid");
	count = strtol (tok[2], &end, 10);
	if (end == tok[2] || *end)
		return Frm_RangeFail (msg, msgsize, l->lineno, "a number is not valid");
	if (first < 0 || count < 1 || first > RANIM_MAX_FRAMES || count > RANIM_MAX_FRAMES)
	{
		snprintf (reason, sizeof(reason), "frames %ld + %ld out of range", first, count);
		return Frm_RangeFail (msg, msgsize, l->lineno, reason);
	}
	m->first = (int)first;
	m->count = (int)count;
	snprintf (m->clip, sizeof(m->clip), "%s", tok[3]);
	if (!Frm_RangeTime (tok[4], &m->t0))
		return Frm_RangeFail (msg, msgsize, l->lineno, "a number is not valid");
	m->t1 = m->t0 + (count - 1) * 0.1f;
	if (l->ntok >= 6 && strcmp (tok[5], "-") && !Frm_RangeTime (tok[5], &m->t1))
		return Frm_RangeFail (msg, msgsize, l->lineno, "a number is not valid");
	return 1;
}

// range FIRST COUNT CLIP START [END], times in seconds: END defaults to START + (COUNT - 1) / 10, as the game runs 10 frames a
// second, and "-" also means the default
int FRM_ParseRanges (const char *text, frm_range_t *ranges, int *count, char *msg, int msgsize)
{
	const char			*p = text;
	char				line[FRM_MAX_LINE], *tok[FRM_MAX_WORDS];
	frm_line_t			l = {"", 0, 0, tok, 0};
	const frm_keyword_t	*kw;

	*count = 0;
	while (*p)
	{
		l.lineno++;
		l.ntok = Frm_NextItem (&p, line, tok);
		if (l.ntok < 0)
			return Frm_RangeFail (msg, msgsize, l.lineno, "too many items");
		if (!l.ntok)
			continue;
		kw = Frm_Keyword (tok[0]);
		if (kw && kw->handler != Frm_SkipRange)
			continue;							// the animation declaration's lines (FRM_Parse)
		if (!kw || l.ntok < 5 || l.ntok > 7)
			return Frm_RangeFail (msg, msgsize, l.lineno, "expected 'range FIRST COUNT CLIP START [END]'");
		if (*count >= FRM_MAX_RANGES)
		{
			if (msgsize > 0)
				snprintf (msg, msgsize, "frame mapping: too many ranges");
			return 0;
		}
		memset (&ranges[*count], 0, sizeof(ranges[0]));
		if (!Frm_RangeLine (&ranges[(*count)++], &l, msg, msgsize))
			return 0;
	}
	return 1;
}

//=============================================================================
// questions about a declaration

int FRM_StateOf (const ranim_def_t *def, int frame)
{
	int		i;

	if (!def)
		return -1;
	for (i = 0; i < def->num_states; i++)
		if (frame >= def->states[i].first && frame < def->states[i].first + def->states[i].count)
			return i;
	return -1;
}

void FRM_BlendFor (const ranim_def_t *def, int from, int to, float *seconds, int *curve)
{
	int		i, best = -1;

	*seconds = 0.1f;
	*curve = RANIM_LINEAR;
	for (i = 0; i < def->num_blends; i++)
	{
		const ranim_blend_t	*b = &def->blends[i];
		int					rank;

		if ((b->from != RANIM_ANY && b->from != from) || (b->to != RANIM_ANY && b->to != to))
			continue;
		rank = (b->from != RANIM_ANY ? 2 : 0) + (b->to != RANIM_ANY ? 1 : 0);
		if (rank >= best)					// the most specific wins; of equals, the later line
		{
			best = rank;
			*seconds = b->seconds;
			*curve = b->curve;
		}
	}
}
