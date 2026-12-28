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
// sv_widetables.c -- wide resource tables, the extension KP_DRAFT_WIDE_TABLES_1 (game/kp_wide_tables.h), and the level's
// model, sound, image and model skin tables behind it.
//
// The tables are protocol 32's configuration strings (the classic ranges) until a level's game declares larger ones. Every
// function of the extension is a status, never an error (KP-RFC 0002, Section 6).

#include "server.h"
#include "../game/kp_wide_tables.h"

_Static_assert (KP_WIDE_TABLES_MODELS == RT_MODELS && KP_WIDE_TABLES_SOUNDS == RT_SOUNDS
	&& KP_WIDE_TABLES_IMAGES == RT_IMAGES && KP_WIDE_TABLES_MODELSKINS == RT_MODELSKINS,
	"the header's table numbers are the engine's");
_Static_assert (KP_WIDE_TABLES_CLASSIC_MODELS == MAX_MODELS, "the header's classic model entries are protocol 32's");
_Static_assert (KP_WIDE_TABLES_CLASSIC_SOUNDS == MAX_SOUNDS, "the header's classic sound entries are protocol 32's");
_Static_assert (KP_WIDE_TABLES_CLASSIC_IMAGES == MAX_IMAGES, "the header's classic image entries are protocol 32's");
_Static_assert (KP_WIDE_TABLES_PLAYER_MODEL == RT_PLAYER_MODEL, "the header's reserved index is protocol 32's player model");
_Static_assert (KP_WIDE_TABLES_MAX_ENTRIES == KPNP_TABLE_ENTRIES, "the header's bound is the KPNP entries' bound");
_Static_assert (KP_WIDE_TABLES_VALUE_BYTES == MAX_QPATH, "the header's value size is a configuration string's");
_Static_assert (1952 == MAX_CONFIGSTRINGS - 2 * MAX_MODELS - MAX_SOUNDS - MAX_IMAGES,
	"the header's other entries are the configuration strings outside the four tables");

#define	WT_TRAILER_TAG		"KPWT"

static struct
{
	qboolean	can_serve;					// SV_WideTablesBegin's answer
	qboolean	spawning;					// the window DeclareTables is allowed in
	qboolean	declared;					// DeclareTables answered OK this level
	int			answer;						// the last DeclareTables status this level, -1 for none: SV_TableFull's words
	int			brush_models;				// the map's
	int			size[RT_NUM];				// entries of each table: the classic size, the brush models' need, or declared
	char		(*names[RT_NUM])[MAX_QPATH];	// the entries from the classic size on, or NULL
	byte		*warned;					// one per model entry: SV_TableFirstWarning
} wt = { .answer = -1 };

/*
==============================================================================

THE STORE

==============================================================================
*/

static int WT_Size (restable_t t)
{
	return wt.size[t] ? wt.size[t] : RT_ClassicSize (t);
}

// the entries of table t past its classic size, when it has size entries
static int WT_Past (restable_t t, int size)
{
	return size > RT_ClassicSize (t) ? size - RT_ClassicSize (t) : 0;
}

// model index 255 of the models and the model skins: reserved once the level has wide tables (or its brush models were
// numbered past a classic table), when it is never an entry
static qboolean WT_Reserved (restable_t t, int index)
{
	return (t == RT_MODELS || t == RT_MODELSKINS) && index == RT_PLAYER_MODEL
		&& (wt.declared || WT_Size (RT_MODELS) > MAX_MODELS);
}

// a block of to units, of which the first from are the old block's and the rest zero; NULL, with the old block kept, when
// the memory cannot be had
static void *WT_Resize (void *block, size_t from, size_t to, size_t unit)
{
	byte	*p = SV_LevelRealloc (block, to * unit);

	if (p)
		memset (p + from * unit, 0, (to - from) * unit);
	return p;
}

static void WT_Free (void)
{
	int		t;

	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		free (wt.names[t]);
	free (wt.warned);
	memset (&wt, 0, sizeof(wt));
	wt.answer = -1;
}

// grows the tables to want[RT_MODELS .. RT_IMAGES] (the model skins to the models'), none below its size now. false, with
// the sizes as they were, when the memory cannot be had or the level's entries would pass the bound
static qboolean WT_Grow (const int want[RT_NUM])
{
	int		to[RT_NUM] = { 0 }, t;
	void	*block;

	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
	{
		to[t] = want[t == RT_MODELSKINS ? RT_MODELS : t];
		if (to[t] < WT_Size ((restable_t)t))
			to[t] = WT_Size ((restable_t)t);
	}
	if (!SV_TablesFit (to, SV_PartLayoutEntries (), 0))
		return false;
	if (to[RT_MODELS] > WT_Size (RT_MODELS))
	{
		block = WT_Resize (wt.warned, WT_Size (RT_MODELS), to[RT_MODELS], 1);
		if (!block)
			return false;
		wt.warned = block;
	}
	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
	{
		if (to[t] == WT_Size ((restable_t)t))
			continue;
		block = WT_Resize (wt.names[t], WT_Past ((restable_t)t, WT_Size ((restable_t)t)), WT_Past ((restable_t)t, to[t]),
			MAX_QPATH);
		if (!block)
			return false;
		wt.names[t] = block;
	}
	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		wt.size[t] = to[t];
	return true;
}

