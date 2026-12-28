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
// movecode.c: a movement module's instance and one movement step run in it (movecode.h)
//
// The module and the engine share only the records of kpmovecode.h, copied into and out of the module's memory. An entity
// a trace hits is given to the module as a token, the trace's number among the step's traces that hit one; what the step
// writes is checked whole before any of it reaches pmove_t.
#include "qcommon.h"
#include "movecode.h"
#include "movecode_rt.h"
#include "kpmovecode.h"

#include <limits.h>
#include <stddef.h>

_Static_assert (KPM_MAXTOUCH == MAXTOUCH, "a step's touch list is pmove_t's");
_Static_assert (KPM_NUM_VALUES == PM_NUM_VALUES && sizeof(int) == sizeof(int32_t), "a step's values are pmstep_t's");
_Static_assert (PM_MODE_FIRST == KPM_MODE_FIRST && PM_MODE_LAST == KPM_MODE_LAST && PM_STATE_WORDS == KPM_MAX_STATE,
	"a module's modes and state record are qcommon.h's");
_Static_assert (KPM_MAX_SOUND_NAME == MAX_QPATH, "a sound list's name is as long as a level's sound name");

#define MOVECODE_WHY	128		// why a host call was refused

struct movecode_s
{
	mcrt_t			*rt;
	int				move;					// the handle of KPM_EXPORT_MOVE
	uint32_t		io;						// where in the memory the module keeps its kpm_io_t
	uint32_t		memsize;
	byte			*image;					// the memory as the module was instantiated, memsize bytes
	qboolean		hasstack;				// KPM_EXPORT_STACK_POINTER is exported; its first value
	int32_t			stack;
	qboolean		running;				// a step is in the module: still set at the next step, it was left by longjmp
	pmove_t			*pm;					// the world of the step running, NULL between steps
	const pmworld_t	*world;					// the world of its shaped traces (NULL: they trap), NULL between steps
	int				numtokens;				// tokens given by the step's traces; token n is tokens[n - 1]
	struct edict_s	*tokens[KPM_MAX_TOKENS];
	char			hostwhy[MOVECODE_WHY];	// why the step's last host call was refused
	movecode_traces_t	traces;				// the step's traces (Movecode_Traces)
	qboolean		declares;				// KPM_EXPORT_DECL_OFFSET is exported: decl is what the module declares
	kpm_decl_t		decl;					// checked; without the export no mode is listed (every type runs, 0 to
											// PM_FREEZE may be written), KPM_NUM_VALUES values are read, no words kept
	int				words;					// the state record's words, decl's floats and integers together
	int				imports;				// the host calls the module imports (Movecode_ImportBit's bits)
	kpm_present_t	present[KPM_MAX_MODES];	// the presentation's entries, checked (Movecode_View)
	int				present_count;
	movecode_local_t	local;				// the local words of the last step (Movecode_Local)
	qboolean		has_local;				// local holds them: the last step succeeded and the module declares some
};

// the step's output fields that are 32-bit integers, and their ranges; on a wide step every value of a wide field is in
// range
static const struct
{
	const char	*name;
	size_t		offset;
	int			count;
	int32_t		min, max;
	qboolean	wide;
} movecode_ints[] = {
	// s.pm_type is the engine's or one the module declares: MC_Mode
	{ "s.origin", offsetof (kpm_out_t, s.origin), 3, SHRT_MIN, SHRT_MAX, true },
	{ "s.velocity", offsetof (kpm_out_t, s.velocity), 3, SHRT_MIN, SHRT_MAX, true },
	{ "s.pm_flags", offsetof (kpm_out_t, s.pm_flags), 1, 0, 255, false },
	{ "s.pm_time", offsetof (kpm_out_t, s.pm_time), 1, 0, 255, false },
	{ "s.gravity", offsetof (kpm_out_t, s.gravity), 1, SHRT_MIN, SHRT_MAX, false },
	{ "s.delta_angles", offsetof (kpm_out_t, s.delta_angles), 3, SHRT_MIN, SHRT_MAX, false },
	{ "s.runscale", offsetof (kpm_out_t, s.runscale), 1, 0, 255, false },
	{ "numtouch", offsetof (kpm_out_t, numtouch), 1, 0, KPM_MAXTOUCH, false },
	{ "waterlevel", offsetof (kpm_out_t, waterlevel), 1, 0, 3, false },
	{ "footsteptype", offsetof (kpm_out_t, footsteptype), 1, 0, 8, false },
	{ "wall_collision", offsetof (kpm_out_t, wall_collision), 1, 0, 1, false },
	// watertype is a set of CONTENTS_* bits: every value is one
};

// the step's output fields that are floats, which must be finite and at most limit from 0
static const struct
{
	const char	*name;
	size_t		offset;
	int			count;
	float		limit;
} movecode_floats[] = {
	{ "viewangles", offsetof (kpm_out_t, viewangles), 3, KPM_MAX_ANGLE },
	{ "viewheight", offsetof (kpm_out_t, viewheight), 1, KPM_MAX_EXTENT },
	{ "mins", offsetof (kpm_out_t, mins), 3, KPM_MAX_EXTENT },
	{ "maxs", offsetof (kpm_out_t, maxs), 3, KPM_MAX_EXTENT },
	{ "vehicle_vec", offsetof (kpm_out_t, vehicle_vec), 3, KPM_MAX_ANGLE },
};

// what a presentation entry's field holds
typedef enum
{
	MCP_NUMBER,				// a float in its range
	MCP_FLOAT_WORD,			// a float word of the local region
	MCP_INT_WORD,			// an integer word of the local region
	MCP_SOUND,				// a voice's sound: KPM_VOICE_ENTITY, KPM_VOICE_LIST, or 1 to num_values
	MCP_SOUND_WORD,			// a voice's sound_word: with KPM_VOICE_LIST an integer word of the local region, else 0
	MCP_STAT_VALUE			// the first of a stat's KPM_STAT_VALUES movement values
} mcpresent_kind_t;

// a number's range: min to max, or above min and at most max
typedef struct
{
	float		min, max;
	qboolean	above;
} mcrange_t;

#define MCP_VOICE_WORDS(i) \
	{ "voice[" #i "].pitch_word", offsetof (kpm_present_t, voice[i].pitch_word), 1, KPM_PRESENT_VOICE0 << (i), \
		MCP_FLOAT_WORD, { 0, 0, false } }, \
	{ "voice[" #i "].volume_word", offsetof (kpm_present_t, voice[i].volume_word), 1, KPM_PRESENT_VOICE0 << (i), \
		MCP_FLOAT_WORD, { 0, 0, false } }
#define MCP_VOICE_SOUND(i) \
	{ "voice[" #i "].sound", offsetof (kpm_present_t, voice[i].sound), 1, KPM_PRESENT_VOICE0 << (i), MCP_SOUND, \
		{ 0, 0, false } }, \
	{ "voice[" #i "].sound_word", offsetof (kpm_present_t, voice[i].sound_word), 1, KPM_PRESENT_VOICE0 << (i), \
		MCP_SOUND_WORD, { 0, 0, false } }

