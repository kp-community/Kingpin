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
// sv_entity.c: the table of the entity extension KP_DRAFT_ENTITY_1 (game/kp_entity.h), its registration, and the end
// of each of the library's frames for the four stores its calls fill. sv_entity.h declares the calls in it.
#include "server.h"
#include "sv_entity.h"

static const kp_entity_draft1_t	sv_entity_table =
{
	(int32_t)sizeof(kp_entity_draft1_t),
	SV_DirectionSet,
	SV_DirectionClear,
	SV_ShapeSetBox,
	SV_ShapeSetBall,
	SV_ShapeClear,
	SV_ShapeTouching,
	SV_ShapeSweep,
	SV_LayoutDefine,
	SV_LayoutSet,
	SV_LightDefine,
	SV_LightSet,
	SV_ShapeSetCapsule
};

/*
===============
SV_EntityRegister
===============
*/
void SV_EntityRegister (void)
{
	SV_RegisterExtension (KP_ENTITY_DRAFT1, &sv_entity_table);
}

qboolean SV_EntityUsed (void)
{
	return SV_ExtensionRequested (KP_ENTITY_DRAFT1);
}

void SV_EntityShutdown (void)
{
	SV_EntityDirectionsClear ();
	SV_EntityShapesClear ();
	SV_PartLayoutShutdown ();
	SV_EntityLightShutdown ();
}

void SV_EntityFrameEnd (void)
{
	int		e, end;

	if (!SV_EntityUsed () || !ge || !ge->edicts)
		return;
	end = ge->num_edicts < MAX_EDICTS ? ge->num_edicts : MAX_EDICTS;
	for (e = 1; e < MAX_EDICTS; e++)
		if (e >= end || !EDICT_NUM (e)->inuse)
		{
			SV_EntityDirectionDrop (e);
			SV_EntityShapeDrop (e);
			SV_EntityPartLayoutDrop (e);
			SV_EntityLightDrop (e);
		}
}
