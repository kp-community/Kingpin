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
events and a LEGACY unit's stuffed text. A value that is out of range closes the connection (clk_close_t); none
raises an error. Compiled only in a build with libkpnp.
*/
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>

#include "cl_kpnp.h"
#include "kpnp/codec/gamebytes.h"
#include "kpnp/codec/negotiate.h"

#define	KS_MAX_TABLES		16		// the tables of one level this client keeps by their number
#define	KS_VALUE_MAX		((CS_AIRACCEL - CS_STATUSBAR) * MAX_QPATH)	// the longest table value: the status bar's
#define	KS_SOUND_MAX_ATTN	64.0f	// the widest attenuation and offset (seconds) a sound event may carry
#define	KS_SOUND_MAX_OFFSET	64.0f

typedef struct
{
	uint32_t			id;			// the server's number for the table
	const msgk_table_t	*table;
} ks_table_t;

static ks_table_t	ks_tables[KS_MAX_TABLES];
static int			ks_num_tables;

// a snapshot read whole: its entities and their rows (the library fills the rows it holds), and the player
static kpnp_entity		ks_entities[MAX_EDICTS];
static kpnp_class_id	ks_classes[MAX_EDICTS];
static msgk_entity_t	ks_rows[MAX_EDICTS];
static msgk_player_t	ks_player;

_Static_assert (sizeof(msgk_player_t) <= sizeof(msgk_entity_t), "the player's row must fit the rows' stride");

// the snapshot's number, and for each entity the number of the last snapshot that held it
static unsigned		ks_snap_no;
static unsigned		ks_seen[MAX_EDICTS];

static qboolean		ks_stuff_noted;		// a discarded stuffed command has been named in this level

/*
==============================================================================

HELPERS

==============================================================================
*/

static qboolean KS_Refuse (clk_close_t *why, uint32_t reason, const char *fmt, ...)
{
	va_list		ap;

	why->reason = kpnp_close_reason_of (reason);
	va_start (ap, fmt);
	vsnprintf (why->text, sizeof(why->text), fmt, ap);
	va_end (ap);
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

// LEVEL: the level's data and the player
qboolean CL_KpnpLevel (const kpnp_client_event *ev, clk_close_t *why)
{
	const uint64_t	usec = ev->u.level.tick_len.v;
	const uint64_t	player = ev->u.level.player.v;
	const char		*game, *problem;
	char			title[KPNP_TITLE_MAX + 1];

	ks_num_tables = 0;
	ks_snap_no = 1;
	memset (ks_seen, 0, sizeof(ks_seen));
	ks_stuff_noted = false;

	if (usec < 1000 || usec > 1000000 || usec % 1000)
		return KS_Refuse (why, KPNP_CLOSE_CANNOT_HOLD, "the tick length of %llu microseconds is not a whole number of "
			"milliseconds from 1 to 1000", (unsigned long long)usec);
	if (player < 1 || player > MAX_CLIENTS)
		return KS_Refuse (why, KPNP_CLOSE_CANNOT_HOLD, "the player entity %llu is not from 1 to %i",
			(unsigned long long)player, MAX_CLIENTS);
	if (!KS_CopySpan (title, sizeof(title), ev->u.level.title))
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "the level's title is too long");

	game = strcmp (ev->u.level.game.text, BASEDIRNAME) ? ev->u.level.game.text : "";
	problem = FS_GamedirProblem (game);
	if (problem)
		return KS_Refuse (why, KPNP_CLOSE_CANNOT_HOLD, "the game folder \"%s\" is not usable: %s", game, problem);

	CL_ServerData ((int)(ev->u.level.serial.v & INT_MAX), false, game, (int)player - 1, title);
	cls.frame_msec = (int)(usec / 1000);
	cls.serverProtocol = PROTOCOL_VERSION;
	return true;
}

// TABLE: a table of the level; one this engine has no use for is left to the library
qboolean CL_KpnpTable (const kpnp_client_event *ev, clk_close_t *why)
{
	const msgk_table_t	*t;

	t = MSG_KpnpTableNamed (ev->u.table.name.text);
	if (!t)
		return true;
	if (ks_num_tables == KS_MAX_TABLES)
		return KS_Refuse (why, KPNP_CLOSE_LIMITS, "the level declares more than %i tables", KS_MAX_TABLES);

	ks_tables[ks_num_tables].id = ev->u.table.id.v;
	ks_tables[ks_num_tables].table = t;
	ks_num_tables++;
	return true;
}

