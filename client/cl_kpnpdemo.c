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
cl_kpnpdemo.c: recording a KPNP connection into a demo file and playing one back. Compiled only in a build with libkpnp.
*/
#include <limits.h>

#include "cl_kpnp.h"

/*
==============================================================================

RECORDING

The library makes the recording's bytes on the connection's client; they are taken after each datagram's events, once a
frame and before the client is destroyed, and written as they come.

==============================================================================
*/

static struct
{
	FILE		*file;			// NULL: no recording
	char		name[MAX_OSPATH];
	double		t0;				// KPLog_Time at the start
	uint64_t	bytes;
	int			snapshots;		// the snapshots read since it began
	byte		*buf;			// the bytes taken at a time
	size_t		size;
} cld_rec;

#define	CLD_TAKE_SIZE	(64 * 1024)		// the room the first take has

static qboolean CLD_Grow (size_t need)
{
	byte	*grown;
	size_t	size = cld_rec.size * 2 > need ? cld_rec.size * 2 : need;

	grown = realloc (cld_rec.buf, size);
	if (!grown)
		return false;
	cld_rec.buf = grown;
	cld_rec.size = size;
	return true;
}

// ends the recording and closes its file; prints why it ended, when there is a reason or the file could not be written
static void CLD_RecordClose (const char *why)
{
	if (!cld_rec.file)
		return;
	if (why)
		Com_Printf ("KPNP: the recording ended: %s\n", why);
	if (fclose (cld_rec.file) && !why)
		Com_Printf ("KPNP: the recording ended: the file could not be written\n");
	KPLOG (LA_CLIENT, LL_INFO, "demo.record", "file=%s seconds=%.1f server_frames=%d bytes=%llu map=%s",
		KPLog_Q (cld_rec.name), KPLog_Time () - cld_rec.t0, cld_rec.snapshots, (unsigned long long)cld_rec.bytes,
		KPLog_Q (cl.configstrings[CS_MODELS+1]));
	free (cld_rec.buf);
	memset (&cld_rec, 0, sizeof(cld_rec));
}

qboolean CLD_Recording (void)
{
	return cld_rec.file != NULL;
}

void CLD_RecordSnapshot (void)
{
	if (cld_rec.file)
		cld_rec.snapshots++;
}

static kpnp_result CLD_Take (kpnp_client *client, size_t *len)
{
	kpnp_mspan	buf;

	*len = 0;
	buf.p = cld_rec.buf;
	buf.n = cld_rec.size;
	return kpnp_client_demo_take (client, buf, len);
}

// gives the recording up (no memory, a failed write): the library's recorder is stopped and what it still holds is
// dropped, so that the connection can record again (but for a record the buffer could not grow to hold: the library
// keeps it, and a new recording on this connection does not start)
static void CLD_RecordGiveUp (kpnp_client *client, const char *why)
{
	size_t	len;

	kpnp_client_demo_stop (client);
	while (CLD_Take (client, &len) == KPNP_OK && len)
		;
	CLD_RecordClose (why);
}

// writes what the library has recorded
void CLD_RecordTake (kpnp_client *client)
{
	size_t		len;
	kpnp_result	r;

	while (cld_rec.file)
	{
		r = CLD_Take (client, &len);
		if (r == KPNP_E_BUFFER)
		{
			if (!CLD_Grow (len))
				CLD_RecordGiveUp (client, "no memory for it");
		}
		else if (r == KPNP_E_NOMEM)
			CLD_RecordClose ("it used up the library's room for it");
		else if (r != KPNP_OK || !len)
			return;
		else if (fwrite (cld_rec.buf, 1, len, cld_rec.file) != len)
			CLD_RecordGiveUp (client, "the file could not be written");
		else
			cld_rec.bytes += len;
	}
}

