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
 * CL_CamStep moves a camera behind a vehicle: the yaw follows the course (where the vehicle goes) or the heading, a
 * critically damped spring carries the eye to the wanted point behind it, and the roll, look and shake are added on
 * top. CL_CamFov gives the field of view the camera adds to the view's own. The numbers (camrules_t) are the movement
 * module's, copied in by the shell and moved by the player's adjustment (CL_CamAdjust); a speed pair (a[0], a[1]) is
 * blended by the speed between speed[0] and speed[1] (a pair whose ends are equal steps at speed[0]).
 *
 * What the core may and may not do:
 *  - It has no engine state and calls no engine function: its state is a camstate_t the shell keeps from frame to
 *    frame (a zeroed one is fresh), its input a camin_t the shell fills, its output a camout_t. Everything a pointer
 *    names is borrowed for the call. It does not trace: the shell traces from the view origin to out->eye.
 *  - Angles are in degrees, lengths in world units, velocities in units per second, time in seconds.
 *  - The velocity is the vehicle's at the end of the frame. The core uses it for the speed (the pairs), the direction
 *    of the course and a restart's spring velocity only; the motion of the view origin it takes from the origin itself.
 *    So eye must be the same point every frame, and dt the time that point advanced by.
 *  - The followers (the yaw, the spring) are integrated over the frame, so the camera comes out the same, within a
 *    fraction of a unit, at any frame rate.
 *  - The shake stays within shake * motion on each axis. motion is held to 0..1 (not a number is 0).
 *  - The target is the view origin plus the camera's direction (its pitch and yaw) times 64.
 *  - The shell bounds what it passes: eye, velocity, heading, pitch and roll are finite, and the rules are the
 *    module's checked ones. The core divides by nothing a rule can make zero.
 *
 * The aim (CAM_AIM): while the player aims, the yaw follows the aim's yaw (where shots go) at aim_follow rather than
 * its course; once the player has not aimed for aim_hold seconds, it follows the course again at the follow pair. The
 * frame is split where the hold runs out, and each part follows its own ramp exactly, so the turn comes out the same at
 * any frame rate given the same input. The look into the turn (CAM_LOOK) is part of the course only; the pitch, roll,
 * shake and field of view do not change, and motion does not scale the turn to the aim (the player makes it).
 *  - Aiming is any change of the look between steps (an exact compare of either angle: there is no threshold), or
 *    hold_aim. The look's change is the signal, not the aim's: a vehicle may turn the view (and so the aim) with its
 *    heading when no one touches the controls, so a change of the aim would read every bend as aiming, while the look
 *    changes only by the player's input.
 *  - hold_aim is the shell's to set: it keeps the camera on the aim (the player's setting, or attack held).
 *  - A zeroed state is still a fresh one: a restart takes the look and the aim as they are (no false move), and puts
 *    the camera on the course (on the aim with hold_aim). Without CAM_AIM idle is held at aim_hold, so turning CAM_AIM
 *    on during a ride does not jump to the aim.
 *  - A look that is not a number compares unequal, so it reads as aiming and keeps the camera on the aim: harmless,
 *    since the aim is finite.
 *
 * CL_CamProject answers where a point is on the screen, for a view given by its place, its angles (roll included), its
 * fields of view and its rectangle. Its caller keeps the fields of view above 0 and below 180 degrees and the
 * rectangle's width and height above 0.
 *
 * q_shared.h comes first: this header needs its types.
 */
#ifndef KP_CL_CAMCORE_H
#define KP_CL_CAMCORE_H

#define CAM_FOV			1			// the speed pair of the field of view is applied
#define CAM_FOV_WORD	2			// the input's field-of-view word is applied
#define CAM_SHAKE		4			// the eye shakes
#define CAM_LOOK		8			// the yaw rate turns the camera
#define CAM_AIM			16			// the camera turns to the aim while the player aims

