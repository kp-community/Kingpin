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
// sv_entlight.c: the light calls of KP_DRAFT_ENTITY_1 (game/kp_entity.h, whose comments are their rules), and what
// they give: the level's lights by number (qcommon/kplight.h's record, checked by its rule) and each entity's light
// number. A level starts with none, lights are defined only until its SpawnEntities returns, and an entity no longer in
// use loses its number after the library's frame. Also the map's entities as the game library is given them, without
// the map's own lights.

#include "server.h"
#include "sv_entity.h"

_Static_assert (KL_MAX_NUMBER == KP_ENTITY_LIGHT_MAX, "the engine's light numbers are the extension's");
_Static_assert (KL_ENTRY_MAX == KP_ENTITY_LIGHT_ENTRY_MAX, "the engine's longest entry is the extension's");
_Static_assert (sizeof(((kplight_t *)0)->cookie) == MAX_QPATH, "SEL_ReadBlock's text holds a light with any cookie");

// a light number's lights: Z_Malloc'ed, as many as the number's text had blocks; length is their wire text's bytes
typedef struct
{
	kplight_t	*lights;
	int			count;
	int			length;
} sellights_t;

static sellights_t	sel_lights[KL_TABLE_ENTRIES];	// by light number; 0 is never set
static byte			sel_entity[MAX_EDICTS];			// each entity's light number, 0 for none
static int			sel_level;						// the serial (sv.lev) of the level they are kept for
static qboolean		sel_spawning;					// LightDefine's window: the level's SpawnEntities
static char			*sel_gametext;					// the map's entities without its lights, when it had any

// whether the lights kept are the running level's. A new level's server clears sv.lev before its Begin, so its tables,
// sized before then, see none of the last level's lights
static qboolean SEL_ThisLevel (void)
{
	return sel_level == sv.lev;
}

// what KP_lights would take if light's entry were length bytes and the other numbers stayed as they are: its entries
// (one more than the highest number with lights, 0 for none) and its values' bytes. Light 0 measures the table as it is
static void SEL_TableNeed (int light, int length, int64_t *entries, int64_t *bytes)
{
	int		l, n;

	*entries = *bytes = 0;
	for (l = 1; l <= KL_MAX_NUMBER; l++)
	{
		n = l == light ? length : sel_lights[l].length;
		if (!n)
			continue;
		*entries = l + 1;
		*bytes += n;
	}
}

// empties light number light and frees its lights
static void SEL_Empty (int light)
{
	if (sel_lights[light].lights)
		Z_Free (sel_lights[light].lights);
	memset (&sel_lights[light], 0, sizeof(sel_lights[light]));
}

static void SEL_FreeGameText (void)
{
	if (sel_gametext)
		Z_Free (sel_gametext);
	sel_gametext = NULL;
}

// empties every light number, clears every entity's number and frees the copy of the map's entities
static void SEL_Clear (void)
{
	int		l;

	for (l = 1; l <= KL_MAX_NUMBER; l++)
		SEL_Empty (l);
	memset (sel_entity, 0, sizeof(sel_entity));
	SEL_FreeGameText ();
}

// what a reading of LightDefine's text found: each light is stored while there is room for it
typedef struct
{
	int			light;			// the light number, for the developer line
	kplight_t	*lights;		// NULL: count and check only
	int			max;			// the lights there is room for at lights
	int			count;			// the blocks read
	int64_t		length;			// the bytes of their wire text
	qboolean	refused;		// a block was refused; the blocks after it are not read
} selread_t;

// why a block of count pairs was refused, bad the key KL_FromPairs or KL_Valid named
static const char *SEL_Refusal (int count, const char *bad)
{
	if (count < 0)
		return va ("more than %d pairs, or a word of %d characters or more", KL_MAX_PAIRS, MAX_TOKEN_CHARS);
	return bad ? va ("%s is refused", bad) : "a key named twice";
}

// one block of LightDefine's text: counts it, checks it as a light, and stores it when read has room. The first
// refusal is printed here, because the key it names is gone when KL_ParseBlocks returns
static void SEL_ReadBlock (const char *const (*pairs)[2], int count, void *user)
{
	selread_t	*read = user;
	kplight_t	light;
	char		text[KL_TEXT_MIN + 2 * MAX_QPATH];
	const char	*bad = NULL;

	read->count++;
	if (read->refused)
		return;
	if (count < 0 || !KL_FromPairs (pairs, count, false, &light, &bad) || !KL_Valid (&light, false, &bad))
	{
		read->refused = true;
		Com_DPrintf ("LightDefine: light %d, block %d: %s\n", read->light, read->count, SEL_Refusal (count, bad));
		return;
	}
	read->length += KL_Text (&light, 1, text, sizeof(text));
	if (read->lights && read->count <= read->max)
		read->lights[read->count - 1] = light;
}

// reads light's text into read, storing up to max lights at lights (NULL: none); false, after a developer line, for a
// text that is not blocks or has a block that is not a light
static qboolean SEL_Read (int light, const char *text, kplight_t *lights, int max, selread_t *read)
{
	memset (read, 0, sizeof(*read));
	read->light = light;
	read->lights = lights;
	read->max = max;
	if (KL_ParseBlocks (text, SEL_ReadBlock, read) >= 0)
		return !read->refused;
	Com_DPrintf ("LightDefine: light %d: the text is not blocks of keys and values\n", light);
	return false;
}

