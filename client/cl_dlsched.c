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
 * cl_dlsched.c: download scheduling (see cl_dlsched.h).
 */
#include <string.h>
#include <stdio.h>
#include "../qcommon/q_platform.h"
#include "cl_dlsched.h"

int DLS_Window (int max_rate)
{
	int		w;

	if (max_rate <= 0)
		return DLS_MAX_WINDOW;
	w = max_rate / (4 * DLS_CHUNK);
	if (w < DLS_MIN_WINDOW)
		w = DLS_MIN_WINDOW;
	if (w > DLS_MAX_WINDOW)
		w = DLS_MAX_WINDOW;
	return w;
}

int DLS_StockWindow (float rate)
{
	return (int)(rate * 0.00125f) + 2;
}

int DLS_FindFreeSlot (int nblocks, const char *got, const int *reqtime, int now, int window, int timeout_ms)
{
	int		i, inflight = 0, last = 0;

	for (i = 0; i < nblocks; i++)
		if (!got[i] && reqtime[i] && reqtime[i] > now - timeout_ms)
			inflight++;
	if (inflight >= window)
		return -1;
	for (i = 0; i < nblocks; i++)
	{
		if (i == nblocks - 1 && last)
			return -1;
		if (!got[i])
		{
			if (i < nblocks - 1)
				last = 1;
			if (!reqtime[i] || reqtime[i] <= now - timeout_ms)
				return i;
		}
	}
	return last ? -1 : -2;
}

void DLS_BucketInit (dls_bucket_t *b, int rate, int now)
{
	b->rate = rate < 0 ? 0 : rate;
	b->last = now;
	b->tokens = b->rate / 4.0;
	if (b->tokens < 4096)
		b->tokens = 4096;
}

void DLS_BucketSetRate (dls_bucket_t *b, int rate, int now)
{
	if (rate < 0)
		rate = 0;
	if (rate == b->rate)
		return;
	DLS_BucketInit (b, rate, now);
}

int DLS_BucketTake (dls_bucket_t *b, int now, int bytes)
{
	double	cap;

	if (b->rate <= 0)
		return 1;
	if (now > b->last)
	{
		b->tokens += (now - b->last) * (b->rate / 1000.0);
		b->last = now;
	}
	else if (now < b->last)
		b->last = now;
	cap = b->rate / 4.0;
	if (cap < 4096)
		cap = 4096;
	if (b->tokens > cap)
		b->tokens = cap;
	if (b->tokens < bytes)
		return 0;
	b->tokens -= bytes;
	return 1;
}

void DLS_CtlInit (dls_ctl_t *c, int now)
{
	memset (c, 0, sizeof(*c));
	c->rate = DLS_START_KB;
	c->server_cap = DLS_SERVER_CAP_KB;
	c->phase = -1;
	c->last = now;
}

float DLS_CtlRate (dls_ctl_t *c)
{
	if (c->user_cap > 0 && c->rate > c->user_cap)
		c->rate = (float)c->user_cap;
	if (c->server_cap > 0 && c->rate > c->server_cap)
		c->rate = (float)c->server_cap;
	if (c->rate < 1)
		c->rate = 1;
	return c->rate;
}

int DLS_CtlDue (dls_ctl_t *c, int now)
{
	double	interval = 4000.0 / DLS_CtlRate (c);

	if (now > c->last)
		c->acc += now - c->last;
	c->last = now;
	if (c->acc < interval)
		return 0;
	c->acc -= interval;
	if (c->acc > interval)
		c->acc = interval;		// no bursts after a pause
	return 1;
}

int DLS_CtlWindow (dls_ctl_t *c, int xdl)
{
	int		w = (int)(DLS_CtlRate (c) * (xdl ? 0.75f : 1.0f));

	return w < 1 ? 1 : w;
}

int DLS_CtlTimeout (const dls_ctl_t *c)
{
	return c->rtt > 0 ? c->rtt : DLS_FIRST_TIMEOUT_MS;
}

static void CtlGrow (dls_ctl_t *c)
{
	if (c->rate < 400)
		c->rate += 10;
	else
		c->rate *= 1.025f;
}

void DLS_CtlCount (dls_ctl_t *c, int requested, int resent, int window)
{
	float	loss, cut;

	c->sent += requested;
	c->resent += resent;
	if (!(c->sent > window || (c->resent >= 20 && c->resent > c->sent / 10)))
		return;
	loss = c->sent ? (float)c->resent / c->sent : 1.0f;
	if (loss >= 0.1f)
	{
		cut = c->phase > 0 ? 0.1f : 0.2f;
		if (loss < cut)
			cut = loss;
		c->rate *= 1.0f - cut;
		if (c->rate < DLS_MIN_KB)
			c->rate = DLS_MIN_KB;
		c->phase = 0;
	}
	else if (loss >= 0.05f)
		CtlGrow (c);
	else if (c->phase < 0 || ++c->phase >= 5)
		c->rate *= 1.5f;
	else
		CtlGrow (c);
	DLS_CtlRate (c);			// held to the caps
	c->sent = c->resent = 0;
}

int DLS_PickChunks (int n, const char *got, int *reqtime, int now, int timeout_ms, int window, int maxpick, int lastok, int *out, int *resent)
{
	int		i, picks = 0, inflight = 0;

	*resent = 0;
	for (i = 0; i < n && picks < maxpick; i++)
	{
		if (got[i])
			continue;
		if (reqtime[i] && now - reqtime[i] < timeout_ms)
		{
			if (++inflight > window)
				break;
			continue;
		}
		if (i == n - 1 && inflight && !lastok)
			break;
		if (reqtime[i])
			(*resent)++;
		reqtime[i] = now ? now : 1;
		out[picks++] = i;
		if (++inflight > window)
			break;
	}
	return picks;
}

int DLS_ClampPps (float v)
{
	if (v <= 0)
		return DLS_DEFAULT_PPS;
	if (v < DLS_MIN_PPS)
		return DLS_MIN_PPS;
	if (v > DLS_MAX_PPS)
		return DLS_MAX_PPS;
	return (int)v;
}

int DLS_PacketDue (int now, int last_sent, int pps)
{
	return now - last_sent >= (1000 + pps - 1) / pps;
}

int DLS_IsPakName (const char *name)
{
	int		n = (int)strlen (name);

	return n > 4 && !_stricmp (name + n - 4, ".pak");
}

int DLS_RootOnly (const char *name)
{
	return name[0] && !strchr (name, '/') && !strchr (name, '\\');
}

int DLS_CollectPaks (const char strs[][64], int n, char out[][64], int maxout)
{
	int		i, k, o = 0;

	for (i = 0; i < n && o < maxout; i++)
	{
		if (!strs[i][0] || !DLS_IsPakName (strs[i]))
			continue;
		for (k = 0; k < o; k++)
			if (!_stricmp (out[k], strs[i]))
				break;
		if (k < o)
			continue;
		strncpy (out[o], strs[i], 63);
		out[o][63] = 0;
		o++;
	}
	return o;
}

int DLS_BackupName (char *out, int outsize, const char *path, dls_exists_t exists, void *ctx)
{
	int		i;

	_snprintf (out, outsize, "%s.bak", path);
	out[outsize - 1] = 0;
	if (!exists (ctx, out))
		return 1;
	for (i = 1; i < 100; i++)
	{
		_snprintf (out, outsize, "%s.bak%d", path, i);
		out[outsize - 1] = 0;
		if (!exists (ctx, out))
			return 1;
	}
	return 0;
}
