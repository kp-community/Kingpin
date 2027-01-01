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
// the recording's text form and the field tables, with the reader that fills a structure from name=value tokens
#include <stdlib.h>
#include "refrec.h"

// ---- the text form ----

void RR_Printf (rr_buf_t *b, const char *fmt, ...)
{
	va_list	ap;
	int		n;
	size_t	room;
	char	*grown;

	for (;;)
	{
		room = b->cap - b->len;
		va_start (ap, fmt);
		n = b->p ? vsnprintf (b->p + b->len, room, fmt, ap) : -1;
		va_end (ap);
		if (n >= 0 && (size_t)n < room)
		{
			b->len += n;
			return;
		}

		b->cap = b->cap ? b->cap * 2 + (n > 0 ? n : 0) : 4096;
		grown = realloc (b->p, b->cap);
		if (!grown)
		{
			fprintf (stderr, "out of memory\n");
			exit (EXIT_FAILURE);
		}
		b->p = grown;
	}
}

// a quoted string: ", \ and bytes outside 0x20..0x7e are escaped; NULL is null
void RR_PutString (rr_buf_t *b, const char *s)
{
	const unsigned char	*p;

	if (!s)
	{
		RR_Printf (b, "null");
		return;
	}

	RR_Printf (b, "\"");
	for (p = (const unsigned char *)s; *p; p++)
	{
		if (*p == '"' || *p == '\\')
			RR_Printf (b, "\\%c", *p);
		else if (*p < 0x20 || *p > 0x7e)
			RR_Printf (b, "\\x%02x", *p);
		else
			RR_Printf (b, "%c", *p);
	}
	RR_Printf (b, "\"");
}

// a quoted string, as RR_PutString writes it, with the home folder as ~ wherever a path starts with it (at the start of s or
// after a space; the folder's name ends at a / or at the end of s)
void RR_PutHomeString (rr_buf_t *b, const char *s, const char *home)
{
	size_t	n = home ? strlen (home) : 0;
	char	*out, *o;
	const char	*p;

	if (!s || !n)
	{
		RR_PutString (b, s);
		return;
	}
	out = malloc (strlen (s) + 1);
	if (!out)
	{
		fprintf (stderr, "out of memory\n");
		exit (EXIT_FAILURE);
	}
	for (o = out, p = s; *p;)
	{
		if ((p == s || p[-1] == ' ') && !strncmp (p, home, n) && (p[n] == '/' || !p[n]))
		{
			*o++ = '~';
			p += n;
		}
		else
			*o++ = *p++;
	}
	*o = 0;
	RR_PutString (b, out);
	free (out);
}

float RR_GetFloat (const char *s, char **end)
{
	uint32_t	bits;
	float		v;

	if (*s == 'b')
	{
		bits = (uint32_t)strtoul (s + 1, end, 16);
		memcpy (&v, &bits, sizeof (v));
		return v;
	}
	return strtof (s, end);
}

qboolean RR_StartsWith (const char *s, const char *prefix)
{
	return !strncmp (s, prefix, strlen (prefix));
}

// splits a copy of the line into tokens: "quoted strings" are unescaped, an unquoted null is a NULL string. Returns the
// token count.
int RR_Tokenize (const char *line, rr_line_t *t)
{
	char	*s = t->copy, *o;

	snprintf (t->copy, sizeof (t->copy), "%s", line);
	t->n = 0;
	while (*s && t->n < RR_MAX_TOKENS)
	{
		while (*s == ' ' || *s == '\r' || *s == '\n')
			s++;
		if (!*s)
			break;

		if (*s == '"')
		{
			o = ++s;
			t->tok[t->n++] = o;
			while (*s && *s != '"')
			{
				if (*s == '\\' && s[1] == 'x' && s[2] && s[3])
				{
					char	h[3] = { s[2], s[3], 0 };

					*o++ = (char)strtoul (h, NULL, 16);
					s += 4;
				}
				else if (*s == '\\' && s[1])
				{
					*o++ = s[1];
					s += 2;
				}
				else
					*o++ = *s++;
			}
			if (*s)
				s++;
			*o = 0;
			continue;
		}

		t->tok[t->n] = s;
		while (*s && *s != ' ' && *s != '\r' && *s != '\n')
			s++;
		if (*s)
			*s++ = 0;
		if (!strcmp (t->tok[t->n], "null"))
			t->tok[t->n] = NULL;
		t->n++;
	}
	return t->n;
}

// token k (NULL when the line has fewer tokens, or for null)
char *RR_Arg (const rr_line_t *t, int k)
{
	return k < t->n ? t->tok[k] : NULL;
}

// token k as an integer (0 when it is missing or null)
int RR_Int (const rr_line_t *t, int k)
{
	const char	*s = RR_Arg (t, k);

	return s ? atoi (s) : 0;
}