int32_t KP_EXT_CALL SV_LightDefine (int32_t light, const char *text)
{
	selread_t	read;
	int64_t		entries, bytes;

	if (!sel_spawning)
		return KP_ENTITY_BAD_TIME;
	if (light < 1 || light > KL_MAX_NUMBER)
		return KP_ENTITY_BAD_LIGHT;
	if (!text || !SEL_Read (light, text, NULL, 0, &read))
		return KP_ENTITY_BAD_VALUE;
	if (read.length > KL_ENTRY_MAX)
		return KP_ENTITY_NO_ROOM;
	if (read.count)
	{
		SEL_TableNeed (light, (int)read.length, &entries, &bytes);
		if (!SV_TablesFit (NULL, entries + SV_PartLayoutEntries (), bytes + SV_PartLayoutTableBytes ()))
			return KP_ENTITY_NO_ROOM;
	}
	SEL_Empty (light);
	if (!read.count)
		return KP_ENTITY_OK;
	sel_lights[light].lights = Z_Malloc (read.count * (int)sizeof(kplight_t));
	SEL_Read (light, text, sel_lights[light].lights, read.count, &read);
	sel_lights[light].count = read.count;
	sel_lights[light].length = (int)read.length;
	return KP_ENTITY_OK;
}

int32_t KP_EXT_CALL SV_LightSet (int32_t entity, int32_t light)
{
	if (!SV_LibraryEntity (entity))
		return KP_ENTITY_BAD_ENTITY;
	if (light < 0 || light > KL_MAX_NUMBER)
		return KP_ENTITY_BAD_LIGHT;
	sel_entity[entity] = (byte)light;
	return KP_ENTITY_OK;
}

void SV_EntityLightBegin (void)
{
	SEL_Clear ();
	sel_level = sv.lev;
	sel_spawning = true;
}

void SV_EntityLightSpawned (void)
{
	sel_spawning = false;
}

void SV_EntityLightShutdown (void)
{
	SEL_Clear ();
	sel_level = 0;
	sel_spawning = false;
}

void SV_EntityLightNumbersClear (void)
{
	memset (sel_entity, 0, sizeof(sel_entity));
}

void SV_EntityLightDrop (int number)
{
	sel_entity[number] = 0;
}

// steps *cursor over the next block of a text KL_ParseBlocks has read as blocks: true when it is a kp_light, a block
// whose classname is kp_light. The block ends, and its last classname counts, as in the game library's reader
static qboolean SEL_MapBlock (char **cursor)
{
	const char	*token;
	qboolean	classname, light = false;

	COM_Parse (cursor);		// its "{"
	for (;;)
	{
		token = COM_Parse (cursor);
		if (!*cursor || token[0] == '}')
			return light;
		classname = !strcmp (token, "classname");
		token = COM_Parse (cursor);
		if (classname)
			light = !strcmp (token, "kp_light");
	}
}

// the map's entities as the game library is given them: entities itself for a map with no kp_light, else a copy,
// kept until the next level, with each kp_light block overwritten by spaces
char *SV_EntityLightGameText (char *entities)
{
	char	*cursor = entities, *start;
	int		blocks, b;
	size_t	length = 0;

	SEL_FreeGameText ();
	blocks = KL_ParseBlocks (entities, NULL, NULL);
	for (b = 0; b < blocks && cursor; b++)
	{
		start = cursor;
		if (!SEL_MapBlock (&cursor))
			continue;
		if (!sel_gametext)
		{
			length = strlen (entities);
			sel_gametext = Z_Malloc ((int)length + 1);
			memcpy (sel_gametext, entities, length + 1);
		}
		memset (sel_gametext + (start - entities), ' ', (size_t)((cursor ? cursor : entities + length) - start));
	}
	return sel_gametext ? sel_gametext : entities;
}

const kplight_t *SV_EntityLights (int light, int *count)
{
	if (light < 1 || light > KL_MAX_NUMBER || !SEL_ThisLevel () || !sel_lights[light].count)
	{
		*count = 0;
		return NULL;
	}
	*count = sel_lights[light].count;
	return sel_lights[light].lights;
}

int SV_EntityLightEntries (void)
{
	int64_t	entries, bytes;

	if (!SEL_ThisLevel ())
		return 0;
	SEL_TableNeed (0, 0, &entries, &bytes);
	return (int)entries;
}

int SV_EntityLightLongest (void)
{
	int		l, longest = 0;

	if (!SEL_ThisLevel ())
		return 0;
	for (l = 1; l <= KL_MAX_NUMBER; l++)
		if (sel_lights[l].length > longest)
			longest = sel_lights[l].length;
	return longest;
}

int64_t SV_EntityLightTableBytes (void)
{
	int64_t	entries, bytes;

	if (!SEL_ThisLevel ())
		return 0;
	SEL_TableNeed (0, 0, &entries, &bytes);
	return bytes;
}

int SV_EntityLight (int number)
{
	if (number < 0 || number >= MAX_EDICTS || !SEL_ThisLevel ())
		return 0;
	return sel_entity[number];
}