// a presentation entry's fields but its mode, flags and wheels, in the order they are checked: the flags that use each
// (a field that none of the entry's flags uses is 0), its kind and, for a number, its range
static const struct
{
	const char			*name;
	size_t				offset;
	int					count;
	int					flags;
	mcpresent_kind_t	kind;
	mcrange_t			range;
} movecode_present[] = {
	{ "speed", offsetof (kpm_present_t, speed), 2, KPM_PRESENT_CAMERA | KPM_PRESENT_FOV, MCP_NUMBER,
		{ 0, KPM_PRESENT_MAX_SPEED, false } },
	{ "distance", offsetof (kpm_present_t, distance), 2, KPM_PRESENT_CAMERA, MCP_NUMBER,
		{ 0, KPM_PRESENT_MAX_DISTANCE, false } },
	{ "height", offsetof (kpm_present_t, height), 2, KPM_PRESENT_CAMERA, MCP_NUMBER,
		{ -KPM_PRESENT_MAX_DISTANCE, KPM_PRESENT_MAX_DISTANCE, false } },
	{ "follow", offsetof (kpm_present_t, follow), 2, KPM_PRESENT_CAMERA, MCP_NUMBER,
		{ 0, KPM_PRESENT_MAX_RATE, true } },
	{ "spring", offsetof (kpm_present_t, spring), 2, KPM_PRESENT_CAMERA, MCP_NUMBER,
		{ 0, KPM_PRESENT_MAX_RATE, true } },
	{ "course", offsetof (kpm_present_t, course), 1, KPM_PRESENT_CAMERA, MCP_NUMBER, { 0, 1, false } },
	{ "roll", offsetof (kpm_present_t, roll), 1, KPM_PRESENT_CAMERA, MCP_NUMBER, { 0, 1, false } },
	{ "fov", offsetof (kpm_present_t, fov), 2, KPM_PRESENT_FOV, MCP_NUMBER, { 0, KPM_PRESENT_MAX_FOV, false } },
	{ "look", offsetof (kpm_present_t, look), 1, KPM_PRESENT_LOOK, MCP_NUMBER,
		{ -KPM_PRESENT_MAX_LOOK, KPM_PRESENT_MAX_LOOK, false } },
	{ "shake_hz", offsetof (kpm_present_t, shake_hz), 1, KPM_PRESENT_SHAKE, MCP_NUMBER,
		{ 0, KPM_PRESENT_MAX_SHAKE_HZ, true } },
	{ "smoke_slip", offsetof (kpm_present_t, smoke_slip), 1, KPM_PRESENT_SMOKE, MCP_NUMBER, { 0, 1, false } },
	{ "yaw_rate_word", offsetof (kpm_present_t, yaw_rate_word), 1, KPM_PRESENT_LOOK, MCP_FLOAT_WORD, { 0, 0, false } },
	{ "shake_word", offsetof (kpm_present_t, shake_word), 1, KPM_PRESENT_SHAKE, MCP_FLOAT_WORD, { 0, 0, false } },
	{ "fov_word", offsetof (kpm_present_t, fov_word), 1, KPM_PRESENT_FOV_WORD, MCP_FLOAT_WORD, { 0, 0, false } },
	{ "slip_word", offsetof (kpm_present_t, slip_word), 1, KPM_PRESENT_SMOKE, MCP_FLOAT_WORD, { 0, 0, false } },
	{ "contact_word", offsetof (kpm_present_t, contact_word), 1, KPM_PRESENT_SMOKE, MCP_INT_WORD, { 0, 0, false } },
	MCP_VOICE_WORDS (0), MCP_VOICE_WORDS (1), MCP_VOICE_WORDS (2), MCP_VOICE_WORDS (3),
	MCP_VOICE_WORDS (4), MCP_VOICE_WORDS (5), MCP_VOICE_WORDS (6), MCP_VOICE_WORDS (7),
	MCP_VOICE_SOUND (0), MCP_VOICE_SOUND (1), MCP_VOICE_SOUND (2), MCP_VOICE_SOUND (3),
	MCP_VOICE_SOUND (4), MCP_VOICE_SOUND (5), MCP_VOICE_SOUND (6), MCP_VOICE_SOUND (7),
	{ "aim_hold", offsetof (kpm_present_t, aim_hold), 1, KPM_PRESENT_AIM, MCP_NUMBER,
		{ 0, KPM_PRESENT_MAX_AIM_HOLD, true } },
	{ "aim_follow", offsetof (kpm_present_t, aim_follow), 1, KPM_PRESENT_AIM, MCP_NUMBER,
		{ 0, KPM_PRESENT_MAX_RATE, true } },
	{ "stat_value", offsetof (kpm_present_t, stat_value), 1, KPM_PRESENT_STAT, MCP_STAT_VALUE, { 0, 0, false } },
};
_Static_assert (KPM_MAX_VOICES == 8, "movecode_present lists every voice");

#undef MCP_VOICE_WORDS
#undef MCP_VOICE_SOUND

/*
==============================================================================

THE HOST CALLS

==============================================================================
*/

static int MC_Refuse (movecode_t *m, const char *fmt, ...) KP_PRINTF (2, 3);

// a host call refused: the reason kept for the step, and -1 to trap the call
static int MC_Refuse (movecode_t *m, const char *fmt, ...)
{
	va_list		args;

	va_start (args, fmt);
	vsnprintf (m->hostwhy, sizeof(m->hostwhy), fmt, args);
	va_end (args);
	return -1;
}

// count arguments' bits as floats; false: one is not a number from -limit to limit (the negated test is false for NaN too)
static qboolean MC_Floats (const uint32_t *args, float *v, int count, float limit)
{
	int		i;

	for (i = 0 ; i < count ; i++)
	{
		memcpy (&v[i], &args[i], sizeof(v[i]));
		if (!(fabsf (v[i]) <= limit))
			return false;
	}
	return true;
}

// a trace of the step counted in t: kept as the last, and as the last stopped when it stopped short
static void MC_Tally (movecode_traces_t *t, const trace_t *tr, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end)
{
	movecode_trace_t	*k = &t->last;

	VectorCopy (tr->endpos, t->ends[t->traces % MOVECODE_ENDS]);
	t->traces++;
	t->startsolid += tr->startsolid != 0;
	t->allsolid += tr->allsolid != 0;
	VectorCopy (start, k->start);
	VectorCopy (end, k->end);
	VectorCopy (mins, k->mins);
	VectorCopy (maxs, k->maxs);
	VectorCopy (tr->endpos, k->endpos);
	VectorCopy (tr->plane.normal, k->normal);
	k->fraction = tr->fraction;
	k->contents = tr->contents;
	k->ent = tr->ent;
	if (tr->fraction < 1)
	{
		t->stopped = true;
		t->stop = *k;
	}
}

// the answer to a trace of the step, as the module sees it: the entity it hit becomes the step's next token
static void MC_TraceRecord (movecode_t *m, const trace_t *tr, kpm_trace_t *out)
{
	memset (out, 0, sizeof(*out));
	out->allsolid = tr->allsolid != 0;
	out->startsolid = tr->startsolid != 0;
	out->fraction = tr->fraction;
	VectorCopy (tr->endpos, out->endpos);
	VectorCopy (tr->plane.normal, out->normal);
	out->dist = tr->plane.dist;
	out->plane_type = tr->plane.type;
	out->signbits = tr->plane.signbits;
	out->contents = tr->contents;
	out->surface_flags = tr->surface ? tr->surface->flags : 0;
	if (tr->ent)
	{
		m->tokens[m->numtokens++] = tr->ent;
		out->ent = m->numtokens;
	}
}

// KPM_IMPORT_TRACE: the record's place and the tokens left are checked before the world is asked
static int MC_Trace (void *ctx, const uint32_t args[14], byte *memory, uint32_t memsize)
{
	movecode_t	*m = ctx;
	uint32_t	offset = args[12], length = args[13];
	vec3_t		start, mins, maxs, end;
	kpm_trace_t	out;
	trace_t		tr;

	if (!m->pm)
		return MC_Refuse (m, "%s called outside a step", KPM_IMPORT_TRACE);
	if (length != sizeof(kpm_trace_t) || (uint64_t)offset + length > memsize)
		return MC_Refuse (m, "%s: a record of %u bytes at %u (%d bytes inside the memory of %u)", KPM_IMPORT_TRACE,
			length, offset, (int)sizeof(kpm_trace_t), memsize);
	if (m->numtokens == KPM_MAX_TOKENS)
		return MC_Refuse (m, "%s: the step's %d entity tokens are used up", KPM_IMPORT_TRACE, KPM_MAX_TOKENS);
	if (!MC_Floats (args, start, 3, KPM_MAX_COORD) || !MC_Floats (args + 9, end, 3, KPM_MAX_COORD))
		return MC_Refuse (m, "%s: a coordinate that is not a number from %d to %d", KPM_IMPORT_TRACE, -KPM_MAX_COORD,
			KPM_MAX_COORD);
	if (!MC_Floats (args + 3, mins, 3, KPM_MAX_EXTENT) || !MC_Floats (args + 6, maxs, 3, KPM_MAX_EXTENT))
		return MC_Refuse (m, "%s: a box value that is not a number from %d to %d", KPM_IMPORT_TRACE, -KPM_MAX_EXTENT,
			KPM_MAX_EXTENT);

	tr = m->pm->trace (start, mins, maxs, end);
	MC_Tally (&m->traces, &tr, start, mins, maxs, end);
	MC_TraceRecord (m, &tr, &out);
	memcpy (memory + offset, &out, sizeof(out));
	return 0;
}

