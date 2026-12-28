/*
SPDX-License-Identifier: MIT

Copyright (C) 2026 The Community Kingpin contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/
// kp_collision.h: a sweep against one entity, the extension "KP_DRAFT_COLLISION_1" (KP-RFC 0002), provided by the
// server.
//
// gi.trace (game.h) sweeps a box through the world and every solid entity at once, and passes through trigger volumes.
// A library that wants to know whether a moving box touches one entity (a checkpoint's trigger, the racer ahead) gets
// the nearest thing on the way instead. TraceEntity sweeps the box through the one entity it names and nothing else.
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Maturity: draft (the contract can still change; a change takes a new draft number).
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_COLLISION_DRAFT1). NULL (a Kingpin 1.21 server,
// a server without the extension, a game host that does not carry it): the library sweeps with gi.trace and keeps the
// result only when it hit the wanted entity (exact only when nothing else is in the way), and tests a trigger's box
// itself. The table pointer is valid until the server begins to call the library's Shutdown.
//
// TraceEntity (start, mins, maxs, end, entity, contentmask, out): sweeps the box from mins to maxs (relative to the
// moving point; NULL is three zeros) from start to end, in world coordinates, through entity alone, reacting only to the
// brushes whose contents share a bit with contentmask, and writes the result to out. start, mins, maxs and end each
// point to three floats of the library's, and out to a result of the library's; the server reads the first four and
// writes out during the call only, and reads them all before it writes out, so out may be one of them (a sweep that
// goes on from the last one's endpos). It returns:
// - KP_COLLISION_TRACED: the sweep was made. A sweep that touches nothing gives a clear trace.
// - KP_COLLISION_SKIPPED: the arguments are valid but the entity cannot be hit now: the world (entity 0), an entity
//   not in use, not linked or SOLID_NOT, or a SOLID_BSP entity whose model index names no inline model of the map (the
//   server prints its warning for that entity once a map). out is a clear trace.
// - KP_COLLISION_INVALID: start, end or out is NULL, a coordinate is not finite, an element of mins is above the same
//   element of maxs, the entity number is negative or not below the library's num_edicts, or no game is running. out,
//   when it is not NULL, is a clear trace, its endpos zeros when end is NULL or not finite.
// The entity's shape: a SOLID_BSP entity is its inline model at its origin, turned by its angles; a SOLID_BBOX entity is
// its box (mins to maxs around its origin, contents CONTENTS_MONSTER); a SOLID_TRIGGER entity is its inline model when
// its model index names one, else its box. Only a SOLID_BSP entity is turned. A trigger of an inline model is its brushes,
// which can be smaller than the box the server's own touch test uses (a trigger of several brushes, or a sloped one).
// The entity is swept where it is at the
// call, by its origin, angles, mins, maxs, solid and model index: none of gi.trace's leaving out applies (no pass
// entity or owner, no SVF_DEADMONSTER rule: the mask decides by the shape's contents), and neither does sv_antilag's
// moving of the other players to where a shooter saw them. A clear trace: allsolid 0, startsolid 0, fraction 1, endpos
// end, plane_normal zeros, contents 0, entity -1, surface_name empty, surface_flags and
// surface_value 0. Call it on the main thread, from within a call the server made into the library between its Init and
// its Shutdown, never from SetGameExtensions. It does not fail in any other way: it never long-jumps, calls the error
// routine or ends the process. It changes nothing but the warning above, calls nothing in the library and keeps no
// pointer it was given. A library that has requested KP_DRAFT_ENTITY_SHAPE_1 (game/kp_entity_shape.h) and given an
// entity a shape changes what that entity is here, as for gi.trace: that header says how. Nothing changes for a library
// that has not.
//
// The extension has no callbacks and depends on nothing beyond KP-RFC 0002. It changes nothing a client or another
// module can observe. Its conformance test is the headless host's server scenario entity_collision (tests/server).
//
// A game host can carry the extension: the call takes and returns values and hands the module no pointer into server
// memory. The host answers it where the map's collision data and the entity as the server last saw it are (by
// forwarding the call to the server); a host that cannot gives NULL for the name.

#ifndef KP_COLLISION_H
#define KP_COLLISION_H

#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_COLLISION_DRAFT1	"KP_DRAFT_COLLISION_1"	// the name for GetExtension

// what TraceEntity returns (the values of draft 1)
#define KP_COLLISION_TRACED		0
#define KP_COLLISION_SKIPPED	1
#define KP_COLLISION_INVALID	-1

// the result of a sweep, in the world frame; every member is set on every return
typedef struct kp_trace_draft1_s
{
	int32_t		allsolid;			// 1: the box was inside the entity's solid for the whole sweep (then startsolid 1,
									// fraction 0, endpos start, and the plane, contents and surface members zero)
	int32_t		startsolid;			// 1: the box was inside at the start
	float		fraction;			// how far from start to end the box moved: 1 when nothing stopped it
	float		endpos[3];			// start plus fraction times (end - start)
	float		plane_normal[3];	// the unit normal of the surface that stopped the box; zeros unless fraction < 1 and
									// allsolid is 0
	int32_t		contents;			// the contents of the brush that stopped it (CONTENTS_MONSTER for a box); else 0
	int32_t		entity;				// the entity number passed when fraction < 1 or startsolid is 1; else -1
	char		surface_name[16];	// the map's surface that stopped the box, NUL terminated (cut to 15 characters);
									// empty for a box or no hit
	int32_t		surface_flags;
	int32_t		surface_value;
} kp_trace_draft1_t;

// the table GetExtension (KP_COLLISION_DRAFT1) returns
typedef struct kp_collision_draft1_s
{
	int32_t		(KP_EXT_CALL *TraceEntity) (const float *start, const float *mins, const float *maxs, const float *end,
		int32_t entity, int32_t contentmask, kp_trace_draft1_t *out);
} kp_collision_draft1_t;

// the layout: the result is 68 bytes on every platform, the table one function pointer (checked by C11 and C++11)
#if defined (__cplusplus) || (defined (__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#include <assert.h>
#include <stddef.h>
static_assert (sizeof (kp_trace_draft1_t) == 68, "kp_trace_draft1_t size");
static_assert (offsetof (kp_trace_draft1_t, startsolid) == 4, "kp_trace_draft1_t layout");
static_assert (offsetof (kp_trace_draft1_t, fraction) == 8, "kp_trace_draft1_t layout");
static_assert (offsetof (kp_trace_draft1_t, endpos) == 12, "kp_trace_draft1_t layout");
static_assert (offsetof (kp_trace_draft1_t, plane_normal) == 24, "kp_trace_draft1_t layout");
static_assert (offsetof (kp_trace_draft1_t, contents) == 36, "kp_trace_draft1_t layout");
static_assert (offsetof (kp_trace_draft1_t, entity) == 40, "kp_trace_draft1_t layout");
static_assert (offsetof (kp_trace_draft1_t, surface_name) == 44, "kp_trace_draft1_t layout");
static_assert (offsetof (kp_trace_draft1_t, surface_flags) == 60, "kp_trace_draft1_t layout");
static_assert (offsetof (kp_trace_draft1_t, surface_value) == 64, "kp_trace_draft1_t layout");
static_assert (sizeof (kp_collision_draft1_t) == sizeof (void *), "kp_collision_draft1_t size");
static_assert (offsetof (kp_collision_draft1_t, TraceEntity) == 0, "kp_collision_draft1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
