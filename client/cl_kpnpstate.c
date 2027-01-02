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
cl_kpnpstate.c: what a KPNP connection (KP-RFC 0003) gives the client's state: the level, its tables, the snapshots, the
events and the stuffed text of a KPNP demo's LEGACY units. A value that is out of range closes the connection
(clk_close_t); none raises an error. Compiled only in a build with libkpnp.
*/
#include <limits.h>

#include "cl_kpnp.h"
#include "kpnp/codec/gamebytes.h"
#include "kpnp/codec/negotiate.h"
#include "../qcommon/movelevel.h"
#include "../game/kp_sound.h"

#define	KS_SOUND_MAX_ATTN	64.0f	// the widest attenuation a sound event may carry
#define	KS_SOUND_MAX_OFFSET	64.0f	// the widest offset it may carry, in seconds

// a sound event's KP_sound.flags reach the client's start as they are
_Static_assert (SND_START_FIXED_PITCH == KP_SOUND_FIXED_PITCH && SND_START_UNOCCLUDED == KP_SOUND_UNOCCLUDED
	&& SND_START_SKIP_SILENCE == KP_SOUND_SKIP_SILENCE, "the client's start flags are KP_sound.flags' bits");

typedef struct
{
	uint32_t			id;			// the server's number for the table
	const msgk_table_t	*table;
	int					entries;	// as the level declared it
} ks_table_t;

static ks_table_t	ks_tables[CLK_MAX_TABLES];
static int			ks_num_tables;

// the level's part layouts, by number, from KP_part_layouts' entries (count 0: none)
static partlayout_t	ks_layouts[PL_TABLE_ENTRIES];
// whether the level has already declared each game table (one that holds no configuration strings), indexed by the
// table's number less MSGK_T_PART_LAYOUTS: only the first table of a name is bound
static qboolean		ks_game_table_seen[MSGK_T_HUD_BINDINGS - MSGK_T_PART_LAYOUTS + 1];

// the level's light numbers: each one's lights, from KP_lights' entries (count 0: none)
static struct
{
	kplight_t	*lights;
	int			count;
}					ks_lights[KL_TABLE_ENTRIES];

// frees the lights of light number number
static void KS_LightsFree (int number)
{
	if (ks_lights[number].lights)
		Z_Free (ks_lights[number].lights);
	ks_lights[number].lights = NULL;
	ks_lights[number].count = 0;
}

// the level's light numbers have no lights
static void KS_LightsClear (void)
{
	int		i;

	for (i = 0; i < KL_TABLE_ENTRIES; i++)
		KS_LightsFree (i);
}

// a snapshot read whole: its entities and their rows (the library fills the rows it holds), and the player; the
// classes are written by the read and not used (a class this engine has no binding for gives an empty row)
static kpnp_entity		ks_entities[MAX_EDICTS];
static kpnp_class_id	ks_classes[MAX_EDICTS];
static msgk_row_t		ks_rows[MAX_EDICTS];
static msgk_player_t	ks_player;

// the newest snapshot's area bits, which cl.frame points at: a run for the loaded map's areas, never fewer than the 32
// bytes a renderer that does not read areabytes reads, made at the level's first snapshot that carries any, and freed
// only where cl is cleared (CL_KpnpLevel), since cl.frames[] and cl.refdef hold the pointer too
static byte				*ks_vis;
static int				ks_vis_areas;	// the areas it was made for

// the snapshot's number (the level's first is 2), and for each entity the number of the last snapshot that held it (0:
// none)
static unsigned		ks_snap_no;
static unsigned		ks_seen[MAX_EDICTS];

// the level's number for each class whose events this client reads, by this engine's class number (MSGK_*); 0 for a
// class the level has not declared
static uint32_t		ks_class_ids[MSGK_CLASS_MAX + 1];

// whether KP_DRAFT_HUD_1 is active on the connection; the room this client offers in its HELLO, and the empty room of a
// connection without the extension
static qboolean			ks_hud_active;
static const hudroom_t	ks_hud_room = HUD_CLIENT_ROOM;
static const hudroom_t	ks_no_room;

// the tick of each of the last snapshots by its number, to find a snapshot's base among the frames held; the tick of the
// snapshot before and of its base (-1 for none); ks_base_at, ks_prev_at and ks_pbase_at map an
// entity's number to its place (plus one) in the frame of the base, of the snapshot before and of its base while the
// snapshot is compared with them
#define	KS_SNAP_RING	64
static struct
{
	uint64_t	number;
	int			tick;
}				ks_snap_ticks[KS_SNAP_RING];
static int		ks_prev_tick, ks_prev_base_tick;
static short	ks_base_at[MAX_EDICTS], ks_prev_at[MAX_EDICTS], ks_pbase_at[MAX_EDICTS];

/*
==============================================================================

HELPERS

==============================================================================
*/

qboolean CL_KpnpRefuse (clk_close_t *why, uint64_t reason, const char *fmt, ...)
{
	va_list	args;

	why->reason = kpnp_close_reason_of (reason);
	va_start (args, fmt);
	vsnprintf (why->text, sizeof(why->text), fmt, args);
	va_end (args);
	return false;
}

