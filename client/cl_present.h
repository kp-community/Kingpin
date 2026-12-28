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
 * module it predicts with (qcommon/kpmovecode.h: the view rules and the presentation).
 *
 * CL_ModulePresent is the one query: the scene (the player's model, the chase camera, the field of view, the smoke) and
 * the sound (the voices) read the frame's presentation from it, and neither calls the other. It is true only while the
 * module's step is predicted: cl_predict on, the level's module selected (or the local server's), PMF_NO_PREDICTION
 * clear, not a demo. The signals come from the local words of the last prediction run's last step (cl.predlocal), read
 * only while that step's movement type is the frame's, and each is checked against its range (kpmovecode.h's
 * KPM_PRESENT_MAX_* and MIN_*): a word that is not a number in its range turns its effect off for the frame (on without
 * its flag), never anything worse.
 *
 * The predicted stat (CL_PresentStat) takes the place of one stat in every layout read; the engine itself reads stat 15
 * (STAT_FLASHES) nowhere, so that stat is free for a game's predicted meter.
 *
 * client.h comes first: this header needs its types.
 */
#ifndef CL_PRESENT_H
#define CL_PRESENT_H

#include "../qcommon/kpmovecode.h"

#define CL_STAT_FIRST	8		// the first stat a layout's pic draws (SCR_ExecuteLayoutString)

// one voice this frame
typedef struct
{
	int		sound;		// an index of the level's sound table, 0 silent (checked where it is played)
	float	pitch;		// the rate it plays at, 1 as recorded
	float	volume;		// 0 to 1
} clvoice_t;

// the frame's presentation of the client's own player
typedef struct
{
	int					view;			// the view rules this frame (KPM_VIEW_*)
	float				heading;		// degrees, with KPM_VIEW_CHASE_HEADING
	const kpm_present_t	*rules;			// the mode's presentation, valid within the frame; NULL: none
	int					on;				// rules->flags less the stat and the effects that are off this frame
	vec3_t				velocity;		// units a second
	float				yaw_rate, shake, fov, slip;	// the signals, each in its range when its flag is in on
	int					contact;		// the wheels that touch, bits below rules->num_wheels
	clvoice_t			voice[KPM_MAX_VOICES];
	int					voice_entity;	// the entity whose loop sound is one of the voices; 0: none
} clpresent_t;

// whether the client's own player is presented by a module's rules this frame (see above); p gets them, all 0 and NULL
// when false
qboolean	CL_ModulePresent (clpresent_t *p);

// the frame's predicted stat of the client's own player into *stat (reads cl, writes nothing else); once a frame,
// after the prediction run
void		CL_PresentStatFrame (clpredstat_t *stat);

// whether the layout's read of stat index takes the predicted value this frame (*value gets it); else *value unchanged
qboolean	CL_PresentStat (int index, int *value);

#endif