// the first declaration empties index 255: on a map of exactly the last brush model a classic table holds, "*254" moves
// to 256 (its name, its skins and its collision model, for which SV_InlineModels left room); any other name there was
// the game's, and its next index of that name is past 255
static void WT_EmptyReserved (void)
{
	if (wt.brush_models == RT_LAST_CLASSIC_BRUSH)
	{
		strcpy (wt.names[RT_MODELS][0], sv.configstrings[CS_MODELS + RT_PLAYER_MODEL]);
		strcpy (wt.names[RT_MODELSKINS][0], sv.configstrings[CS_MODELSKINS + RT_PLAYER_MODEL]);
		sv.models[MAX_MODELS] = sv.models[RT_PLAYER_MODEL];
		sv.models[RT_PLAYER_MODEL] = NULL;
	}
	sv.configstrings[CS_MODELS + RT_PLAYER_MODEL][0] = 0;
	sv.configstrings[CS_MODELSKINS + RT_PLAYER_MODEL][0] = 0;
}

/*
==============================================================================

THE EXTENSION

==============================================================================
*/

// the status of a declaration of want[RT_MODELS .. RT_IMAGES], in the order the header gives them after the time (which
// the caller checks)
static int WT_DeclareStatus (const int want[RT_NUM])
{
	int		t;

	for (t = RT_MODELS; t <= RT_IMAGES; t++)
		if (want[t] < RT_ClassicSize ((restable_t)t) || (wt.declared && want[t] < wt.size[t]))
			return KP_WIDE_TABLES_BAD_VALUE;
	if (want[RT_MODELS] < wt.brush_models + 3 || !SV_TablesFit (want, SV_PartLayoutEntries (), 0))
		return KP_WIDE_TABLES_BAD_VALUE;
	return wt.can_serve ? KP_WIDE_TABLES_OK : KP_WIDE_TABLES_UNAVAILABLE;
}

// the declaration the status allowed: the tables grow and the level has wide tables. The memory it needs may fail, and then
// nothing has changed
static int WT_Declare (const int want[RT_NUM])
{
	if (!WT_Grow (want))
		return KP_WIDE_TABLES_UNAVAILABLE;
	if (!wt.declared)
		WT_EmptyReserved ();
	wt.declared = true;
	return KP_WIDE_TABLES_OK;
}

static int32_t KP_EXT_CALL WT_DeclareTables (int32_t models, int32_t sounds, int32_t images)
{
	int		want[RT_NUM] = { 0, models, sounds, images, models };
	int		status;

	if (!wt.spawning)
		return KP_WIDE_TABLES_BAD_TIME;
	status = WT_DeclareStatus (want);
	if (status == KP_WIDE_TABLES_OK)
		status = WT_Declare (want);
	wt.answer = status;
	return status;
}

static int32_t KP_EXT_CALL WT_GetTables (kp_wide_tables_info_t *out)
{
	if (!out)
		return KP_WIDE_TABLES_BAD_VALUE;
	out->models = SV_TableSize (RT_MODELS);
	out->sounds = SV_TableSize (RT_SOUNDS);
	out->images = SV_TableSize (RT_IMAGES);
	out->brush_models = wt.brush_models;
	return KP_WIDE_TABLES_OK;
}

// whether table is one of the four and index one of its entries (from 1); the reserved model index only when allowed
static qboolean WT_EntryValid (int32_t table, int32_t index, qboolean reserved_ok)
{
	if (table < RT_MODELS || table > RT_MODELSKINS || index < 1)
		return false;
	return reserved_ok ? index < SV_TableSize ((restable_t)table) : SV_TableHolds ((restable_t)table, index);
}

static int32_t KP_EXT_CALL WT_ConfigString (int32_t table, int32_t index, const char *value)
{
	if (!wt.declared)
		return KP_WIDE_TABLES_NOT_WIDE;
	if (!WT_EntryValid (table, index, false) || !value || strlen (value) >= KP_WIDE_TABLES_VALUE_BYTES)
		return KP_WIDE_TABLES_BAD_VALUE;
	return SV_TableSet ((restable_t)table, index, value) ? KP_WIDE_TABLES_OK : KP_WIDE_TABLES_BAD_VALUE;
}

