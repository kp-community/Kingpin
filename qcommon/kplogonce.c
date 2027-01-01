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
// kplogonce.c: the keys of the lines printed once (KPLog_Once, kplog.h). Each scope is one open-addressed table of 64-bit
// hashes: a key is kept as its hash, never as text. The engine and the renderer each compile this file.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "kplog.h"

#define ONCE_FIRST_SLOTS	64					// the slots of a scope's first table
#define ONCE_FNV_BASIS		UINT64_C(0xcbf29ce484222325)
#define ONCE_FNV_PRIME		UINT64_C(0x100000001b3)
#define ONCE_MIX_MULTIPLIER	UINT64_C(0xff51afd7ed558ccd)	// the final mix's multiplier

typedef struct
{
	uint64_t	*slots;		// a hash, or 0 for a free slot
	unsigned	size;		// the number of slots: 0, or a power of two
	unsigned	count;		// the slots in use
} onceset_t;

static onceset_t	once_sets[LO_NUM];

// the 64-bit FNV-1a hash of the key's bytes and the index's four bytes, with a final mix; never 0, which marks a free slot
static uint64_t Once_Hash (const char *key, unsigned index)
{
	uint64_t	h = ONCE_FNV_BASIS;
	int			i;

	for ( ; *key; key++)
		h = (h ^ (unsigned char)*key) * ONCE_FNV_PRIME;
	for (i = 0; i < 4; i++)
		h = (h ^ ((index >> (8 * i)) & 0xFF)) * ONCE_FNV_PRIME;
	h ^= h >> 33;
	h *= ONCE_MIX_MULTIPLIER;
	h ^= h >> 33;
	return h ? h : 1;
}

// the slot holding h, or the free slot it would go in; a table is at most half full, so the search always ends
static uint64_t *Once_Slot (uint64_t *slots, unsigned size, uint64_t h)
{
	unsigned	i = (unsigned)h & (size - 1);

	while (slots[i] && slots[i] != h)
		i = (i + 1) & (size - 1);
	return &slots[i];
}

// makes the first table, or one of twice the slots with the keys moved over; with no memory the table stays as it is
static void Once_Grow (onceset_t *set)
{
	unsigned	size = set->size ? set->size * 2 : ONCE_FIRST_SLOTS;
	uint64_t	*slots = calloc (size, sizeof(*slots));
	unsigned	i;

	if (!slots)
		return;
	for (i = 0; i < set->size; i++)
		if (set->slots[i])
			*Once_Slot (slots, size, set->slots[i]) = set->slots[i];
	free (set->slots);
	set->slots = slots;
	set->size = size;
}

int KPLog_Once (logonce_t scope, const char *key, unsigned index)
{
	uint64_t	h;
	onceset_t	*set;

	if ((unsigned)scope >= LO_NUM || !key)
		return 1;
	h = Once_Hash (key, index);
	set = &once_sets[scope];
	if (set->size && *Once_Slot (set->slots, set->size, h) == h)
		return 0;
	if (set->count >= LOG_ONCE_MAX)
		return 1;
	if (set->count * 2 >= set->size)
	{
		Once_Grow (set);
		if (set->count * 2 >= set->size)
			return 1;
	}
	*Once_Slot (set->slots, set->size, h) = h;
	set->count++;
	return 1;
}

void KPLog_OnceClear (logonce_t scope)
{
	if ((unsigned)scope >= LO_NUM)
		return;
	free (once_sets[scope].slots);
	memset (&once_sets[scope], 0, sizeof(once_sets[scope]));
}
