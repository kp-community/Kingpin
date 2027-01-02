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
sv_kpnpsnap.c: what the server tells libkpnp of the level and the world for its KPNP clients (KP-RFC 0003): the level's
declarations (its tables, its classes, the configuration strings set so far and the baselines), then a tick of the world
each frame and each client's view of it. Compiled only in a build with libkpnp.
*/
#include "sv_kpnp.h"
#include "../qcommon/movelevel.h"
#include "../qcommon/hudstat.h"

// the world of the newest tick, one row for every viewer, and each entity's class (0: not in the world)
static msgk_entity_t	svk_world[MAX_EDICTS];
static kpnp_class_id	svk_class_of[MAX_EDICTS];
// 1 for each row to mark afresh in the next tick stored; kept when the library refuses a tick
static uint8_t			svk_afresh[MAX_EDICTS];
static int				svk_packed;					// the rows SVK_PackWorld filled last
static kpnp_entity		svk_visible[MAX_EDICTS];	// a client's view, while its snapshot is made

// the frame number of the newest tick stored in this level, -1 for none
static int				svk_last_tick;

// the entries of the level's resource tables, which every row's indexes are staged within
static int				svk_sizes[RT_NUM];
// the level's entity class declares the entity extension's fields (the game library looked it up): every row stages
// its entity's direction, shape, layout number and light number
static qboolean			svk_entity_fields;

// the lines printed once a level: each is KPLog_Once's index under the key "sv.kpnp"
enum
{
	SVK_ONCE_TICK_RANGE,
	SVK_ONCE_TICK_NOMEM,
	SVK_ONCE_TICK_BUG,
	SVK_ONCE_SNAP_RANGE,
	SVK_ONCE_SNAP_NOMEM,
	SVK_ONCE_SNAP_BUG,
	SVK_ONCE_STRING,
	SVK_ONCE_LAYOUT,
	SVK_ONCE_LIGHT,
	SVK_ONCE_INDEX,
	SVK_ONCE_BINDING
};

// prints that who (an entity, a player) named a model or a sound outside the level's tables
static void SVK_PrintBadIndex (const char *who)
{
	Com_Printf ("KPNP: %s names a model or a sound outside the level's tables: KPNP clients are sent none in its "
		"place\n", who);
}

// what SV_BuildClientFrame sends of an entity before it looks at a viewer
static qboolean SVK_Visible (const entity_state_t *s, int svflags)
{
	if (svflags & SVF_NOCLIENT)
		return false;
	return s->num_parts || s->modelindex || s->effects || s->sound || s->event;
}

// the baselines protocol 32 sends: an entity with a model, an effect or a sound
static qboolean SVK_HasBaseline (const entity_state_t *s)
{
	return s->modelindex || s->effects || s->sound;
}

// the bytes of value that SVK_SetValue gives table t: a value over the table's length is given as one byte more
static size_t SVK_ValueLength (const msgk_table_t *t, const char *value)
{
	const char	*end = memchr (value, 0, (size_t)t->length + 1);

	return end ? (size_t)(end - value) : (size_t)t->length + 1;
}

// sets one entry of table t to value; the library refuses a value longer than the table's length
static kpnp_result SVK_SetValue (kpnp_server *svk, const msgk_table_t *t, int entry, const char *value)
{
	return kpnp_server_table_set (svk, kpnp_table_id_of (t->table), kpnp_table_ix_of ((uint32_t)entry),
		kpnp_span_of (value, SVK_ValueLength (t, value)));
}

// the configuration string index as its table's entry; KPNP_EMPTY for a string of no table
static kpnp_result SVK_SetEntry (kpnp_server *svk, int index)
{
	const msgk_table_t	*t;
	int					entry;

	t = MSG_KpnpTableOf (index, &entry);
	if (!t)
		return KPNP_EMPTY;
	return SVK_SetValue (svk, t, entry, t->rt ? SV_TableName (t->rt, entry) : sv.configstrings[index]);
}

