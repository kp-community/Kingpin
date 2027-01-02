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
 * msg_kpnp.h: the rows KPNP (KP-RFC 0003) sends of the engine's state, its four classes and its configuration string
 * tables. The entity and player rows hold the engine's own structures; only what no engine structure holds is staged
 * beside them: the model parts and the lights, as runs of protocol 32's bytes. Also the two classes of the HUD
 * elements a game sets (game/kp_hud.h), what the server and the client keep of a connection for its log events
 * (net_kpnp.c writes them), and GAMEDATA. Engine types only. Needs qcommon/qcommon.h first.
 */
#ifndef MSG_KPNP_H
#define MSG_KPNP_H

#include "hudset.h"

// a part run: the part count, the part mask and each part as protocol 32 writes them against an empty base
#define	MSGK_PARTS_MAX		(2 + MAX_MODEL_PARTS * (4 + MAX_MODELPART_OBJECTS))
// the same with each part's model index as a varint (at most 5 bytes) in place of a byte: KPNP's parts.wide
#define	MSGK_PARTS_WIDE_MAX	(2 + MAX_MODEL_PARTS * (8 + MAX_MODELPART_OBJECTS))
#define	MSGK_LEVEL_LENGTH	((CS_AIRACCEL - CS_STATUSBAR) * MAX_QPATH - 1)	// kp.level's longest value: the status bar's
#define	MSGK_LIGHTING_MAX	4		// a light run: the light bits, little-endian, or nothing for no lights

typedef struct
{
	uint32_t	len;
	byte		data[MSGK_PARTS_MAX];
} msgk_parts_t;

typedef struct
{
	uint32_t	len;
	byte		data[MSGK_PARTS_WIDE_MAX];
} msgk_wparts_t;

typedef struct
{
	uint32_t	len;
	byte		data[MSGK_LIGHTING_MAX];
} msgk_lighting_t;

// a row of kp.entity
typedef struct
{
	entity_state_t	s;
	msgk_parts_t	parts;
	msgk_wparts_t	wparts;			// the parts when the level's model table holds more than 256 entries (parts is then empty)
	msgk_lighting_t	lighting;
	float			direction[2];	// KP_direction.x and .y: the entity's direction, [PITCH] and [YAW], degrees
	byte			direction_set;	// KP_direction.set: bit 0, the entity has a direction
	byte			shape_kind;		// KP_shape.kind: 1 box, 2 ball, 3 capsule, other values none
	float			shape_mins[3], shape_maxs[3];	// KP_shape.mins.x .. .z, KP_shape.maxs.x .. .z, units
	float			shape_a[3], shape_b[3];			// KP_shape.a.x .. .z, KP_shape.b.x .. .z, units: a capsule's ends
	byte			part_layout;	// KP_part_layout: the entity's part layout number, 0 none
	byte			light;			// KP_light: the entity's light number, 0 none
} msgk_entity_t;

// a row of kp.player
typedef struct
{
	player_state_t	ps;				// every field but pm.origin and pm.velocity, which pmw holds
	pmwide_t		pmw;			// the position and velocity, in 32 bits
	msgk_parts_t	parts;
	msgk_wparts_t	wparts;			// as the entity's
	int				movevalues[PM_NUM_VALUES];	// pm.values.0 to 15: the KPNP files fill and read them beside
												// MSG_KpnpPlayerRow and MSG_KpnpRowPlayer
	int				movestate[PM_STATE_WORDS];	// pm.state.0 to 63, the movement state words, as the values
} msgk_player_t;

// a row of either class: the stride a client reads a snapshot's rows at (the player's row is the larger)
typedef union
{
	msgk_entity_t	entity;
	msgk_player_t	player;
} msgk_row_t;

#define	MSGK_SOUND_POSITIONED	1	// msgk_sound_t.flags: the sound plays at origin, not at its entity

// a row of kp.sound: one sound, as the server starts it and the client plays it
typedef struct msgk_sound_s
{
	uint32_t	index;			// the sound's configuration string, from CS_SOUNDS
	uint32_t	entity;
	byte		channel;		// 0 to 7
	byte		flags;			// MSGK_SOUND_POSITIONED
	float		origin[3];
	float		volume;			// 0 to 1
	float		attenuation;
	float		offset;			// seconds after the frame's start; below 0, Kingpin's voice pitch
	// what a game's KP_DRAFT_SOUND_1 Start adds (game/kp_sound.h), each 0 for none; sent only on a level that declares
	// them (MSGK_DECLARE_SOUND). 32 bits each, so that every value a server sends reaches the receiver's own check
	uint32_t	start_ms;		// the milliseconds of the sound the client skips
	uint32_t	lowpass_hz;		// the cut-off of a low-pass filter
	uint32_t	dry;			// how much of it the room reverb does not hear, out of 255
	uint32_t	play_flags;		// KP_SOUND_FIXED_PITCH, KP_SOUND_UNOCCLUDED, KP_SOUND_SKIP_SILENCE
} msgk_sound_t;