static int32_t KP_EXT_CALL WT_GetConfigString (int32_t table, int32_t index, char *out, int32_t size)
{
	const char	*name;

	if (!wt.declared)
		return KP_WIDE_TABLES_NOT_WIDE;
	if (!WT_EntryValid (table, index, true) || !out)
		return KP_WIDE_TABLES_BAD_VALUE;
	name = SV_TableName ((restable_t)table, index);
	if (size < 0 || (size_t)size < strlen (name) + 1)
		return KP_WIDE_TABLES_BAD_VALUE;
	strcpy (out, name);
	return KP_WIDE_TABLES_OK;
}

static const kp_wide_tables_draft1_t	wt_table = { WT_DeclareTables, WT_GetTables, WT_ConfigString, WT_GetConfigString };

void SV_WideTablesRegister (void)
{
	SV_RegisterExtension (KP_WIDE_TABLES_DRAFT1, &wt_table);
}

/*
==============================================================================

THE LEVEL

==============================================================================
*/

qboolean SV_WideTablesBegin (qboolean can_serve, int brush_models)
{
	int		want[RT_NUM] = { 0 };
	int		t;

	WT_Free ();
	wt.spawning = true;
	wt.can_serve = can_serve;
	wt.brush_models = brush_models > 0 ? brush_models : 0;
	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		wt.size[t] = RT_ClassicSize ((restable_t)t);
	wt.warned = WT_Resize (NULL, 0, MAX_MODELS, 1);
	// a map whose brush models do not fit a classic model table holds them from the start: index 0, the map and the
	// reserved index with them
	want[RT_MODELS] = wt.brush_models + 3;
	if (!wt.warned || (wt.brush_models > RT_LAST_CLASSIC_BRUSH && !WT_Grow (want)))
	{
		WT_Free ();
		return false;
	}
	return true;
}

void SV_WideTablesSpawned (void)
{
	wt.spawning = false;
}

qboolean SV_WideTablesLevel (void)
{
	return wt.declared;
}

qboolean SV_WideTablesAsked (void)
{
	return SV_ExtensionRequested (KP_WIDE_TABLES_DRAFT1);
}

// the bytes of every table value the level holds now: each configuration string (the status bar's run on through the
// strings after it) and each entry past the classic sizes
static int64_t WT_ValueBytes (void)
{
	const char	*end;
	int64_t		bytes = 0;
	int			i, t;

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		end = memchr (sv.configstrings[i], 0, MAX_QPATH);
		bytes += end ? end - sv.configstrings[i] : MAX_QPATH;
	}
	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		for (i = 0; i < WT_Past ((restable_t)t, wt.size[t]); i++)
			bytes += (int64_t)strlen (wt.names[t][i]);
	return bytes;
}

qboolean SV_TablesFit (const int sizes[RT_NUM], int64_t layout_entries, int64_t layout_bytes)
{
	int		now[RT_NUM] = { 0 };
	int		t;

	if (!sizes)
	{
		for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
			now[t] = WT_Size ((restable_t)t);
		sizes = now;
	}
	return RT_LevelEntries (sizes) + layout_entries <= KPNP_TABLE_ENTRIES
		&& WT_ValueBytes () + layout_bytes <= KPNP_TABLE_BYTES;
}

// a table that is full ends the level, with the words that say why: a map whose brush models alone fill a classic model
// table lacks the game's declaration (or the server's way to serve it)
void SV_TableFull (restable_t t)
{
	if (t == RT_MODELS && wt.size[RT_MODELS] > MAX_MODELS && !wt.declared)
	{
		if (wt.answer == KP_WIDE_TABLES_UNAVAILABLE)
			Com_Error (ERR_DROP, "SV_SpawnServer: map has too many inline models (%i >= %i): this server cannot serve wide tables",
				wt.brush_models + 1, MAX_MODELS);
		else
			Com_Error (ERR_DROP, "SV_SpawnServer: map has too many inline models (%i >= %i) for a game that does not declare wide tables",
				wt.brush_models + 1, MAX_MODELS);
	}
	Com_Error (ERR_DROP, "*Index: overflow [%i]", RT_ClassicFirst (t));
}

/*
==============================================================================

THE TABLES

==============================================================================
*/

int SV_TableSize (restable_t t)
{
	return WT_Size (t);
}

qboolean SV_TableHolds (restable_t t, int index)
{
	return index >= 0 && index < WT_Size (t) && !WT_Reserved (t, index);
}

const char *SV_TableName (restable_t t, int index)
{
	if (!SV_TableHolds (t, index))
		return "";
	if (index < RT_ClassicSize (t))
		return sv.configstrings[RT_ClassicFirst (t) + index];
	return wt.names[t][index - RT_ClassicSize (t)];
}