// ---- fields by name ----

const rr_field_t rr_entity_fields[] =
{
	RRF (entity_t, model, RR_MODEL, 1),
	RRF (entity_t, angles, RR_F32, 3),
	RRF (entity_t, origin, RR_F32, 3),
	RRF (entity_t, frame, RR_I32, 1),
	RRF (entity_t, oldorigin, RR_F32, 3),
	RRF (entity_t, oldframe, RR_I32, 1),
	RRF (entity_t, backlerp, RR_F32, 1),
	RRF (entity_t, skinnum, RR_I32, 1),
	RRF (entity_t, lightstyle, RR_I32, 1),
	RRF (entity_t, alpha, RR_F32, 1),
	RRF (entity_t, skin, RR_IMAGE, 1),
	RRF (entity_t, flags, RR_I32, 1),
	RRF (entity_t, renderfx2, RR_I32, 1),
	RRF (entity_t, invisible_objects, RR_U8, 1),
	RRF (entity_t, skinnum_parts, RR_U8, MAX_MODELPART_OBJECTS),
	RRF (entity_t, has_parts, RR_U8, 1),
	RRF (entity_t, anim, RR_U16, 1),
	RRN (entity_t, "ml.light_indexes", model_lighting.light_indexes, RR_I32, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_t, "ml.light_vecs", model_lighting.light_vecs, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRN (entity_t, "ml.light_colors", model_lighting.light_colors, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRN (entity_t, "ml.light_intensities", model_lighting.light_intensities, RR_F32, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_t, "ml.light_styles", model_lighting.light_styles, RR_U8, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_t, "ml.num_dir_lights", model_lighting.num_dir_lights, RR_I32, 1),
	RRN (entity_t, "ml.light_orgs", model_lighting.light_orgs, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRF (entity_t, scale, RR_F32, 1),
	RRF (entity_t, drawn, RR_I32, 1),
	{ NULL }
};

// the fields from gun_fov_y on are written only when the session's refdef_size covers them
// (areabytes is not in the table: a refdef line gives it only with REFEX_HOST_AREABYTES in the host line's caps)
const rr_field_t rr_refdef_fields[] =
{
	RRF (refdef_t, x, RR_I32, 1),
	RRF (refdef_t, y, RR_I32, 1),
	RRF (refdef_t, width, RR_I32, 1),
	RRF (refdef_t, height, RR_I32, 1),
	RRF (refdef_t, fov_x, RR_F32, 1),
	RRF (refdef_t, fov_y, RR_F32, 1),
	RRF (refdef_t, vieworg, RR_F32, 3),
	RRF (refdef_t, viewangles, RR_F32, 3),
	RRF (refdef_t, blend, RR_F32, 4),
	RRF (refdef_t, time, RR_F32, 1),
	RRF (refdef_t, rdflags, RR_I32, 1),
	RRF (refdef_t, num_entities, RR_I32, 1),
	RRF (refdef_t, num_dlights, RR_I32, 1),
	RRF (refdef_t, num_particles, RR_I32, 1),
	RRF (refdef_t, num_weather_particles, RR_I32, 1),
	RRF (refdef_t, num_flare_dlights, RR_I32, 1),
	RRF (refdef_t, num_lightpaints, RR_I32, 1),
	RRF (refdef_t, gun_fov_y, RR_F32, 1),
	{ NULL }
};

const rr_field_t rr_dlight_fields[] =
{
	RRF (dlight_t, origin, RR_F32, 3),
	RRF (dlight_t, color, RR_F32, 3),
	RRF (dlight_t, intensity, RR_F32, 1),
	RRF (dlight_t, kp_ext, RR_F32, 4),
	{ NULL }
};

const rr_field_t rr_particle_fields[] =
{
	RRF (particle_t, origin, RR_F32, 3),
	RRF (particle_t, color, RR_I32, 1),
	RRF (particle_t, alpha, RR_F32, 1),
	RRF (particle_t, kp_type, RR_I32, 1),
	RRF (particle_t, kp_extra, RR_I32, 1),
	{ NULL }
};

const rr_field_t rr_lightpaint_fields[] =
{
	RRF (lightpaint_t, kp_unused0, RR_I32, 1),
	RRF (lightpaint_t, origin, RR_F32, 3),
	RRF (lightpaint_t, radius, RR_F32, 1),
	RRF (lightpaint_t, kp_param, RR_F32, 4),
	{ NULL }
};

const rr_field_t rr_lightstyle_fields[] =
{
	RRF (lightstyle_t, rgb, RR_F32, 3),
	RRF (lightstyle_t, white, RR_F32, 1),
	{ NULL }
};

// one SetEntityAnims request (ranim.h)
const rr_field_t rr_anim_fields[] =
{
	RRF (ranim_req_t, num_samples, RR_I32, 1),
	RRA (ranim_req_t, "s.pos", samples, pos, RR_F32, RANIM_MAX_SAMPLES),
	RRA (ranim_req_t, "s.first", samples, first, RR_I16, RANIM_MAX_SAMPLES),
	RRA (ranim_req_t, "s.count", samples, count, RR_I16, RANIM_MAX_SAMPLES),
	RRA (ranim_req_t, "s.flags", samples, flags, RR_I32, RANIM_MAX_SAMPLES),
	RRA (ranim_req_t, "s.weight", samples, weight, RR_F32, RANIM_MAX_SAMPLES),
	RRF (ranim_req_t, num_active, RR_I32, 1),
	RRA (ranim_req_t, "a.layer", active, layer, RR_I16, RANIM_MAX_ACTIVE),
	RRA (ranim_req_t, "a.weight", active, weight, RR_F32, RANIM_MAX_ACTIVE),
	RRA (ranim_req_t, "a.time", active, time, RR_F32, RANIM_MAX_ACTIVE),
	RRF (ranim_req_t, offset, RR_F32, 3),
	RRF (ranim_req_t, angles, RR_F32, 3),
	RRF (ranim_req_t, blendmode, RR_I32, 1),
	RRF (ranim_req_t, has_rigid, RR_I32, 1),
	{ NULL }
};

// one SetEntityPoses piece, pose and reference (rpose.h)
const rr_field_t rr_pose_piece_fields[] =
{
	RRF (rpose_piece_t, m, RR_F32, 12),
	{ NULL }
};

const rr_field_t rr_pose_fields[] =
{
	RRF (rpose_t, first_piece, RR_I32, 1),
	RRF (rpose_t, num_pieces, RR_I32, 1),
	RRF (rpose_t, frame, RR_I32, 1),
	RRF (rpose_t, oldframe, RR_I32, 1),
	RRF (rpose_t, backlerp, RR_F32, 1),
	RRF (rpose_t, flags, RR_I32, 1),
	RRF (rpose_t, lightorigin, RR_F32, 3),
	{ NULL }
};

const rr_field_t rr_pose_ref_fields[] =
{
	RRF (rpose_ref_t, pose, RR_I32, 1),
	RRF (rpose_ref_t, first, RR_I32, 1),
	{ NULL }
};

// one SetLights light and key (rlights.h)
const rr_field_t rr_light_fields[] =
{
	RRF (rlight_t, kind, RR_I32, 1),
	RRF (rlight_t, flags, RR_I32, 1),
	RRF (rlight_t, cookie, RR_IMAGE, 1),
	RRF (rlight_t, origin, RR_F32, 3),
	RRF (rlight_t, forward, RR_F32, 3),
	RRF (rlight_t, up, RR_F32, 3),
	RRF (rlight_t, color, RR_F32, 3),
	RRF (rlight_t, range, RR_F32, 1),
	RRF (rlight_t, cone, RR_F32, 1),
	RRF (rlight_t, cone_inner, RR_F32, 1),
	RRF (rlight_t, nearclip, RR_F32, 1),
	RRF (rlight_t, beam, RR_F32, 1),
	RRF (rlight_t, holder, RR_I32, 1),
	RRF (rlight_t, flare, RR_F32, 1),
	RRF (rlight_t, flare_size, RR_F32, 1),
	RRF (rlight_t, flare_origin, RR_F32, 3),
	{ NULL }
};

const rr_field_t rr_light_key_fields[] =
{
	RRF (rr_light_key_t, key, RR_I32, 1),
	{ NULL }
};

static size_t TypeSize (rr_type_t type)
{
	switch (type)
	{
	case RR_I16:
	case RR_U16:
		return 2;
	case RR_U8:
		return 1;
	case RR_MODEL:
	case RR_IMAGE:
		return sizeof (void *);
	default:
		return 4;
	}
}

// the distance from one of a field's values to the next
static size_t Stride (const rr_field_t *fl)
{
	return fl->stride ? fl->stride : TypeSize (fl->type);
}

// a token that is one of the space-separated words of list
static qboolean InList (const char *list, const char *word)
{
	size_t		n = strlen (word);
	const char	*k;

	for (k = list ? strstr (list, word) : NULL; k; k = strstr (k + 1, word))
		if ((k == list || k[-1] == ' ') && (k[n] == ' ' || !k[n]))
			return true;
	return false;
}

static char *GetValue (char *s, const rr_field_t *fl, char *p, rr_pointer_of_t pointer_of)
{
	char	*end = s;

	switch (fl->type)
	{
	case RR_F32:
		*(float *)p = RR_GetFloat (s, &end);
		break;
	case RR_I32:
		*(int *)p = (int)strtol (s, &end, 10);
		break;
	case RR_I16:
		*(short *)p = (short)strtol (s, &end, 10);
		break;
	case RR_U8:
		*(unsigned char *)p = (unsigned char)strtoul (s, &end, 10);
		break;
	case RR_U16:
		*(unsigned short *)p = (unsigned short)strtoul (s, &end, 10);
		break;
	case RR_MODEL:
	case RR_IMAGE:
		if (*s == 'm' || *s == 'i')
		{
			*(void **)p = pointer_of (fl->type, (int)strtol (s + 1, &end, 10));
			break;
		}
		*(void **)p = NULL;
		while (*end && *end != ' ' && *end != ',')
			end++;
		break;
	}
	return end;
}

static void PutValue (rr_buf_t *b, const rr_field_t *fl, const char *p, rr_handle_of_t handle_of)
{
	float		v;
	uint32_t	bits;
	int			handle;

	switch (fl->type)
	{
	case RR_F32:
		memcpy (&v, p, sizeof (v));
		memcpy (&bits, p, sizeof (bits));
		if (isfinite (v))
			RR_Printf (b, "%.9g", v);
		else
			RR_Printf (b, "b%08x", bits);
		break;
	case RR_I32:
		RR_Printf (b, "%d", *(const int *)p);
		break;
	case RR_I16:
		RR_Printf (b, "%d", *(const short *)p);
		break;
	case RR_U8:
		RR_Printf (b, "%u", *(const unsigned char *)p);
		break;
	case RR_U16:
		RR_Printf (b, "%u", *(const unsigned short *)p);
		break;
	case RR_MODEL:
	case RR_IMAGE:
		handle = handle_of (fl->type, *(void *const *)p);
		if (handle)
			RR_Printf (b, "%c%d", fl->type == RR_MODEL ? 'm' : 'i', handle);
		else
			RR_Printf (b, "0");
		break;
	}
}

// " name=value[,value...]": one field of base
static void PutField (rr_buf_t *b, const rr_field_t *fl, const void *base, rr_handle_of_t handle_of)
{
	int		i;

	RR_Printf (b, " %s=", fl->name);
	for (i = 0; i < fl->count; i++)
	{
		if (i)
			RR_Printf (b, ",");
		PutValue (b, fl, (const char *)base + fl->offset + i * Stride (fl), handle_of);
	}
}

// Writes base as " name=value[,value...]" tokens (the form RR_GetStruct reads), without the names in skip.
void RR_PutStruct (rr_buf_t *b, const rr_field_t *fields, const void *base, rr_handle_of_t handle_of, const char *skip)
{
	const rr_field_t	*fl;

	for (fl = fields; fl->name; fl++)
		if (!InList (skip, fl->name))
			PutField (b, fl, base, handle_of);
}

// Writes the fields whose values differ between base and old, in RR_PutStruct's form. Returns how many it wrote.
int RR_PutChanged (rr_buf_t *b, const rr_field_t *fields, const void *base, const void *old, rr_handle_of_t handle_of)
{
	const rr_field_t	*fl;
	size_t				at;
	int					i, n = 0;

	for (fl = fields; fl->name; fl++)
	{
		for (i = 0; i < fl->count; i++)
		{
			at = fl->offset + i * Stride (fl);
			if (memcmp ((const char *)base + at, (const char *)old + at, TypeSize (fl->type)))
				break;
		}
		if (i < fl->count)
		{
			PutField (b, fl, base, handle_of);
			n++;
		}
	}
	return n;
}

// Reads "name=value[,value...]" tokens into base. Returns the number of names that are neither in the table nor in
// skip (space-separated, e.g. the list flags of a refdef line).
int RR_GetStruct (char *s, const rr_field_t *fields, void *base, rr_pointer_of_t pointer_of, const char *skip)
{
	const rr_field_t	*fl;
	char				*eq;
	int					i, unknown = 0;

	for (;;)
	{
		while (*s == ' ')
			s++;
		eq = strchr (s, '=');
		if (!*s || !eq)
			return unknown;

		*eq = 0;
		for (fl = fields; fl->name; fl++)
			if (!strcmp (fl->name, s))
				break;
		if (!fl->name)
		{
			if (!InList (skip, s))
				unknown++;
			s = eq + 1;
			while (*s && *s != ' ')
				s++;
			continue;
		}

		s = eq + 1;
		for (i = 0; i < fl->count; i++)
		{
			s = GetValue (s, fl, (char *)base + fl->offset + i * Stride (fl), pointer_of);
			if (*s == ',')
				s++;
		}
	}
}