// a row of KP_hud_element: an element as the game set it (kind 0: the element is removed)
typedef struct
{
	uint32_t	id;
	uint8_t		kind, anchor, align, unused;
	int32_t		x, y;
	uint32_t	width, height, depth, text_scale, flags, colour, picture;
	int16_t		column_x[KP_HUD_COLUMNS];
	uint8_t		column_align[KP_HUD_COLUMNS];
} msgk_hudelem_t;

// a row of KP_hud_content: a slot of an element, its text and its number
typedef struct
{
	uint32_t	id, slot, source;
	int32_t		number;
	struct
	{
		uint32_t	len;
		byte		data[KP_HUD_TEXT_MAX];
	} text;
} msgk_hudcontent_t;

// the class numbers
#define	MSGK_INPUT		1		// kp.usercmd: a usercmd_t
#define	MSGK_PLAYER		2		// kp.player: an msgk_player_t
#define	MSGK_ENTITY		3		// kp.entity: an msgk_entity_t
#define	MSGK_SOUND		4		// kp.sound: an msgk_sound_t
#define	MSGK_HUD_ELEMENT	5	// KP_hud_element: an msgk_hudelem_t
#define	MSGK_HUD_CONTENT	6	// KP_hud_content: an msgk_hudcontent_t
#define	MSGK_CLASS_MAX		MSGK_HUD_CONTENT	// the highest class number

// a table: the configuration strings first to first + count - 1, each at most length bytes. The game tables
// (KP_part_layouts, KP_lights and KP_hud_binding) hold no configuration strings: their first is -1 and count is their
// entries
typedef struct
{
	uint32_t	table;			// the table's number
	const char	*name;
	int			first, count, length;
	restable_t	rt;				// the resource table that can be larger than count on a level with wide tables, else 0
} msgk_table_t;

#define	MSGK_DECLARE_WIDEPARTS	1	// MSG_KpnpClasses: parts.wide in place of parts, on a level of more than 256 models
#define	MSGK_DECLARE_DIRECTION	2	// MSG_KpnpClasses: the entity class declares the direction's three fields
#define	MSGK_DECLARE_SHAPE		4	// MSG_KpnpClasses: the entity class declares the shape's thirteen fields
#define	MSGK_DECLARE_LAYOUT		8	// MSG_KpnpClasses: the entity class declares KP_part_layout
#define	MSGK_DECLARE_SOUND		16	// MSG_KpnpClasses: the sound class declares its four KP_sound fields
#define	MSGK_DECLARE_LIGHT		32	// MSG_KpnpClasses: the entity class declares KP_light
#define	MSGK_DECLARE_HUD		64	// MSG_KpnpClasses: the two HUD classes are declared too

#define	MSGK_T_PART_LAYOUTS		12	// KP_part_layouts' number (not a configuration string table)
#define	MSGK_PART_LAYOUTS_NAME	"KP_part_layouts"
#define	MSGK_T_LIGHTS			13	// KP_lights' number (not a configuration string table)
#define	MSGK_LIGHTS_NAME		"KP_lights"
#define	MSGK_T_HUD_BINDINGS		14	// KP_hud_binding's number (not a configuration string table)
#define	MSGK_HUD_BINDING_NAME	"KP_hud_binding"

// the classes a level declares, and the rows a client keeps their fields in (msg_kpnp.c), good until the next call. The
// player class declares its first numvalues movement values and numstate state words (0 without a movement module);
// declare holds MSGK_DECLARE_* flags. A client binds every class and field and reads zeros where one is not declared
struct kpnp_class_desc;
struct kpnp_class_bind;
struct kpnp_table_desc;
const struct kpnp_class_desc *MSG_KpnpClasses (int numvalues, int numstate, int declare, size_t *count);
const struct kpnp_class_bind *MSG_KpnpBinds (size_t *count);
int MSG_KpnpClassNumber (const char *name);		// the number of a class this engine binds, by name; 0 for none
// a class's fields in declared order, each with its form, encoding and parameter, for the log
void MSG_KpnpClassText (const struct kpnp_class_desc *c, char *text, size_t size);
// a sound event's KP_sound values as a receiver takes them: unknown flag bits are cleared, and a value outside
// KP_DRAFT_SOUND_1's range becomes 0, so the sound plays without it. Returns whether a value was left out
qboolean MSG_KpnpSoundAdditions (msgk_sound_t *s);