// the KPNP table of resource table t
static const msgk_table_t *SVK_ResourceTable (restable_t t)
{
	const msgk_table_t	*table;
	int					i, count;

	table = MSG_KpnpTables (&count);
	for (i = 0; i < count; i++)
		if (table[i].rt == t)
			return &table[i];
	return NULL;
}

// declares the resource tables' entries past their classic sizes, which no configuration string holds
static kpnp_result SVK_DeclareWide (kpnp_server *svk, int *count)
{
	kpnp_result	r;
	int			t, i;

	for (t = RT_MODELS; t < RT_NUM; t++)
		for (i = RT_ClassicSize ((restable_t)t); i < SV_TableSize ((restable_t)t); i++)
		{
			if (!SV_TableName ((restable_t)t, i)[0])
				continue;
			r = SVK_SetValue (svk, SVK_ResourceTable ((restable_t)t), i, SV_TableName ((restable_t)t, i));
			if (r == KPNP_EMPTY)
				continue;
			if (r != KPNP_OK)
				return r;
			(*count)++;
		}
	return KPNP_OK;
}

static kpnp_result SVK_DeclareStrings (kpnp_server *svk, int *count)
{
	kpnp_result	r;
	int			i;

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		if (!sv.configstrings[i][0])
			continue;
		r = SVK_SetEntry (svk, i);
		if (r == KPNP_EMPTY)
			continue;
		if (r != KPNP_OK)
			return r;
		(*count)++;
	}
	return SVK_DeclareWide (svk, count);
}

// the stream 0 bytes of the TABLESETs SVK_DeclareStrings sends
static int64_t SVK_StringsBytes (void)
{
	const msgk_table_t	*t;
	const char			*value;
	int64_t				bytes = 0;
	int					i, entry, r;

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		t = sv.configstrings[i][0] ? MSG_KpnpTableOf (i, &entry) : NULL;
		value = !t ? NULL : t->rt ? SV_TableName (t->rt, entry) : sv.configstrings[i];
		if (value)
			bytes += MSG_KpnpTableSetBytes (t->table, (uint32_t)entry, (int64_t)SVK_ValueLength (t, value));
	}
	for (r = RT_MODELS; r < RT_NUM; r++)
		for (i = RT_ClassicSize ((restable_t)r); i < SV_TableSize ((restable_t)r); i++)
		{
			value = SV_TableName ((restable_t)r, i);
			t = SVK_ResourceTable ((restable_t)r);
			if (value[0] && t)
				bytes += MSG_KpnpTableSetBytes (t->table, (uint32_t)i, (int64_t)SVK_ValueLength (t, value));
		}
	return bytes;
}

// sets each defined layout's entry of KP_part_layouts to its text, and counts those set in count. An entry that cannot
// be set is reported once: its layout's entities are drawn as with none, and the level is still served
static void SVK_DeclareLayouts (kpnp_server *svk, int *count)
{
	const msgk_table_t	*table = MSG_KpnpTableNamed (MSGK_PART_LAYOUTS_NAME);
	const partgroup_t	*groups;
	char				text[PL_TEXT_MAX + 1];
	int					layout, n, entries = SV_PartLayoutEntries ();
	kpnp_result			r;

	for (layout = 1; layout < entries; layout++)
	{
		groups = SV_PartLayout (layout, &n);
		if (!groups || !PL_LayoutText (groups, n, text, sizeof(text)))
			continue;
		r = SVK_SetValue (svk, table, layout, text);
		if (r == KPNP_OK)
			(*count)++;
		else
			Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_LAYOUT,
				"KPNP: entry %i of %s could not be set (%d): KPNP clients draw it as no layout\n", layout, table->name, r);
	}
}

