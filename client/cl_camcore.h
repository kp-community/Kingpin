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
 * module's, copied in by the shell; a speed pair (a[0], a[1]) is blended by the speed between speed[0] and speed[1]
 * (a pair whose ends are equal steps at speed[0]).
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
 * q_shared.h comes first: this header needs its types.
 */
#ifndef KP_CL_CAMCORE_H
#define KP_CL_CAMCORE_H

#define CAM_FOV			1			// the speed pair of the field of view is applied
#define CAM_FOV_WORD	2			// the input's field-of-view word is applied
#define CAM_SHAKE		4			// the eye shakes
#define CAM_LOOK		8			// the yaw rate turns the camera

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

#endif
