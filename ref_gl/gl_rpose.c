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
 * gl_rpose.c: entity pose data in the renderer: this frame's poses (refexport_t.SetEntityPoses), each model's pose data
 * (piece map, handle, binding: refexport_t.SetModelPoseBinding), the model as a frame shows it with where its pieces
 * join (refexport_t.ModelPosePoints), and the posed result of an entity, once per frame (RM_PosedEntity). The checks,
 * the posing and the join search are gl_rposecore.h's.
 */
#include "gl_local.h"
#include "gl_rmodel.h"
#include "gl_rposecore.h"

void R_SetEntityPoses (const rposes_t *poses)
{
}

int R_SetModelPoseBinding (struct model_s *model, const rpose_binding_t *binding)
{
	return 0;
}

int R_ModelPosePoints (const rpose_query_t *query, rpose_points_t *out)
{
	return 0;
}

const rm_posed_t *RM_PosedEntity (const entity_t *e, rmodel_t *rm)
{
	return NULL;
}

void RM_PoseFrameEnd (void)
{
}

void RM_PoseFree (rmodel_t *rm)
{
}

void RM_PoseShutdown (void)
{
}
