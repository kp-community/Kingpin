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
// cl_tables.c -- the client's model, sound, image and model skin tables: the blocks cl.model_draw and its companions
// point at, and the names of the entries.
//
// The blocks are made once, when the client starts, at protocol 32's sizes (the configuration strings' ranges), and every
// level starts from those sizes again, zeroed. A KPNP level that declares larger tables grows them before it loads (the
// entries past the classic range keep their names here, not in the configuration strings). Everything is malloc, realloc
// and free; an entry of a block past its table's size is always zero.

#include <stdint.h>

#include "client.h"

typedef struct
{
	void	*mem;
	int		cap;		// entries held
	size_t	size;		// of an entry
} tab_block_t;

// the blocks the cl members point at: three for the models, one each for the sounds and the images
enum { TB_MODEL_DRAW, TB_MODEL_MISSING, TB_MODEL_CLIP, TB_SOUND, TB_IMAGE, TB_NUM };

static tab_block_t	tab_block[TB_NUM] = {
	{NULL, 0, sizeof(struct model_s *)},
	{NULL, 0, sizeof(qboolean)},
	{NULL, 0, sizeof(struct cmodel_s *)},
	{NULL, 0, sizeof(struct sfx_s *)},
	{NULL, 0, sizeof(struct image_s *)}
};

// each table's names past the classic range, and how many of them are allocated
static char		(*tab_names[RT_NUM])[MAX_QPATH];
static int		tab_names_cap[RT_NUM];

// resizes a block to n entries and zeroes the new ones; false, with the block unchanged, when there is no memory
static qboolean CL_BlockResize (tab_block_t *b, int n)
{
	void	*mem;

	if (n < 0 || (size_t)n > SIZE_MAX / b->size)
		return false;
	mem = realloc (b->mem, (size_t)n * b->size);
	if (!mem)
		return false;
	if (n > b->cap)
		memset ((char *)mem + (size_t)b->cap * b->size, 0, (size_t)(n - b->cap) * b->size);
	b->mem = mem;
	b->cap = n;
	return true;
}

// resizes every block of table t (models, sounds or images) to n entries; false when one of them could not grow
static qboolean CL_BlocksResize (restable_t t, int n)
{
	int		first = t == RT_MODELS ? TB_MODEL_DRAW : t == RT_SOUNDS ? TB_SOUND : TB_IMAGE;
	int		count = t == RT_MODELS ? 3 : 1;
	int		i;

	for (i = first; i < first + count; i++)
		if (!CL_BlockResize (&tab_block[i], n))
			return false;
	return true;
}

// resizes table t's names to n entries past the classic range (0 frees them); false when there is no memory
static qboolean CL_NamesResize (restable_t t, int n)
{
	char	(*mem)[MAX_QPATH];

	if (n == 0)
	{
		free (tab_names[t]);
		tab_names[t] = NULL;
		tab_names_cap[t] = 0;
		return true;
	}
	if (n < 0 || (size_t)n > SIZE_MAX / sizeof(*mem))
		return false;
	mem = realloc (tab_names[t], (size_t)n * sizeof(*mem));
	if (!mem)
		return false;
	if (n > tab_names_cap[t])
		memset (mem + tab_names_cap[t], 0, (size_t)(n - tab_names_cap[t]) * sizeof(*mem));
	tab_names[t] = mem;
	tab_names_cap[t] = n;
	return true;
}

// cl's count of the entries of table t
static int *CL_TableCount (restable_t t)
{
	switch (t)
	{
	case RT_MODELS:		return &cl.num_models;
	case RT_SOUNDS:		return &cl.num_sounds;
	case RT_IMAGES:		return &cl.num_images;
	default:			return &cl.num_modelskins;
	}
}

// points cl's members at the blocks, which a resize may have moved
static void CL_TablesPoint (void)
{
	cl.model_draw = tab_block[TB_MODEL_DRAW].mem;
	cl.model_missing = tab_block[TB_MODEL_MISSING].mem;
	cl.model_clip = tab_block[TB_MODEL_CLIP].mem;
	cl.sound_precache = tab_block[TB_SOUND].mem;
	cl.image_precache = tab_block[TB_IMAGE].mem;
}

// puts every table back at protocol 32's size, with every entry zero
static void CL_TablesClassic (void)
{
	int		t, i;

	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		CL_NamesResize ((restable_t)t, 0);
	for (t = RT_MODELS; t <= RT_IMAGES; t++)
		CL_BlocksResize ((restable_t)t, RT_ClassicSize ((restable_t)t));	// (a block that cannot shrink stays as it is)
	for (i = 0; i < TB_NUM; i++)
		memset (tab_block[i].mem, 0, (size_t)tab_block[i].cap * tab_block[i].size);
	CL_TablesPoint ();
	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		*CL_TableCount ((restable_t)t) = RT_ClassicSize ((restable_t)t);
}

void CL_TablesInit (void)
{
	int		t;

	for (t = RT_MODELS; t <= RT_IMAGES; t++)
		if (!CL_BlocksResize ((restable_t)t, RT_ClassicSize ((restable_t)t)))
			Sys_Error ("CL_TablesInit: out of memory");
	CL_TablesClassic ();
}

void CL_TablesReset (void)
{
	if (!tab_block[TB_MODEL_DRAW].mem)		// a client that did not start (a dedicated server)
		CL_TablesInit ();
	else
		CL_TablesClassic ();
}

int CL_TableSize (restable_t t)
{
	return *CL_TableCount (t);
}

char *CL_TableSlot (restable_t t, int index)
{
	int		classic = RT_ClassicSize (t);

	if (index < 0 || index >= CL_TableSize (t))
		return NULL;
	if (index < classic)
		return cl.configstrings[RT_ClassicFirst (t) + index];
	return tab_names[t][index - classic];
}

const char *CL_TableName (restable_t t, int index)
{
	const char	*name = CL_TableSlot (t, index);

	return name ? name : "";
}

qboolean CL_TablesLoaded (void)
{
	return cl.refresh_prepped || cl.sound_prepped;
}

qboolean CL_TablesGrow (restable_t t, int entries)
{
	qboolean	grown;

	if (t < RT_MODELS || t > RT_MODELSKINS || entries < 0)
		return false;
	if (entries <= CL_TableSize (t))
		return true;		// the table never shrinks within a level
	if (CL_TablesLoaded ())
		return false;
	if (!CL_NamesResize (t, entries - RT_ClassicSize (t)))
		return false;
	grown = t == RT_MODELSKINS || CL_BlocksResize (t, entries);
	CL_TablesPoint ();		// a block may have moved, even when a later one could not grow
	if (!grown)
		return false;		// (the names and blocks grown stay: entries past the counts are zero)
	*CL_TableCount (t) = entries;
	return true;
}

void CL_TableEntry (restable_t t, int index, const char *value, int skinlen)
{
	char	*slot = CL_TableSlot (t, index);

	if (!slot)
		return;
	if (index < RT_ClassicSize (t))
	{
		CL_ConfigString (RT_ClassicFirst (t) + index, value, skinlen);
		return;
	}
	CL_CopyString (slot, value, MAX_QPATH);
	CL_TableUpdate (t, index, skinlen);
}