// a span (no zero byte in it) as a string in dst: false when it does not fit
static qboolean KS_CopySpan (char *dst, size_t size, kpnp_span s)
{
	if (s.n >= size)
		return false;
	if (s.n)
		memcpy (dst, s.p, s.n);
	dst[s.n] = 0;
	return true;
}

/*
==============================================================================

THE LEVEL AND ITS TABLES

==============================================================================
*/

// the movement the level names (7.1): kp.pmove with no identity, or a movement module (whose positions are the classic
// move's), is classic; kp.pmove.wide with the extension's name, or a movement module on a wide level, is wide; the
// client does not predict any other
static cl_move_t KS_Movement (const kpnp_client_event *ev)
{
	const char		*name = ev->u.level.movement.text;
	const kpnp_span	id = ev->u.level.move_id;

	if ((!strcmp (name, MOVELEVEL_PMOVE) && !id.n) || !strcmp (name, MOVELEVEL_MODULE))
		return CL_MOVE_CLASSIC;
	if ((!strcmp (name, MOVELEVEL_PMOVE_WIDE) && id.n == sizeof(NETKPNP_EXT_MOVE_WIDE) - 1
		&& !memcmp (id.p, NETKPNP_EXT_MOVE_WIDE, id.n)) || !strcmp (name, MOVELEVEL_MODULE_WIDE))
		return CL_MOVE_WIDE;
	return CL_MOVE_NONE;
}

// LEVEL: the level's data, the player, and an empty store for the server's HUD elements
qboolean CL_KpnpLevel (const kpnp_client_event *ev, clk_close_t *why)
{
	uint64_t	usec, player;
	const char	*game, *problem;
	char		title[KPNP_TITLE_MAX + 1];

	ks_num_tables = 0;
	memset (ks_layouts, 0, sizeof(ks_layouts));
	memset (ks_game_table_seen, 0, sizeof(ks_game_table_seen));
	KS_LightsClear ();
	ks_snap_no = 1;
	memset (ks_seen, 0, sizeof(ks_seen));
	memset (ks_snap_ticks, 0, sizeof(ks_snap_ticks));
	ks_prev_tick = ks_prev_base_tick = -1;
	memset (ks_class_ids, 0, sizeof(ks_class_ids));

	usec = ev->u.level.tick_len.v;
	player = ev->u.level.player.v;
	if (usec < 1000 || usec > 1000000 || usec % 1000)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the tick length of %llu microseconds is not a whole number "
			"of milliseconds from 1 to 1000", (unsigned long long)usec);
	if (player < 1 || player > MAX_CLIENTS)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the player entity %llu is not from 1 to %i",
			(unsigned long long)player, MAX_CLIENTS);
	if (!KS_CopySpan (title, sizeof(title), ev->u.level.title))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "the level's title is too long");

	game = strcmp (ev->u.level.game.text, BASEDIRNAME) ? ev->u.level.game.text : "";
	problem = FS_GamedirProblem (game);
	if (problem)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the game folder \"%s\" is not usable: %s", game, problem);

	free (ks_vis);
	ks_vis = NULL;
	// the count only has to differ from the last level's: the library's serial starts again with each connection
	CL_ServerData (cl.servercount + 1, false, game, (int)player - 1, title);
	HUD_Init (&cl.hud, ks_hud_active ? &ks_hud_room : &ks_no_room, false);
	cl.movement = KS_Movement (ev);
	cl_soundload.trips = -1;
	cls.frame_msec = (int)(usec / 1000);
	cls.serverProtocol = PROTOCOL_VERSION;
	return true;
}

// how many entries a table holds: the level's size for a resource table, its fixed count for any other
static int KS_TableSize (const msgk_table_t *t)
{
	return t->rt ? CL_TableSize (t->rt) : t->count;
}

/*
True when the table can hold that many entries; a resource table is grown to them while the level has not loaded.
Otherwise the connection is refused: with PROTOCOL for a resource table past KPNP_TABLE_ENTRIES or without the memory,
with CANNOT_HOLD for any other table and for a resource table that would grow after the level loaded.
*/
static qboolean KS_TableHeld (const msgk_table_t *t, uint64_t entries, clk_close_t *why)
{
	const uint64_t	most = t->rt ? KPNP_TABLE_ENTRIES : (uint64_t)t->count;

	if (entries > most)
		return CL_KpnpRefuse (why, t->rt ? KPNP_CLOSE_PROTOCOL : KPNP_CLOSE_CANNOT_HOLD, "%s has %llu entries, the most "
			"held is %llu", t->name,
			(unsigned long long)entries, (unsigned long long)most);
	if (!t->rt || entries <= (uint64_t)KS_TableSize (t))
		return true;
	if (CL_TablesLoaded ())
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "%s declared again with %llu entries after the level loaded",
			t->name, (unsigned long long)entries);
	if (!CL_TablesGrow (t->rt, (int)entries))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "no memory for the %llu entries of %s",
			(unsigned long long)entries, t->name);
	return true;
}