// sets each defined light number's entry of KP_lights to its lights' text, and counts those set in count. An entry that
// cannot be set is reported once: its number's entities show no lights, and the level is still served
static void SVK_DeclareLights (kpnp_server *svk, int *count)
{
	const msgk_table_t	*table = MSG_KpnpTableNamed (MSGK_LIGHTS_NAME);
	const kplight_t		*lights;
	char				*text;
	int					light, n, length;
	int					size = SV_EntityLightLongest () + 1, entries = SV_EntityLightEntries ();
	kpnp_result			r;

	if (!entries)
		return;
	text = Z_Malloc (size);
	for (light = 1; light < entries; light++)
	{
		lights = SV_EntityLights (light, &n);
		length = lights ? KL_Text (lights, n, text, (size_t)size) : 0;
		if (!length)
			continue;
		r = kpnp_server_table_set (svk, kpnp_table_id_of (table->table), kpnp_table_ix_of ((uint32_t)light),
			kpnp_span_of (text, (size_t)length));
		if (r == KPNP_OK)
			(*count)++;
		else
			Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_LIGHT,
				"KPNP: entry %i of %s could not be set (%d): KPNP clients show no lights for it\n", light, table->name, r);
	}
	Z_Free (text);
}

// sets each held binding's entry of KP_hud_binding and counts those set in count
static void SVK_DeclareBindings (kpnp_server *svk, int *count)
{
	kp_hud_binding_t	b;
	int					binding;

	for (binding = 0; binding < KP_HUD_BINDINGS; binding++)
		if (SV_HudBinding (binding, &b) && SV_KpnpSetHudBinding (svk, binding) == KPNP_OK)
			(*count)++;
}

// sets the entries of every game table the level declared
static void SVK_DeclareGameTables (kpnp_server *svk, msgk_level_log_t *decl)
{
	SVK_DeclareLayouts (svk, &decl->entries);
	SVK_DeclareLights (svk, &decl->entries);
	if (decl->bindings)
		SVK_DeclareBindings (svk, &decl->entries);
}

static kpnp_result SVK_DeclareBaselines (kpnp_server *svk, int *count)
{
	msgk_entity_t	row;
	kpnp_result		r;
	int				e;

	for (e = 1; e < ge->num_edicts; e++)
	{
		if (!SVK_HasBaseline (&sv.baselines[e]))
			continue;
		if (MSG_KpnpEntityRow (&row, &sv.baselines[e], svk_sizes)
			&& KPLog_Once (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_INDEX))
			SVK_PrintBadIndex (va ("entity %d", e));
		r = kpnp_server_baseline (svk, kpnp_entity_of ((uint32_t)e), kpnp_class_id_of (MSGK_ENTITY), &row);
		if (r != KPNP_OK)
			return r;
		(*count)++;
	}
	return KPNP_OK;
}

// one kpnp.decl event a class declared, at the debug level: its fields in declared order
static void SVK_LogClasses (const kpnp_class_desc *classes, size_t num_classes)
{
	char	text[2048];
	size_t	i;

	if (!KPLOG_ON (LA_NET, LL_DEBUG))
		return;
	for (i = 0; i < num_classes; i++)
	{
		MSG_KpnpClassText (&classes[i], text, sizeof(text));
		KPLOG (LA_NET, LL_DEBUG, "kpnp.decl", "map=%s class=%s id=%u kind=%llu field_count=%u fields=%s",
			KPLog_Q (sv.name), classes[i].name, classes[i].id.v, (unsigned long long)classes[i].kind,
			(unsigned)classes[i].field_count, text);
	}
}

// fills sizes with the entries each resource table of the level has
static void SVK_TableSizes (int sizes[RT_NUM])
{
	int		t;

	memset (sizes, 0, RT_NUM * sizeof(sizes[0]));
	for (t = RT_MODELS; t < RT_NUM; t++)
		sizes[t] = SV_TableSize ((restable_t)t);
}

// the LEVEL message, the classes and READY at their largest, framed: under 4,700 bytes with every optional field
#define	SVK_LEVEL_RESERVE	5120

_Static_assert (KPNP_VERSION_MAJOR == 0 && KPNP_VERSION_MINOR == 4, "KPNP_LIB_ENTRY_MOST and KPNP_LIB_LEVEL_MOST are "
	"libkpnp 0.4's: set them for this libkpnp");