typedef struct
{
	int		on;						// CAM_* bits
	float	speed[2];				// units per second: where the pairs below start and finish blending
	float	distance[2];			// behind the view origin, units
	float	height[2];				// above the point behind it, units
	float	follow[2];				// the yaw's rate of following, per second
	float	spring[2];				// the spring's natural frequency, per second
	float	course;					// 0 to 1: how far the yaw goes from the heading toward the velocity's direction
	float	roll;					// the view roll's factor
	float	fov[2];					// added field of view, degrees (CAM_FOV)
	float	look;					// degrees of turn per unit of yaw rate (CAM_LOOK)
	float	shake_hz;				// the shake's base frequency (CAM_SHAKE)
	float	aim_hold;				// seconds the camera stays on the aim once the player stops aiming (CAM_AIM)
	float	aim_follow;				// the rate it turns to the aim, per second (CAM_AIM)
} camrules_t;

typedef struct
{
	qboolean	valid;				// false: the next step restarts the camera (a zeroed state is a fresh one)
	vec3_t		pos, vel;			// the spring's position and velocity
	float		yaw;				// degrees, -180 to 180
	float		phase[6];			// the shake's phases, radians, 0 to 2 pi
	int			pm_type;			// the movement type of the last step
	vec3_t		eye, want;			// the last step's view origin and wanted point
	float		target;				// the last step's target yaw, degrees
	float		blend;				// the last step's place between the speed pair's ends, 0 to 1
	float		look[2];			// the player's look (yaw, pitch) at the last step, degrees
	float		aim;				// the aim's yaw at the last step, degrees
	float		idle;				// seconds since the player last aimed, at most the rules' aim_hold (aim_hold without
								// CAM_AIM)
} camstate_t;

typedef struct
{
	const camrules_t	*rules;
	int			pm_type;
	vec3_t		eye, velocity;		// the view origin and the vehicle's velocity
	float		heading, pitch, roll;	// degrees
	float		yaw_rate, shake, fov_word;	// the look's input, the shake's amplitude in units, the field-of-view word
	float		motion;				// 0 to 1: scales roll, look, shake and both field-of-view terms
	float		dt;					// seconds since the last step
	qboolean	teleport;			// the view jumped: restart
	float		aim;				// the aim's yaw (where shots go: the predicted view's), degrees
	float		look[2];			// the player's own look (yaw, pitch), degrees: any change between steps is aiming
	qboolean	hold_aim;			// the camera stays on the aim (with CAM_AIM): cam_aim 2, or attack held
} camin_t;

typedef struct
{
	vec3_t	eye;					// the camera's position, before the shell's trace
	vec3_t	target;					// the point to look at: the view origin plus the camera's direction times 64
	float	roll;					// degrees
	float	fov;					// degrees to add to the view's field of view
} camout_t;

// Moves the camera by in->dt and writes the output. The state restarts (the spring at the wanted point, at the
// vehicle's velocity, the shake at phase 0) when it is not valid, dt is below 0 or above 1 (or not a number), the
// movement type changed or in->teleport is set. A dt of 0 moves nothing.
void	CL_CamStep (camstate_t *s, const camin_t *in, camout_t *out);

// The field of view the rules add at this speed, with the input's word, times motion
float	CL_CamFov (const camrules_t *rules, float speed, float fov_word, float motion);

// Moves the rules' camera by the player's adjustment: dist_add is added to both ends of distance[], height_add to
// both ends of height[]. A distance stops at 16 (or at its own value, when that is less) and at
// KPM_PRESENT_MAX_DISTANCE, a height within KPM_PRESENT_MAX_DISTANCE of 0. An add that is not finite counts as 0;
// with both adds 0 the rules are left as they are.
void	CL_CamAdjust (camrules_t *r, float dist_add, float height_add);

typedef struct
{
	vec3_t	origin, angles;			// the view's place and angles (degrees, roll included)
	float	fov_x, fov_y;			// degrees, each above 0 and below 180
	float	x, y, width, height;	// the view's rectangle on the screen, pixels; width and height above 0
} camview_t;

// where point is on the screen, in pixels: false when it is less than 1 unit in front of the view or outside its
// rectangle (edges included). The fields of view and the rectangle are the caller's to keep in range.
qboolean	CL_CamProject (const camview_t *view, const vec3_t point, float screen[2]);

#endif