// true when t is a game table that is not bound: any table after the first of that name in a level, or a first one
// with more entries than this client holds (for which the client prints why; the connection stays)
static qboolean KS_GameTableUnbound (const msgk_table_t *t, uint64_t entries)
{
	qboolean	*seen;

	if (t->first >= 0)
		return false;
	if (t->table - MSGK_T_PART_LAYOUTS >= sizeof(ks_game_table_seen) / sizeof(ks_game_table_seen[0]))
		return true;		// a game table this client has no slot for
	seen = &ks_game_table_seen[t->table - MSGK_T_PART_LAYOUTS];
	if (*seen)
		return true;
	*seen = true;
	if (entries <= (uint64_t)t->count)
		return false;
	Com_Printf ("KPNP: %s of %llu entries is not used: this client holds %d\n", t->name, (unsigned long long)entries,
		t->count);
	return true;
}

// TABLE: a table of the level; one this engine has no use for, or a second table of a name already bound, is left to
// the library
qboolean CL_KpnpTable (const kpnp_client_event *ev, clk_close_t *why)
{
	const msgk_table_t	*t;
	int					i;

	t = MSG_KpnpTableNamed (ev->u.table.name.text);
	if (!t || KS_GameTableUnbound (t, ev->u.table.entries))
		return true;
	if (!KS_TableHeld (t, ev->u.table.entries, why))
		return false;
	for (i = 0; i < ks_num_tables; i++)
		if (ks_tables[i].table == t)
			return true;
	if (ks_num_tables == CLK_MAX_TABLES)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "more tables than this client's limit of %i", CLK_MAX_TABLES);

	ks_tables[ks_num_tables].id = ev->u.table.id.v;
	ks_tables[ks_num_tables].table = t;
	ks_tables[ks_num_tables].entries = (int)ev->u.table.entries;
	ks_num_tables++;
	return true;
}

/*
The length of the skin a model's skin list gained: the value over the string held, when the string held is the value's
start. 0 for any other string, for another table, and before the refresh is prepared.
*/
static int KS_SkinLength (const msgk_table_t *t, uint32_t index, const char *value)
{
	const char	*held;
	size_t		have, len;

	if (!cl.refresh_prepped || t->rt != RT_MODELSKINS)
		return 0;
	held = CL_TableName (RT_MODELSKINS, (int)index);
	have = strlen (held);
	len = strlen (value);
	if (len <= have || strncmp (value, held, have))
		return 0;
	return (int)(len - have);
}

// stores an entry's value: a resource table's entry in its table, any other entry as its configuration string
static qboolean KS_SetEntry (const msgk_table_t *t, uint32_t index, const char *value, size_t n, clk_close_t *why)
{
	const int	cs = t->first + (int)index;		// the entry's configuration string, in the classic range

	if ((t->rt || cs != CS_STATUSBAR) && n >= MAX_QPATH)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "entry %u of %s: a value of %llu bytes, the most held is %i",
			(unsigned)index, t->name, (unsigned long long)n, MAX_QPATH - 1);
	if (cl.refresh_prepped && t->rt == RT_MODELS && index > 0 && value[0] == '*'
		&& (atoi (value + 1) < 1 || atoi (value + 1) >= CM_NumInlineModels ()))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "entry %u of %s: the map has no brush model %s",
			(unsigned)index, t->name, value);
	if ((t->rt == RT_MODELS || t->rt == RT_MODELSKINS) && index == RT_PLAYER_MODEL && cl.num_models > MAX_MODELS)
		return true;		// index 255 means the player's own model: a model table past protocol 32's has no entry there
	if (t->rt)
		CL_TableEntry (t->rt, (int)index, value, KS_SkinLength (t, index, value));
	else if (MSG_KpnpEntryOf (cs) == cs)	// not the status bar's tail: entry CS_STATUSBAR holds the whole bar
		CL_ConfigString (cs, value, 0);
	return true;
}

// parses entry index of KP_part_layouts into that layout's groups; a text PL_ParseLayout refuses leaves the layout
// empty
static void KS_SetLayout (uint32_t index, kpnp_span value)
{
	ks_layouts[index].count = PL_ParseLayout ((const char *)value.p, value.n, ks_layouts[index].groups);
}

// parses entry index of KP_lights into that light number's lights, in place of those it held. An entry KL_ParseText
// refuses, an empty one and number 0's leave the number with none
static void KS_SetLights (uint32_t index, kpnp_span value)
{
	const char	*text = (const char *)value.p;
	int			count = KL_ParseText (text, value.n, NULL, 0);

	KS_LightsFree ((int)index);
	if (!index || count <= 0)
		return;		// no entity carries light number 0
	ks_lights[index].lights = Z_Malloc (count * (int)sizeof(kplight_t));
	ks_lights[index].count = KL_ParseText (text, value.n, ks_lights[index].lights, count);
}

// parses an entry of a game table into the client's copy of that table
static void KS_SetGameEntry (const msgk_table_t *t, uint32_t index, kpnp_span value)
{
	if (t->table == MSGK_T_PART_LAYOUTS)
		KS_SetLayout (index, value);
	else if (t->table == MSGK_T_LIGHTS)
		KS_SetLights (index, value);
	else if (t->table == MSGK_T_HUD_BINDINGS)
		CL_HudStatSet (&cl.hudstat, (int)index, (const char *)value.p, value.n, cl.num_images);
}