// each axis is of unit length and each pair at right angles, within KPM_AXIS_TOLERANCE
static qboolean MC_Axes (const float axis[3][3])
{
	int		i, j;

	for (i = 0 ; i < 3 ; i++)
		for (j = i ; j < 3 ; j++)
			if (!(fabsf (DotProduct (axis[i], axis[j]) - (i == j)) <= KPM_AXIS_TOLERANCE))
				return false;
	return true;
}

// the oriented trace's record checked whole, in the header's order; 0 and its start, end and box, or -1 and the reason
static int MC_OrientedRecord (movecode_t *m, const kpm_otrace_t *rec, vec3_t start, vec3_t end, cmobox_t *box)
{
	uint32_t	words[21];		// the record's floats as bits, up to mask
	int			i;

	_Static_assert (offsetof (kpm_otrace_t, mask) == sizeof(words), "the record's floats are the words before mask");
	memcpy (words, rec, sizeof(words));

	if (!MC_Floats (words, start, 3, KPM_MAX_COORD) || !MC_Floats (words + 3, end, 3, KPM_MAX_COORD))
		return MC_Refuse (m, "%s: a coordinate that is not a number from %d to %d", KPM_IMPORT_TRACE_ORIENTED,
			-KPM_MAX_COORD, KPM_MAX_COORD);
	if (!MC_Floats (words + 6, box->mins, 3, KPM_MAX_EXTENT) || !MC_Floats (words + 9, box->maxs, 3, KPM_MAX_EXTENT))
		return MC_Refuse (m, "%s: a box value that is not a number from %d to %d", KPM_IMPORT_TRACE_ORIENTED,
			-KPM_MAX_EXTENT, KPM_MAX_EXTENT);
	for (i = 0 ; i < 3 ; i++)
		if (box->mins[i] > box->maxs[i])
			return MC_Refuse (m, "%s: mins[%d] of %g is above maxs[%d] of %g", KPM_IMPORT_TRACE_ORIENTED, i,
				box->mins[i], i, box->maxs[i]);
	for (i = 0 ; i < 3 ; i++)
		if (!MC_Floats (words + 12 + 3 * i, box->axis[i], 3, 2))
			return MC_Refuse (m, "%s: an axis component that is not a number from -2 to 2", KPM_IMPORT_TRACE_ORIENTED);
	if (!MC_Axes (box->axis))
		return MC_Refuse (m, "%s: the axes are not of unit length and at right angles within %g",
			KPM_IMPORT_TRACE_ORIENTED, (double)KPM_AXIS_TOLERANCE);
	return 0;
}

// the checks the two record calls share, in the header's order: a step is running, it has a world for shaped traces
// (kind names them in the refusal), the pair names a record of size inside the memory, the tokens are not used up;
// 0, or -1 and the reason
static int MC_RecordBegin (movecode_t *m, const char *name, const char *kind, uint32_t size, const uint32_t args[2],
	uint32_t memsize)
{
	uint32_t	offset = args[0], length = args[1];

	if (!m->pm)
		return MC_Refuse (m, "%s called outside a step", name);
	if (!m->world || !m->world->trace_shape)
		return MC_Refuse (m, "%s: the step has no world for %s traces", name, kind);
	if (length != size || (uint64_t)offset + length > memsize)
		return MC_Refuse (m, "%s: a record of %u bytes at %u (%d bytes inside the memory of %u)", name, length, offset,
			(int)size, memsize);
	if (m->numtokens == KPM_MAX_TOKENS)
		return MC_Refuse (m, "%s: the step's %d entity tokens are used up", name, KPM_MAX_TOKENS);
	return 0;
}

// the world's answer to the shape swept from start to end, counted in the step and written as a kpm_trace_t at out
static void MC_RecordAnswer (movecode_t *m, const cmshape_t *shape, const vec3_t start, const vec3_t end, int mask,
	byte *out)
{
	vec3_t		mins, maxs;
	kpm_trace_t	rec;
	trace_t		tr;

	if (shape->box)
	{
		VectorCopy (shape->box->mins, mins);
		VectorCopy (shape->box->maxs, maxs);
	}
	else
	{
		VectorSet (mins, -shape->radius, -shape->radius, -shape->radius);
		VectorSet (maxs, shape->radius, shape->radius, shape->radius);
	}
	tr = m->world->trace_shape (start, end, shape, mask, m->world->mover);
	MC_Tally (&m->traces, &tr, start, mins, maxs, end);
	MC_TraceRecord (m, &tr, &rec);
	memcpy (out, &rec, sizeof(rec));
}

// KPM_IMPORT_TRACE_ORIENTED: the checks run in the header's order, and only the record's out is written
static int MC_TraceOriented (void *ctx, const uint32_t args[2], byte *memory, uint32_t memsize)
{
	movecode_t		*m = ctx;
	kpm_otrace_t	rec;
	cmobox_t		box = { 0 };
	cmshape_t		shape = { &box, 0 };
	vec3_t			start, end;

	if (MC_RecordBegin (m, KPM_IMPORT_TRACE_ORIENTED, "oriented", sizeof(rec), args, memsize))
		return -1;

	memcpy (&rec, memory + args[0], sizeof(rec));
	if (MC_OrientedRecord (m, &rec, start, end, &box))
		return -1;

	MC_RecordAnswer (m, &shape, start, end, rec.mask, memory + args[0] + offsetof (kpm_otrace_t, out));
	return 0;
}

// KPM_IMPORT_TRACE_SPHERE: the checks run in the header's order, and only the record's out is written
static int MC_TraceSphere (void *ctx, const uint32_t args[2], byte *memory, uint32_t memsize)
{
	movecode_t		*m = ctx;
	kpm_strace_t	rec;
	cmshape_t		shape = { NULL, 0 };
	uint32_t		words[7];		// the record's floats as bits, up to mask
	vec3_t			start, end;

	_Static_assert (offsetof (kpm_strace_t, mask) == sizeof(words), "the record's floats are the words before mask");
	if (MC_RecordBegin (m, KPM_IMPORT_TRACE_SPHERE, "sphere", sizeof(rec), args, memsize))
		return -1;

	memcpy (&rec, memory + args[0], sizeof(rec));
	memcpy (words, &rec, sizeof(words));
	if (!MC_Floats (words, start, 3, KPM_MAX_COORD) || !MC_Floats (words + 3, end, 3, KPM_MAX_COORD))
		return MC_Refuse (m, "%s: a coordinate that is not a number from %d to %d", KPM_IMPORT_TRACE_SPHERE,
			-KPM_MAX_COORD, KPM_MAX_COORD);
	if (!MC_Floats (words + 6, &shape.radius, 1, KPM_MAX_EXTENT) || shape.radius < 0)
		return MC_Refuse (m, "%s: a radius that is not a number from 0 to %d", KPM_IMPORT_TRACE_SPHERE,
			KPM_MAX_EXTENT);
	if (shape.radius == 0)
		shape.radius = 0;		// -0.0 as +0

	MC_RecordAnswer (m, &shape, start, end, rec.mask, memory + args[0] + offsetof (kpm_strace_t, out));
	return 0;
}

