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
// snd_spatial.c: sets each playing voice's targets, once a frame (S_Update) and when the voice starts, from the
// listener and the world around it: Doppler on looping sounds (s_doppler), and occlusion, air absorption and water
// (s_spatial_eq), through the world view the listener record lends. Both settings are 0 by default, and then a voice
// keeps only what its start asked for.
#define KPLOG_AREA	LA_SOUND		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <float.h>
#include "client.h"
#include "snd_loc.h"

#define SND_TRACE_MS			64		// a voice's occlusion is traced at most once in this much client time
#define SND_RAY_SPREAD			24		// the side rays pass this many units to each side of the source
#define SND_RAY_NEAR_SOURCE		4		// a ray stopped within this many units of the source is not blocked
#define SND_RAYS_PER_FRAME		24		// the rays cast in a frame over all voices, at most
#define SND_QUIET_VOL			16		// a voice whose louder side is below this (of 255) is not traced or filtered
#define SND_DOPPLER_NEAR		64		// a source nearer than this (units) is not shifted
#define SND_RAYS_PER_VOICE		3		// a voice's rays: the centre one and one to each side
#define SND_BLOCKED_SMOOTH		0.5f	// how far a new trace moves a voice's blocked share towards what it found
#define SND_BLOCKED_FLUSH		1e-4f	// a blocked share below this is flushed to 0 (no subnormals)

cvar_t	*s_doppler;
cvar_t	*s_spatial_eq;

// a voice due an occlusion trace, and how long since its last one
typedef struct
{
	channel_t	*ch;
	int			wait_ms;		// INT_MAX: it has never been traced
} snd_traceneed_t;

// the voices due a trace, the longest waiting first. A frame queues them and the next frame's start traces as many
// as its rays allow; a frame traces no more voices than it has rays, so that many entries are enough
static snd_traceneed_t	s_traceq[SND_RAYS_PER_FRAME];
static int				s_traceq_count;
static int				s_spatial_frame = -1;	// cls.framecount of the frame the rays below belong to
static int				s_rays_left;			// the rays this frame may still cast

// the newest snapshot the Doppler shift has read, the time since the snapshot before it, and that one's entities
static int				s_snap_level = -1, s_snap_frame;	// cl.servercount and cl.frame.serverframe
static int				s_snap_msec;						// 0: no snapshot before it is held
static byte				s_snap_before[MAX_EDICTS];			// 1: the entity of that number was in it

void S_SpatialInit (void)
{
	s_doppler = Cvar_Get ("s_doppler", "0", CVAR_ARCHIVE);
	s_spatial_eq = Cvar_Get ("s_spatial_eq", "0", CVAR_ARCHIVE);
}

static void S_SourceOrigin (const channel_t *ch, vec3_t origin)
{
	if (ch->fixed_origin)
		VectorCopy (ch->origin, origin);
	else
		CL_GetEntitySoundOrigin (ch->entnum, origin);
}

// a velocity longer than SND_SPEED_MAX is cut to it
static void S_LimitSpeed (vec3_t velocity)
{
	float	speed = VectorLength (velocity);

	if (speed > SND_SPEED_MAX)
		VectorScale (velocity, SND_SPEED_MAX / speed, velocity);
}

/*
=================
S_SnapshotBefore

For each new snapshot: the time since the snapshot before it and which entities that one held. When that snapshot's
entities are no longer in the ring, or it lies more than the ring's length behind, the time is 0 and every entity
counts as new
=================
*/
static void S_SnapshotBefore (void)
{
	const frame_t	*before = NULL;
	int				i, n;

	if (cl.servercount == s_snap_level && cl.frame.serverframe == s_snap_frame)
		return;
	s_snap_level = cl.servercount;
	s_snap_frame = cl.frame.serverframe;
	s_snap_msec = 0;
	memset (s_snap_before, 0, sizeof(s_snap_before));
	for (i = 0; i < UPDATE_BACKUP; i++)
		if (cl.frames[i].valid && cl.frames[i].serverframe < s_snap_frame
			&& (!before || cl.frames[i].serverframe > before->serverframe))
			before = &cl.frames[i];
	if (!before || s_snap_frame - before->serverframe > UPDATE_BACKUP
		|| cl.parse_entities - before->parse_entities > MAX_PARSE_ENTITIES)
		return;
	s_snap_msec = (s_snap_frame - before->serverframe) * cls.frame_msec;
	for (i = 0; i < before->num_entities; i++)
	{
		n = cl_parse_entities[(before->parse_entities + i) & (MAX_PARSE_ENTITIES - 1)].number;
		if (n >= 0 && n < MAX_EDICTS)
			s_snap_before[n] = 1;
	}
}

