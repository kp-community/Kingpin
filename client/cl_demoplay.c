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
// cl_demoplay.c -- the player's control of a demo while it plays

#include "client.h"

/*
While a demo plays (as in MonkeyHarris's community patch) the mouse wheel controls it, instead of the key bindings:

  wheel up / down      twice / half the speed (up to 16 times); below normal speed, half a step slower or faster;
                       from stopped, a notch down goes back one second of the demo (and stops there)
  Ctrl + wheel up      plays one frame and stops
  Ctrl + wheel down    goes back one frame
  Shift + going back   plays the demo again from its start

A protocol 32 demo is played by the server (sv_demo.c: it reads a recorded message per server frame, or none while stopped),
a KPNP demo by the client (cl_kpnpdemo.c), which cannot go back in it. Here the wheel is turned into speeds, and going back
is done by having the server read the file again up to the earlier frame while the client takes each message in, without a
sound, a picture, a console line or a stuffed command.
*/

#define DEMO_WHEEL_GAP		200		// ms between a change of speed and a notch that goes back

static qboolean	wheel_pending;		// a notch not yet taken (a later one replaces it)
static int		wheel_dir;			// 1 up, -1 down
static qboolean	wheel_shift, wheel_ctrl;
static int		speed_time;			// when the speed was last changed
static int		rewind_line;		// con.current after the "rewind" line

/*
==================
CL_DemoWheel

A wheel notch in the game view while a demo plays
==================
*/
void CL_DemoWheel (int dir, qboolean shift, qboolean ctrl)
{
	wheel_pending = true;
	wheel_dir = dir;
	wheel_shift = shift;
	wheel_ctrl = ctrl;
}

// whether a KPNP demo plays; its play when it does
static qboolean CL_DemoKpnp (cl_kpnpplay_t *play)
{
	CL_KpnpPlayState (play);
	return play->playing;
}

// the controls: a KPNP demo's own, or the local server's for a protocol 32 demo
static void CL_DemoSetSpeed (float speed)
{
	cl_kpnpplay_t	play;

	if (CL_DemoKpnp (&play))
		CL_KpnpPlaySetSpeed (speed);
	else
		SV_DemoSetSpeed (speed);
}

static void CL_DemoStep (void)
{
	cl_kpnpplay_t	play;

	if (CL_DemoKpnp (&play))
		CL_KpnpPlayStep ();
	else
		SV_DemoStep ();
}

// the client takes in the messages of the demo up to the frame the server went back to
static void CL_DemoRewind (int back)
{
	int		target, frames;

	target = SV_DemoRewindStart (back);
	if (!target)
		return;

	S_StopAllSounds ();
	if (con.current != rewind_line)
	{
		Com_Printf ("--- rewind ---\n");
		rewind_line = con.current;
	}
	while (SV_DemoFrames () < target)
	{
		frames = SV_DemoFrames ();
		SV_SendClientMessages ();
		if (SV_DemoFrames () == frames)
			break;				// no message came
		CL_ReadPackets ();
	}
	SV_DemoRewindEnd ();

	// what the frames made (shots, sparks, the view's easing, messages on the screen) belongs to the time they were played at
	CL_ClearParticles ();
	CL_ClearDlights ();
	CL_ClearTEnts ();
	CL_CasingsRemove ();
	cls.epoch++;
	cl.force_refdef = true;	// a paused view is built again from the frame rewound to
	CL_FlamesClear ();
	CL_ViewEaseClear ();
	Con_ClearNotify ();
	SCR_ClearCenterString ();
}

// back one frame (one_frame) or a second (not for a KPNP demo)
static void CL_DemoBack (qboolean one_frame)
{
	cl_kpnpplay_t	play;

	if (CL_DemoKpnp (&play))
		CL_KpnpPlayBack ();
	else
		CL_DemoRewind (one_frame ? 1 : 1000 / SV_DemoFrameMsec ());
}

// plays the demo again from its start
static void CL_DemoRestart (void)
{
	cl_kpnpplay_t	play;

	if (CL_DemoKpnp (&play))
	{
		CL_KpnpPlayBack ();
		return;
	}
	SV_DemoRestart ();
	cls.state = ca_connected;
	SV_SendClientMessages ();
}

/*
==================
CL_DemoFrame

Once a frame: the last wheel notch
==================
*/
void CL_DemoFrame (void)
{
	float	speed, to;

	if (!wheel_pending)
		return;
	wheel_pending = false;
	if (!CL_DemoPlaying ())
		return;

	speed = CL_DemoSpeed ();
	if (wheel_ctrl)
	{
		if (wheel_dir > 0)
		{
			CL_DemoStep ();
			speed_time = curtime;
			return;
		}
		to = -1;
	}
	else if (speed >= 1)
		to = wheel_dir > 0 ? speed * 2 : speed / 2;
	else
		to = speed + wheel_dir * 0.5f;

	if (to >= 0)
	{
		CL_DemoSetSpeed (to);
		speed_time = curtime;
		return;
	}

	// back
	if (curtime - speed_time > DEMO_WHEEL_GAP)
	{
		if (wheel_shift)
		{
			CL_DemoRestart ();
			return;
		}
		CL_DemoBack (wheel_ctrl);
	}
	CL_DemoSetSpeed (0);
}

// the queries the client asks about demo play: a KPNP demo plays in the client, a protocol 32 demo on the local server

qboolean CL_DemoPlaying (void)
{
	cl_kpnpplay_t	play;

	return CL_DemoKpnp (&play) || SV_DemoPlaying ();
}

float CL_DemoSpeed (void)
{
	cl_kpnpplay_t	play;

	return CL_DemoKpnp (&play) ? play.speed : SV_DemoSpeed ();
}

qboolean CL_DemoStopped (void)
{
	cl_kpnpplay_t	play;

	return CL_DemoKpnp (&play) ? play.stopped : SV_DemoStopped ();
}

qboolean CL_DemoGoingBack (void)
{
	cl_kpnpplay_t	play;

	return !CL_DemoKpnp (&play) && SV_DemoRewinding ();		// (a KPNP demo does not go back)
}

int CL_DemoFrames (void)
{
	cl_kpnpplay_t	play;

	return CL_DemoKpnp (&play) ? play.snapshots : SV_DemoFrames ();
}

int CL_DemoSeconds (void)
{
	cl_kpnpplay_t	play;

	return CL_DemoKpnp (&play) ? play.msec / 1000 : SV_DemoFrames () * SV_DemoFrameMsec () / 1000;
}

int CL_DemoPercent (void)
{
	cl_kpnpplay_t	play;

	return CL_DemoKpnp (&play) ? play.percent : SV_DemoPercent ();
}

void CL_DemoSetFrameMsec (int msec)
{
	SV_DemoSetFrameMsec (msec);
}

void CL_DemoMark (int sequence)
{
	SV_DemoMark (sequence);
}

float CL_DemoTimeScale (void)
{
	cl_kpnpplay_t	play;

	return CL_DemoKpnp (&play) ? play.time_scale : SV_DemoTimeScale ();
}