/*
The length of the skin a model's skin list gained: the value over the string held, when the string held is the value's
start. 0 for any other string, and before the refresh is prepared.
*/
static int KS_SkinLength (int cs, const char *value)
{
	size_t	have, len;

	if (!cl.refresh_prepped || cs < CS_MODELSKINS || cs >= CS_MODELSKINS + MAX_MODELS)
		return 0;
	have = strlen (cl.configstrings[cs]);
	len = strlen (value);
	if (len <= have || strncmp (value, cl.configstrings[cs], have))
		return 0;
	return (int)(len - have);
}

// TABLE_SET: an entry as its configuration string
qboolean CL_KpnpTableSet (const kpnp_client_event *ev, clk_close_t *why)
{
	const msgk_table_t	*t;
	char				value[KS_VALUE_MAX];
	uint32_t			index;
	int					i, cs;

	for (i = 0; i < ks_num_tables; i++)
		if (ks_tables[i].id == ev->u.table_set.table.v)
			break;
	if (i == ks_num_tables)
		return true;
	t = ks_tables[i].table;

	index = ev->u.table_set.index.v;
	if (index >= (uint32_t)t->count)
		return KS_Refuse (why, KPNP_CLOSE_CANNOT_HOLD, "entry %u of %s: the table has %i", (unsigned)index, t->name,
			t->count);
	if (ev->u.table_set.value.n > (size_t)t->length || !KS_CopySpan (value, sizeof(value), ev->u.table_set.value))
		return KS_Refuse (why, KPNP_CLOSE_CANNOT_HOLD, "entry %u of %s: a value of %llu bytes, the most held is %i",
			(unsigned)index, t->name, (unsigned long long)ev->u.table_set.value.n, t->length);

	cs = t->first + (int)index;
	if (cs > CS_STATUSBAR && cs < CS_AIRACCEL)
		return true;	// the status bar's tail: entry 7 holds it
	CL_ConfigString (cs, value, KS_SkinLength (cs, value));
	return true;
}

/*
==============================================================================

SNAPSHOTS

==============================================================================
*/

// the rows of the snapshot into the static arrays, only as many of them cleared as it holds
static kpnp_result KS_ReadRows (const kpnp_client *client, const kpnp_client_event *ev, size_t *count)
{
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
	return r;
}

// entity i of the rows read, into the frame
static qboolean KS_FrameEntity (size_t i, clk_close_t *why)
{
	const unsigned	number = ks_entities[i].v;
	entity_state_t	s;
	unsigned		lightbits;
	qboolean		continued;

	if (number < 1 || number >= MAX_EDICTS)
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "entity number %u", number);
	if (ks_classes[i].v != MSGK_ENTITY)
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "entity %u is of class %u", number, (unsigned)ks_classes[i].v);
	if (!MSG_KpnpRowEntity (&ks_rows[i], &s, &lightbits))
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "entity %u: bad parts or lighting", number);

	s.number = number;
	CL_SetModelLighting (&s, lightbits);

	continued = ks_seen[number] == ks_snap_no - 1;
	ks_seen[number] = ks_snap_no;
	CL_LiftGrenadeFromSolid (continued ? &cl_entities[number].current : &cl_entities[number].baseline, &s);
	CL_FrameEntity (&cl.frame, &s, continued);
	return true;
}