/*
=================
S_SourceVelocity

A voice's entity's velocity from the snapshot before to the newest, units a second. Zero for a sound at a fixed place,
an entity not in both snapshots, and a step longer than a teleport's
=================
*/
static void S_SourceVelocity (const channel_t *ch, vec3_t velocity)
{
	const centity_t	*ent;
	vec3_t			step;
	int				n = ch->entnum;

	VectorClear (velocity);
	S_SnapshotBefore ();
	if (ch->fixed_origin || n <= 0 || n >= MAX_EDICTS || s_snap_msec <= 0 || !s_snap_before[n])
		return;
	ent = &cl_entities[n];
	if (ent->serverframe != cl.frame.serverframe)
		return;
	VectorSubtract (ent->current.origin, ent->prev.origin, step);
	if (!(VectorLength (step) <= SND_TELEPORT_STEP))
		return;
	VectorScale (step, 1000.0f / s_snap_msec, velocity);
	S_LimitSpeed (velocity);
}

// a voice that loops: an entity's kept loop sound, or a started sound with a loop mark
static qboolean S_Looping (const channel_t *ch)
{
	return ch->kept_loop || (ch->sfx->cache && ch->sfx->cache->loopstart >= 0);
}

// the pitch the Doppler shift gives a voice; to_listener is the unit vector from its source to the listener
static float S_DopplerTarget (const channel_t *ch, const snd_listener_t *listener, const vec3_t to_listener,
	float distance, float factor)
{
	vec3_t	v_listener, v_source;

	if ((ch->voice.start_flags & SND_START_FIXED_PITCH) || !S_Looping (ch) || !(distance >= SND_DOPPLER_NEAR))
		return 1;
	VectorCopy (listener->velocity, v_listener);
	S_LimitSpeed (v_listener);
	S_SourceVelocity (ch, v_source);
	return SndDsp_DopplerPitch (to_listener, v_listener, v_source, factor);
}

// client time since a voice's last trace; INT_MAX when it has never been traced
static int S_TraceWait (const snd_voice_t *v)
{
	return v->traced ? cls.realtime - v->traced_ms : INT_MAX;
}

// queues a voice for a trace, behind those that have waited as long or longer; a full queue drops its last
static void S_QueueTrace (channel_t *ch, int wait_ms)
{
	int		i;

	if (s_traceq_count == SND_RAYS_PER_FRAME)
	{
		if (s_traceq[SND_RAYS_PER_FRAME - 1].wait_ms >= wait_ms)
			return;
		s_traceq_count--;
	}
	for (i = s_traceq_count; i > 0 && s_traceq[i - 1].wait_ms < wait_ms; i--)
		s_traceq[i] = s_traceq[i - 1];
	s_traceq[i].ch = ch;
	s_traceq[i].wait_ms = wait_ms;
	s_traceq_count++;
}

// whether a ray from the eye to a point is stopped: a ray that starts in solid is, one stopped within
// SND_RAY_NEAR_SOURCE of the point is not (that is the source's own surface)
static qboolean S_RayBlocked (const cl_world_t *w, const vec3_t eye, const vec3_t point, const cl_clip_t *clip)
{
	trace_t	tr;
	vec3_t	start, end, rest;

	VectorCopy (eye, start);
	VectorCopy (point, end);
	tr = CL_WorldTraceThroughAlpha (w, start, vec3_origin, vec3_origin, end, clip);
	if (tr.startsolid || tr.allsolid)
		return true;
	if (tr.fraction >= 1)
		return false;
	VectorSubtract (end, tr.endpos, rest);
	return VectorLength (rest) > SND_RAY_NEAR_SOURCE;
}

