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
 * header_alone_rlights.c: ref_gl/rlights.h, the scene lights' types a module builds for KP_SceneAddLight, compiled
 * alone as the only header of a source file (KP-RFC 0001, section 12).
 */
#include "ref_gl/rlights.h"

int KP_HeaderAlone_rlights (void)
{
	rlight_t	light = { .kind = RLIGHT_SPOT, .flags = RLIGHT_SHADOWS, .range = RLIGHT_MAX_RANGE };
	rlights_t	set = { sizeof (set), sizeof (rlight_t), 1, 0, &light, NULL };

	return set.size + set.count + (int)light.range + RLIGHTS_REFUSED + RLIGHTS_KEPT + RLIGHTS_DRAWN;
}
