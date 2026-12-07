/*
Copyright (C) 2026 The kp-engine contributors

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
 * kpperf.c: the perf area's window events (new in this engine, not in the original game).
 *
 * Every perf_window seconds (default 10) one wide event, perf.window, says how the frames of that window went: their count
 * and rate, the average and the 50th/95th/99th percentile and worst frame time, the frames over perf_hitch_ms, and where
 * the time of an average frame went (server, game, client, renderer). It is written when a window is over; a map load
 * starts a fresh one (its frames would be one long hitch). Collected only while something wants perf at info (the log
 * ring does by default: a crash report then has the recent windows); the cost is a few counter reads per frame.
 */
#include "qcommon.h"

#define PERF_MAX_SAMPLES	8192		// frame times kept per window for the percentiles (beyond that only sum and max)

int		perf_on;					// set each frame: perf windows are being collected
double	perf_game_s, perf_ref_s;	// this frame's game (ge->RunFrame) and renderer (SCR_UpdateScreen) seconds (sv_main.c, cl_main.c)

static cvar_t	*perf_window, *perf_hitch_ms;
static double	win_start, last_frame;
static double	sum_s, max_s, sv_s, game_s, cl_s, ref_s;
static int		frames, hitches, nsamples;
static float	samples[PERF_MAX_SAMPLES];

void Perf_Init (void)
{
	perf_window = Cvar_Get ("perf_window", "10", 0);
	perf_hitch_ms = Cvar_Get ("perf_hitch_ms", "50", 0);
}

// a fresh window (after a map load, or when collecting starts)
void Perf_Reset (void)
{
	win_start = last_frame = KPLog_Time ();
	sum_s = max_s = sv_s = game_s = cl_s = ref_s = 0;
	frames = hitches = nsamples = 0;
}

static int CompareFloats (const void *a, const void *b)
{
	float	x = *(const float *)a, y = *(const float *)b;

	return x < y ? -1 : x > y;
}

static float Percentile (int p)
{
	int	i = (nsamples - 1) * p / 100;

	return nsamples ? samples[i] : 0;
}

static void Perf_Report (double now)
{
	cvar_t	*mapname = Cvar_Get ("mapname", "", 0);
	double	secs = now - win_start;

	if (!frames || secs <= 0)
		return;
	qsort (samples, nsamples, sizeof(samples[0]), CompareFloats);
	KPLOG (LA_PERF, LL_INFO, "perf.window", "seconds=%.1f frames=%d fps=%.1f frame_ms=%.2f p50_ms=%.2f p95_ms=%.2f p99_ms=%.2f max_ms=%.2f"
		" hitches=%d hitch_ms=%d sv_ms=%.2f game_ms=%.2f cl_ms=%.2f ref_ms=%.2f map=%s",
		secs, frames, frames / secs, sum_s * 1000.0 / frames, Percentile (50), Percentile (95), Percentile (99), max_s * 1000.0,
		hitches, (int)perf_hitch_ms->value, (sv_s - game_s) * 1000.0 / frames, game_s * 1000.0 / frames, (cl_s - ref_s) * 1000.0 / frames,
		ref_s * 1000.0 / frames, KPLog_Q (mapname->string[0] ? mapname->string : "-"));
}

// start of a host frame: the previous frame's time goes into the window; a window that is over is reported
void Perf_FrameStart (void)
{
	double	now, dt;
	int		was = perf_on;

	perf_on = perf_window && perf_window->value > 0 && KPLOG_ON (LA_PERF, LL_INFO);
	if (!perf_on)
		return;
	now = KPLog_Time ();
	if (!was)
	{
		Perf_Reset ();
		return;
	}
	dt = now - last_frame;
	last_frame = now;
	frames++;
	sum_s += dt;
	if (dt > max_s)
		max_s = dt;
	if (dt * 1000.0 >= perf_hitch_ms->value)
		hitches++;
	if (nsamples < PERF_MAX_SAMPLES)
		samples[nsamples++] = (float)(dt * 1000.0);
	if (now - win_start >= perf_window->value)
	{
		Perf_Report (now);
		Perf_Reset ();
	}
}

// the server's and the client's parts of this frame (Qcommon_Frame), with the game's and the renderer's shares
void Perf_FrameParts (double sv, double cl)
{
	if (!perf_on)
		return;
	sv_s += sv;
	cl_s += cl;
	game_s += perf_game_s;
	ref_s += perf_ref_s;
	perf_game_s = perf_ref_s = 0;
}