// the bytes the entries of KP_hud_binding take on stream 0: one for each binding the level holds
static int64_t SVK_BindingsBytes (void)
{
	kp_hud_binding_t	held;
	char				text[HUDSTAT_TEXT_LONGEST + 1];
	int64_t				bytes = 0;
	int					binding;

	for (binding = 0; binding < KP_HUD_BINDINGS; binding++)
		if (SV_HudBinding (binding, &held) && HudStat_Text (&held, text, sizeof(text)))
			bytes += MSG_KpnpTableSetBytes (MSGK_T_HUD_BINDINGS, (uint32_t)binding, (int64_t)strlen (text));
	return bytes;
}

int64_t SV_KpnpLevelBytes (int light, int length)
{
	const kpnp_table_desc	*tables;
	size_t					num_tables, i;
	int						sizes[RT_NUM], l, n, entries = 0, longest = 0, layouts = SV_PartLayoutEntries ();
	int64_t					bytes = SVK_LEVEL_RESERVE + SVK_StringsBytes () + SVK_BindingsBytes ();

	for (l = 1; l <= KL_MAX_NUMBER; l++)
	{
		n = l == light ? length : SV_EntityLightLength (l);
		if (!n)
			continue;
		bytes += MSG_KpnpTableSetBytes (MSGK_T_LIGHTS, (uint32_t)l, n);
		entries = l + 1;
		longest = n > longest ? n : longest;
	}
	for (l = 1; l < layouts; l++)
		if (SV_PartLayout (l, &n))
			bytes += MSG_KpnpTableSetBytes (MSGK_T_PART_LAYOUTS, (uint32_t)l, (int64_t)n * PL_GROUP_TEXT);
	SVK_TableSizes (sizes);
	tables = MSG_KpnpTableDescs (sizes, &(msgk_game_sizes_t){layouts, entries, longest, SV_HudBindingEntries ()},
		&num_tables);
	for (i = 0; i < num_tables; i++)
		bytes += MSG_KpnpTableDefBytes (&tables[i]);
	return bytes;
}

// what the level's classes declare beyond protocol 32's fields, as MSGK_DECLARE_* flags, kept for the level's rows:
// parts.wide for a model table past protocol 32's, every group of the entity extension's fields once the game
// library has looked it up, kp.sound's KP_sound fields once it has looked KP_DRAFT_SOUND_1 up, and the two HUD classes
// once it has looked KP_DRAFT_HUD_1 up
static int SVK_DeclareFlags (const int sizes[RT_NUM])
{
	svk_entity_fields = SV_EntityUsed ();
	return (sizes[RT_MODELS] > MAX_MODELS ? MSGK_DECLARE_WIDEPARTS : 0)
		| (svk_entity_fields ? MSGK_DECLARE_DIRECTION | MSGK_DECLARE_SHAPE | MSGK_DECLARE_LAYOUT | MSGK_DECLARE_LIGHT
			: 0)
		| (SV_SoundUsed () ? MSGK_DECLARE_SOUND : 0)
		| (SV_HudUsed () ? MSGK_DECLARE_HUD : 0);
}

// fills svk_sizes and returns the level's table descriptions, num_tables of them; decl->bindings records whether
// KP_hud_binding is among them. When the level holds bindings that no longer have room, it prints why
static const kpnp_table_desc *SVK_DeclaredTables (msgk_level_log_t *decl, size_t *num_tables)
{
	msgk_game_sizes_t	game = {SV_PartLayoutEntries (), SV_EntityLightEntries (), SV_EntityLightLongest (),
		SV_HudBindingEntries ()};

	SVK_TableSizes (svk_sizes);
	if (game.binding_entries && SV_KpnpLevelBytes (0, 0) > KPNP_LIB_LEVEL_MOST)
		game.binding_entries = 0;
	decl->bindings = game.binding_entries > 0;
	if (!decl->bindings && SVK_BindingsBytes () > 0)
		Com_Printf ("KPNP: %s is not declared: the level's tables have no room for it; KPNP clients show the server's "
			"stats\n", MSGK_HUD_BINDING_NAME);
	return MSG_KpnpTableDescs (svk_sizes, &game, num_tables);
}