// TABLE_SET: one entry of a table the level declared
qboolean CL_KpnpTableSet (const kpnp_client_event *ev, clk_close_t *why)
{
	const msgk_table_t	*t;
	char				value[MSGK_LEVEL_LENGTH + 1];
	uint32_t			index;
	int					i;

	for (i = 0; i < ks_num_tables; i++)
		if (ks_tables[i].id == ev->u.table_set.table.v)
			break;
	if (i == ks_num_tables)
		return true;
	t = ks_tables[i].table;

	index = ev->u.table_set.index.v;
	if (index >= (uint32_t)KS_TableSize (t))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "entry %u of %s: the table has %i", (unsigned)index, t->name,
			KS_TableSize (t));
	if (t->first < 0)
	{
		KS_SetGameEntry (t, index, ev->u.table_set.value);
		return true;		// no entry of a game table closes the connection
	}
	if (ev->u.table_set.value.n > (size_t)t->length || !KS_CopySpan (value, sizeof(value), ev->u.table_set.value))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "entry %u of %s: a value of %llu bytes, the most held is %i",
			(unsigned)index, t->name, (unsigned long long)ev->u.table_set.value.n, t->length);
	return KS_SetEntry (t, index, value, ev->u.table_set.value.n, why);
}

const partgroup_t *CL_PartLayout (int layout, int *count)
{
	if (layout < 1 || layout >= PL_TABLE_ENTRIES || !ks_layouts[layout].count)
	{
		*count = 0;
		return NULL;
	}
	*count = ks_layouts[layout].count;
	return ks_layouts[layout].groups;
}

const kplight_t *CL_LightNumber (int number, int *count)
{
	if (number < 1 || number > KL_MAX_NUMBER || !ks_lights[number].count)
	{
		*count = 0;
		return NULL;
	}
	*count = ks_lights[number].count;
	return ks_lights[number].lights;
}

/*
==============================================================================

SNAPSHOTS

==============================================================================
*/

// the rows of the snapshot into the static arrays, only as many of them cleared as it holds; the count is set for
// KPNP_OK. counts takes the rows, the time it took, and a snapshot the library no longer held.
static kpnp_result KS_ReadRows (const kpnp_client *client, const kpnp_client_event *ev, msgk_counts_t *counts,
	size_t *count)
{
	const double	start = KPLog_Time ();
	kpnp_rows_out	out;
	kpnp_result		r;

	memset (ks_rows, 0, ev->u.snapshot.entities * sizeof(ks_rows[0]));
	memset (&ks_player, 0, sizeof(ks_player));
	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	out.player_row = &ks_player;
	out.entities = ks_entities;
	out.class_of = ks_classes;
	out.rows = ks_rows;
	out.row_stride = sizeof(ks_rows[0]);
	out.capacity = ev->u.snapshot.entities;

	r = kpnp_client_snapshot_read (client, ev->u.snapshot.number, &out);
	*count = out.count;
	counts->read_us += (uint64_t)((KPLog_Time () - start) * 1000000 + 0.5);
	if (r == KPNP_OK)
		counts->rows_read += out.count;
	else if (r == KPNP_E_STATE)
		counts->snaps_gone++;
	return r;
}

// the entries the level declared for the table whose entries carry configuration strings from first; 0 when it
// declared none
static int KS_DeclaredEntries (int first)
{
	int		i;

	for (i = 0; i < ks_num_tables; i++)
		if (ks_tables[i].table->first == first)
			return ks_tables[i].entries;
	return 0;
}

int CL_KpnpJuniorsDeclared (void)
{
	return KS_DeclaredEntries (CS_JUNIORS);
}

// true when the model (an entity's or the gun's) and the sound are inside the client's tables, and every part's model
// is one the level declared for kp.models (or none)
static qboolean KS_IndexesHeld (int model, int sound, const model_part_t *parts)
{
	if ((unsigned)model >= (unsigned)cl.num_models || (unsigned)sound >= (unsigned)cl.num_sounds)
		return false;
	return MSG_KpnpPartsHeld (parts, KS_DeclaredEntries (CS_MODELS));
}

// marks entity number as in this snapshot; true when it was in the last one too. An entity that is back after missing
// exactly one snapshot is counted in counts->gaps
static qboolean KS_Continued (unsigned number, msgk_counts_t *counts)
{
	const qboolean	continued = ks_seen[number] == ks_snap_no - 1;

	counts->gaps += ks_seen[number] && ks_seen[number] == ks_snap_no - 2;
	ks_seen[number] = ks_snap_no;
	return continued;
}

// a row's direction, shape, part layout number and light number; one the row does not carry, or whose value its
// reader refuses, is none
static void KS_EntityExtras (const msgk_entity_t *row, entextras_t *extras)
{
	extras->dir.set = MSG_KpnpRowDirection (row, extras->dir.angles);
	MSG_KpnpRowShape (row, &extras->shape);
	extras->layout = row->part_layout;
	extras->light = row->light;
}

