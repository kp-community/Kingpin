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
 * rrtext.h: the text form the test recordings share (the renderer call recording, refrec.h, and the client-state log,
 * tests/host/clrec.c): lines of tokens, quoted strings, and structures written and read by field name. Include it after
 * the engine's headers (game/q_shared.h).
 */
#ifndef RRTEXT_H
#define RRTEXT_H

#define RR_MAX_LINE		65536		// the longest line a reader takes
#define RR_MAX_TOKENS	64

// ---- the text form ----

typedef struct
{
	char	*p;
	size_t	len, cap;
} rr_buf_t;

// a line split into tokens (a copy of the line holds them)
typedef struct
{
	char	copy[RR_MAX_LINE];
	char	*tok[RR_MAX_TOKENS];
	int		n;
} rr_line_t;

void		RR_Printf (rr_buf_t *b, const char *fmt, ...) KP_PRINTF (2, 3);
void		RR_PutString (rr_buf_t *b, const char *s);
void		RR_PutHomeString (rr_buf_t *b, const char *s, const char *home);
float		RR_GetFloat (const char *s, char **end);
qboolean	RR_StartsWith (const char *s, const char *prefix);
int			RR_Tokenize (const char *line, rr_line_t *t);
char		*RR_Arg (const rr_line_t *t, int k);
int			RR_Int (const rr_line_t *t, int k);

// ---- fields by name ----

typedef enum { RR_F32, RR_I32, RR_I16, RR_U8, RR_U16, RR_MODEL, RR_IMAGE } rr_type_t;

// count values of the type, each stride bytes apart (0: packed)
typedef struct
{
	const char	*name;
	rr_type_t	type;
	int			count;
	size_t		offset, stride;
} rr_field_t;

#define RRF(st, field, type, count)			{ #field, type, count, offsetof (st, field), 0 }
#define RRN(st, name, field, type, count)	{ name, type, count, offsetof (st, field), 0 }
#define RRA(st, name, arr, member, type, n)	{ name, type, n, offsetof (st, arr[0].member), sizeof (((st *)0)->arr[0]) }

// maps a handle number of a pointer field back to the pointer (NULL for 0 or an unknown handle)
typedef void	*(*rr_pointer_of_t) (rr_type_t type, int handle);
// the handle number of a pointer field's pointer (0 for NULL); NULL for a table without pointer fields
typedef int		(*rr_handle_of_t) (rr_type_t type, const void *pointer);

int		RR_GetStruct (char *s, const rr_field_t *fields, void *base, rr_pointer_of_t pointer_of, const char *skip);
void	RR_PutStruct (rr_buf_t *b, const rr_field_t *fields, const void *base, rr_handle_of_t handle_of, const char *skip);
int		RR_PutChanged (rr_buf_t *b, const rr_field_t *fields, const void *base, const void *old, rr_handle_of_t handle_of);

#endif