kpnp_result SV_KpnpDeclare (kpnp_server *svk, msgk_level_log_t *decl)
{
	const kpnp_table_desc	*tables;
	const kpnp_class_desc	*classes;
	size_t					num_tables, num_classes;
	int						numvalues, numstate, declare;
	kpnp_result				r;

	svk_last_tick = -1;
	memset (svk_class_of, 0, sizeof(svk_class_of));
	memset (svk_afresh, 0, sizeof(svk_afresh));
	svk_packed = 0;

	// the rows staged for a tick hold MAX_EDICTS entities: the bound of KPNP's own arrays
	if (ge->max_edicts > MAX_EDICTS)
		return KPNP_E_LIMIT;

	// the tables first: the classes' index fields name them (7.2)
	tables = SVK_DeclaredTables (decl, &num_tables);
	Movelevel_ServerRecords (&numvalues, &numstate);
	declare = SVK_DeclareFlags (svk_sizes);
	decl->hud = (declare & MSGK_DECLARE_HUD) != 0;
	classes = MSG_KpnpClasses (numvalues, numstate, declare, &num_classes);
	r = kpnp_server_tables (svk, tables, num_tables);
	if (r == KPNP_OK)
		r = kpnp_server_classes (svk, classes, num_classes);
	if (r == KPNP_OK)
	{
		SVK_LogClasses (classes, num_classes);
		r = SVK_DeclareStrings (svk, &decl->entries);
	}
	if (r == KPNP_OK)
		SVK_DeclareGameTables (svk, decl);
	if (r == KPNP_OK)
		r = SVK_DeclareBaselines (svk, &decl->baselines);
	decl->tables = (int)num_tables;
	decl->classes = (int)num_classes;
	return r;
}

kpnp_result SV_KpnpSetEntry (kpnp_server *svk, restable_t t, int index)
{
	const msgk_table_t	*table = SVK_ResourceTable (t);
	kpnp_result			r;

	if (!table)
		return KPNP_EMPTY;
	r = SVK_SetValue (svk, table, index, SV_TableName (t, index));
	if (r != KPNP_OK && r != KPNP_EMPTY)
		Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_STRING,
			"KPNP: entry %i of %s could not be set (%d): KPNP clients do not have it\n", index, table->name, r);
	return r;
}

kpnp_result SV_KpnpSetHudBinding (kpnp_server *svk, int binding)
{
	const msgk_table_t	*table = MSG_KpnpTableNamed (MSGK_HUD_BINDING_NAME);
	kp_hud_binding_t	held;
	char				text[HUDSTAT_TEXT_LONGEST + 1] = "";
	kpnp_result			r;

	if (SV_HudBinding (binding, &held))
		HudStat_Text (&held, text, sizeof(text));
	r = SVK_SetValue (svk, table, binding, text);
	if (r != KPNP_OK)
		Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_BINDING,
			"KPNP: entry %i of %s could not be set (%d): KPNP clients show the server's stat\n", binding,
			table->name, r);
	return r;
}

kpnp_result SV_KpnpSetConfigstring (kpnp_server *svk, int index)
{
	kpnp_result	r;

	r = SVK_SetEntry (svk, MSG_KpnpEntryOf (index));
	if (r != KPNP_OK && r != KPNP_EMPTY)
		Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_STRING,
			"KPNP: configuration string %i could not be set (%d): KPNP clients do not have it\n", index, r);
	return r;
}

// ent's shape into its row, on a level that declares it: the shape it collides as, and only while its packed solid is a
// box (0 is not solid, 31 a brush model), so the client collides with what the server does. Otherwise kind stays 0
static void SVK_StageShape (msgk_entity_t *row, const edict_t *ent)
{
	const cmentshape_t	*shape = SV_EntityShape (ent);

	if (shape && ent->s.solid != 0 && ent->s.solid != 31)
		MSG_KpnpShapeRow (row, shape);
}