// entity i of the rows read, into the frame, with what its row gives beside its state (KS_EntityExtras)
static qboolean KS_FrameEntity (size_t i, msgk_counts_t *counts, clk_close_t *why)
{
	const unsigned	number = ks_entities[i].v;
	entity_state_t	s;
	entextras_t		extras;
	unsigned		lightbits;
	qboolean		continued;

	if (number < 1 || number >= MAX_EDICTS)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "entity number %u", number);
	if (!MSG_KpnpRowEntity (&ks_rows[i].entity, &s, &lightbits))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "entity %u: bad parts or lighting", number);

	if (!KS_IndexesHeld (s.modelindex, s.sound, s.model_parts))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "entity %u: model %i, sound %i or a part's model is past the "
			"level's tables", number, s.modelindex, s.sound);

	s.number = number;
	CL_SetModelLighting (&s, lightbits);

	continued = KS_Continued (number, counts);
	// as protocol 32's client: the old origin of an entity that stays is its origin in the frame before; a beam's is
	// the server's
	if (continued && !(s.renderfx & RF_BEAM))
		VectorCopy (cl_entities[number].current.origin, s.old_origin);
	CL_LiftGrenadeFromSolid (continued ? &cl_entities[number].current : &cl_entities[number].baseline, &s);
	KS_EntityExtras (&ks_rows[i].entity, &extras);
	CL_FrameEntity (&cl.frame, &s, &extras, continued);
	return true;
}

// the snapshot's area bits into cl.frame, as protocol 32's: none leaves every area visible
static qboolean KS_AreaBits (const kpnp_client_event *ev, clk_close_t *why)
{
	const kpnp_span	vis = ev->u.snapshot.vis;
	const int		areas = ks_vis ? ks_vis_areas : CM_NumAreas ();
	const size_t	bytes = ((size_t)areas + 7) >> 3;
	const size_t	size = bytes > MAX_MAP_AREAS / 8 ? bytes : MAX_MAP_AREAS / 8;

	if (vis.n > bytes)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the snapshot's area bits are %llu bytes, the map has %i "
			"areas", (unsigned long long)vis.n, areas);
	if (!vis.n)
		return true;
	if (!ks_vis)
	{
		ks_vis = malloc (size);
		if (!ks_vis)
			return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "no memory for the map's area bits (%llu bytes)",
				(unsigned long long)size);
		ks_vis_areas = areas;
	}

	memcpy (ks_vis, vis.p, vis.n);
	memset (ks_vis + vis.n, 0, size - vis.n);
	cl.frame.areabits = ks_vis;
	cl.frame.areabytes = (int)vis.n;
	return true;
}

// the frame of a tick, when it is still held whole: in the ring of frames and with its entities in the ring of entities
static const frame_t *KS_HeldFrame (int tick)
{
	const frame_t	*f = &cl.frames[tick & UPDATE_MASK];

	if (tick < 0 || f->serverframe != tick || !f->valid || cl.parse_entities - f->parse_entities > MAX_PARSE_ENTITIES)
		return NULL;
	return f;
}

static const entity_state_t *KS_FrameState (const frame_t *f, int i)
{
	return &cl_parse_entities[(f->parse_entities + i) & (MAX_PARSE_ENTITIES - 1)];
}