int SV_TableFree (restable_t t)
{
	int		i;

	for (i = 1; i < SV_TableSize (t); i++)
		if (SV_TableHolds (t, i) && !SV_TableName (t, i)[0])
			break;
	return i;
}

qboolean SV_TableSet (restable_t t, int index, const char *value)
{
	// nothing is sent while the level loads: SV_InlineModels names the brush models before the state is ss_loading
	qboolean	quiet = sv.state == ss_loading || wt.spawning;

	if (!SV_TableHolds (t, index) || !value || strlen (value) >= MAX_QPATH)
		return false;
	if (index < RT_ClassicSize (t))
	{
		strcpy (sv.configstrings[RT_ClassicFirst (t) + index], value);
		if (!quiet)
			SV_SendConfigstring (RT_ClassicFirst (t) + index, value);
		return true;
	}
	strcpy (wt.names[t][index - RT_ClassicSize (t)], value);
	if (!quiet)
		SV_KpnpTableEntry (t, index);
	return true;
}

qboolean SV_TableFirstWarning (int index)
{
	if (index < 0 || index >= SV_TableSize (RT_MODELS) || !wt.warned || wt.warned[index])
		return false;
	wt.warned[index] = true;
	return true;
}

/*
==============================================================================

SAVES

The trailer of a level's .sv2 file, after the configuration strings and the portal state, on a level with wide tables
only: "KPWT", the sizes of the four tables as little-endian int32, then each table's entries past its classic size as
MAX_QPATH-byte strings.
==============================================================================
*/

static void WT_PutInt (FILE *f, int32_t v)
{
	byte	b[4] = { (byte)v, (byte)(v >> 8), (byte)(v >> 16), (byte)(v >> 24) };

	fwrite (b, 1, sizeof(b), f);
}

static qboolean WT_GetInt (FILE *f, int *v)
{
	byte	b[4];

	if (fread (b, 1, sizeof(b), f) != sizeof(b))
		return false;
	*v = (int)((unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24);
	return true;
}

void SV_WideTablesWrite (FILE *f)
{
	char	entry[MAX_QPATH];
	int		t, i;

	if (!wt.declared)
		return;
	fwrite (WT_TRAILER_TAG, 1, 4, f);
	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		WT_PutInt (f, wt.size[t]);
	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		for (i = 0; i < WT_Past ((restable_t)t, wt.size[t]); i++)
		{
			memset (entry, 0, sizeof(entry));
			strcpy (entry, wt.names[t][i]);
			fwrite (entry, 1, sizeof(entry), f);
		}
}

// the four sizes of a trailer: a level's (each its classic size or more, the skins the models', the entries in all within
// the bound)
static qboolean WT_ReadSizes (FILE *f, int sizes[RT_NUM])
{
	int		t;

	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		if (!WT_GetInt (f, &sizes[t]) || sizes[t] < RT_ClassicSize ((restable_t)t))
			return false;
	return sizes[RT_MODELSKINS] == sizes[RT_MODELS] && SV_TablesFit (sizes, SV_PartLayoutEntries (), 0);
}

// the trailer's entries, each cut at MAX_QPATH - 1 characters; the level's entries past the file's sizes are emptied, as
// the file's configuration strings replace the classic range whole
static qboolean WT_ReadEntries (FILE *f, const int sizes[RT_NUM])
{
	char	entry[MAX_QPATH];
	int		t, i;

	for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
		for (i = 0; i < WT_Past ((restable_t)t, wt.size[t]); i++)
		{
			if (i >= WT_Past ((restable_t)t, sizes[t]))
			{
				wt.names[t][i][0] = 0;
				continue;
			}
			if (fread (entry, 1, sizeof(entry), f) != sizeof(entry))
				return false;
			entry[MAX_QPATH - 1] = 0;
			strcpy (wt.names[t][i], entry);
		}
	return true;
}

qboolean SV_WideTablesRead (FILE *f)
{
	char	tag[4];
	int		file[RT_NUM] = { 0 };
	size_t	n = fread (tag, 1, sizeof(tag), f);

	if (wt.declared)
	{	// a model at the reserved index is from a save of the level without wide tables: its entity there would be drawn
		// as a player and lose its collision model, so the save is refused
		if (sv.configstrings[CS_MODELS + RT_PLAYER_MODEL][0])
			return false;
		sv.configstrings[CS_MODELSKINS + RT_PLAYER_MODEL][0] = 0;
	}
	if (n == 0)
		return true;		// a save written before the level had wide tables
	// the level grows to the file's sizes, as a second declaration would
	return n == sizeof(tag) && !memcmp (tag, WT_TRAILER_TAG, sizeof(tag)) && wt.declared
		&& WT_ReadSizes (f, file) && WT_Grow (file) && WT_ReadEntries (f, file);
}

void SV_WideTablesShutdown (void)
{
	WT_Free ();
}
