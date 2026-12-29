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
// the null renderer's animation declarations: a model's X.frames read through the renderer's ref_gl/gl_rmanim.c and the
// parser it calls (qcommon/kpframes.c), linked beside this file, on a model of no data. Compiled with the renderer's headers:
// gl_rmanim.c reads its files through ri, a copy of the null renderer's imports.
#include "../../ref_gl/gl_local.h"
#include "../../ref_gl/gl_rmodel.h"
#include "nullanim.h"

refimport_t	ri;

void NullAnim_Init (const refimport_t *imports)
{
	ri = *imports;
}

const ranim_def_t *NullAnim_Read (const char *model)
{
	static rm_frame_t	frames[RANIM_MAX_FRAMES];	// no data: the frames have no names, and every event position fits
	rmodel_t			rm;
	char				msg[160];

	memset (&rm, 0, sizeof(rm));
	rm.num_frames = RANIM_MAX_FRAMES;
	rm.frames = frames;
	if (RM_AnimAttach (&rm, model, msg, sizeof(msg)) <= 0)
		return NULL;
	if (RANIM_POSES (rm.anim))
	{
		// states, blends or layers would have the client make pose requests, which no scene asserts: the models of the
		// other scenes and of the retail demos keep no declaration
		RM_AnimFree (&rm);
		return NULL;
	}
	return rm.anim;
}
