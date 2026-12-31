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
 * cl_camcore.h: the chase camera as a function of its input, without the client around it.
 *
 * CL_CamStep moves a camera behind a vehicle: the yaw follows a direction between the heading and the direction of
 * travel, a critically damped spring carries the eye to the wanted point behind the pivot, and the roll, look and shake
 * are added on top. Its numbers (camrules_t) are the movement module's camera at this frame's signals, which the shell
 * evaluates (cl_modview.c).
 *
 * What the core may and may not do:
 *  - It has no engine state and calls no engine function: its state is a camstate_t the shell keeps from frame to
 *    frame (a zeroed one is fresh), its input a camin_t the shell fills, its output a camout_t. Everything a pointer
 *    names is borrowed for the call. It does not trace: the shell traces from the view origin to out->eye.
 *  - Angles are in degrees, lengths in world units, velocities in units per second, time in seconds.
 *  - The velocity is the vehicle's at the end of the frame. The core uses it only for the direction of travel and for
 *    the spring's velocity at a restart; how the pivot moved it takes from the pivot itself. So the pivot must be the
 *    same point every frame, and dt the time that point advanced by.
 *  - The followers (the yaw, the spring) are integrated over the frame, each at the mean of the last frame's rate and
 *    this one's, so the camera comes out the same, within a fraction of a unit, at any frame rate. A follower whose
 *    rate times dt is past CAM_SETTLED is at its target.
 *  - The shake stays within shake * motion on each axis. motion is held to 0..1 (not a number is 0).
 *  - The target is the view origin plus the camera's direction (its pitch and yaw) times 64.
 *  - The shell bounds what it passes: pivot, velocity, heading, pitch, roll and aim are finite, and the rules are finite
 *    numbers in the module's checked ranges (rates above 0). The core divides by nothing a rule can make zero, and no
 *    finite rule makes a value that is not a number.
 *
 * The aim (CAM_AIM): while the player aims, the yaw follows the aim's yaw (where shots go) at aim_rate instead of the
 * yaw it wants from the heading and the direction of travel; once the player has not aimed for recenter_wait seconds,
 * it follows that yaw again. The frame is split where the wait runs out and each part follows its own target, so the
 * turn is the same at any frame rate. The module's look (CAM_LOOK) is added only to the yaw from the heading; the pitch,
 * roll, shake and motion do not change the turn to the aim.
 *  - Aiming is any change of the player's look between steps (an exact compare, no threshold), or hold_aim. It is the
 *    look's change, not the aim's: a vehicle may turn the view, and so the aim, with its heading when no one touches
 *    the controls, while the look changes only by the player's input.
 *  - hold_aim is the shell's to set: it keeps the camera on the aim (the player's setting, or attack held).
 *  - A restart takes the look and the aim as they are and puts the yaw where it wants to be (on the aim with hold_aim).
 *    Without CAM_AIM the wait is held as run out, so turning CAM_AIM on during a ride does not jump to the aim.
 *
 * CL_CamProject answers where a point is on the screen, for a view given by its place, its angles (roll included), its
 * fields of view and its rectangle. Its caller keeps the fields of view above 0 and below 180 degrees and the
 * rectangle's width and height above 0.
 *
 * q_shared.h comes first: this header needs its types.
 */
#ifndef KP_CL_CAMCORE_H
#define KP_CL_CAMCORE_H

#define CAM_SHAKE		1			// the eye shakes
#define CAM_LOOK		2			// the look turns the camera
#define CAM_AIM			4			// the camera turns to the aim while the player aims

#define CAM_SETTLED		30			// a follower's rate times dt past this has reached its target (e^-30 is below a float's
									// precision)

// the module's camera at this frame's signals
typedef struct
{
	int		on;						// CAM_* bits
	float	distance;				// behind the view origin, units
	float	height;					// above the point behind it, units
	float	rotation_rate;			// the yaw's rate of following, per second
	float	position_rate;			// the spring's natural frequency, per second
	float	course;					// 0 to 1: how far the yaw goes from the heading toward the velocity's direction
	float	roll;					// the share of the vehicle's roll the camera takes
	float	look;					// degrees added to the yaw (CAM_LOOK)
	float	shake;					// the shake's amplitude, units (CAM_SHAKE)
	float	shake_hz;				// the shake's base frequency (CAM_SHAKE)
	float	aim_rate;				// the rate the yaw turns to the aim, per second (CAM_AIM)
	float	recenter_wait;			// seconds without aiming before the yaw turns back from the aim (CAM_AIM)
} camrules_t;

// the camera between frames; the shell keeps one and a zeroed one is fresh
typedef struct
{
	qboolean	valid;				// false: the next step restarts the camera (a zeroed state is a fresh one)
	vec3_t		pos, vel;			// the spring's position and velocity
	float		yaw;				// degrees, -180 to 180
	float		phase[6];			// the shake's phases, turns, 0 to 1
	int			pm_type;			// the movement type of the last step
	vec3_t		pivot, want;		// the last step's pivot and wanted point
	float		target;				// the last step's target yaw, degrees
	float		rotation_rate;		// the last step's rates
	float		position_rate;
	float		look[2];			// the player's look (yaw, pitch) at the last step, degrees
	float		aim;				// the aim's yaw at the last step, degrees
	float		idle;				// seconds since the player last aimed, at most the rules' recenter_wait (held there
								// without CAM_AIM)
} camstate_t;

typedef struct
{
	const camrules_t	*rules;
	int			pm_type;
	vec3_t		pivot, velocity;	// the pivot (the view origin) and the vehicle's velocity
	float		heading, pitch, roll;	// degrees
	float		motion;				// 0 to 1: scales roll, look and shake
	float		dt;					// seconds since the last step
	qboolean	teleport;			// the view jumped: restart
	float		aim;				// the aim's yaw (where shots go: the predicted view's), degrees
	float		look[2];			// the player's own look (yaw, pitch), degrees: any change between steps is aiming
	qboolean	hold_aim;			// the camera stays on the aim (with CAM_AIM)
} camin_t;

typedef struct
{
	vec3_t	eye;					// the camera's position, before the shell's trace
	vec3_t	target;					// the point to look at: the view origin plus the camera's direction times 64
	float	roll;					// degrees
} camout_t;

// Moves the camera by in->dt and writes the output. The state restarts (the spring at the wanted point, at the
// vehicle's velocity, the shake at phase 0) when it is not valid, dt is below 0 or above 1 (or not a number), the
// movement type changed or in->teleport is set. A dt of 0 moves nothing.
void	CL_CamStep (camstate_t *s, const camin_t *in, camout_t *out);

// value times motion, with motion held to 0..1 (not a number is 0); scales a module's added field of view
float	CL_CamScale (float value, float motion);

typedef struct
{
	vec3_t	origin, angles;			// the view's place and angles (degrees, roll included)
	float	fov_x, fov_y;			// degrees, each above 0 and below 180
	float	x, y, width, height;	// the view's rectangle on the screen, pixels; width and height above 0
} camview_t;

// where point is on the screen, in pixels: false when it is less than 1 unit in front of the view or outside its
// rectangle (edges included)
qboolean	CL_CamProject (const camview_t *view, const vec3_t point, float screen[2]);

#endif