// entity e's row of the world: its state, and its direction, its shape, its layout number and its light number on a
// level that declares them
static void SVK_StageEntity (int e, const edict_t *ent)
{
	float		angles[2];
	qboolean	set;

	if (MSG_KpnpEntityRow (&svk_world[e], &ent->s, svk_sizes) && KPLog_Once (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_INDEX))
		SVK_PrintBadIndex (va ("entity %d", e));
	if (!svk_entity_fields)
		return;
	set = SV_EntityDirection (e, angles);
	MSG_KpnpDirectionRow (&svk_world[e], set, angles);
	SVK_StageShape (&svk_world[e], ent);
	svk_world[e].part_layout = (byte)SV_EntityPartLayout (e);
	svk_world[e].light = (byte)SV_EntityLight (e);
}

// the game's entity count, clamped to what the level's tick store and KPNP arrays hold
static int SVK_NumEdicts (void)
{
	int	count = ge->num_edicts;

	if (count < 0)
		return 0;
	if (count > ge->max_edicts)
		count = ge->max_edicts;
	return count > MAX_EDICTS ? MAX_EDICTS : count;
}

// fills the world's rows and classes from the game's entities, and marks a beam's row afresh when MSG_KpnpEntityAfresh
// says so. An entity with nothing to show, or numbered past the game's entities, gets class 0
static void SVK_PackWorld (int count)
{
	const edict_t	*ent;
	qboolean		had_row;
	int				e;

	for (e = 1; e < count; e++)
	{
		ent = EDICT_NUM (e);
		had_row = svk_class_of[e].v != 0;
		if (!SVK_Visible (&ent->s, ent->svflags))
		{
			svk_class_of[e] = kpnp_class_id_of (0);
			svk_afresh[e] = 0;
			continue;
		}
		if (MSG_KpnpEntityAfresh (had_row ? &svk_world[e].s : NULL, &ent->s))
			svk_afresh[e] = 1;
		SVK_StageEntity (e, ent);
		svk_class_of[e] = kpnp_class_id_of (MSGK_ENTITY);
	}
	for (; e < svk_packed; e++)
	{
		svk_class_of[e] = kpnp_class_id_of (0);
		svk_afresh[e] = 0;
	}
	svk_packed = count;
}

static void SVK_TickResult (kpnp_result r)
{
	switch (r)
	{
	case KPNP_OK:
		break;
	case KPNP_E_RANGE:
		Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_TICK_RANGE,
			"KPNP: an entity holds a value that cannot be sent: no new snapshot goes out while it does\n");
		break;
	case KPNP_E_NOMEM:
		Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_TICK_NOMEM,
			"KPNP: the tick store budget is too small for this level\n");
		break;
	default:
		Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_TICK_BUG, "KPNP: the tick of frame %i was refused (%d)\n",
			sv.framenum, r);
		break;
	}
}

kpnp_result SV_KpnpStoreTick (kpnp_server *svk)
{
	kpnp_rows	world;
	kpnp_result	r;
	int			count;

	if (sv.framenum <= svk_last_tick)
		return KPNP_OK;
	svk_last_tick = sv.framenum;

	count = SVK_NumEdicts ();
	SVK_PackWorld (count);
	memset (&world, 0, sizeof(world));
	world.size = sizeof(world);
	world.base = svk_world;
	world.stride = sizeof(svk_world[0]);
	world.class_of = svk_class_of;
	world.count = (size_t)count;	// the game's entities are numbered below it
	world.afresh = svk_afresh;
	r = kpnp_server_tick (svk, kpnp_tick_of ((uint64_t)sv.framenum), &world);
	if (r == KPNP_OK)
		memset (svk_afresh, 0, sizeof(svk_afresh));
	SVK_TickResult (r);
	return r;
}