static qboolean KS_SameOrigin (const vec3_t a, const vec3_t b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

// at[] for the frame's entities (plus one), or cleared
static void KS_IndexFrame (const frame_t *f, short *at, qboolean set)
{
	int		i, n;

	for (i = 0; i < f->num_entities; i++)
	{
		n = KS_FrameState (f, i)->number;
		if (n > 0 && n < MAX_EDICTS)
			at[n] = set ? (short)(i + 1) : 0;
	}
}

/*
Whether entity now, of the snapshot, is a step-back: at its row in the base's frame (as the base has it: the snapshot left
it out) while the snapshot before showed it at another row that was newer: one that its own base did not have, or one that
its own base, a newer snapshot than this one's, had. An entity held back for a while and then shown at the row of a newer
base is catching up, and is not a step-back. A row is the entity's origin. The tables say where the entity is in each frame.
*/
static qboolean KS_IsStepBack (const entity_state_t *now, const frame_t *base, const frame_t *prev, const frame_t *pbase,
	qboolean pbase_newer)
{
	const int				n = now->number;
	const entity_state_t	*was, *before;

	if (n < 1 || n >= MAX_EDICTS || !ks_base_at[n] || !ks_prev_at[n])
		return false;
	was = KS_FrameState (prev, ks_prev_at[n] - 1);
	if (!KS_SameOrigin (KS_FrameState (base, ks_base_at[n] - 1)->origin, now->origin)
		|| KS_SameOrigin (was->origin, now->origin))
		return false;
	before = ks_pbase_at[n] ? KS_FrameState (pbase, ks_pbase_at[n] - 1) : NULL;
	return !before || !KS_SameOrigin (before->origin, was->origin) || pbase_newer;
}

static uint64_t KS_CountBack (const frame_t *base, const frame_t *prev, const frame_t *pbase, qboolean pbase_newer)
{
	uint64_t	found = 0;
	int			i;

	KS_IndexFrame (base, ks_base_at, true);
	KS_IndexFrame (prev, ks_prev_at, true);
	KS_IndexFrame (pbase, ks_pbase_at, true);
	for (i = 0; i < cl.frame.num_entities; i++)
		found += KS_IsStepBack (KS_FrameState (&cl.frame, i), base, prev, pbase, pbase_newer);
	KS_IndexFrame (base, ks_base_at, false);
	KS_IndexFrame (prev, ks_prev_at, false);
	KS_IndexFrame (pbase, ks_pbase_at, false);
	return found;
}

/*
The step-backs of the snapshot just read into cl.frame (KS_CountBack): counted when the frames of its base, of the snapshot
before and of that one's base are still held whole, and the base is one of the last KS_SNAP_RING snapshots, and the snapshot
before is newer than the base; otherwise not.
*/
static uint64_t KS_StepBacks (const kpnp_client_event *ev)
{
	const uint64_t	base = ev->u.snapshot.base.v;
	const uint64_t	number = ev->u.snapshot.number.v;
	const int		tick = cl.frame.serverframe;
	const int		base_tick = base && ks_snap_ticks[base % KS_SNAP_RING].number == base
		? ks_snap_ticks[base % KS_SNAP_RING].tick : -1;
	const frame_t	*bf = KS_HeldFrame (base_tick);
	const frame_t	*pf = KS_HeldFrame (ks_prev_tick);
	const frame_t	*pbf = KS_HeldFrame (ks_prev_base_tick);
	uint64_t		found = 0;

	if (bf && pf && pbf && bf->serverframe < pf->serverframe && pf->serverframe < tick)
		found = KS_CountBack (bf, pf, pbf, pbf->serverframe > bf->serverframe);

	ks_snap_ticks[number % KS_SNAP_RING].number = number;
	ks_snap_ticks[number % KS_SNAP_RING].tick = tick;
	ks_prev_tick = tick;
	ks_prev_base_tick = base_tick;
	return found;
}

/*
The command a snapshot applied: one this client sent. A demo's commands are those of the client that recorded it, and this
client sends none while it plays, so the one a demo's snapshot names stands for the newest sent.
*/
static qboolean KS_Applied (uint64_t input, clk_close_t *why)
{
	if (cl.attractloop && input < INT_MAX)
		cls.netchan.outgoing_sequence = (int)input + 1;
	if (input >= (uint64_t)cls.netchan.outgoing_sequence)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "the snapshot applies command %llu, the newest sent is %i",
			(unsigned long long)input, cls.netchan.outgoing_sequence - 1);
	return true;
}

static qboolean KS_Short (int v)
{
	return v >= SHRT_MIN && v <= SHRT_MAX;
}

/*
The snapshot's player into cl.frame. On a level of the classic move a position or a velocity beyond 16 bits is a value
the client does not hold there, as the 16-bit fields protocol 32 and the classic move keep them.
*/
static qboolean KS_FramePlayer (clk_close_t *why)
{
	const pmwide_t	*w = &cl.frame.pmw;
	int				i;

	if (!MSG_KpnpRowPlayer (&ks_player, &cl.frame.playerstate, &cl.frame.pmw))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "the player: bad parts");
	memcpy (cl.frame.movevalues, ks_player.movevalues, sizeof(cl.frame.movevalues));
	memcpy (cl.frame.movestate, ks_player.movestate, sizeof(cl.frame.movestate));
	for (i = 0; i < 3 && cl.movement == CL_MOVE_CLASSIC; i++)
		if (!KS_Short (w->origin[i]) || !KS_Short (w->velocity[i]))
			return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the player: a position of %i,%i,%i or a velocity of "
				"%i,%i,%i eighths, beyond the classic move's 16 bits", w->origin[0], w->origin[1], w->origin[2],
				w->velocity[0], w->velocity[1], w->velocity[2]);
	if (!KS_IndexesHeld (cl.frame.playerstate.gunindex, 0, cl.frame.playerstate.model_parts))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "the player: gun model %i or a part's model is past the level's "
			"tables", cl.frame.playerstate.gunindex);
	if (!(cl.frame.playerstate.fov >= 1 && cl.frame.playerstate.fov <= 179))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the player: a field of view of %g",
			cl.frame.playerstate.fov);
	return true;
}

