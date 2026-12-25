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
// the test movement module: the engine's own player movement (qcommon/pmove.c, compiled into the module) behind the
// interface of qcommon/kpmovecode.h. kp_move fills a pmove_t from the input record, runs PM_Step (wide when the input
// says so) and writes the output record; the world's two functions are the module's two imports.
#include "../../qcommon/qcommon.h"
#include "../../qcommon/kpmovecode.h"

#define EXPORT(name)	__attribute__((export_name(#name)))
#define IMPORT(name)	__attribute__((import_module(KPM_IMPORT_MODULE), import_name(#name)))

IMPORT(kp_trace) void kp_trace (float sx, float sy, float sz, float nx, float ny, float nz,
	float xx, float xy, float xz, float ex, float ey, float ez, int32_t offset, int32_t length);
IMPORT(kp_pointcontents) int32_t kp_pointcontents (float x, float y, float z);

#define NUM_SURFACES	16		// surfaces the traces of one step can hold at once

static kpm_io_t		io;
static csurface_t	surfaces[NUM_SURFACES];
static unsigned	surface_next;

// the engine's prints: a module has nowhere to print to
void Com_DPrintf (char *fmt, ...) { (void)fmt; }
void Com_DPrintfArea (int area, char *fmt, ...) { (void)area; (void)fmt; }

// the world's trace as Pmove calls it: a host call that writes one kpm_trace_t in the module's memory
static trace_t mod_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	kpm_trace_t	r;
	trace_t		t;
	csurface_t	*s;

	kp_trace (start[0], start[1], start[2], mins[0], mins[1], mins[2], maxs[0], maxs[1], maxs[2],
		end[0], end[1], end[2], (int32_t)(uintptr_t)&r, (int32_t)sizeof (r));
	memset (&t, 0, sizeof (t));
	t.allsolid = r.allsolid;
	t.startsolid = r.startsolid;
	t.fraction = r.fraction;
	VectorCopy (r.endpos, t.endpos);
	VectorCopy (r.normal, t.plane.normal);
	t.plane.dist = r.dist;
	t.plane.type = (byte)r.plane_type;
	t.plane.signbits = (byte)r.signbits;
	s = &surfaces[surface_next++ % NUM_SURFACES];
	s->flags = r.surface_flags;
	t.surface = s;
	t.contents = r.contents;
	t.ent = (struct edict_s *)(uintptr_t)(uint32_t)r.ent;
	return t;
}

static int mod_pointcontents (vec3_t p)
{
	return kp_pointcontents (p[0], p[1], p[2]);
}

EXPORT(kp_io_offset) int32_t kp_io_offset (void)
{
	return (int32_t)(uintptr_t)&io;
}

// the input as PM_Step takes it: a wide step's position and velocity into *w, a classic one's into pm->s
static void read_input (const kpm_in_t *in, pmove_t *pm, pmwide_t *w)
{
	int		i;

	memset (pm, 0, sizeof (*pm));
	pm->s.pm_type = (pmtype_t)in->s.pm_type;
	for (i = 0 ; i < 3 ; i++)
	{
		w->origin[i] = in->s.origin[i];
		w->velocity[i] = in->s.velocity[i];
		pm->s.origin[i] = (short)in->s.origin[i];
		pm->s.velocity[i] = (short)in->s.velocity[i];
		pm->s.delta_angles[i] = (short)in->s.delta_angles[i];
		pm->cmd.angles[i] = (short)in->cmd.angles[i];
	}
	pm->s.pm_flags = (byte)in->s.pm_flags;
	pm->s.pm_time = (byte)in->s.pm_time;
	pm->s.gravity = (short)in->s.gravity;
	pm->s.runscale = (byte)in->s.runscale;
	pm->cmd.msec = (byte)in->cmd.msec;
	pm->cmd.buttons = (byte)in->cmd.buttons;
	pm->cmd.forwardmove = (short)in->cmd.forwardmove;
	pm->cmd.sidemove = (short)in->cmd.sidemove;
	pm->cmd.upmove = (short)in->cmd.upmove;
	pm->cmd.impulse = (byte)in->cmd.impulse;
	pm->cmd.lightlevel = (byte)in->cmd.lightlevel;
	pm->snapinitial = in->snapinitial != 0;
	pm->trace = mod_trace;
	pm->pointcontents = mod_pointcontents;
}

static void write_output (const pmove_t *pm, const pmstep_t *step, kpm_out_t *out)
{
	int		i;

	memset (out, 0, sizeof (*out));
	out->s.pm_type = pm->s.pm_type;
	for (i = 0 ; i < 3 ; i++)
	{
		out->s.origin[i] = step->wide ? step->wide->origin[i] : pm->s.origin[i];
		out->s.velocity[i] = step->wide ? step->wide->velocity[i] : pm->s.velocity[i];
		out->s.delta_angles[i] = pm->s.delta_angles[i];
		out->viewangles[i] = pm->viewangles[i];
		out->mins[i] = pm->mins[i];
		out->maxs[i] = pm->maxs[i];
		out->vehicle_vec[i] = step->vehicle_vec[i];
	}
	out->s.pm_flags = pm->s.pm_flags;
	out->s.pm_time = pm->s.pm_time;
	out->s.gravity = pm->s.gravity;
	out->s.runscale = pm->s.runscale;
	out->numtouch = pm->numtouch;
	for (i = 0 ; i < pm->numtouch && i < KPM_MAXTOUCH ; i++)
		out->touch[i] = (int32_t)(uintptr_t)pm->touchents[i];
	out->viewheight = pm->viewheight;
	out->groundentity = (int32_t)(uintptr_t)pm->groundentity;
	out->watertype = pm->watertype;
	out->waterlevel = pm->waterlevel;
	out->footsteptype = pm->footsteptype;
	out->wall_collision = pm->wall_collision;
}

EXPORT(kp_move) void kp_move (void)
{
	pmove_t		pm;
	pmwide_t	w;
	pmstep_t	step;

	read_input (&io.in, &pm, &w);
	step.snap_nearest = io.in.snap_nearest != 0;
	step.wide = io.in.wide ? &w : NULL;
	VectorClear (step.vehicle_vec);
	PM_Step (&pm, &step);
	write_output (&pm, &step, &io.out);
}