// the tables, one for each range of configuration strings. Strings 8 to 28 are the status bar's tail, which entry 7 of
// kp.level holds: they belong to no table (MSG_KpnpTableOf gives NULL). Beside them the game tables, whose entries are
// not configuration strings: the entity extension's KP_part_layouts and KP_lights (game/kp_entity.h), the level's part
// layouts and lights, and the HUD extension's KP_hud_binding (game/kp_hud.h), the level's stat bindings.
// MSG_KpnpTables and MSG_KpnpTableOf do not give them.

// what a level declares of the game tables: each with its entries, none when they are 0; light_length is the longest
// value of KP_lights the level sets
typedef struct
{
	int		layout_entries;
	int		light_entries, light_length;
	int		binding_entries;
} msgk_game_sizes_t;
// the descriptions as the server declares them. sizes[RT_MODELS], [RT_SOUNDS] and [RT_IMAGES] are the entries of those
// tables (the model skins take the models'); NULL for protocol 32's sizes. Then the game tables that game gives (NULL:
// none). Good until the next call
const struct kpnp_table_desc *MSG_KpnpTableDescs (const int sizes[RT_NUM], const msgk_game_sizes_t *game,
	size_t *count);
const msgk_table_t *MSG_KpnpTables (int *count);
const msgk_table_t *MSG_KpnpTableOf (int cs, int *index);	// configuration string cs's table and its entry there
// the configuration string whose entry carries cs: CS_STATUSBAR for the status bar's tail (8 to 28), else cs itself
int MSG_KpnpEntryOf (int cs);
// the table of that name, the game tables included; NULL for a name of no table of this engine's
const msgk_table_t *MSG_KpnpTableNamed (const char *name);
// the bytes a table's TABLEDEF, and a TABLESET of entry index of table number table with a value of length bytes, take
// on stream 0: the message's type and length, then its body (KP-RFC 0003 6.2)
int64_t MSG_KpnpTableDefBytes (const struct kpnp_table_desc *desc);
int64_t MSG_KpnpTableSetBytes (int table, uint32_t index, int64_t length);

// the rows of an entity and the player, for a level whose resource tables have sizes entries (NULL: protocol 32's). A
// level with more than MAX_MODELS models has its parts staged as a parts.wide run instead of a parts run. A model or a
// sound index outside its table is staged as 0 (none), and a writer then answers true; a narrow level's parts go as
// protocol 32 writes them, which always name one of its entries. A part run is empty for no parts and a light run for no
// lights. A reader is false for a run that ends early or runs on after its end; an entity's part count is any byte,
// read back as it is. A reader leaves the light bits for CL_SetModelLighting, which needs the client's light table, and
// gives angles from -180 to 180, as protocol 32's reads do.
qboolean MSG_KpnpEntityRow (msgk_entity_t *row, const entity_state_t *s, const int sizes[RT_NUM]);
qboolean MSG_KpnpRowEntity (const msgk_entity_t *row, entity_state_t *s, unsigned *lightbits);
// whether each of the MAX_MODEL_PARTS parts names a model the level has: index 0 (none), or one below models, the
// entries the level declared for kp.models
qboolean MSG_KpnpPartsHeld (const model_part_t *parts, int models);
// whether the server must mark the entity's row afresh, so that every client is sent its old origin again: true for a
// beam (its far end is its old origin) that had no row at the tick before (before is NULL), was no beam then, or whose
// far end moved. libkpnp itself sends the old origin of an entity that is new to a client.
qboolean MSG_KpnpEntityAfresh (const entity_state_t *before, const entity_state_t *now);
// an entity row's direction ([PITCH] and [YAW], degrees), which MSG_KpnpEntityRow leaves unset. The reader is true,
// with both angles taken to -180 to 180, when bit 0 of the set field is on and both angles are finite and within -360
// to 360; otherwise false with angles 0
void MSG_KpnpDirectionRow (msgk_entity_t *row, qboolean set, const float angles[2]);
qboolean MSG_KpnpRowDirection (const msgk_entity_t *row, float angles[2]);
// an entity row's shape; MSG_KpnpEntityRow stages none. The reader writes the whole record. It is true for kind 1, 2
// or 3 with every length it uses finite and within CM_ENTSHAPE_MAX of 0 and each max 1/8 or more above its min; a ball
// needs three equal sides, a capsule ends 1/8 or more apart along an axis and one margin, 1/8 or more, on all six
// sides. False: the record is kind none. A box's and a ball's ends are not read, and come back as zeros
void MSG_KpnpShapeRow (msgk_entity_t *row, const cmentshape_t *shape);
qboolean MSG_KpnpRowShape (const msgk_entity_t *row, cmentshape_t *shape);
// The player's position and velocity travel in pmw: the server's row takes them from pmw, not from ps; the client's
// reader gives them in pmw, and in ps cut to their low 16 bits.
qboolean MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw, const int sizes[RT_NUM]);
qboolean MSG_KpnpRowPlayer (const msgk_player_t *row, player_state_t *ps, pmwide_t *pmw);

