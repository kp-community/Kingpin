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
 * refrec.h: the renderer call recording, its format and field tables. A recording is a text file: the header
 * (refrec 1), the host line (host api=ex|retail caps= ...: the entry point the engine used), then one event per line:
 *   data "<file>" sha256=              a file of the game's main folder the recording was made on (a pak or a loose file),
 *                                      right after the host line
 *   x <Export> args... [-> result]     a call from the engine to the renderer
 *   i <Import> args... [-> result]     a call from the renderer to the engine, made during the next x call
 *   refdef / ent / dl / p / wp / fl / lp / ls / anim lines   data of the next RenderFrame / SetEntityAnims, by field name
 *   cvar <name> "string" value= mod=   a cvar the renderer holds, changed by the engine since the last call
 *   fpu cw= mxcsr=                     the floating-point state the engine calls the renderer with (x86)
 *   frame <n>, load                    a BeginFrame; the engine unloaded the renderer library and loaded it again
 * Model and image pointers are written as handles (m3, i12) given at their Register* line; 0 is NULL. Floats are
 * written with %.9g, or as their bits (b7fc00000) when they are not finite. Structures are written by field name
 * (client/ref.h), so a reader fills its own layout on any target.
 */
#ifndef REFREC_H
#define REFREC_H

#include "../../client/ref.h"

#define REFREC_HEADER	"refrec 1"
#define RR_MAX_LINE		65536		// the longest line a reader takes
#define RR_MAX_TOKENS	64
#define RR_AREABITS		(MAX_MAP_AREAS / 8)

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

extern const rr_field_t	rr_entity_fields[];
extern const rr_field_t	rr_refdef_fields[];
extern const rr_field_t	rr_dlight_fields[];
extern const rr_field_t	rr_particle_fields[];
extern const rr_field_t	rr_lightpaint_fields[];
extern const rr_field_t	rr_lightstyle_fields[];
extern const rr_field_t	rr_anim_fields[];

// maps a handle number of a pointer field back to the pointer (NULL for 0 or an unknown handle)
typedef void	*(*rr_pointer_of_t) (rr_type_t type, int handle);
// the handle number of a pointer field's pointer (0 for NULL)
typedef int		(*rr_handle_of_t) (rr_type_t type, const void *pointer);

int		RR_GetStruct (char *s, const rr_field_t *fields, void *base, rr_pointer_of_t pointer_of, const char *skip);
void	RR_PutStruct (rr_buf_t *b, const rr_field_t *fields, const void *base, rr_handle_of_t handle_of, const char *skip);

#endif