// the numbers of the entities the client's view shows that it can hold, in rising order, which the library requires
// and checks; *cut the entities it shows that are numbered at or above the client's max_entities, which are left out.
// The frame gets the area bits and the player state
static size_t SVK_ViewList (client_t *cl, client_frame_t *frame, kpnp_entity *visible, size_t *cut)
{
	static int	numbers[MAX_EDICTS];
	int			limit, count, i;

	limit = cl->kpnp.max_entities < MAX_EDICTS ? (int)cl->kpnp.max_entities : MAX_EDICTS;
	count = SV_BuildClientView (cl, frame, MAX_EDICTS, numbers);
	for (i = 0; i < count && numbers[i] < limit; i++)
		visible[i] = kpnp_entity_of ((uint32_t)numbers[i]);
	*cut = (size_t)(count - i);
	return (size_t)i;
}

static void SVK_SnapshotResult (kpnp_result r, const client_t *cl)
{
	switch (r)
	{
	case KPNP_OK:
	case KPNP_E_CLOSED:
	case KPNP_E_STATE:
	case KPNP_E_BUFFER:
		break;
	case KPNP_E_NOMEM:
		if (KPLog_Once (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_SNAP_NOMEM))
			Com_DPrintf ("KPNP: the tick store budget is too small for the snapshot of %s\n", cl->name);
		break;
	case KPNP_E_RANGE:
		Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_SNAP_RANGE,
			"KPNP: the state of %s holds a value that KPNP cannot send: it gets no snapshot while it does\n", cl->name);
		break;
	default:
		Com_PrintfOnce (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_SNAP_BUG, "KPNP: the snapshot of %s was refused (%d)\n",
			cl->name, r);
		break;
	}
}

// the player's row of cl's frame: its state, and the slot's movement values and state words as they are now, as
// input_applied is (the words as the frame's movement type reads them); the slot is read, never written
static void SVK_PlayerRow (const client_t *cl, const client_frame_t *frame, msgk_player_t *player)
{
	if (MSG_KpnpPlayerRow (player, &frame->ps, &frame->pmw, svk_sizes)
		&& KPLog_Once (LO_SERVER_LEVEL, "sv.kpnp", SVK_ONCE_INDEX))
		SVK_PrintBadIndex (va ("the player %s", cl->name));
	memcpy (player->movevalues, cl->movevalues, sizeof(player->movevalues));
	Movelevel_StateWords (&cl->movestate, frame->ps.pmove.pm_type, player->movestate);
}

kpnp_result SV_KpnpWriteSnapshot (kpnp_server *svk, client_t *cl)
{
	msgk_player_t		player;
	kpnp_view			view;
	client_frame_t		*frame;
	kpnp_conn_id		id;
	size_t				cut;
	bool				due;
	kpnp_result			r;

	id = kpnp_conn_id_of (cl->kpnp.id);
	due = false;
	r = kpnp_server_snapshot_due (svk, id, &due);
	if (r != KPNP_OK)
	{
		SVK_SnapshotResult (r, cl);
		return r;
	}
	if (!due)
		return KPNP_EMPTY;

	memset (&view, 0, sizeof(view));
	frame = &cl->frames[SV_CLIENT_FRAME (cl) & UPDATE_MASK];
	view.visible_count = SVK_ViewList (cl, frame, svk_visible, &cut);
	SVK_PlayerRow (cl, frame, &player);

	view.size = sizeof(view);
	view.player_class = kpnp_class_id_of (MSGK_PLAYER);
	view.input_applied = kpnp_cmd_num_of (cl->kpnp.input_applied);
	view.player_row = &player;
	view.vis = kpnp_span_of (frame->areabits, (size_t)frame->areabytes);
	view.visible = svk_visible;
	r = kpnp_server_snapshot (svk, id, &view);
	if (r == KPNP_OK)
		cl->kpnp.counts.cut_entities += cut;
	SVK_SnapshotResult (r, cl);
	return r;
}
