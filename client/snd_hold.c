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
// snd_hold.c: the held voices' arithmetic and rule (snd_hold.h)
#include "../game/q_shared.h"
#include "snd_hold.h"

holdaction_t S_HoldAction (qboolean held, qboolean same, qboolean fading, qboolean wanted)
{
	if (!wanted)
		return held ? HOLD_RELEASE : HOLD_NONE;
	if (held && same)
		return HOLD_KEEP;
	if (fading)
		return HOLD_WAIT;
	return held ? HOLD_SWAP : HOLD_START;
}

int S_HoldLoop (int loopstart, int length)
{
	return loopstart > 0 && loopstart < length ? loopstart : 0;
}

// share is a 0.32 fraction (floor division), so the start lies less than one step of it before the exact position;
// share * (to_length - to_loop) is below 2^63 for any sound below 2^31 samples
unsigned long long S_HoldPhase (unsigned long long fpos, int loop, int length, int to_loop, int to_length)
{
	unsigned long long	from = (unsigned long long)loop << 32;
	unsigned long long	share = 0;

	if (fpos >= from)
		share = (fpos - from) / (unsigned long long)(length - loop);
	return ((unsigned long long)to_loop << 32) + share * (unsigned long long)(to_length - to_loop);
}

unsigned long long S_HoldPlace (unsigned place, int loop, int length)
{
	return ((unsigned long long)loop << 32) + (unsigned long long)place * (unsigned long long)(length - loop);
}