// SNAPSHOT: the snapshot read whole into cl.frame
qboolean CL_KpnpSnapshot (const kpnp_client *client, const kpnp_client_event *ev, msgk_counts_t *counts,
	clk_close_t *why)
{
	const uint64_t	tick = ev->u.snapshot.tick.v;
	const uint64_t	input = ev->u.snapshot.input_applied.v;
	kpnp_result		r;
	size_t			i, count;

	if (ev->u.snapshot.entities > MAX_EDICTS)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a snapshot of %llu entities, the most held is %i",
			(unsigned long long)ev->u.snapshot.entities, MAX_EDICTS);
	if (!KS_Applied (input, why))
		return false;
	if (tick > (uint64_t)(INT_MAX / cls.frame_msec))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the snapshot's tick %llu is out of range",
			(unsigned long long)tick);

	r = KS_ReadRows (client, ev, counts, &count);
	if (r == KPNP_E_STATE)
		return true;	// the library no longer holds the snapshot
	if (r == KPNP_E_CANNOT_HOLD)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a snapshot holds a value this client cannot");
	if (r != KPNP_OK)
		return CL_KpnpRefuse (why, KPNP_CLOSE_FINISHED, "the snapshot could not be read (%i)", (int)r);

	memset (&cl.frame, 0, sizeof(cl.frame));
	if (!KS_AreaBits (ev, why) || !KS_FramePlayer (why))
		return false;
	if (cl.attractloop)
		cl.frame.playerstate.pmove.pm_flags |= PMF_NO_PREDICTION;	// a demo's view is the recorded one, as protocol 32's
	cl.frame.serverframe = (int)tick;
	cl.frame.deltaframe = -1;
	cl.frame.valid = true;
	CL_FrameClock ();

	cl.frame.parse_entities = cl.parse_entities;
	ks_snap_no++;
	for (i = 0; i < count; i++)
		if (!KS_FrameEntity (i, counts, why))
		{
			cl.frame.valid = false;		// the last whole picture stays up until the connection ends
			return false;
		}

	counts->stepbacks += KS_StepBacks (ev);
	cls.netchan.incoming_acknowledged = (int)input;
	CL_FrameArrived ();
	return true;
}

/*
==============================================================================

EVENTS AND A DEMO'S STUFFED TEXT

==============================================================================
*/

// checks a sound event's KP_sound values (MSG_KpnpSoundAdditions): unknown flag bits are cleared, and a value outside
// KP_DRAFT_SOUND_1's range becomes 0, so the sound plays without it. Named once a level on the console;
// never a protocol error
static void KS_SoundAdditions (msgk_sound_t *s)
{
	if (MSG_KpnpSoundAdditions (s))
		Com_PrintfOnce (LO_CLIENT_LEVEL, "kpnp.sound", 0, "kp.sound: KP_sound values out of range are left out of this level's sounds\n");
}

// kp.sound: the sound is started
static qboolean KS_SoundEvent (const kpnp_client_event *ev, clk_close_t *why)
{
	msgk_sound_t	s;

	if (ev->u.event.row.n != sizeof(s))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "a sound row of %llu bytes",
			(unsigned long long)ev->u.event.row.n);
	memcpy (&s, ev->u.event.row.p, sizeof(s));

	if (s.entity >= MAX_EDICTS || s.index >= (uint32_t)cl.num_sounds || s.channel > 7)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "a sound %u of entity %u on channel %u", (unsigned)s.index,
			(unsigned)s.entity, (unsigned)s.channel);
	if (!(s.volume >= 0 && s.volume <= 1) || !(s.attenuation >= 0 && s.attenuation <= KS_SOUND_MAX_ATTN)
		|| !(s.offset >= -KS_SOUND_MAX_OFFSET && s.offset <= KS_SOUND_MAX_OFFSET))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a sound with volume %g, attenuation %g and offset %g",
			s.volume, s.attenuation, s.offset);
	if (s.offset < 0 && s.offset > -1.0f / 64)
		s.offset = 0;	// below the smallest step protocol 32 sends: no pitch change, as its byte gives
	KS_SoundAdditions (&s);

	CL_ServerSound (&s);
	return true;
}

// a HUD status's name, for the line that closes the connection
static const char *KS_HudStatus (int status)
{
	static const char	*const names[] = {"OK", "NOT_SHOWN", "BAD_CLIENT", "BAD_VALUE", "NO_ELEMENT", "NO_ROOM"};

	if (status < 0 || status >= (int)(sizeof(names) / sizeof(names[0])))
		return "an unknown status";
	return names[status];
}

// KP_hud_element: sets the element, or removes it (kind 0). A record that breaks game/kp_hud.h's rules or passes what
// this client offered closes the connection.
static qboolean KS_HudElementEvent (const kpnp_client_event *ev, clk_close_t *why)
{
	msgk_hudelem_t		row;
	kp_hud_element_t	e;
	int32_t				id;
	int					status;

	if (ev->u.event.row.n != sizeof(row))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "a HUD element row of %llu bytes",
			(unsigned long long)ev->u.event.row.n);
	if (!ks_hud_active)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a HUD element on a connection without %s", KP_HUD_DRAFT1);
	memcpy (&row, ev->u.event.row.p, sizeof(row));
	if (!MSG_KpnpRowHudElement (&row, &id, &e))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a HUD element %u: a value past 2147483647",
			(unsigned)row.id);

	e.flags &= KP_HUD_FLAGS_ALL;	// bits this client does not know are ignored
	status = e.kind ? HUD_ElementRule (&e, cl.num_images) : KP_HUD_OK;
	if (status == KP_HUD_OK)
		status = HUD_SetElement (&cl.hud, id, &e);
	if (status != KP_HUD_OK)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a HUD element %d: %s", (int)id, KS_HudStatus (status));
	return true;
}