qboolean CLD_RecordStart (kpnp_client *client, const char *path, kpnp_time_us now)
{
	FILE		*f;
	byte		*buf = malloc (CLD_TAKE_SIZE);
	kpnp_result	r;

	if (!buf)
	{
		Com_Printf ("KPNP: the recording could not start: no memory for it\n");
		return false;
	}
	FS_CreatePath ((char *)path);
	f = FS_fopen (path, "wb");
	if (!f)
	{
		free (buf);
		Com_Printf ("KPNP: %s could not be opened for writing\n", path);
		return false;
	}
	r = kpnp_client_demo_start (client, 0, now);
	if (r != KPNP_OK)
	{
		free (buf);
		fclose (f);
		FS_remove (path);
		Com_Printf ("KPNP: the recording could not start (%d)\n", (int)r);
		return false;
	}
	memset (&cld_rec, 0, sizeof(cld_rec));
	cld_rec.file = f;
	cld_rec.buf = buf;
	cld_rec.size = CLD_TAKE_SIZE;
	Com_sprintf (cld_rec.name, sizeof(cld_rec.name), "%s", path);
	cld_rec.t0 = KPLog_Time ();
	CLD_RecordTake (client);	// the signature and what the level has declared so far
	return cld_rec.file != NULL;		// (false when that take gave the recording up)
}

void CLD_RecordStop (kpnp_client *client)
{
	kpnp_client_demo_stop (client);
	CLD_RecordTake (client);
	CLD_RecordClose (NULL);
}

void CLD_RecordEnd (kpnp_client *client)
{
	if (client)
		CLD_RecordTake (client);
	CLD_RecordClose (NULL);
}

/*
==============================================================================

PLAYING

The file is read in pieces and fed to the player; its events come out at the pace of their records' times.

==============================================================================
*/

#define	CLD_PIECE		(16 * 1024)		// the bytes of a demo read at a time
#define	CLD_GAP_MAX		5000			// the longest gap (ms) between two records that play is held for

static struct
{
	qboolean			on;
	FILE				*file;
	char				name[MAX_OSPATH];
	long				remaining;		// the file's bytes not yet read (a file in a pack is read to its length)
	long				length;
	byte				piece[CLD_PIECE];	// the bytes read and not yet taken by the player: [used, len)
	size_t				len, used;
	qboolean			finished;		// the file's end has been given to the player
	kpnp_client_event	held;			// the next event, taken from the player and not yet given
	qboolean			have;
	uint64_t			due;			// the held event's time, less the gaps cut
	uint64_t			last;			// the time of the last event taken
	uint64_t			cut;			// the time cut from gaps longer than CLD_GAP_MAX
	uint64_t			clock;			// the demo's time reached, in microseconds
	uint64_t			time;			// the time of the last event given
	float				speed;
	qboolean			step;			// the next snapshot, then stopped
	qboolean			free;			// events are given regardless of the clock, up to a snapshot
	int					snapshots;
	int					frame;			// the frame the clock last moved in
	double				t0;
} cld_play;

#define	CLD_GAP_US		(CLD_GAP_MAX * 1000ULL)

qboolean CLD_PlayStart (const char *path)
{
	FILE	*f;
	long	length;

	memset (&cld_play, 0, sizeof(cld_play));
	if (!strncmp (path, "demos/", 6))
		length = FS_FOpenFile ((char *)path, &f, 1);
	else
	{
		f = FS_fopen (path, "rb");
		length = f ? FS_filelength (f) : -1;
	}
	if (!f || length < 0)
	{
		if (f)
			fclose (f);
		Com_Printf ("%s could not be read\n", path);
		return false;
	}
	cld_play.on = true;
	cld_play.file = f;
	cld_play.length = cld_play.remaining = length;
	cld_play.speed = 1;
	cld_play.frame = -1;
	cld_play.t0 = KPLog_Time ();
	Com_sprintf (cld_play.name, sizeof(cld_play.name), "%s", path);
	return true;
}

// gives the player the next bytes: false when it has none to take
static qboolean CLD_Feed (kpnp_demo_player *p)
{
	size_t		taken = 0, want;

	if (cld_play.finished)
		return false;
	if (cld_play.used == cld_play.len)
	{
		want = cld_play.remaining < (long)sizeof(cld_play.piece) ? (size_t)cld_play.remaining : sizeof(cld_play.piece);
		cld_play.len = want ? fread (cld_play.piece, 1, want, cld_play.file) : 0;
		cld_play.used = 0;
		cld_play.remaining -= (long)cld_play.len;
		if (!cld_play.len)
		{
			cld_play.finished = true;
			return kpnp_demo_player_finish (p) == KPNP_OK;
		}
	}
	// what the player refuses it takes none of, and says why in its CLOSED event; a player that takes nothing has
	// nothing new to give
	(void)kpnp_demo_player_feed (p, kpnp_span_of (cld_play.piece + cld_play.used, cld_play.len - cld_play.used), &taken);
	cld_play.used += taken;
	return taken > 0;
}