static qboolean S_VecFinite (const vec3_t v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

/*
=================
S_TraceVoice

Traces a voice's occlusion and whether its source is in water. The centre ray goes first; the two side rays, horizontal
and at right angles to it, only when it is blocked. Returns the rays cast
=================
*/
static int S_TraceVoice (channel_t *ch, const snd_listener_t *listener)
{
	snd_voice_t	*v = &ch->voice;
	cl_clip_t	clip = { MASK_SOLID, CONTENTS_SOLID, ch->entnum };
	vec3_t		origin, side, end;
	float		share = 0;
	int			rays = 1;

	S_SourceOrigin (ch, origin);
	if (!S_VecFinite (origin) || !S_VecFinite (listener->origin))
		return 0;
	if (S_RayBlocked (listener->world, listener->origin, origin, &clip))
	{
		VectorSet (side, origin[1] - listener->origin[1], listener->origin[0] - origin[0], 0);
		if (VectorNormalize (side) == 0)
			VectorCopy (listener->right, side);		// the source is straight above or below
		VectorMA (origin, SND_RAY_SPREAD, side, end);
		share = 1 + S_RayBlocked (listener->world, listener->origin, end, &clip);
		VectorMA (origin, -SND_RAY_SPREAD, side, end);
		share = (share + S_RayBlocked (listener->world, listener->origin, end, &clip)) / SND_RAYS_PER_VOICE;
		rays = SND_RAYS_PER_VOICE;
	}
	v->source_underwater = (CL_WorldPointContents (listener->world, origin) & MASK_WATER) != 0;
	v->blocked = v->traced ? v->blocked + (share - v->blocked) * SND_BLOCKED_SMOOTH : share;
	if (v->blocked < SND_BLOCKED_FLUSH)
		v->blocked = 0;
	v->traced = 1;
	v->traced_ms = cls.realtime;
	return rays;
}

// whether the world changes how a voice sounds: not the listener's own, positioned, and loud enough to matter
static qboolean S_SpatialHeard (const channel_t *ch, const snd_listener_t *listener)
{
	return listener->world && ch->entnum != cl.playernum + 1 && (ch->dist_mult != 0 || ch->kept_loop)
		&& (ch->leftvol >= SND_QUIET_VOL || ch->rightvol >= SND_QUIET_VOL);
}

// whether a voice's occlusion is traced at all: one the world changes, whose start
// did not ask to be left unoccluded
static qboolean S_WantsTrace (const channel_t *ch, const snd_listener_t *listener)
{
	return S_SpatialHeard (ch, listener) && !(ch->voice.start_flags & SND_START_UNOCCLUDED);
}

/*
=================
S_SpatialFrame

Starts a frame at its first voice: gives the frame its rays and runs the traces the last frame queued, in the queue's
order, while a whole voice's rays are left
=================
*/
static void S_SpatialFrame (const snd_listener_t *listener)
{
	channel_t	*ch;
	int			i;

	if (s_spatial_frame == cls.framecount)
		return;
	s_spatial_frame = cls.framecount;
	s_rays_left = SND_RAYS_PER_FRAME;
	if (!listener->world)
	{
		s_traceq_count = 0;
		return;
	}
	for (i = 0; i < s_traceq_count && s_rays_left >= SND_RAYS_PER_VOICE && S_SpatialEq (); i++)
	{
		ch = s_traceq[i].ch;
		if (ch->sfx && S_WantsTrace (ch, listener)
			&& S_TraceWait (&ch->voice) >= SND_TRACE_MS)	// not traced since it was queued
			s_rays_left -= S_TraceVoice (ch, listener);
	}
	s_traceq_count = 0;
}

// fills in what SndDsp_Acoustics needs for a voice: its distance and, when its occlusion is traced, the blocked share
// and the water at both ends from its last trace. A voice never traced is traced at once while the frame has rays
// left; any other is queued for the next frame's start
static void S_AcousticsInput (channel_t *ch, const snd_listener_t *listener, float distance, snd_acoustics_t *in)
{
	snd_voice_t	*v = &ch->voice;
	int			wait_ms = S_TraceWait (v);

	in->distance = distance;
	if (!S_WantsTrace (ch, listener))
		return;
	if (!v->traced && s_rays_left >= SND_RAYS_PER_VOICE)
		s_rays_left -= S_TraceVoice (ch, listener);
	else if (wait_ms >= SND_TRACE_MS)
		S_QueueTrace (ch, wait_ms);
	if (!v->traced)
		return;
	in->occlusion = v->blocked;
	in->listener_underwater = listener->underwater;
	in->source_underwater = v->source_underwater;
}

/*
=================
S_SpatialTargets

A playing voice's targets for this frame, from S_Update and when the voice starts: what its start asked for (low-pass,
dry share), with Doppler's pitch for a looping voice and the world's acoustics when those settings are on
=================
*/
void S_SpatialTargets (channel_t *ch, const snd_listener_t *listener)
{
	snd_voice_t		*v = &ch->voice;
	snd_acoustics_t	in;
	vec3_t			origin, to_listener;
	float			factor = S_DopplerFactor ();
	float			distance, gain;
	int				eq = S_SpatialEq ();

	S_SpatialFrame (listener);
	memset (&in, 0, sizeof(in));
	in.lowpass_hz = v->start_lowpass_hz;
	in.rate = dma.speed;
	v->targets.pitch = 1;
	if ((factor > 0 || eq) && S_SpatialHeard (ch, listener))
	{
		S_SourceOrigin (ch, origin);
		VectorSubtract (listener->origin, origin, to_listener);
		distance = VectorNormalize (to_listener);
		if (distance <= FLT_MAX)	// false for a place that is not a finite number: neither shifted nor traced
		{
			if (factor > 0)
				v->targets.pitch = S_DopplerTarget (ch, listener, to_listener, distance, factor);
			if (eq)
				S_AcousticsInput (ch, listener, distance, &in);
		}
	}
	SndDsp_Acoustics (&in, &v->targets.cutoff, &gain);
	v->targets.loss = 1 - gain;
	v->targets.dry = v->start_dry;
}
