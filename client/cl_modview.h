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
 * cl_modview.h: the scene's side of a movement module's presentation (cl_present.h): the mode's chase camera, its field
 * of view and its smoke. The camera's motion is cl_camcore.c's; this is the shell around it, which reads the frame and
 * traces the camera's eye against the map.
 *
 * client.h and cl_present.h come first: this header needs their types.
 */
#ifndef CL_MODVIEW_H
#define CL_MODVIEW_H

// the chase camera of a mode whose presentation has KPM_PRESENT_CAMERA in p->on: sets cl.refdef's view origin and
// angles, and cl.v_forward, v_right and v_up, from the view origin CL_CalcViewValues set (ps: the frame's player)
void	CL_ModuleChase (const clpresent_t *p, const player_state_t *ps);

// the field of view fov with the mode's own added (KPM_PRESENT_FOV, KPM_PRESENT_FOV_WORD), held below the renderer's
// limit; fov as it is without them
float	CL_ModuleFov (const clpresent_t *p, float fov);

// once a frame, from CL_AddEntities after the view is set: the smoke of the frame's presentation p (KPM_PRESENT_SMOKE)
void	CL_ModuleEffects (const clpresent_t *p);

// from V_RenderView when it rebuilds the view, after V_AdjustFov: cl.aim (the crosshair's place while the module's
// chase camera draws; marked false otherwise). A paused frame keeps the last one, as it keeps the view.
void	CL_ModuleAimMark (void);

#endif