// KPM_IMPORT_POINTCONTENTS
static int MC_PointContents (void *ctx, const uint32_t args[3], int32_t *result)
{
	movecode_t	*m = ctx;
	vec3_t		point;

	if (!m->pm)
		return MC_Refuse (m, "%s called outside a step", KPM_IMPORT_POINTCONTENTS);
	if (!MC_Floats (args, point, 3, KPM_MAX_COORD))
		return MC_Refuse (m, "%s: a coordinate that is not a number from %d to %d", KPM_IMPORT_POINTCONTENTS,
			-KPM_MAX_COORD, KPM_MAX_COORD);
	*result = m->pm->pointcontents (point);
	return 0;
}

/*
==============================================================================

INSTANCES

==============================================================================
*/

// a call into the module; when it traps on a host call the bridge refused, the reason is the bridge's
static qboolean MC_Call (movecode_t *m, int function, int32_t *result, char *why, int whysize)
{
	m->hostwhy[0] = 0;
	if (Mcrt_Call (m->rt, function, result, why, whysize))
		return true;
	if (m->hostwhy[0])
		snprintf (why, whysize, "%s", m->hostwhy);
	return false;
}

// whether the module declares movement type pm_type (none, for a module without a declaration)
static qboolean MC_Declared (const movecode_t *m, int pm_type)
{
	int		i;

	for (i = 0 ; i < m->decl.num_modes ; i++)
		if (m->decl.modes[i] == pm_type)
			return true;
	return false;
}

static qboolean MC_Fail (char *why, int whysize, const char *fmt, ...) KP_PRINTF (3, 4);

// a refusal: its reason into why, and false
static qboolean MC_Fail (char *why, int whysize, const char *fmt, ...)
{
	va_list		args;

	va_start (args, fmt);
	vsnprintf (why, whysize, fmt, args);
	va_end (args);
	return false;
}

// a count of the declaration from min to max
static qboolean MC_DeclRange (const char *field, int32_t value, int min, int max, char *why, int whysize)
{
	if (value >= min && value <= max)
		return true;
	return MC_Fail (why, whysize, "the declaration's %s is %d (%d to %d)", field, value, min, max);
}

// a region of the declaration, its prefix_floats float words then its prefix_ints integer words: each count 0 to max,
// at most max together
static qboolean MC_DeclWords (const char *prefix, int32_t floats, int32_t ints, int max, char *why, int whysize)
{
	char	f[16], n[16];

	snprintf (f, sizeof(f), "%s_floats", prefix);
	snprintf (n, sizeof(n), "%s_ints", prefix);
	if (!MC_DeclRange (f, floats, 0, max, why, whysize) || !MC_DeclRange (n, ints, 0, max, why, whysize))
		return false;
	if (floats + ints > max)
		return MC_Fail (why, whysize, "the declaration's %s %d and %s %d are over %d words", f, floats, n, ints, max);
	return true;
}

// the declaration's first num_modes modes: each the engine's PM_NORMAL to PM_FREEZE or a module's own, none twice
static qboolean MC_DeclModes (const kpm_decl_t *decl, char *why, int whysize)
{
	int		i, j, mode;

	for (i = 0 ; i < decl->num_modes ; i++)
	{
		mode = decl->modes[i];
		if ((mode < PM_NORMAL || mode > PM_FREEZE) && (mode < KPM_MODE_FIRST || mode > KPM_MODE_LAST))
			return MC_Fail (why, whysize, "the declaration's modes[%d] is %d (%d to %d, or %d to %d)", i, mode, PM_NORMAL,
				PM_FREEZE, KPM_MODE_FIRST, KPM_MODE_LAST);
		for (j = 0 ; j < i ; j++)
			if (decl->modes[j] == mode)
				return MC_Fail (why, whysize, "the declaration's modes[%d] is %d, as modes[%d] is", i, mode, j);
	}
	return true;
}

// whether bytes bytes at offset lie inside the memory
static qboolean MC_Inside (const movecode_t *m, int32_t offset, uint64_t bytes)
{
	return offset >= 0 && (uint64_t)offset + bytes <= m->memsize;
}

// the declared state record of m->words words: none, or inside the memory and apart from the kpm_io_t
static qboolean MC_DeclRecord (const movecode_t *m, char *why, int whysize)
{
	int32_t		offset = m->decl.state_offset;
	uint64_t	bytes = (uint64_t)m->words * sizeof(int32_t);

	if (!m->words)
		return true;
	if (!MC_Inside (m, offset, bytes))
		return MC_Fail (why, whysize, "the declaration's state record of %d words at %d does not fit in the memory of %u",
			m->words, offset, m->memsize);
	if ((uint64_t)offset < (uint64_t)m->io + sizeof(kpm_io_t) && (uint64_t)offset + bytes > m->io)
		return MC_Fail (why, whysize,
			"the declaration's state record of %d words at %d overlaps the %d bytes of the records at %u", m->words, offset,
			(int)sizeof(kpm_io_t), m->io);
	return true;
}

// the view rules of the declaration's first num_modes modes: KPM_VIEW_* bits, and with KPM_VIEW_CHASE_HEADING a float
// word of the record, else 0
static qboolean MC_DeclView (const kpm_decl_t *decl, char *why, int whysize)
{
	int		i, view, word;

	for (i = 0 ; i < decl->num_modes ; i++)
	{
		view = decl->view[i];
		word = decl->heading_word[i];
		if (view & ~KPM_VIEW_ALL)
			return MC_Fail (why, whysize, "the declaration's view[%d] is %d (bits of %d)", i, view, KPM_VIEW_ALL);
		if ((view & KPM_VIEW_CHASE_HEADING) && (word < 0 || word >= decl->state_floats))
			return MC_Fail (why, whysize, "the declaration's heading_word[%d] is %d (a float word, 0 to %d)", i, word,
				decl->state_floats - 1);
		if (!(view & KPM_VIEW_CHASE_HEADING) && word)
			return MC_Fail (why, whysize, "the declaration's heading_word[%d] is %d, without a heading (0)", i, word);
	}
	return true;
}

// whether size bytes of the declaration at offset lie inside the memory
static qboolean MC_DeclFits (const movecode_t *m, int32_t offset, int size, char *why, int whysize)
{
	if (MC_Inside (m, offset, (uint64_t)size))
		return true;
	return MC_Fail (why, whysize, "%s gave %d: the %d bytes of the declaration do not fit in the memory of %u",
		KPM_EXPORT_DECL_OFFSET, offset, size, m->memsize);
}

// the declared local region: counts not negative, at most KPM_MAX_LOCAL words together, inside the memory; its counts
// into m->local
static qboolean MC_DeclLocal (movecode_t *m, char *why, int whysize)
{
	const kpm_decl_t	*d = &m->decl;
	int					words;

	if (!MC_DeclWords ("local", d->local_floats, d->local_ints, KPM_MAX_LOCAL, why, whysize))
		return false;
	words = d->local_floats + d->local_ints;
	if (words && !MC_Inside (m, d->local_offset, (uint64_t)words * sizeof(int32_t)))
		return MC_Fail (why, whysize,
			"the declaration's local region of %d words at %d does not fit in the memory of %u", words, d->local_offset,
			m->memsize);
	m->local.floats = d->local_floats;
	m->local.ints = d->local_ints;
	return true;
}

// name i of the sound list, KPM_MAX_SOUND_NAME bytes: ended by a 0 within them, not empty, every byte before the 0 from
// 33 to 126 and every byte after it 0
static qboolean MC_DeclSoundName (const byte *name, int i, char *why, int whysize)
{
	const byte	*end = memchr (name, 0, KPM_MAX_SOUND_NAME);
	int			length, j;

	if (!end)
		return MC_Fail (why, whysize, "the declaration's sounds[%d] is not ended within %d bytes", i,
			KPM_MAX_SOUND_NAME);
	length = (int)(end - name);
	if (!length)
		return MC_Fail (why, whysize, "the declaration's sounds[%d] is empty", i);
	for (j = 0 ; j < length ; j++)
		if (name[j] < 33 || name[j] > 126)
			return MC_Fail (why, whysize,
				"the declaration's sounds[%d] has byte %d at %d (33 to 126 before its end)", i, name[j], j);
	for (j = length + 1 ; j < KPM_MAX_SOUND_NAME ; j++)
		if (name[j])
			return MC_Fail (why, whysize, "the declaration's sounds[%d] has byte %d at %d, after its end (0)", i,
				name[j], j);
	return true;
}

