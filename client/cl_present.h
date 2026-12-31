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
 * cl_present.h: how the client presents its own player this frame while the player's movement type runs in a movement
 * module it predicts with (qcommon/kpmovecode.h's presentation).
 *
 * CL_ModulePresent is the one query: the scene (the player's model, the chase camera, the field of view, the effects)
 * and the sound (the layers) read the frame's presentation from it, and neither calls the other. It is true only while
 * the module's step is predicted: cl_predict on, the level's module selected (or the local server's), PMF_NO_PREDICTION
 * clear, not a demo. The entry and its tables were checked when the module was loaded; what is read each frame is a
 * signal (CL_PresentCurve), and a signal that cannot be read or is not finite turns off what reads it for the frame.
 *
 * client.h comes first: this header needs its types.
 */
#ifndef CL_PRESENT_H
#define CL_PRESENT_H

#include "../qcommon/movecode.h"

// the frame's presentation of the client's own player
typedef struct
{
	movecode_view_t		module;			// the mode's entry (module.present; NULL: none) and its signals' counts
	int					view;			// the entry's KPM_VIEW_* bits
	float				heading;		// the yaw the chase camera and the player's own model face, degrees:
										// vehicle_vec[1] with KPM_VIEW_HEADING, else the predicted view's yaw
	vec3_t				velocity;		// the player's predicted velocity, units a second
	const kpm_camera_t	*camera;		// the mode's camera; NULL: none
	const kpm_effect_t	*effects;		// the mode's effects, num_effects of them
	int					num_effects;
	const kpm_layer_t	*layers;		// the mode's layers, num_layers of them
	int					num_layers;
} clpresent_t;

// one effect of the frame's presentation, evaluated (CL_PresentEffect)
typedef struct
{
	int		effect;			// KPM_EFFECT_*
	vec3_t	point;			// forward, left and up of the body, units
	float	rate;			// emissions a second, from 0
} cleffect_t;

// one layer of the frame's presentation, evaluated (CL_PresentLayer)
typedef struct
{
	int		sound;			// an index of the level's sound table (checked where it is played)
	float	volume;			// volume times gain, 0 to 1
	float	pitch;			// the rate it plays at, 1 as recorded, above 0
	float	lowpass;		// a low-pass cut-off, hertz; 0: none
} cllayer_t;

// whether the client's own player is presented by a module this frame (see above); p gets the presentation, all 0
// and NULL when false
qboolean	CL_ModulePresent (clpresent_t *p);

// curve c of p's entry this frame into *value: fallback with no points, the point's y with one, else the curve at its
// signal. false, with *value fallback, when the signal cannot be read or is not finite
qboolean	CL_PresentCurve (const clpresent_t *p, const kpm_curve_t *c, float fallback, float *value);

// effect i of p's entry at this frame's signals into *out. false, with *out all 0, when its gate's bit is clear or a
// signal it reads cannot be read
qboolean	CL_PresentEffect (const clpresent_t *p, int i, cleffect_t *out);

// layer i of p's entry this frame into *out: false (out all 0) when it has no sound or a signal it reads cannot be read
qboolean	CL_PresentLayer (const clpresent_t *p, int i, cllayer_t *out);

// the entity whose loop sound p's layers play in its place, heard or not: the player's entity while it is in the frame
// and a layer's sound is KPM_SOUND_ENTITY; 0: none
int			CL_PresentLoopEntity (const clpresent_t *p);

// the value of the count points (x never falling) at x: the first y below the first x, the last y above the last x,
// on the straight line between two points in between, and at a shared x the later point's y; computed in double and
// held between the two points' y
float		CL_CurveAt (const kpm_point_t *points, int count, double x);

#endif
