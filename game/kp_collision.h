/*
SPDX-License-Identifier: MIT

Copyright (c) 2026 the Community Kingpin contributors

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
// kp_collision.h: the entity collision query extension of a Kingpin server (KP_DRAFT_COLLISION_1), for a game module that asks for
// it through the extension interface (kp_ext.h).
//
//     const kp_collision_v1_t *coll = engine->GetExtension (KP_COLLISION_EXTENSION);
//
// TraceEntity sweeps a box through one entity, named by its number, and returns what gi.trace returns for it: how far the
// box moved, where it stopped, the surface it struck and whether it began inside. The world and every other entity are
// ignored. A trigger volume is swept against by its brush model, a rotating brush entity by its angles, and a dead body
// like any other entity: the mask decides by contents. Call it from the server's main thread, from any function the server
// calls after the module's Init and before its Shutdown in which gi.trace can be called.

#ifndef KP_COLLISION_H
#define KP_COLLISION_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

// the name to pass to GetExtension (a draft: the contract can still change)
#define KP_COLLISION_EXTENSION "KP_DRAFT_COLLISION_1"

// what TraceEntity returns
#define KP_COLLISION_TRACED		0	// the sweep was made (a sweep that touches nothing has fraction 1)
#define KP_COLLISION_SKIPPED	1	// valid arguments, but the entity cannot be hit now: a clear trace
#define KP_COLLISION_INVALID	-1	// an argument is invalid: a clear trace when out is not NULL

// the result of a sweep, in the world frame. Every member is set on every return. 68 bytes on every platform.
typedef struct kp_trace_v1_s {
	int32_t	allsolid;			// the box was inside the entity's solid for the whole sweep (then startsolid is 1, fraction 0)
	int32_t	startsolid;			// the box was inside at the start
	float	fraction;			// how far from start to end the box moved: 1 when nothing stopped it
	float	endpos[3];			// start plus fraction times (end - start)
	float	plane_normal[3];	// the unit normal of the surface that stopped the box; zeros unless fraction < 1 and not allsolid
	int32_t	contents;			// the contents of the brush that stopped it (CONTENTS_MONSTER for a box entity); else 0
	int32_t	entity;				// the entity number passed when fraction < 1 or startsolid; else -1
	char	surface_name[16];	// the surface that stopped the box, NUL terminated; empty for a box entity or no hit
	int32_t	surface_flags;
	int32_t	surface_value;
} kp_trace_v1_t;

typedef struct kp_collision_v1_s {
	// mins and maxs may be NULL (zeros); start, end and out may not; each element of mins must not exceed maxs; entity is
	// a number from 1 to num_edicts - 1
	int32_t	(KP_EXT_CALL *TraceEntity) (const float *start, const float *mins, const float *maxs, const float *end,
		int32_t entity, int32_t contentmask, kp_trace_v1_t *out);
} kp_collision_v1_t;

#ifdef __cplusplus
#define KP_COLLISION_ASSERT(cond, text) static_assert (cond, text)
#else
#define KP_COLLISION_ASSERT(cond, text) _Static_assert (cond, text)
#endif
KP_COLLISION_ASSERT (sizeof (kp_trace_v1_t) == 68, "kp_trace_v1_t layout");
KP_COLLISION_ASSERT (offsetof (kp_trace_v1_t, fraction) == 8, "kp_trace_v1_t layout");
KP_COLLISION_ASSERT (offsetof (kp_trace_v1_t, endpos) == 12, "kp_trace_v1_t layout");
KP_COLLISION_ASSERT (offsetof (kp_trace_v1_t, plane_normal) == 24, "kp_trace_v1_t layout");
KP_COLLISION_ASSERT (offsetof (kp_trace_v1_t, contents) == 36, "kp_trace_v1_t layout");
KP_COLLISION_ASSERT (offsetof (kp_trace_v1_t, entity) == 40, "kp_trace_v1_t layout");
KP_COLLISION_ASSERT (offsetof (kp_trace_v1_t, surface_name) == 44, "kp_trace_v1_t layout");
KP_COLLISION_ASSERT (offsetof (kp_trace_v1_t, surface_flags) == 60, "kp_trace_v1_t layout");
KP_COLLISION_ASSERT (offsetof (kp_trace_v1_t, surface_value) == 64, "kp_trace_v1_t layout");
#if UINTPTR_MAX == 0xffffffffu
KP_COLLISION_ASSERT (sizeof (kp_collision_v1_t) == 4, "kp_collision_v1_t layout");
#else
KP_COLLISION_ASSERT (sizeof (kp_collision_v1_t) == 8, "kp_collision_v1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
