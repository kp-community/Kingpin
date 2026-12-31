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

#include <float.h>
#include <limits.h>
#include <stddef.h>

_Static_assert (KPM_MAXTOUCH == MAXTOUCH, "a step's touch list is pmove_t's");
_Static_assert (KPM_NUM_VALUES == PM_NUM_VALUES && sizeof(int) == sizeof(int32_t), "a step's values are pmstep_t's");
_Static_assert (PM_MODE_FIRST == KPM_MODE_FIRST && PM_MODE_LAST == KPM_MODE_LAST && PM_STATE_WORDS == KPM_MAX_STATE,
	"a module's modes and state record are qcommon.h's");
_Static_assert (KPM_MAX_SOUND_NAME == MAX_QPATH, "a layer's sound name is as long as a level's sound name");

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
	const kpm_present_t	*present;			// the presentation's decl.present.count entries, checked, in image
	movecode_local_t	local;				// the local words of the last step (Movecode_Local), words allocated at load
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

// adds one trace to t's counts and keeps it as the last trace, and as the last stopped one if it stopped short
static void MC_Tally (movecode_traces_t *t, const trace_t *tr, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end)
{
	movecode_trace_t	*last = &t->last;

	VectorCopy (tr->endpos, t->ends[t->traces % MOVECODE_ENDS]);
	t->traces++;
	t->startsolid += tr->startsolid != 0;
	t->allsolid += tr->allsolid != 0;
	VectorCopy (start, last->start);
	VectorCopy (end, last->end);
	VectorCopy (mins, last->mins);
	VectorCopy (maxs, last->maxs);
	VectorCopy (tr->endpos, last->endpos);
	VectorCopy (tr->plane.normal, last->normal);
	last->fraction = tr->fraction;
	last->contents = tr->contents;
	last->ent = tr->ent;
	if (tr->fraction < 1)
	{
		t->stopped = true;
		t->stop = *last;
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

// whether each axis is of unit length and each pair is at right angles, within KPM_AXIS_TOLERANCE
static qboolean MC_Axes (const float axis[3][3])
{
	int		i, j;

	for (i = 0 ; i < 3 ; i++)
		for (j = i ; j < 3 ; j++)
			if (!(fabsf (DotProduct (axis[i], axis[j]) - (i == j)) <= KPM_AXIS_TOLERANCE))
				return false;
	return true;
}

// checks the oriented trace's record in kpmovecode.h's order: 0 with its start, end and box filled, or -1 with the
// reason kept
static int MC_OrientedRecord (movecode_t *m, const kpm_trace_oriented_t *rec, vec3_t start, vec3_t end, cmobox_t *box)
{
	uint32_t	words[21];		// the record's floats as bits, up to mask
	int			i;

	_Static_assert (offsetof (kpm_trace_oriented_t, mask) == sizeof(words),
		"the record's floats are the words before mask");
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

// the checks kp_trace_oriented and kp_trace_sphere share, in kpmovecode.h's order. args is the record's offset and
// length in the module's memory, size what its length must be; kind names the traces in a refusal. 0, or -1 with the
// reason kept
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

// KPM_IMPORT_TRACE_ORIENTED: the checks run in kpmovecode.h's order, and only the record's out is written
static int MC_TraceOriented (void *ctx, const uint32_t args[2], byte *memory, uint32_t memsize)
{
	movecode_t				*m = ctx;
	kpm_trace_oriented_t	rec;
	cmobox_t				box = { 0 };
	cmshape_t				shape = { &box, 0 };
	vec3_t					start, end;

	if (MC_RecordBegin (m, KPM_IMPORT_TRACE_ORIENTED, "oriented", sizeof(rec), args, memsize))
		return -1;

	memcpy (&rec, memory + args[0], sizeof(rec));
	if (MC_OrientedRecord (m, &rec, start, end, &box))
		return -1;

	MC_RecordAnswer (m, &shape, start, end, rec.mask, memory + args[0] + offsetof (kpm_trace_oriented_t, out));
	return 0;
}

// KPM_IMPORT_TRACE_SPHERE: the checks run in kpmovecode.h's order, and only the record's out is written
static int MC_TraceSphere (void *ctx, const uint32_t args[2], byte *memory, uint32_t memsize)
{
	movecode_t			*m = ctx;
	kpm_trace_sphere_t	rec;
	cmshape_t			shape = { NULL, 0 };
	uint32_t			words[7];		// the record's floats as bits, up to mask
	vec3_t				start, end;

	_Static_assert (offsetof (kpm_trace_sphere_t, mask) == sizeof(words),
		"the record's floats are the words before mask");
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

	MC_RecordAnswer (m, &shape, start, end, rec.mask, memory + args[0] + offsetof (kpm_trace_sphere_t, out));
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

// the declared state record (m->words words, at least one): inside the memory and apart from the kpm_io_t
static qboolean MC_DeclRecord (const movecode_t *m, char *why, int whysize)
{
	int32_t		offset = m->decl.state_offset;
	uint64_t	bytes = (uint64_t)m->words * sizeof(int32_t);

	if (offset < 0 || (uint64_t)offset + bytes > m->memsize)
		return MC_Fail (why, whysize, "the declaration's state record of %d words at %d does not fit in the memory of %u",
			m->words, offset, m->memsize);
	if ((uint64_t)offset < (uint64_t)m->io + sizeof(kpm_io_t) && (uint64_t)offset + bytes > m->io)
		return MC_Fail (why, whysize,
			"the declaration's state record of %d words at %d overlaps the %d bytes of the records at %u", m->words, offset,
			(int)sizeof(kpm_io_t), m->io);
	return true;
}

/*
==============================================================================

THE PRESENTATION

==============================================================================
*/

// the names the log gives a refusal of the presentation, by its KPM_PRESENT_* status
static const char *const movecode_status[] =
{
	"KPM_PRESENT_OK", "KPM_PRESENT_BAD_LOCAL", "KPM_PRESENT_BAD_TABLE", "KPM_PRESENT_BAD_MODE", "KPM_PRESENT_BAD_VIEW",
	"KPM_PRESENT_BAD_SIGNAL", "KPM_PRESENT_BAD_CURVE", "KPM_PRESENT_BAD_NUMBER", "KPM_PRESENT_NOT_ZERO",
	"KPM_PRESENT_BAD_EFFECT", "KPM_PRESENT_BAD_SOUND", "KPM_PRESENT_BAD_AIM"
};
_Static_assert (sizeof(movecode_status) / sizeof(movecode_status[0]) == KPM_PRESENT_BAD_AIM + 1,
	"a name for each KPM_PRESENT_* status");

// the longest name of an entry's field in a refusal, with its terminator; a longer name built
// from one gets a buffer of two or three times this
#define MC_NAME_MAX	64

// what the check of one declaration's presentation carries from table to table
typedef struct
{
	const movecode_t	*m;				// the module
	uint64_t			table_bytes;	// the bytes of every table named so far (a table named twice counts twice)
	char				*why;			// where a refusal is written
	int					whysize;
} mcwalk_t;

// what a field of a record is
typedef enum
{
	MCF_CURVE,
	MCF_NUMBER
} mcfield_kind_t;

// one field of a record the presentation names, and how MC_CheckFields checks it
typedef struct
{
	const char		*name;			// in a refusal
	size_t			offset;
	mcfield_kind_t	kind;
	float			min, max;		// its range
	qboolean		min_excluded;	// the range starts above min, not at it
	qboolean		needed;			// a curve that must have points
	int				goes_with;		// the field it goes with (it is 0 unless that field is there); -1: none
} mcfield_t;

// the rows of movecode_camera, in the order of kpm_camera_t
enum
{
	MCC_DISTANCE,
	MCC_HEIGHT,
	MCC_ROTATION_RATE,
	MCC_POSITION_RATE,
	MCC_COURSE,
	MCC_LOOK_AHEAD,
	MCC_SHAKE,
	MCC_ROLL,
	MCC_SHAKE_HZ,
	MCC_AIM_RATE,
	MCC_RECENTER_WAIT,
	MCC_COUNT
};

static const mcfield_t	movecode_camera[MCC_COUNT] =
{
	[MCC_DISTANCE] = { "distance", offsetof (kpm_camera_t, distance), MCF_CURVE, 0, KPM_MAX_COORD, false, true, -1 },
	[MCC_HEIGHT] = { "height", offsetof (kpm_camera_t, height), MCF_CURVE, -KPM_MAX_COORD, KPM_MAX_COORD, false, true,
		-1 },
	[MCC_ROTATION_RATE] = { "rotation_rate", offsetof (kpm_camera_t, rotation_rate), MCF_CURVE, 0, FLT_MAX, true, true,
		-1 },
	[MCC_POSITION_RATE] = { "position_rate", offsetof (kpm_camera_t, position_rate), MCF_CURVE, 0, FLT_MAX, true, true,
		-1 },
	[MCC_COURSE] = { "course", offsetof (kpm_camera_t, course), MCF_CURVE, 0, 1, false, false, -1 },
	[MCC_LOOK_AHEAD] = { "look_ahead", offsetof (kpm_camera_t, look_ahead), MCF_CURVE, -180, 180, false, false, -1 },
	[MCC_SHAKE] = { "shake", offsetof (kpm_camera_t, shake), MCF_CURVE, 0, KPM_MAX_EXTENT, false, false, -1 },
	[MCC_ROLL] = { "roll", offsetof (kpm_camera_t, roll), MCF_NUMBER, 0, 1, false, false, -1 },
	[MCC_SHAKE_HZ] = { "shake_hz", offsetof (kpm_camera_t, shake_hz), MCF_NUMBER, 0, FLT_MAX, true, false, MCC_SHAKE },
	[MCC_AIM_RATE] = { "aim_rate", offsetof (kpm_camera_t, aim_rate), MCF_NUMBER, 0, FLT_MAX, false, false, -1 },
	[MCC_RECENTER_WAIT] = { "recenter_wait", offsetof (kpm_camera_t, recenter_wait), MCF_NUMBER, 0, FLT_MAX, true,
		false, MCC_AIM_RATE },
};

static const mcfield_t	movecode_effect_point[] =
{
	{ "point[0]", offsetof (kpm_effect_t, point[0]), MCF_NUMBER, -KPM_MAX_EXTENT, KPM_MAX_EXTENT, false, false, -1 },
	{ "point[1]", offsetof (kpm_effect_t, point[1]), MCF_NUMBER, -KPM_MAX_EXTENT, KPM_MAX_EXTENT, false, false, -1 },
	{ "point[2]", offsetof (kpm_effect_t, point[2]), MCF_NUMBER, -KPM_MAX_EXTENT, KPM_MAX_EXTENT, false, false, -1 },
};

static const mcfield_t	movecode_layer[] =
{
	{ "volume", offsetof (kpm_layer_t, volume), MCF_CURVE, 0, FLT_MAX, false, false, -1 },
	{ "gain", offsetof (kpm_layer_t, gain), MCF_CURVE, 0, FLT_MAX, false, false, -1 },
	{ "pitch", offsetof (kpm_layer_t, pitch), MCF_CURVE, 0, FLT_MAX, true, false, -1 },
	{ "lowpass", offsetof (kpm_layer_t, lowpass), MCF_CURVE, 0, FLT_MAX, true, false, -1 },
};

static qboolean MC_PresentFail (mcwalk_t *w, int status, const char *fmt, ...) KP_PRINTF (3, 4);

// refuses the presentation: writes the status's name and the reason to the walk's why; always false
static qboolean MC_PresentFail (mcwalk_t *w, int status, const char *fmt, ...)
{
	va_list		args;
	int			n;

	n = snprintf (w->why, (size_t)w->whysize, "%s: ", movecode_status[status]);
	if (n < 0 || n >= w->whysize)
		return false;
	va_start (args, fmt);
	vsnprintf (w->why + n, (size_t)(w->whysize - n), fmt, args);
	va_end (args);
	return false;
}

// the 32 bits at p, as an integer
static int32_t MC_Bits (const void *p)
{
	int32_t	v;

	memcpy (&v, p, sizeof(v));
	return v;
}

// checks span, a table named name of at most max entries of size bytes each, and adds its bytes to the walk's sum.
// *table gets its first entry in the first image (NULL with none)
static qboolean MC_CheckSpan (mcwalk_t *w, const char *name, const kpm_span_t *span, size_t size, int max,
	const void **table)
{
	const movecode_t	*m = w->m;
	uint64_t			bytes;

	*table = NULL;
	if (span->count < 0 || span->count > max)
		return MC_PresentFail (w, KPM_PRESENT_BAD_TABLE, "%s.count is %d (0 to %d)", name, span->count, max);
	if (!span->count)
		return true;
	if (span->offset % 4)
		return MC_PresentFail (w, KPM_PRESENT_BAD_TABLE, "%s.offset is %d, not a multiple of 4", name, span->offset);
	if (span->size != (int32_t)size)
		return MC_PresentFail (w, KPM_PRESENT_BAD_TABLE, "%s.size is %d, not %d", name, span->size, (int)size);
	bytes = (uint64_t)span->count * size;
	if (span->offset < 0 || (uint64_t)span->offset + bytes > m->memsize)
		return MC_PresentFail (w, KPM_PRESENT_BAD_TABLE, "%s of %d entries at %d does not fit in the memory of %u",
			name, span->count, span->offset, m->memsize);
	w->table_bytes += bytes;
	if (w->table_bytes > m->memsize)
		return MC_PresentFail (w, KPM_PRESENT_BAD_TABLE,
			"%s makes the tables named %llu bytes, more than the memory of %u", name,
			(unsigned long long)w->table_bytes, m->memsize);
	*table = m->image + span->offset;
	return true;
}

// signal, named name: no source and no index, or a known source and an index within it. With integer set, a source
// must be an integer word
static qboolean MC_CheckSignal (mcwalk_t *w, const char *name, const kpm_signal_t *signal, qboolean integer)
{
	const kpm_decl_t	*d = &w->m->decl;
	int					count;

	switch (signal->source)
	{
	case KPM_SIGNAL_NONE:
		if (signal->index)
			return MC_PresentFail (w, KPM_PRESENT_NOT_ZERO, "%s.index is %d, with no source (0)", name, signal->index);
		return true;
	case KPM_SIGNAL_LOCAL:		count = d->local_floats; break;
	case KPM_SIGNAL_LOCAL_INT:	count = d->local_ints; break;
	case KPM_SIGNAL_RECORD:		count = d->state_floats; break;
	case KPM_SIGNAL_RECORD_INT:	count = d->state_ints; break;
	case KPM_SIGNAL_SPEED:		count = 2; break;
	case KPM_SIGNAL_ANGLE:		count = 3; break;
	default:
		return MC_PresentFail (w, KPM_PRESENT_BAD_SIGNAL, "%s.source is %d (%d to %d)", name, signal->source,
			KPM_SIGNAL_NONE, KPM_SIGNAL_ANGLE);
	}
	if (signal->index < 0 || signal->index >= count)
		return MC_PresentFail (w, KPM_PRESENT_BAD_SIGNAL, "%s.index is %d (0 to %d for source %d)", name, signal->index,
			count - 1, signal->source);
	if (integer && signal->source != KPM_SIGNAL_LOCAL_INT && signal->source != KPM_SIGNAL_RECORD_INT)
		return MC_PresentFail (w, KPM_PRESENT_BAD_SIGNAL, "%s.source is %d, not an integer word (%d or %d)", name,
			signal->source, KPM_SIGNAL_LOCAL_INT, KPM_SIGNAL_RECORD_INT);
	return true;
}

// whether v is in f's range
static qboolean MC_InRange (const mcfield_t *f, float v)
{
	return f->min_excluded ? v > f->min && v <= f->max : v >= f->min && v <= f->max;
}

// checks curve c, the field f named name: its table of points, its input for its number of points, and each point
// against f's range
static qboolean MC_CheckCurve (mcwalk_t *w, const char *name, const mcfield_t *f, const kpm_curve_t *c)
{
	char				field[3 * MC_NAME_MAX];
	const void			*table;
	const kpm_point_t	*points;
	int					i;

	snprintf (field, sizeof(field), "%s.points", name);
	if (!MC_CheckSpan (w, field, &c->points, sizeof(kpm_point_t), INT_MAX, &table))
		return false;
	points = table;
	if (f->needed && !c->points.count)
		return MC_PresentFail (w, KPM_PRESENT_BAD_CURVE, "%s has no points, which it needs", name);
	if (c->points.count < 2 && (c->input.source || c->input.index))
		return MC_PresentFail (w, KPM_PRESENT_BAD_CURVE, "%s has %d points and an input (source %d, index %d)", name,
			c->points.count, c->input.source, c->input.index);
	if (c->points.count >= 2 && c->input.source == KPM_SIGNAL_NONE)
		return MC_PresentFail (w, KPM_PRESENT_BAD_CURVE, "%s has %d points and no input", name, c->points.count);
	snprintf (field, sizeof(field), "%s.input", name);
	if (!MC_CheckSignal (w, field, &c->input, false))
		return false;
	for (i = 0 ; points && i < c->points.count ; i++)
	{
		if (!isfinite (points[i].x) || !isfinite (points[i].y))
			return MC_PresentFail (w, KPM_PRESENT_BAD_CURVE, "%s's point %d is not finite", name, i);
		if (i && points[i].x < points[i - 1].x)
			return MC_PresentFail (w, KPM_PRESENT_BAD_CURVE, "%s's point %d has x %g, below point %d's %g", name, i,
				points[i].x, i - 1, points[i - 1].x);
		if (!MC_InRange (f, points[i].y))
			return MC_PresentFail (w, KPM_PRESENT_BAD_CURVE, "%s's point %d has y %g (%s%g, at most %g)", name, i,
				points[i].y, f->min_excluded ? "above " : "", f->min, f->max);
	}
	return true;
}

// whether field f of record is there: a curve with points, or a number whose bits are not all 0
static qboolean MC_FieldThere (const mcfield_t *f, const byte *record)
{
	if (f->kind == MCF_CURVE)
		return ((const kpm_curve_t *)(record + f->offset))->points.count > 0;
	return MC_Bits (record + f->offset) != 0;
}

// checks the number field f of record (named name; fields is the record's table): finite and in its range. A field
// that goes with another (f->goes_with) must be 0 while that one is not there
static qboolean MC_CheckNumber (mcwalk_t *w, const char *name, const mcfield_t *fields, const mcfield_t *f,
	const byte *record)
{
	float	v;

	memcpy (&v, record + f->offset, sizeof(v));
	if (f->goes_with >= 0 && !MC_FieldThere (&fields[f->goes_with], record))
	{
		if (MC_Bits (record + f->offset))
			return MC_PresentFail (w, KPM_PRESENT_NOT_ZERO, "%s is %g, without %s (0)", name, v,
				fields[f->goes_with].name);
		return true;
	}
	if (!isfinite (v))
		return MC_PresentFail (w, KPM_PRESENT_BAD_NUMBER, "%s is not finite", name);
	if (!MC_InRange (f, v))
		return MC_PresentFail (w, KPM_PRESENT_BAD_NUMBER, "%s is %g (%s%g, at most %g)", name, v,
			f->min_excluded ? "above " : "", f->min, f->max);
	return true;
}

// checks the count fields of record, each by its kind; prefix is the record's name in a refusal
static qboolean MC_CheckFields (mcwalk_t *w, const char *prefix, const mcfield_t *fields, int count, const byte *record)
{
	char	name[2 * MC_NAME_MAX];
	int		i;

	for (i = 0 ; i < count ; i++)
	{
		snprintf (name, sizeof(name), "%s.%s", prefix, fields[i].name);
		if (fields[i].kind == MCF_CURVE
			? !MC_CheckCurve (w, name, &fields[i], (const kpm_curve_t *)(record + fields[i].offset))
			: !MC_CheckNumber (w, name, fields, &fields[i], record))
			return false;
	}
	return true;
}

// checks entry i's mode (declared, and in no earlier entry) and its view bits (KPM_VIEW_* only, and none on a mode
// of the engine's, 0 to 9)
static qboolean MC_CheckMode (mcwalk_t *w, const kpm_present_t *entries, int i)
{
	const kpm_present_t	*p = &entries[i];
	int					j;

	if (!MC_Declared (w->m, p->mode))
		return MC_PresentFail (w, KPM_PRESENT_BAD_MODE, "present[%d].mode is %d, not a declared mode", i, p->mode);
	for (j = 0 ; j < i ; j++)
		if (entries[j].mode == p->mode)
			return MC_PresentFail (w, KPM_PRESENT_BAD_MODE, "present[%d].mode is %d, as present[%d].mode is", i,
				p->mode, j);
	if (p->view & ~KPM_VIEW_ALL)
		return MC_PresentFail (w, KPM_PRESENT_BAD_VIEW, "present[%d].view is %d (bits of %d)", i, p->view,
			KPM_VIEW_ALL);
	if (p->view && p->mode <= PM_FREEZE)
		return MC_PresentFail (w, KPM_PRESENT_BAD_VIEW, "present[%d].view is %d on mode %d, one of the engine's", i,
			p->view, p->mode);
	return true;
}

// effect e, named name, in the order of kpm_effect_t: a known kind, its point, its gate (none with bit 0, or an
// integer word and a bit 0 to 31) and its rate
static qboolean MC_CheckEffect (mcwalk_t *w, const char *name, const kpm_effect_t *e)
{
	static const mcfield_t	rate = { "rate", 0, MCF_CURVE, 0, FLT_MAX, false, true, -1 };
	char					field[2 * MC_NAME_MAX];

	if (e->effect != KPM_EFFECT_SMOKE && e->effect != KPM_EFFECT_DUST)
		return MC_PresentFail (w, KPM_PRESENT_BAD_EFFECT, "%s.effect is %d (%d or %d)", name, e->effect,
			KPM_EFFECT_SMOKE, KPM_EFFECT_DUST);
	if (!MC_CheckFields (w, name, movecode_effect_point,
		(int)(sizeof(movecode_effect_point) / sizeof(movecode_effect_point[0])), (const byte *)e))
		return false;

	snprintf (field, sizeof(field), "%s.gate", name);
	if (!MC_CheckSignal (w, field, &e->gate, true))
		return false;
	if (e->gate_bit < 0 || e->gate_bit > 31 || (e->gate.source == KPM_SIGNAL_NONE && e->gate_bit))
		return MC_PresentFail (w, KPM_PRESENT_BAD_EFFECT, "%s.gate_bit is %d (0 to 31; 0 without a gate)", name,
			e->gate_bit);

	snprintf (field, sizeof(field), "%s.rate", name);
	return MC_CheckCurve (w, field, &rate, &e->rate);
}

// entry i's effects
static qboolean MC_CheckEffects (mcwalk_t *w, const kpm_present_t *p, int i)
{
	const void			*table;
	const kpm_effect_t	*effects;
	char				name[MC_NAME_MAX];
	int					j;

	snprintf (name, sizeof(name), "present[%d].effects", i);
	if (!MC_CheckSpan (w, name, &p->effects, sizeof(kpm_effect_t), INT_MAX, &table))
		return false;
	effects = table;
	for (j = 0 ; effects && j < p->effects.count ; j++)
	{
		snprintf (name, sizeof(name), "present[%d].effects[%d]", i, j);
		if (!MC_CheckEffect (w, name, &effects[j]))
			return false;
	}
	return true;
}

// sound name j of the list named list: ended by a 0 within KPM_MAX_SOUND_NAME bytes, not empty, every byte before the 0
// from 33 to 126 and every byte after it 0
static qboolean MC_CheckSoundName (mcwalk_t *w, const char *list, int j, const kpm_sound_t *sound)
{
	const byte	*name = (const byte *)sound->name;
	const byte	*end = memchr (name, 0, KPM_MAX_SOUND_NAME);
	int			length, k;

	if (!end)
		return MC_PresentFail (w, KPM_PRESENT_BAD_SOUND, "%s[%d] is not ended within %d bytes", list, j,
			KPM_MAX_SOUND_NAME);
	length = (int)(end - name);
	if (!length)
		return MC_PresentFail (w, KPM_PRESENT_BAD_SOUND, "%s[%d] is empty", list, j);
	for (k = 0 ; k < length ; k++)
		if (name[k] < 33 || name[k] > 126)
			return MC_PresentFail (w, KPM_PRESENT_BAD_SOUND, "%s[%d] has byte %d at %d (33 to 126 before its end)", list,
				j, name[k], k);
	for (k = length + 1 ; k < KPM_MAX_SOUND_NAME ; k++)
		if (name[k])
			return MC_PresentFail (w, KPM_PRESENT_BAD_SOUND, "%s[%d] has byte %d at %d, after its end (0)", list, j,
				name[k], k);
	return true;
}

// layer l's names and pick, named name: with KPM_SOUND_NAMES at least one name, each well formed, and a pick that is
// an integer word or none; else no names and no pick
static qboolean MC_CheckLayerNames (mcwalk_t *w, const char *name, const kpm_layer_t *l)
{
	char				field[2 * MC_NAME_MAX];
	const void			*table;
	const kpm_sound_t	*names;
	int					j;

	if (l->sound != KPM_SOUND_NAMES)
	{
		if (l->names.count || l->pick.source || l->pick.index)
			return MC_PresentFail (w, KPM_PRESENT_NOT_ZERO, "%s has names or a pick, without KPM_SOUND_NAMES", name);
		return true;
	}
	snprintf (field, sizeof(field), "%s.names", name);
	if (!MC_CheckSpan (w, field, &l->names, sizeof(kpm_sound_t), INT_MAX, &table))
		return false;
	if (!l->names.count)
		return MC_PresentFail (w, KPM_PRESENT_BAD_SOUND, "%s has no names", name);
	names = table;
	for (j = 0 ; names && j < l->names.count ; j++)
		if (!MC_CheckSoundName (w, field, j, &names[j]))
			return false;
	snprintf (field, sizeof(field), "%s.pick", name);
	return MC_CheckSignal (w, field, &l->pick, true);
}

// layer l, named name, in the order of kpm_layer_t: a known sound source, a movement value the module reads for
// KPM_SOUND_VALUE (else 0), its curves, then its names and pick
static qboolean MC_CheckLayer (mcwalk_t *w, const char *name, const kpm_layer_t *l)
{
	int		values = w->m->decl.num_values;

	if (l->sound != KPM_SOUND_ENTITY && l->sound != KPM_SOUND_VALUE && l->sound != KPM_SOUND_NAMES)
		return MC_PresentFail (w, KPM_PRESENT_BAD_SOUND, "%s.sound is %d (%d to %d)", name, l->sound, KPM_SOUND_ENTITY,
			KPM_SOUND_NAMES);
	if (l->sound == KPM_SOUND_VALUE && (l->value < 0 || l->value >= values))
		return MC_PresentFail (w, KPM_PRESENT_BAD_SOUND, "%s.value is %d (0 to %d)", name, l->value, values - 1);
	if (l->sound != KPM_SOUND_VALUE && l->value)
		return MC_PresentFail (w, KPM_PRESENT_NOT_ZERO, "%s.value is %d, without KPM_SOUND_VALUE (0)", name, l->value);
	return MC_CheckFields (w, name, movecode_layer, (int)(sizeof(movecode_layer) / sizeof(movecode_layer[0])),
			(const byte *)l)
		&& MC_CheckLayerNames (w, name, l);
}

// entry i's layers
static qboolean MC_CheckLayers (mcwalk_t *w, const kpm_present_t *p, int i)
{
	const void			*table;
	const kpm_layer_t	*layers;
	char				name[MC_NAME_MAX];
	int					j;

	snprintf (name, sizeof(name), "present[%d].layers", i);
	if (!MC_CheckSpan (w, name, &p->layers, sizeof(kpm_layer_t), INT_MAX, &table))
		return false;
	layers = table;
	for (j = 0 ; layers && j < p->layers.count ; j++)
	{
		snprintf (name, sizeof(name), "present[%d].layers[%d]", i, j);
		if (!MC_CheckLayer (w, name, &layers[j]))
			return false;
	}
	return true;
}

// whether a camera of mode may not turn to the aim: the client turns the view itself in the engine's vehicles (2 to
// 5) and holds it for the dead and the frozen (7 to 9)
static qboolean MC_ModeRefusesAim (int mode)
{
	return (mode >= PM_HOVERCAR && mode <= PM_CAR) || (mode >= PM_DEAD && mode <= PM_FREEZE);
}

// entry i: its mode and view, its field of view, its camera and the camera's aim, its effects and its layers
static qboolean MC_CheckEntry (mcwalk_t *w, const kpm_present_t *entries, int i)
{
	static const mcfield_t	fov = { "fov", 0, MCF_CURVE, -180, 180, false, false, -1 };
	const kpm_present_t		*p = &entries[i];
	const void				*table;
	const kpm_camera_t		*camera;
	char					name[MC_NAME_MAX];

	if (!MC_CheckMode (w, entries, i))
		return false;
	snprintf (name, sizeof(name), "present[%d].fov", i);
	if (!MC_CheckCurve (w, name, &fov, &p->fov))
		return false;
	snprintf (name, sizeof(name), "present[%d].camera", i);
	if (!MC_CheckSpan (w, name, &p->camera, sizeof(kpm_camera_t), 1, &table))
		return false;
	camera = table;
	snprintf (name, sizeof(name), "present[%d].camera[0]", i);
	if (camera && !MC_CheckFields (w, name, movecode_camera, MCC_COUNT, (const byte *)camera))
		return false;
	if (camera && camera->aim_rate > 0 && MC_ModeRefusesAim (p->mode))
		return MC_PresentFail (w, KPM_PRESENT_BAD_AIM, "%s.aim_rate is %g on mode %d, one of 2 to 5 or 7 to 9", name,
			camera->aim_rate, p->mode);
	return MC_CheckEffects (w, p, i) && MC_CheckLayers (w, p, i);
}

// the declared local words: counts from 0, inside the memory; m->local takes their counts and a place for a copy
static qboolean MC_DeclLocal (movecode_t *m, mcwalk_t *w)
{
	const kpm_decl_t	*d = &m->decl;
	uint64_t			words = (uint64_t)(int64_t)d->local_floats + (uint64_t)(int64_t)d->local_ints;

	if (d->local_floats < 0 || d->local_ints < 0)
		return MC_PresentFail (w, KPM_PRESENT_BAD_LOCAL, "local_floats %d or local_ints %d is below 0", d->local_floats,
			d->local_ints);
	if (!words)
		return true;
	if (d->local_offset < 0 || (uint64_t)d->local_offset + words * sizeof(int32_t) > m->memsize)
		return MC_PresentFail (w, KPM_PRESENT_BAD_LOCAL, "the %llu local words at %d do not fit in the memory of %u",
			(unsigned long long)words, d->local_offset, m->memsize);
	m->local.floats = d->local_floats;
	m->local.ints = d->local_ints;
	m->local.words = Z_Malloc ((int)(words * sizeof(int32_t)));
	return true;
}

// checks the declared presentation in kpmovecode.h's order: the local words, the table of entries, then each entry.
// The entries are read where they lie in the first image (m->present)
static qboolean MC_DeclPresent (movecode_t *m, char *why, int whysize)
{
	mcwalk_t			w = { m, 0, why, whysize };
	const void			*table;
	const kpm_present_t	*entries;
	int					i;

	if (!MC_DeclLocal (m, &w)
		|| !MC_CheckSpan (&w, "present", &m->decl.present, sizeof(kpm_present_t), m->decl.num_modes, &table))
		return false;
	entries = table;
	for (i = 0 ; entries && i < m->decl.present.count ; i++)
		if (!MC_CheckEntry (&w, entries, i))
			return false;
	m->present = entries;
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
	m->declares = function >= 0;
	if (!m->declares)
		return true;
	if (!MC_Call (m, function, &offset, why, whysize))
		return false;
	if (offset < 0 || (uint64_t)offset + KPM_DECL_SIZE_1 > m->memsize)
		return MC_Fail (why, whysize, "%s gave %d: the %d bytes of the declaration do not fit in the memory of %u",
			KPM_EXPORT_DECL_OFFSET, offset, KPM_DECL_SIZE_1, m->memsize);
	memcpy (&size, m->image + offset, sizeof(size));
	if (size != KPM_DECL_SIZE_1 && size != (int32_t)sizeof(*d))
		return MC_Fail (why, whysize, "the declaration's size is %d, not %d or %d", size, KPM_DECL_SIZE_1,
			(int)sizeof(*d));
	if ((uint64_t)offset + (uint64_t)size > m->memsize)
		return MC_Fail (why, whysize, "%s gave %d: the %d bytes of the declaration do not fit in the memory of %u",
			KPM_EXPORT_DECL_OFFSET, offset, size, m->memsize);
	memcpy (d, m->image + offset, (size_t)size);
	if (!MC_DeclRange ("num_modes", d->num_modes, 1, KPM_MAX_MODES, why, whysize) || !MC_DeclModes (d, why, whysize)
		|| !MC_DeclRange ("num_values", d->num_values, 0, KPM_NUM_VALUES, why, whysize)
		|| !MC_DeclRange ("state_floats", d->state_floats, 0, KPM_MAX_STATE, why, whysize)
		|| !MC_DeclRange ("state_ints", d->state_ints, 0, KPM_MAX_STATE, why, whysize))
		return false;
	m->words = d->state_floats + d->state_ints;
	if (m->words > KPM_MAX_STATE)
		return MC_Fail (why, whysize, "the declaration's state_floats %d and state_ints %d are over %d words", d->state_floats,
			d->state_ints, KPM_MAX_STATE);
	return (!m->words || MC_DeclRecord (m, why, whysize)) && MC_DeclPresent (m, why, whysize);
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
	if (offset < 0 || (uint64_t)offset + sizeof(kpm_io_t) > m->memsize)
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
	if (m->local.words)
		Z_Free (m->local.words);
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

// reads back what the step wrote and checks it whole: its output, its movement type and the declared words of the
// state record. Only when every check passes are pm, step and state written and the local words copied to m->local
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
	m->has_local = m->local.words != NULL;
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
Movecode_View
=================
*/
void Movecode_View (const movecode_t *m, int pm_type, movecode_view_t *view)
{
	int		i;

	memset (view, 0, sizeof(*view));
	if (!MC_Declared (m, pm_type))
		return;
	view->image = m->image;
	view->state_floats = m->decl.state_floats;
	view->state_ints = m->decl.state_ints;
	view->local_floats = m->decl.local_floats;
	view->local_ints = m->decl.local_ints;
	for (i = 0 ; i < m->decl.present.count ; i++)
		if (m->present[i].mode == pm_type)
		{
			view->present = &m->present[i];
			break;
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
Movecode_StateFloats
=================
*/
int Movecode_StateFloats (const movecode_t *m)
{
	return m->decl.state_floats;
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