// the time of the held event as paced: a gap longer than CLD_GAP_MAX counts as that long
static void CLD_Pace (void)
{
	uint64_t	t = cld_play.held.demo_time.v;

	if (t < cld_play.last)
		t = cld_play.last;
	if (t - cld_play.last > CLD_GAP_US)
		cld_play.cut += t - cld_play.last - CLD_GAP_US;
	cld_play.last = t;
	cld_play.due = t - cld_play.cut;
}

// takes the next event from the player into cld_play.held; false: it has none until it is fed more
static qboolean CLD_Pull (kpnp_demo_player *p)
{
	int		dry = 0;	// feeds that gave the player nothing more

	for (;;)
	{
		memset (&cld_play.held, 0, sizeof(cld_play.held));
		cld_play.held.size = sizeof(cld_play.held);
		if (kpnp_demo_player_next_event (p, &cld_play.held) == KPNP_OK)
		{
			cld_play.have = true;
			CLD_Pace ();
			return true;
		}
		if (!CLD_Feed (p) && dry++)
			return false;
	}
}

qboolean CLD_PlayNext (kpnp_demo_player *p, kpnp_client_event *ev)
{
	if (!cld_play.have && !CLD_Pull (p))
		return false;
	if (!cld_play.free && (cld_play.speed <= 0 || cld_play.due > cld_play.clock))
		return false;
	*ev = cld_play.held;
	cld_play.have = false;
	cld_play.time = cld_play.held.demo_time.v;
	if (cld_play.due > cld_play.clock)
		cld_play.clock = cld_play.due;
	if (ev->kind == KPNP_CEV_SNAPSHOT)
	{
		cld_play.snapshots++;
		cld_play.free = false;
		if (cld_play.step)
		{
			cld_play.step = false;
			cld_play.speed = 0;
		}
	}
	return true;
}

void CLD_PlayFrame (void)
{
	double	ms;

	if (cld_play.frame == cls.framecount)
		return;
	cld_play.frame = cls.framecount;
	if (cld_play.step || cl_timedemo->value)
		cld_play.free = true;
	else if (cld_play.speed > 0)
	{
		// the frame's time is the speed's already; with a fixed frame time it is that, times the speed
		ms = fixedtime->value ? fixedtime->value * cld_play.speed : cls.frametime * 1000.0;
		if (ms > 0)		// (a frame moves the clock by a gap's length at the most)
			cld_play.clock += (uint64_t)((ms < CLD_GAP_MAX ? ms : CLD_GAP_MAX) * 1000.0);
	}
}

void CLD_PlaySetSpeed (float speed)
{
	cld_play.speed = speed < 0 ? 0 : speed > DEMO_SPEED_MAX ? DEMO_SPEED_MAX : speed;
	cld_play.step = false;
}

void CLD_PlayStep (void)
{
	cld_play.speed = 1;
	cld_play.step = true;
}

void CLD_PlayState (cl_kpnpplay_t *out)
{
	memset (out, 0, sizeof(*out));
	out->speed = 1;
	out->time_scale = 1;
	if (!cld_play.on)
		return;
	out->playing = true;
	out->stopped = cld_play.speed == 0 || cld_play.step;
	out->speed = cld_play.speed;
	out->time_scale = cl_timedemo->value ? 1 : cld_play.step ? DEMO_SPEED_MAX : cld_play.speed > 0 ? cld_play.speed : 1;
	out->snapshots = cld_play.snapshots;
	out->msec = cld_play.time / 1000 < INT_MAX ? (int)(cld_play.time / 1000) : INT_MAX;
	out->percent = cld_play.length > 0 ? (int)((cld_play.length - cld_play.remaining) * 100.0 / cld_play.length) : 0;
}

const char *CLD_PlayName (void)
{
	return cld_play.name;
}

void CLD_PlayEnd (const char *cause)
{
	if (!cld_play.on)
		return;
	KPLOG (LA_CLIENT, LL_INFO, "demo.play", "file=%s seconds=%.1f snapshots=%d cause=%s real_seconds=%.1f",
		KPLog_Q (cld_play.name), (double)cld_play.time / 1e6, cld_play.snapshots, cause,
		KPLog_Time () - cld_play.t0);
	if (cld_play.file)
		fclose (cld_play.file);
	memset (&cld_play, 0, sizeof(cld_play));
}