// SNAPSHOT: the snapshot read whole into cl.frame
qboolean CL_KpnpSnapshot (const kpnp_client *client, const kpnp_client_event *ev, clk_close_t *why)
{
	const uint64_t	tick = ev->u.snapshot.tick.v;
	const uint64_t	input = ev->u.snapshot.input_applied.v;
	kpnp_result		r;
	size_t			i, count;

	if (ev->u.snapshot.entities > MAX_EDICTS)
		return KS_Refuse (why, KPNP_CLOSE_CANNOT_HOLD, "a snapshot of %llu entities, the most held is %i",
			(unsigned long long)ev->u.snapshot.entities, MAX_EDICTS);
	if (input >= (uint64_t)cls.netchan.outgoing_sequence)
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "the snapshot applies command %llu, the newest sent is %i",
			(unsigned long long)input, cls.netchan.outgoing_sequence - 1);
	if (tick > (uint64_t)(INT_MAX / cls.frame_msec))
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "the snapshot's tick %llu is out of range", (unsigned long long)tick);
	if (ev->u.snapshot.vis.n > sizeof(cl.frame.areabits))
		return KS_Refuse (why, KPNP_CLOSE_CANNOT_HOLD, "the snapshot's area bits are %llu bytes, the most held is %i",
			(unsigned long long)ev->u.snapshot.vis.n, (int)sizeof(cl.frame.areabits));

	r = KS_ReadRows (client, ev, &count);
	if (r == KPNP_E_STATE)
		return true;	// the library no longer holds the snapshot
	if (r == KPNP_E_CANNOT_HOLD)
		return KS_Refuse (why, KPNP_CLOSE_CANNOT_HOLD, "a snapshot holds a value this client cannot");
	if (r != KPNP_OK)
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "the snapshot could not be read (%i)", (int)r);

	memset (&cl.frame, 0, sizeof(cl.frame));
	if (!MSG_KpnpRowPlayer (&ks_player, &cl.frame.playerstate))
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "the player: bad parts");
	cl.frame.serverframe = (int)tick;
	cl.frame.deltaframe = -1;
	cl.frame.valid = true;
	CL_FrameClock ();
	if (ev->u.snapshot.vis.n)
		memcpy (cl.frame.areabits, ev->u.snapshot.vis.p, ev->u.snapshot.vis.n);

	cl.frame.parse_entities = cl.parse_entities;
	ks_snap_no++;
	for (i = 0; i < count; i++)
		if (!KS_FrameEntity (i, why))
			return false;

	cls.netchan.incoming_acknowledged = (int)input;
	CL_FrameArrived ();
	return true;
}

/*
==============================================================================

EVENTS AND STUFFED TEXT

==============================================================================
*/

// EVENT: a sound (kp.sound) is started
qboolean CL_KpnpEvent (const kpnp_client_event *ev, clk_close_t *why)
{
	msgk_sound_t	s;

	if (ev->u.event.cls.v != MSGK_SOUND)
		return true;
	if (ev->u.event.row.n != sizeof(s))
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "a sound row of %llu bytes", (unsigned long long)ev->u.event.row.n);
	memcpy (&s, ev->u.event.row.p, sizeof(s));

	if (s.entity >= MAX_EDICTS || s.index >= MAX_SOUNDS || s.channel > 7)
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "a sound %u of entity %u on channel %u", (unsigned)s.index,
			(unsigned)s.entity, (unsigned)s.channel);
	if (!(s.attenuation >= 0 && s.attenuation <= KS_SOUND_MAX_ATTN)
		|| !(s.offset >= -KS_SOUND_MAX_OFFSET && s.offset <= KS_SOUND_MAX_OFFSET))
		return KS_Refuse (why, KPNP_CLOSE_PROTOCOL, "a sound with attenuation %g and offset %g", s.attenuation, s.offset);

	CL_ServerSound (&s);
	return true;
}

// a stuffed command this client does not run, named once in a level
static void KS_NoteDiscarded (kpnp_span command)
{
	char	name[32];
	size_t	i;

	if (ks_stuff_noted)
		return;
	ks_stuff_noted = true;

	for (i = 0; i < command.n && i < sizeof(name) - 1; i++)
		name[i] = (command.p[i] >= ' ' && command.p[i] < 127) ? command.p[i] : '?';
	name[i] = 0;
	Com_Printf ("The server's command \"%s\" is not run: a KPNP connection runs no console text from the server\n", name);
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

// a LEGACY unit's stuffed text (9.4): sounds are played, a command for the server goes back to it, and the rest is not run
qboolean CL_KpnpStuffText (const char *text, void (*forward) (const char *command))
{
	kpnp_stuffed_iter	it;
	kpnp_stuffed_cmd	cmd;
	char				arg[KPNP_COMMAND_TEXT_MAX + 1];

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
			if (KS_CopySpan (arg, sizeof(arg), cmd.arg))
				forward (arg);
			else
				KS_NoteDiscarded (cmd.command);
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
