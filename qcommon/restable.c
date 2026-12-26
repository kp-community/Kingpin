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
// restable.c -- the resource tables a level may hold past protocol 32's configuration strings: their ranges and classic sizes, a
// level's entries in all, and the walk rule for the reserved model index (qcommon.h). Pure functions.

#include "qcommon.h"

int RT_ClassicFirst (restable_t t)
{
	switch (t)
	{
	case RT_MODELS:		return CS_MODELS;
	case RT_SOUNDS:		return CS_SOUNDS;
	case RT_IMAGES:		return CS_IMAGES;
	default:			return CS_MODELSKINS;
	}
}

int RT_ClassicSize (restable_t t)
{
	switch (t)
	{
	case RT_SOUNDS:		return MAX_SOUNDS;
	case RT_IMAGES:		return MAX_IMAGES;
	default:			return MAX_MODELS;
	}
}

int64_t RT_LevelEntries (const int sizes[RT_NUM])
{
	int64_t		entries = MAX_CONFIGSTRINGS;
	int64_t		past;		// 64-bit: any int size, the model skins' double included, sums without overflow
	int			t;

	for (t = RT_MODELS; t <= RT_IMAGES; t++)
	{
		past = (int64_t)sizes[t] - RT_ClassicSize ((restable_t)t);
		if (past > 0)
			entries += past * (t == RT_MODELS ? 2 : 1);		// the model skins have the models' entries
	}
	return entries;
}

int RT_BrushIndex (int brush_models, int i)
{
	return i + 1 + (brush_models > RT_LAST_CLASSIC_BRUSH && i >= RT_LAST_CLASSIC_BRUSH);
}

qboolean RT_WalkOn (restable_t t, int index, const char *name)
{
	return name[0] || ((t == RT_MODELS || t == RT_MODELSKINS) && index == RT_PLAYER_MODEL);
}