// the rows of a HUD element and of a slot. A reader returns false for a row with an unsigned field past what the
// engine's signed field holds, or a text longer than KP_HUD_TEXT_MAX. The slot's text points into the row, with no
// zero after it.
void MSG_KpnpHudElementRow (msgk_hudelem_t *row, int32_t id, const kp_hud_element_t *e);
qboolean MSG_KpnpRowHudElement (const msgk_hudelem_t *row, int32_t *id, kp_hud_element_t *e);
void MSG_KpnpHudContentRow (msgk_hudcontent_t *row, int32_t id, int slot, const hudslot_t *s);
qboolean MSG_KpnpRowHudContent (const msgk_hudcontent_t *row, int32_t *id, int *slot, int *source, int32_t *number,
	const char **text, uint32_t *len);

// GAMEDATA (KP-RFC 0003, Section 9.3). A logged unit as GAMEDATA items: the bytes written to out (at most size); -1 when
// they do not fit, the log is unusable, or an item is refused (the unit is then not sent as GAMEDATA)
int MSG_KpnpGameData (const msglog_t *log, byte *out, int size);
// sizebuf_t.item for a GAMEDATA body: the next item at data + readcount. It keeps no state outside the buffer, so a copy
// of the buffer reads the same items
qboolean MSG_KpnpGameDataItem (sizebuf_t *msg, msgitem_t *out);

// a level's sign-on on one connection, for its kpnp.level event: the KPLog_Time of each step, 0 until it is reached (the
// LEVEL sent or received; READY, which the server queues with the level; ENTER received or sent; the first snapshot
// after it), and what the level declared: on the server what it had given the library when the level was sent, on the
// client what arrived before READY
typedef struct
{
	uint64_t	serial;
	char		map[MAX_QPATH];
	int			tick_ms;
	int			classes, tables, entries, baselines;
	qboolean	hud;			// the server: the level declared the HUD classes (MSGK_DECLARE_HUD)
	qboolean	bindings;		// the server: the level declared KP_hud_binding
	double		t_level, t_ready, t_enter, t_snapshot;
	qboolean	logged;			// its event is written
} msgk_level_log_t;

// what a connection carried, for its kpnp.closed event
typedef struct
{
	uint64_t	commands;		// the server: INPUT rows taken; the client: commands numbered
	uint64_t	applied;		// the server: rows run; the client: the newest command the server said it applied
	uint64_t	units;			// game-byte units the library took, or received
	uint64_t	sound_events;	// kp.sound events the library took, or received
	uint64_t	game_sounds;	// the server: units of a game's own sound message the library took as kp.sound events
	uint64_t	game_sounds_unsent;	// the server: units of a game's own sound message not sent
	uint64_t	table_sets;		// table entries set once the level was sent, or received after READY
	uint64_t	snaps_missed;	// the client: snapshot numbers it never read (made, but expired, lost or incomplete)
	uint64_t	signon_ignored;	// the server: protocol 32 sign-on and download commands ignored
	uint64_t	snaps_gone;		// the client: snapshot events whose rows the library no longer held
	uint64_t	rows_read;		// the client: rows read from snapshots
	uint64_t	read_us;		// the client: microseconds spent reading them
	uint64_t	stepbacks;		// the client: entities a snapshot showed at its base's row after a newer snapshot showed them elsewhere
	uint64_t	gaps;			// the client: entities a snapshot showed that the snapshot before left out and the one before that showed
	uint64_t	cut_entities;	// the server: entities left out of snapshots at the client's max_entities
	uint64_t	hud_records;	// the server: HUD element and slot records sent; the client: those it kept
	uint64_t	hud_unsent;		// the server: HUD changes left unsent when the client's elements stopped for a level
} msgk_counts_t;

#endif
