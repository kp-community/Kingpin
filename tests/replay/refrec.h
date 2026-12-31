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
 *   refdef / ent / dl / p / wp / fl / lp / ls / anim / pp / pose / pref / light / lkey lines   data of the next
 *                                      RenderFrame / SetEntityAnims / SetEntityPoses / SetLights, by field name (a
 *                                      refdef line's areabytes, the length of its areabits, only with
 *                                      REFEX_HOST_AREABYTES in the host line's caps; RR_AREABITS bytes without it)
 *   cvar <name> "string" value= mod=   a cvar the renderer holds, changed by the engine since the last call
 *   fpu cw= mxcsr=                     the floating-point state the engine calls the renderer with (x86)
 *   frame <n>, load                    a BeginFrame; the engine unloaded the renderer library and loaded it again
 * Model and image pointers are written as handles (m3, i12) given at their Register* line; 0 is NULL. Floats are
 * written with %.9g, or as their bits (b7fc00000) when they are not finite. Structures are written by field name
 * (ref_gl/ref.h), so a reader fills its own layout on any target.
 */
#ifndef REFREC_H
#define REFREC_H

#include "../../ref_gl/ref.h"
#include "rrtext.h"

#define REFREC_HEADER	"refrec 1"
#define RR_AREABITS		(MAX_MAP_AREAS / 8)	// a refdef line's areabits without a length: the original 256 areas

extern const rr_field_t	rr_entity_fields[];
extern const rr_field_t	rr_refdef_fields[];
extern const rr_field_t	rr_dlight_fields[];
extern const rr_field_t	rr_particle_fields[];
extern const rr_field_t	rr_lightpaint_fields[];
extern const rr_field_t	rr_lightstyle_fields[];
extern const rr_field_t	rr_anim_fields[];
extern const rr_field_t	rr_pose_piece_fields[];
extern const rr_field_t	rr_pose_fields[];
extern const rr_field_t	rr_pose_ref_fields[];
extern const rr_field_t	rr_light_fields[];
extern const rr_field_t	rr_light_key_fields[];

// one key of a SetLights set (rlights_t.keys), as an lkey line holds it
typedef struct
{
	int		key;
} rr_light_key_t;

#endif