// KP_hud_content: sets a slot of an element the client holds. A record that breaks game/kp_hud.h's rules for the
// element's kind or passes what this client offered closes the connection.
static qboolean KS_HudContentEvent (const kpnp_client_event *ev, clk_close_t *why)
{
	msgk_hudcontent_t	row;
	const hudelem_t		*el;
	const char			*text;
	uint32_t			len;
	int32_t				id, number;
	int					slot, source, status;

	if (ev->u.event.row.n != sizeof(row))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "a HUD content row of %llu bytes",
			(unsigned long long)ev->u.event.row.n);
	if (!ks_hud_active)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a HUD slot on a connection without %s", KP_HUD_DRAFT1);
	memcpy (&row, ev->u.event.row.p, sizeof(row));
	if (row.text.len > sizeof(row.text.data))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a HUD element %u, slot %u: a text of %u bytes",
			(unsigned)row.id, (unsigned)row.slot, (unsigned)row.text.len);
	if (!MSG_KpnpRowHudContent (&row, &id, &slot, &source, &number, &text, &len))
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a HUD element %u, slot %u: a value past 2147483647",
			(unsigned)row.id, (unsigned)row.slot);

	el = HUD_Find (&cl.hud, id);
	status = el ? HUD_SlotRule (el->e.kind, slot, len > 0, source || number, source, number) : KP_HUD_NO_ELEMENT;
	if (status == KP_HUD_OK)
		status = HUD_SetSlot (&cl.hud, id, slot, source, number, text, len);
	if (status != KP_HUD_OK)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "a HUD element %d, slot %d: %s", (int)id, slot,
			KS_HudStatus (status));
	return true;
}

// EVENT: by its class, a sound is started or the server's HUD elements change; counts takes the sounds and the HUD
// records kept. An event of a class this client does not read closes the connection.
qboolean CL_KpnpEvent (const kpnp_client_event *ev, msgk_counts_t *counts, clk_close_t *why)
{
	const uint32_t	class_id = ev->u.event.cls.v;
	qboolean		ok;

	// ks_class_ids holds 0 for a class the level has not declared, so class 0 must match none
	if (!class_id)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "an event of class 0, which this client does not read");
	if (class_id == ks_class_ids[MSGK_SOUND])
	{
		counts->sound_events++;
		return KS_SoundEvent (ev, why);
	}
	if (class_id == ks_class_ids[MSGK_HUD_ELEMENT])
		ok = KS_HudElementEvent (ev, why);
	else if (class_id == ks_class_ids[MSGK_HUD_CONTENT])
		ok = KS_HudContentEvent (ev, why);
	else
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "an event of class %u, which this client does not read",
			(unsigned)class_id);
	if (ok)
		counts->hud_records++;
	return ok;
}

// a class the level declared and the library bound: its number is kept when this client reads its events
void CL_KpnpClassSeen (const char *name, kpnp_class_id id)
{
	const int	n = MSG_KpnpClassNumber (name);

	if (n == MSGK_SOUND || n == MSGK_HUD_ELEMENT || n == MSGK_HUD_CONTENT)
		ks_class_ids[n] = id.v;
}

void CL_KpnpSetHudActive (qboolean active)
{
	ks_hud_active = active;
}

// a demo's stuffed command that is not run, named once in a level
static void KS_NoteDiscarded (kpnp_span command)
{
	char	name[32];
	size_t	i;

	if (!KPLog_Once (LO_CLIENT_LEVEL, "kpnp.stuff", 0))
		return;

	for (i = 0; i < command.n && i < sizeof(name) - 1; i++)
		name[i] = (command.p[i] >= ' ' && command.p[i] < 127) ? command.p[i] : '?';
	name[i] = 0;
	Com_Printf ("The demo's command \"%s\" is not run: a KPNP demo runs only \"play\"\n", name);
}

// "play": each word is a sound's name, started when it is a path this client may use
static void KS_StuffPlay (kpnp_span args)
{
	kpnp_split_iter	it;
	kpnp_span		word;
	kpnp_path		path;

	memset (&it, 0, sizeof(it));
	it.size = sizeof(it);
	if (kpnp_split_begin (&it, args) != KPNP_OK)
		return;
	while (kpnp_split_next (&it, &word) == KPNP_OK)
		if (kpnp_stuffed_sound (word, &path) == KPNP_OK)
			S_StartLocalSound (path.text);
}

// a KPNP demo's stuffed text (9.4): plays its sounds and runs nothing else (a demo has no server, so "cmd" is dropped
// too); false when it ends the play (disconnect)
qboolean CL_KpnpStuffText (const char *text)
{
	kpnp_stuffed_iter	it;
	kpnp_stuffed_cmd	cmd;

	memset (&it, 0, sizeof(it));
	it.size = sizeof(it);
	if (kpnp_stuffed_begin (&it, kpnp_span_of (text, strlen (text))) != KPNP_OK)
		return false;

	memset (&cmd, 0, sizeof(cmd));
	cmd.size = sizeof(cmd);
	while (kpnp_stuffed_next (&it, &cmd) == KPNP_OK)
	{
		switch (cmd.action)
		{
		case KPNP_STUFF_PLAY:
			KS_StuffPlay (cmd.arg);
			break;
		case KPNP_STUFF_CMD:
			break;
		case KPNP_STUFF_DISCONNECT:
			return false;
		default:
			KS_NoteDiscarded (cmd.command);
			break;
		}
	}
	return true;
}