// the declared sound list: sound_count 0 to KPM_MAX_SOUNDS names and, when there are any, inside the memory, each name
// checked where it lies in the first image (Movecode_View points there)
static qboolean MC_DeclSounds (const movecode_t *m, char *why, int whysize)
{
	const kpm_decl_t	*d = &m->decl;
	int					i;

	if (!MC_DeclRange ("sound_count", d->sound_count, 0, KPM_MAX_SOUNDS, why, whysize))
		return false;
	if (!d->sound_count)
		return true;
	if (!MC_Inside (m, d->sound_offset, (uint64_t)d->sound_count * sizeof(kpm_sound_t)))
		return MC_Fail (why, whysize, "the declaration's sound list of %d names at %d does not fit in the memory of %u",
			d->sound_count, d->sound_offset, m->memsize);
	for (i = 0 ; i < d->sound_count ; i++)
		if (!MC_DeclSoundName (m->image + d->sound_offset + (size_t)i * sizeof(kpm_sound_t), i, why, whysize))
			return false;
	return true;
}

#define MCP_NAME	48		// a presentation field's name in a refusal, with its terminator, at most

// element j of movecode_present[f] in p
static const void *MC_PresentField (const kpm_present_t *p, int f, int j)
{
	return (const byte *)p + movecode_present[f].offset + (size_t)j * sizeof(int32_t);
}

// the 32 bits at field, as an integer and as a float
static int32_t MC_Bits (const void *field)
{
	int32_t	v;

	memcpy (&v, field, sizeof(v));
	return v;
}

static float MC_Float (const void *field)
{
	float	v;

	memcpy (&v, field, sizeof(v));
	return v;
}

// the name of element j of movecode_present[f] in entry i, into name (MCP_NAME bytes)
static const char *MC_PresentName (char *name, int i, int f, int j)
{
	if (movecode_present[f].count > 1)
		snprintf (name, MCP_NAME, "present[%d].%s[%d]", i, movecode_present[f].name, j);
	else
		snprintf (name, MCP_NAME, "present[%d].%s", i, movecode_present[f].name);
	return name;
}

// a number of the presentation named name: finite and in r
static qboolean MC_DeclNumber (const char *name, float v, const mcrange_t *r, char *why, int whysize)
{
	if (!isfinite (v))
		return MC_Fail (why, whysize, "the declaration's %s is not a finite number", name);
	if (r->above && (v <= r->min || v > r->max))
		return MC_Fail (why, whysize, "the declaration's %s is %g (above %g, at most %g)", name, v, r->min, r->max);
	if (!r->above && (v < r->min || v > r->max))
		return MC_Fail (why, whysize, "the declaration's %s is %g (%g to %g)", name, v, r->min, r->max);
	return true;
}

// the modes whose view the client turns, holds or freezes itself, which cannot have KPM_PRESENT_AIM: the engine's
// vehicles, and the dead and the frozen
static qboolean MC_AimlessMode (int mode)
{
	return (mode >= PM_HOVERCAR && mode <= PM_CAR) || (mode >= PM_DEAD && mode <= PM_FREEZE);
}

// entry i's mode, declared and in no earlier entry, and its flags: KPM_PRESENT_* bits, a shake, a look or an aim only
// with the camera, an aim not in a mode of MC_AimlessMode
static qboolean MC_PresentMode (const movecode_t *m, int i, char *why, int whysize)
{
	const kpm_present_t	*p = &m->present[i];
	int					j;

	if (!MC_Declared (m, p->mode))
		return MC_Fail (why, whysize, "the declaration's present[%d].mode is %d, not a declared mode", i, p->mode);
	for (j = 0 ; j < i ; j++)
		if (m->present[j].mode == p->mode)
			return MC_Fail (why, whysize, "the declaration's present[%d].mode is %d, as present[%d].mode is", i,
				p->mode, j);
	if (p->flags & ~KPM_PRESENT_ALL)
		return MC_Fail (why, whysize, "the declaration's present[%d].flags is %d (bits of %d)", i, p->flags,
			KPM_PRESENT_ALL);
	if ((p->flags & (KPM_PRESENT_SHAKE | KPM_PRESENT_LOOK | KPM_PRESENT_AIM)) && !(p->flags & KPM_PRESENT_CAMERA))
		return MC_Fail (why, whysize,
			"the declaration's present[%d].flags is %d, with a shake, a look or an aim (%d) but no camera (%d)", i,
			p->flags, KPM_PRESENT_SHAKE | KPM_PRESENT_LOOK | KPM_PRESENT_AIM, KPM_PRESENT_CAMERA);
	if ((p->flags & KPM_PRESENT_AIM) && MC_AimlessMode (p->mode))
		return MC_Fail (why, whysize,
			"the declaration's present[%d].flags has the aim (%d), which a mode of 2 to 5 or 7 to 9 cannot have", i,
			KPM_PRESENT_AIM);
	return true;
}

// entry i's numbers that its flags use: each finite and in its range, and speed[0] not above speed[1]
static qboolean MC_PresentNumbers (const kpm_present_t *p, int i, char *why, int whysize)
{
	char	name[MCP_NAME];
	int		f, j;

	for (f = 0 ; f < (int)(sizeof(movecode_present) / sizeof(movecode_present[0])) ; f++)
	{
		if (movecode_present[f].kind != MCP_NUMBER || !(p->flags & movecode_present[f].flags))
			continue;
		for (j = 0 ; j < movecode_present[f].count ; j++)
			if (!MC_DeclNumber (MC_PresentName (name, i, f, j), MC_Float (MC_PresentField (p, f, j)),
				&movecode_present[f].range, why, whysize))
				return false;
	}
	if ((p->flags & (KPM_PRESENT_CAMERA | KPM_PRESENT_FOV)) && p->speed[0] > p->speed[1])
		return MC_Fail (why, whysize, "the declaration's present[%d].speed[1] is %g, below speed[0] %g", i, p->speed[1],
			p->speed[0]);
	return true;
}

// what a word of the local region of kind MCP_FLOAT_WORD or MCP_INT_WORD may be in d: lo to hi, and the words that
// name it in a refusal
static const char *MC_PresentRange (const kpm_decl_t *d, mcpresent_kind_t kind, int *lo, int *hi)
{
	if (kind == MCP_FLOAT_WORD)
	{
		*lo = 0;
		*hi = d->local_floats - 1;
		return "a float word of the local region, ";
	}
	*lo = d->local_floats;
	*hi = d->local_floats + d->local_ints - 1;
	return "an integer word of the local region, ";
}

// entry i's words of the local region that its flags use: each one of its kind (MC_PresentRange)
static qboolean MC_PresentWords (const kpm_decl_t *d, const kpm_present_t *p, int i, char *why, int whysize)
{
	char				name[MCP_NAME];
	const char			*what;
	mcpresent_kind_t	kind;
	int					f, v, lo, hi;

	for (f = 0 ; f < (int)(sizeof(movecode_present) / sizeof(movecode_present[0])) ; f++)
	{
		kind = movecode_present[f].kind;
		if ((kind != MCP_FLOAT_WORD && kind != MCP_INT_WORD) || !(p->flags & movecode_present[f].flags))
			continue;
		v = MC_Bits (MC_PresentField (p, f, 0));
		what = MC_PresentRange (d, kind, &lo, &hi);
		if (v < lo || v > hi)
			return MC_Fail (why, whysize, "the declaration's %s is %d (%s%d to %d)", MC_PresentName (name, i, f, 0), v,
				what, lo, hi);
	}
	return true;
}

