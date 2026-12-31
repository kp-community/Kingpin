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
 * snd_hold.h: the held voices' arithmetic and rule, with no engine state, for snd_setplay.c and its unit test.
 *
 * S_HoldAction says what a held slot does at an update, from four facts about it; S_HoldLoop gives the sample a held
 * voice loops back to; S_HoldPhase gives the position a new sound starts at when a held voice changes its sound: the
 * same share of its loop as the old one had reached, in 32.32 fixed point, by integer arithmetic only. Its fpos lies below
 * length << 32 (a held voice's position always does), so the result lies inside [to_loop << 32, to_length << 32) and no
 * product reaches 2^63 for any sound below 2^31 samples.
 *
 * q_shared.h comes first: this header needs its types.
 */
#ifndef KP_SND_HOLD_H
#define KP_SND_HOLD_H

typedef enum
{
	HOLD_NONE,		// nothing plays and nothing starts
	HOLD_KEEP,		// the held voice plays on at the frame's pitch and gain
	HOLD_START,		// a new voice starts from the sound's start
	HOLD_SWAP,		// the held voice fades and a new one starts at its share of the loop (S_HoldPhase)
	HOLD_WAIT,		// one of the slot's voices still fades: the held one (if any) plays on unchanged
	HOLD_RELEASE	// the held voice fades
} holdaction_t;

// what a slot does this update: held, a voice holds it; same, that voice plays the asked sound; fading, one of its
// voices fades; wanted, a sound with a pitch and a gain in range is asked
holdaction_t		S_HoldAction (qboolean held, qboolean same, qboolean fading, qboolean wanted);
// the sample a held voice of a sound of length samples loops back to: loopstart when it lies inside the sound, else 0
int					S_HoldLoop (int loopstart, int length);
// the 32.32 position at the same share of a loop of to_length samples from to_loop as fpos has of length from loop
// (to_loop's own start when fpos lies before loop); loop below length and to_loop below to_length
unsigned long long	S_HoldPhase (unsigned long long fpos, int loop, int length, int to_loop, int to_length);
// the 32.32 position at place, a 0.32 share of the loop from loop to length samples (loop below length)
unsigned long long	S_HoldPlace (unsigned place, int loop, int length);

#endif
