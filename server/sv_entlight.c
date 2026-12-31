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
// sv_entlight.c: the light calls of KP_DRAFT_ENTITY_1 (game/kp_entity.h, whose comments are their rules), and what they
// give: the level's lights by number and each entity's light number. For now the calls are not served and no level has
// a light.

#include "server.h"
#include "sv_entity.h"

_Static_assert (KL_MAX_NUMBER == KP_ENTITY_LIGHT_MAX, "the engine's light numbers are the extension's");
_Static_assert (KL_ENTRY_MAX == KP_ENTITY_LIGHT_ENTRY_MAX, "the engine's longest entry is the extension's");

int32_t KP_EXT_CALL SV_LightDefine (int32_t light, const char *text)
{
	return KP_ENTITY_UNAVAILABLE;
}

int32_t KP_EXT_CALL SV_LightSet (int32_t entity, int32_t light)
{
	return KP_ENTITY_UNAVAILABLE;
}

void SV_EntityLightBegin (void)
{
}

void SV_EntityLightSpawned (void)
{
}

void SV_EntityLightShutdown (void)
{
}

void SV_EntityLightNumbersClear (void)
{
}

void SV_EntityLightDrop (int number)
{
}

char *SV_EntityLightGameText (char *entities)
{
	return entities;
}

const kplight_t *SV_EntityLights (int light, int *count)
{
	*count = 0;
	return NULL;
}

int SV_EntityLightEntries (void)
{
	return 0;
}

int SV_EntityLightLongest (void)
{
	return 0;
}

int64_t SV_EntityLightTableBytes (void)
{
	return 0;
}

int SV_EntityLight (int number)
{
	return 0;
}