// entry i's voices that its flags use: each sound KPM_VOICE_LIST or 0 to num_values; KPM_VOICE_LIST only with a sound
// list and with sound_word an integer word of the local region, any other sound with sound_word 0
static qboolean MC_PresentVoices (const movecode_t *m, const kpm_present_t *p, int i, char *why, int whysize)
{
	const kpm_voice_t	*v;
	qboolean			list;
	int					j, lo, hi;
	const char			*what = MC_PresentRange (&m->decl, MCP_INT_WORD, &lo, &hi);

	for (j = 0 ; j < KPM_MAX_VOICES ; j++)
	{
		if (!(p->flags & (KPM_PRESENT_VOICE0 << j)))
			continue;
		v = &p->voice[j];
		list = v->sound == KPM_VOICE_LIST;
		if (!list && (v->sound < 0 || v->sound > m->decl.num_values))
			return MC_Fail (why, whysize, "the declaration's present[%d].voice[%d].sound is %d (%d, or 0 to %d)", i, j,
				v->sound, KPM_VOICE_LIST, m->decl.num_values);
		if (list && !m->decl.sound_count)
			return MC_Fail (why, whysize, "the declaration's present[%d].voice[%d].sound is %d, with no sound list",
				i, j, v->sound);
		if (list && (v->sound_word < lo || v->sound_word > hi))
			return MC_Fail (why, whysize, "the declaration's present[%d].voice[%d].sound_word is %d (%s%d to %d)", i, j,
				v->sound_word, what, lo, hi);
		if (!list && v->sound_word)
			return MC_Fail (why, whysize,
				"the declaration's present[%d].voice[%d].sound_word is %d, with sound %d (0 unless sound is %d)", i, j,
				v->sound_word, v->sound, KPM_VOICE_LIST);
	}
	return true;
}

// entry i's stat_value, with KPM_PRESENT_STAT: the first of KPM_STAT_VALUES movement values the module declares
static qboolean MC_PresentStat (const kpm_decl_t *d, const kpm_present_t *p, int i, char *why, int whysize)
{
	int		hi = d->num_values - KPM_STAT_VALUES;

	if ((p->flags & KPM_PRESENT_STAT) && (p->stat_value < 0 || p->stat_value > hi))
		return MC_Fail (why, whysize,
			"the declaration's present[%d].stat_value is %d (three values are needed, 0 to %d)", i, p->stat_value, hi);
	return true;
}

// entry i's wheels, with KPM_PRESENT_SMOKE: 1 to KPM_MAX_WHEELS, each point's numbers within KPM_MAX_EXTENT of 0
static qboolean MC_PresentWheels (const kpm_present_t *p, int i, char *why, int whysize)
{
	static const mcrange_t	extent = { -KPM_MAX_EXTENT, KPM_MAX_EXTENT, false };
	char					name[MCP_NAME];
	int						w, j;

	if (!(p->flags & KPM_PRESENT_SMOKE))
		return true;
	if (p->num_wheels < 1 || p->num_wheels > KPM_MAX_WHEELS)
		return MC_Fail (why, whysize, "the declaration's present[%d].num_wheels is %d (1 to %d)", i, p->num_wheels,
			KPM_MAX_WHEELS);
	for (w = 0 ; w < p->num_wheels ; w++)
		for (j = 0 ; j < 3 ; j++)
		{
			snprintf (name, sizeof(name), "present[%d].wheel[%d][%d]", i, w, j);
			if (!MC_DeclNumber (name, p->wheel[w][j], &extent, why, whysize))
				return false;
		}
	return true;
}

// entry i's fields that none of its flags uses, each 0: the table's, then num_wheels without KPM_PRESENT_SMOKE and the
// wheels past the ones it uses
static qboolean MC_PresentUnused (const kpm_present_t *p, int i, char *why, int whysize)
{
	char	name[MCP_NAME];
	int		f, j, w, wheels = (p->flags & KPM_PRESENT_SMOKE) ? p->num_wheels : 0;

	for (f = 0 ; f < (int)(sizeof(movecode_present) / sizeof(movecode_present[0])) ; f++)
	{
		if (p->flags & movecode_present[f].flags)
			continue;
		for (j = 0 ; j < movecode_present[f].count ; j++)
		{
			if (!MC_Bits (MC_PresentField (p, f, j)))
				continue;
			MC_PresentName (name, i, f, j);
			if (movecode_present[f].kind == MCP_NUMBER)
				return MC_Fail (why, whysize, "the declaration's %s is %g, without its flag (0)", name,
					MC_Float (MC_PresentField (p, f, j)));
			return MC_Fail (why, whysize, "the declaration's %s is %d, without its flag (0)", name,
				MC_Bits (MC_PresentField (p, f, j)));
		}
	}
	if (!wheels && p->num_wheels)
		return MC_Fail (why, whysize, "the declaration's present[%d].num_wheels is %d, without its flag (0)", i,
			p->num_wheels);
	for (w = wheels ; w < KPM_MAX_WHEELS ; w++)
		for (j = 0 ; j < 3 ; j++)
			if (MC_Bits (&p->wheel[w][j]))
				return MC_Fail (why, whysize, "the declaration's present[%d].wheel[%d][%d] is %g, past its wheels (0)",
					i, w, j, p->wheel[w][j]);
	return true;
}

// the declared sound list (MC_DeclSounds), then the presentation: present_count 0 to num_modes entries of
// sizeof (kpm_present_t) bytes inside the memory, each copied from the first image into m->present and checked in
// kpmovecode.h's order; kept whole or not at all
static qboolean MC_DeclPresent (movecode_t *m, char *why, int whysize)
{
	const kpm_decl_t	*d = &m->decl;
	const kpm_present_t	*p;
	int					i;

	if (!MC_DeclSounds (m, why, whysize))
		return false;
	if (!MC_DeclRange ("present_count", d->present_count, 0, d->num_modes, why, whysize))
		return false;
	if (!d->present_count)
		return true;
	if (d->present_size != (int32_t)sizeof(*p))
		return MC_Fail (why, whysize, "the declaration's present_size is %d, not %d", d->present_size, (int)sizeof(*p));
	if (!MC_Inside (m, d->present_offset, (uint64_t)d->present_count * sizeof(*p)))
		return MC_Fail (why, whysize,
			"the declaration's presentation of %d entries at %d does not fit in the memory of %u", d->present_count,
			d->present_offset, m->memsize);
	for (i = 0 ; i < d->present_count ; i++)
	{
		p = &m->present[i];
		memcpy (&m->present[i], m->image + d->present_offset + (size_t)i * sizeof(*p), sizeof(*p));
		if (!MC_PresentMode (m, i, why, whysize) || !MC_PresentNumbers (p, i, why, whysize)
			|| !MC_PresentWords (d, p, i, why, whysize) || !MC_PresentVoices (m, p, i, why, whysize)
			|| !MC_PresentStat (d, p, i, why, whysize) || !MC_PresentWheels (p, i, why, whysize)
			|| !MC_PresentUnused (p, i, why, whysize))
			return false;
	}
	m->present_count = d->present_count;
	return true;
}

// the module's declaration (KPM_EXPORT_DECL_OFFSET), read from the first image where it lies inside the memory, then
// checked whole in kpmovecode.h's order; a module without the export declares none. A declaration of KPM_DECL_SIZE_1
// bytes is read as far as it goes, the fields after it 0
static qboolean MC_Declare (movecode_t *m, char *why, int whysize)
{
	int			function = Mcrt_Function (m->rt, KPM_EXPORT_DECL_OFFSET, 1);
	kpm_decl_t	*d = &m->decl;
	int32_t		offset, size;

	memset (d, 0, sizeof(*d));
	d->num_values = KPM_NUM_VALUES;
	m->words = 0;
	m->present_count = 0;
	memset (&m->local, 0, sizeof(m->local));
	m->has_local = false;
	m->declares = function >= 0;
	if (!m->declares)
		return true;
	if (!MC_Call (m, function, &offset, why, whysize))
		return false;
	if (!MC_DeclFits (m, offset, KPM_DECL_SIZE_1, why, whysize))
		return false;
	memcpy (&size, m->image + offset, sizeof(size));
	if (size != KPM_DECL_SIZE_1 && size != (int32_t)sizeof(*d))
		return MC_Fail (why, whysize, "the declaration's size is %d, not %d or %d", size, KPM_DECL_SIZE_1, (int)sizeof(*d));
	if (!MC_DeclFits (m, offset, size, why, whysize))
		return false;
	memcpy (d, m->image + offset, (size_t)size);
	if (!MC_DeclRange ("num_modes", d->num_modes, 1, KPM_MAX_MODES, why, whysize) || !MC_DeclModes (d, why, whysize)
		|| !MC_DeclRange ("num_values", d->num_values, 0, KPM_NUM_VALUES, why, whysize)
		|| !MC_DeclWords ("state", d->state_floats, d->state_ints, KPM_MAX_STATE, why, whysize))
		return false;
	m->words = d->state_floats + d->state_ints;
	return MC_DeclRecord (m, why, whysize) && MC_DeclView (d, why, whysize) && MC_DeclLocal (m, why, whysize)
		&& MC_DeclPresent (m, why, whysize);
}

