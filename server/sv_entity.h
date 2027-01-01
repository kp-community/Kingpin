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
// sv_entity.h: the calls of the entity extension KP_DRAFT_ENTITY_1 (game/kp_entity.h, whose comments are their
// rules). sv_entdir.c, sv_entshape.c, sv_partlayout.c and sv_entlight.c serve them and sv_entity.c puts them in the
// extension's table.
#ifndef SV_ENTITY_H
#define SV_ENTITY_H

#include "../game/kp_entity.h"

int32_t KP_EXT_CALL SV_DirectionSet (int32_t entity, float yaw, float pitch);
int32_t KP_EXT_CALL SV_DirectionClear (int32_t entity);
int32_t KP_EXT_CALL SV_ShapeSetBox (int32_t entity, const float *mins, const float *maxs);
int32_t KP_EXT_CALL SV_ShapeSetBall (int32_t entity, const float *centre, float radius);
int32_t KP_EXT_CALL SV_ShapeClear (int32_t entity);
int32_t KP_EXT_CALL SV_ShapeTouching (int32_t entity, int32_t other, int32_t *touching);
int32_t KP_EXT_CALL SV_ShapeSweep (int32_t entity, const float *end, int32_t contentmask, kp_trace_draft1_t *out);
int32_t KP_EXT_CALL SV_LayoutDefine (int32_t layout, const kp_entity_layout_group_t *groups, int32_t count);
int32_t KP_EXT_CALL SV_LayoutSet (int32_t entity, int32_t layout);
int32_t KP_EXT_CALL SV_LightDefine (int32_t light, const char *text);
int32_t KP_EXT_CALL SV_LightSet (int32_t entity, int32_t light);
int32_t KP_EXT_CALL SV_ShapeSetCapsule (int32_t entity, const float *a, const float *b, float radius);

#endif
