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
 * cl_modview.h: the scene's side of a movement module's presentation (cl_present.h): the mode's chase camera, its
 * field of view and its effects. The camera's motion is cl_camcore.c's; this is the shell around it, which evaluates
 * the module's curves at the frame's signals and traces the camera's eye against the map.
 *
 * client.h and cl_present.h come first: this header needs their types.
 */
#ifndef CL_MODVIEW_H
#define CL_MODVIEW_H

// the module's chase camera of p's mode: sets cl.refdef's view origin and angles, and cl.v_forward, v_right and v_up,
// from the view origin CL_CalcViewValues set (ps: the frame's player), and traces the aim line CL_ModuleAimMark marks.
// false (nothing set) when the mode has no camera or a signal its camera reads cannot be read this frame
qboolean	CL_ModuleChase (const clpresent_t *p, const player_state_t *ps);

// fov plus the degrees p's mode adds (kpm_present_t.fov), kept within what the renderer draws; fov unchanged when the
// mode adds none
float		CL_ModuleFov (const clpresent_t *p, float fov);

// once a frame, from CL_AddEntities: emits the effects of the frame's presentation p about the player's drawn origin.
// What an effect is due beyond its whole puffs counts in the next frame. A p with no effects (all 0 while no module
// presents) lets that go
void		CL_ModuleEffects (const clpresent_t *p, const vec3_t origin);

// when the level's state is cleared (CL_ClearState): the camera starts afresh and what the effects are due is let go
void		CL_ModuleViewClear (void);

// sets cl.aim, the crosshair's place while the module's chase camera draws (marked false otherwise). V_RenderView
// calls it after V_AdjustFov when it rebuilds the view; a paused frame keeps the last one, as it keeps the view
void		CL_ModuleAimMark (void);

#endif