// the exports, the memory's first image, the place of the module's records and its declaration
static qboolean MC_Start (movecode_t *m, char *why, int whysize)
{
	byte	*memory;
	int32_t	offset;
	int		io;

	m->move = Mcrt_Function (m->rt, KPM_EXPORT_MOVE, 0);
	io = Mcrt_Function (m->rt, KPM_EXPORT_IO_OFFSET, 1);
	memory = Mcrt_Memory (m->rt, &m->memsize);
	if (m->move < 0 || io < 0 || !memory || !m->memsize)
		return MC_Fail (why, whysize, "the runtime finds no %s, %s or memory", KPM_EXPORT_MOVE, KPM_EXPORT_IO_OFFSET);
	m->image = Z_Malloc (m->memsize);
	memcpy (m->image, memory, m->memsize);
	m->hasstack = Mcrt_GetGlobal (m->rt, KPM_EXPORT_STACK_POINTER, &m->stack);

	if (!MC_Call (m, io, &offset, why, whysize))
		return false;
	if (!MC_Inside (m, offset, sizeof(kpm_io_t)))
		return MC_Fail (why, whysize, "%s gave %d: the %d bytes of the records do not fit in the memory of %u",
			KPM_EXPORT_IO_OFFSET, offset, (int)sizeof(kpm_io_t), m->memsize);
	m->io = (uint32_t)offset;
	return MC_Declare (m, why, whysize);
}

/*
=================
Movecode_Open
=================
*/
movecode_t *Movecode_Open (const byte *data, int length, char *why, int whysize)
{
	static const mcrt_host_t	host = { MC_Trace, MC_PointContents, MC_TraceOriented, MC_TraceSphere };
	movecode_t					*m;
	int							imports;

	if (!Movecode_Check (data, length, &imports, why, whysize))
		return NULL;
	m = Z_Malloc (sizeof(*m));
	m->imports = imports;
	m->rt = Mcrt_Load (data, length, &host, m, why, whysize);
	if (!m->rt || !MC_Start (m, why, whysize))
	{
		Movecode_Close (m);
		return NULL;
	}
	return m;
}

/*
=================
Movecode_Close
=================
*/
void Movecode_Close (movecode_t *m)
{
	if (!m)
		return;
	Mcrt_Unload (m->rt);
	if (m->image)
		Z_Free (m->image);
	Z_Free (m);
}

/*
==============================================================================

ONE STEP

==============================================================================
*/

// the step's input: pm's state and command, the position and velocity from step->wide on a wide step, the values of
// step's that m reads (the others zeros)
static void MC_In (kpm_in_t *in, const movecode_t *m, const pmove_t *pm, const pmstep_t *step)
{
	int		i;

	memset (in, 0, sizeof(*in));
	in->s.pm_type = pm->s.pm_type;
	for (i = 0 ; i < 3 ; i++)
	{
		in->s.origin[i] = step->wide ? step->wide->origin[i] : pm->s.origin[i];
		in->s.velocity[i] = step->wide ? step->wide->velocity[i] : pm->s.velocity[i];
		in->s.delta_angles[i] = pm->s.delta_angles[i];
		in->cmd.angles[i] = pm->cmd.angles[i];
	}
	in->s.pm_flags = pm->s.pm_flags;
	in->s.pm_time = pm->s.pm_time;
	in->s.gravity = pm->s.gravity;
	in->s.runscale = pm->s.runscale;
	in->cmd.msec = pm->cmd.msec;
	in->cmd.buttons = pm->cmd.buttons;
	in->cmd.forwardmove = pm->cmd.forwardmove;
	in->cmd.sidemove = pm->cmd.sidemove;
	in->cmd.upmove = pm->cmd.upmove;
	in->cmd.impulse = pm->cmd.impulse;
	in->cmd.lightlevel = pm->cmd.lightlevel;
	in->snapinitial = pm->snapinitial != 0;
	in->snap_nearest = step->snap_nearest != 0;
	in->wide = step->wide != NULL;
	memcpy (in->values, step->values, m->decl.num_values * sizeof(in->values[0]));
}

// the step's input record and, after it, the declared words of the state record: state's, or zeros without one
static void MC_Write (const movecode_t *m, byte *memory, const pmove_t *pm, const pmstep_t *step, const pmstate_t *state)
{
	kpm_in_t	in;

	MC_In (&in, m, pm, step);
	memcpy (memory + m->io, &in, sizeof(in));
	if (!m->words)
		return;
	if (state)
		memcpy (memory + m->decl.state_offset, state->words, m->words * sizeof(int32_t));
	else
		memset (memory + m->decl.state_offset, 0, m->words * sizeof(int32_t));
}

static qboolean MC_Token (const movecode_t *m, const char *name, int32_t token, char *why, int whysize)
{
	if (token >= 1 && token <= m->numtokens)
		return true;
	return MC_Fail (why, whysize, "%s wrote %s %d: the step's traces gave %d tokens", KPM_EXPORT_MOVE, name, token,
		m->numtokens);
}

// every value of the step's output in its range (a wide step's position and velocity in any), every float finite and
// in its range, every token one the step's traces gave
static qboolean MC_CheckOut (const movecode_t *m, const kpm_out_t *out, qboolean wide, char *why, int whysize)
{
	int32_t	v;
	float	f;
	int		i, j;

	for (i = 0 ; i < (int)(sizeof(movecode_ints) / sizeof(movecode_ints[0])) ; i++)
	{
		if (wide && movecode_ints[i].wide)
			continue;	// any 32-bit value
		for (j = 0 ; j < movecode_ints[i].count ; j++)
		{
			memcpy (&v, (const byte *)out + movecode_ints[i].offset + j * sizeof(v), sizeof(v));
			if (v < movecode_ints[i].min || v > movecode_ints[i].max)
				return MC_Fail (why, whysize, "%s wrote %s %d (%d to %d)", KPM_EXPORT_MOVE, movecode_ints[i].name, v,
					movecode_ints[i].min, movecode_ints[i].max);
		}
	}
	for (i = 0 ; i < (int)(sizeof(movecode_floats) / sizeof(movecode_floats[0])) ; i++)
		for (j = 0 ; j < movecode_floats[i].count ; j++)
		{
			memcpy (&f, (const byte *)out + movecode_floats[i].offset + j * sizeof(f), sizeof(f));
			if (!isfinite (f))
				return MC_Fail (why, whysize, "%s wrote %s that is not a finite number", KPM_EXPORT_MOVE,
					movecode_floats[i].name);
			if (f < -movecode_floats[i].limit || f > movecode_floats[i].limit)
				return MC_Fail (why, whysize, "%s wrote %s %g (%g to %g)", KPM_EXPORT_MOVE, movecode_floats[i].name, f,
					-movecode_floats[i].limit, movecode_floats[i].limit);
		}
	for (i = 0 ; i < out->numtouch ; i++)
		if (!MC_Token (m, "a touched entity", out->touch[i], why, whysize))
			return false;
	return !out->groundentity || MC_Token (m, "groundentity", out->groundentity, why, whysize);
}

// the checked output into pm and step: a wide step's position and velocity into step->wide, pm->s's left
static void MC_Out (const movecode_t *m, const kpm_out_t *out, pmove_t *pm, pmstep_t *step)
{
	int		i;

	PM_SetType (&pm->s, out->s.pm_type);
	for (i = 0 ; i < 3 ; i++)
	{
		if (step->wide)
		{
			step->wide->origin[i] = out->s.origin[i];
			step->wide->velocity[i] = out->s.velocity[i];
		}
		else
		{
			pm->s.origin[i] = (short)out->s.origin[i];
			pm->s.velocity[i] = (short)out->s.velocity[i];
		}
		pm->s.delta_angles[i] = (short)out->s.delta_angles[i];
	}
	pm->s.pm_flags = (byte)out->s.pm_flags;
	pm->s.pm_time = (byte)out->s.pm_time;
	pm->s.gravity = (short)out->s.gravity;
	pm->s.runscale = (byte)out->s.runscale;
	pm->numtouch = out->numtouch;
	for (i = 0 ; i < out->numtouch ; i++)
		pm->touchents[i] = m->tokens[out->touch[i] - 1];
	VectorCopy (out->viewangles, pm->viewangles);
	pm->viewheight = out->viewheight;
	VectorCopy (out->mins, pm->mins);
	VectorCopy (out->maxs, pm->maxs);
	pm->groundentity = out->groundentity ? m->tokens[out->groundentity - 1] : NULL;
	pm->watertype = out->watertype;
	pm->waterlevel = out->waterlevel;
	pm->footsteptype = out->footsteptype;
	pm->wall_collision = out->wall_collision;
	VectorCopy (out->vehicle_vec, step->vehicle_vec);
}

// a movement type the step wrote: the engine's PM_NORMAL to PM_FREEZE, or one the module declares
static qboolean MC_Mode (const movecode_t *m, int32_t pm_type, char *why, int whysize)
{
	if ((pm_type >= PM_NORMAL && pm_type <= PM_FREEZE) || MC_Declared (m, pm_type))
		return true;
	return MC_Fail (why, whysize, "%s wrote s.pm_type %d: not PM_NORMAL to PM_FREEZE or a mode the module declares",
		KPM_EXPORT_MOVE, pm_type);
}

// the module's memory, which must still have the size it had when the module was opened
static byte *MC_Memory (movecode_t *m, char *why, int whysize)
{
	uint32_t	size;
	byte		*memory = Mcrt_Memory (m->rt, &size);

	if (memory && size == m->memsize)
		return memory;
	snprintf (why, whysize, "the module's memory is not the size it had");
	return NULL;
}

// the memory and the stack pointer as the module was instantiated; a step left by longjmp first gets a new instance
static byte *MC_Restore (movecode_t *m, char *why, int whysize)
{
	byte	*memory;

	if (m->running)
	{
		m->pm = NULL;
		if (!Mcrt_Reset (m->rt, why, whysize))
			return NULL;
		m->running = false;
	}
	memory = MC_Memory (m, why, whysize);
	if (!memory)
		return NULL;
	memcpy (memory, m->image, m->memsize);
	if (m->hasstack)
		Mcrt_SetGlobal (m->rt, KPM_EXPORT_STACK_POINTER, m->stack);
	return memory;
}

// what the step wrote, read back and checked whole: its output, its movement type and the declared words of the state
// record; only when every check passes into pm, step and state, and the local words into m->local
static qboolean MC_Take (movecode_t *m, pmove_t *pm, pmstep_t *step, pmstate_t *state, char *why, int whysize)
{
	byte		*memory = MC_Memory (m, why, whysize);
	kpm_out_t	out;
	int			words[PM_STATE_WORDS], bad;

	if (!memory)
		return false;
	memcpy (&out, memory + m->io + offsetof (kpm_io_t, out), sizeof(out));
	if (!MC_CheckOut (m, &out, step->wide != NULL, why, whysize) || !MC_Mode (m, out.s.pm_type, why, whysize))
		return false;
	if (m->words)
		memcpy (words, memory + m->decl.state_offset, m->words * sizeof(words[0]));
	bad = Movecode_StateRefused (m, words);
	if (bad >= 0)
		return MC_Fail (why, whysize, "%s wrote state word %d, a float that is not finite", KPM_EXPORT_MOVE, bad);
	MC_Out (m, &out, pm, step);
	if (state)
		memcpy (state->words, words, m->words * sizeof(words[0]));
	m->has_local = m->local.floats + m->local.ints > 0;
	if (m->has_local)
		memcpy (m->local.words, memory + m->decl.local_offset,
			(size_t)(m->local.floats + m->local.ints) * sizeof(m->local.words[0]));
	return true;
}

/*
=================
Movecode_Run
=================
*/
qboolean Movecode_Run (movecode_t *m, pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world,
	char *why, int whysize)
{
	byte		*memory;
	qboolean	called;

	m->has_local = false;
	memory = MC_Restore (m, why, whysize);
	if (!memory)
		return false;
	MC_Write (m, memory, pm, step, state);

	m->pm = pm;
	m->world = world;
	m->numtokens = 0;
	m->traces.traces = m->traces.startsolid = m->traces.allsolid = 0;
	m->traces.stopped = false;
	m->running = true;
	called = MC_Call (m, m->move, NULL, why, whysize);
	m->running = false;
	m->pm = NULL;
	m->world = NULL;
	return called && MC_Take (m, pm, step, state, why, whysize);
}

/*
=================
Movecode_Traces
=================
*/
const movecode_traces_t *Movecode_Traces (const movecode_t *m)
{
	return &m->traces;
}

/*
=================
Movecode_Runs
=================
*/
qboolean Movecode_Runs (const movecode_t *m, int pm_type)
{
	return !m->declares || MC_Declared (m, pm_type);
}

/*
=================
Movecode_View
=================
*/
void Movecode_View (const movecode_t *m, int pm_type, movecode_view_t *view)
{
	int		i;

	memset (view, 0, sizeof(*view));
	for (i = 0 ; i < m->decl.num_modes ; i++)
		if (m->decl.modes[i] == pm_type)
		{
			view->rules = m->decl.view[i];
			view->heading_word = m->decl.heading_word[i];
			view->state_floats = m->decl.state_floats;
			break;
		}
	for (i = 0 ; i < m->present_count ; i++)
		if (m->present[i].mode == pm_type)
			view->present = &m->present[i];
	if (view->present && m->decl.sound_count)
	{
		view->sounds = (const kpm_sound_t *)(m->image + m->decl.sound_offset);
		view->num_sounds = m->decl.sound_count;
	}
}

/*
=================
Movecode_Local
=================
*/
const movecode_local_t *Movecode_Local (const movecode_t *m)
{
	return m->has_local ? &m->local : NULL;
}

/*
=================
Movecode_Presents
=================
*/
qboolean Movecode_Presents (const movecode_t *m)
{
	return m->decl.size > KPM_DECL_SIZE_1;
}

/*
=================
Movecode_Records
=================
*/
void Movecode_Records (const movecode_t *m, int *values, int *words)
{
	*values = m->decl.num_values;
	*words = m->words;
}

/*
=================
Movecode_Modes
=================
*/
int Movecode_Modes (const movecode_t *m, int *modes)
{
	int		i;

	for (i = 0 ; i < m->decl.num_modes ; i++)
		modes[i] = m->decl.modes[i];
	return m->decl.num_modes;
}

/*
=================
Movecode_StateRefused
=================
*/
int Movecode_StateRefused (const movecode_t *m, const int *words)
{
	int		i;

	for (i = 0 ; i < m->decl.state_floats ; i++)
		if ((words[i] & 0x7F800000) == 0x7F800000)
			return i;	// every exponent bit set: an infinity or NaN
	return -1;
}

/*
=================
Movecode_Declares
=================
*/
qboolean Movecode_Declares (const movecode_t *m)
{
	return m->declares;
}

/*
=================
Movecode_Imports
=================
*/
qboolean Movecode_Imports (const movecode_t *m, const char *name)
{
	return (m->imports & Movecode_ImportBit (name)) != 0;
}
