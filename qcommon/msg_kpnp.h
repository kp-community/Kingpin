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
 * beside them: the model parts and the lights, as runs of protocol 32's bytes. Also what the server and the client keep
 * of a connection for its log events (net_kpnp.c writes them), and GAMEDATA. Engine types only. Needs qcommon/qcommon.h
 * first.
 */
#ifndef MSG_KPNP_H
#define MSG_KPNP_H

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
	byte			shape_kind;		// KP_shape.kind: 1 box, 2 ball, other values none
	float			shape_mins[3], shape_maxs[3];	// KP_shape.mins.x .. .z, KP_shape.maxs.x .. .z, units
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

// the class numbers
#define	MSGK_INPUT		1		// kp.usercmd: a usercmd_t
#define	MSGK_PLAYER		2		// kp.player: an msgk_player_t
#define	MSGK_ENTITY		3		// kp.entity: an msgk_entity_t
#define	MSGK_SOUND		4		// kp.sound: an msgk_sound_t

// a configuration string table: the strings first to first + count - 1, each at most length bytes. KP_part_layouts and
// KP_lights, which hold no configuration string, have first -1 and their count entries
typedef struct
{
	uint32_t	table;			// the table's number
	const char	*name;
	int			first, count, length;
	restable_t	rt;				// the resource table that can be larger than count on a level with wide tables, else 0
} msgk_table_t;

#define	MSGK_DECLARE_WIDEPARTS	1	// MSG_KpnpClasses: parts.wide in place of parts
#define	MSGK_DECLARE_DIRECTION	2	// MSG_KpnpClasses: the entity class declares the direction's three fields
#define	MSGK_DECLARE_SHAPE		4	// MSG_KpnpClasses: the entity class declares the shape's seven fields
#define	MSGK_DECLARE_LAYOUT		8	// MSG_KpnpClasses: the entity class declares KP_part_layout
#define	MSGK_DECLARE_SOUND		16	// MSG_KpnpClasses: the sound class declares its four KP_sound fields
#define	MSGK_DECLARE_LIGHT		32	// MSG_KpnpClasses: the entity class declares KP_light

#define	MSGK_T_PART_LAYOUTS		12	// KP_part_layouts' number (not a configuration string table)
#define	MSGK_T_LIGHTS			13	// KP_lights' number (not a configuration string table)

// the four classes as the server declares them, and where a client keeps their fields: in these rows (msg_kpnp.c).
// The player class's last fields are the movement values and then the movement state words; it declares the first
// numvalues values (0 to PM_NUM_VALUES) and the first numstate words (0 to PM_STATE_WORDS), the counts the level's
// movement module declares (0 and 0 without a module). declare holds MSGK_DECLARE_* flags. MSGK_DECLARE_WIDEPARTS is
// for a level whose model table holds more than 256 entries, and applies to both classes. Each of the others adds a
// group of KP_DRAFT_ENTITY_1's fields (game/kp_entity.h) after the entity class's other fields, in the order direction,
// shape, layout, light, for a level whose game library looked the extension up. MSGK_DECLARE_SOUND adds
// KP_DRAFT_SOUND_1's four fields (game/kp_sound.h) after kp.sound's other fields, for a level whose library looked
// that extension up. A client binds every field always, and reads zeros where they are not declared. The classes
// returned are good until the next call
struct kpnp_class_desc;
struct kpnp_class_bind;
struct kpnp_table_desc;
const struct kpnp_class_desc *MSG_KpnpClasses (int numvalues, int numstate, int declare, size_t *count);
const struct kpnp_class_bind *MSG_KpnpBinds (size_t *count);
// a class's fields in declared order, each with its form, encoding and parameter, for the log
void MSG_KpnpClassText (const struct kpnp_class_desc *c, char *text, size_t size);
// a sound event's KP_sound values as a receiver takes them: unknown flag bits are cleared, and a value outside
// KP_DRAFT_SOUND_1's range becomes 0, so the sound plays without it. Returns whether a value was left out
qboolean MSG_KpnpSoundAdditions (msgk_sound_t *s);

// the tables, one for each range of configuration strings. Strings 8 to 28 are the status bar's tail, which entry 7 of
// kp.level holds: they belong to no table (MSG_KpnpTableOf gives NULL). Beside them the entity extension's two
// (game/kp_entity.h), KP_part_layouts and KP_lights, whose entries are the level's part layouts and lights, not
// configuration strings: MSG_KpnpTables and MSG_KpnpTableOf do not give them.

// what a level declares of the entity extension's tables: each with its entries, none when they are 0; light_length is
// the longest value of KP_lights the level sets
typedef struct
{
	int		layout_entries;
	int		light_entries, light_length;
} msgk_extra_sizes_t;
// the descriptions as the server declares them. sizes[RT_MODELS], [RT_SOUNDS] and [RT_IMAGES] are the entries of those
// tables (the model skins take the models'); NULL for protocol 32's sizes. Then the entity extension's tables extra
// declares (NULL: none). Good until the next call
const struct kpnp_table_desc *MSG_KpnpTableDescs (const int sizes[RT_NUM], const msgk_extra_sizes_t *extra,
	size_t *count);
const msgk_table_t *MSG_KpnpTables (int *count);
const msgk_table_t *MSG_KpnpTableOf (int cs, int *index);	// configuration string cs's table and its entry there
// the configuration string whose entry carries cs: CS_STATUSBAR for the status bar's tail (8 to 28), else cs itself
int MSG_KpnpEntryOf (int cs);
// the table of that name, the entity extension's included; NULL for a name of no table of this engine's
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
// an entity row's direction ([PITCH] and [YAW], degrees), which MSG_KpnpEntityRow leaves unset. The reader is true,
// with both angles taken to -180 to 180, when bit 0 of the set field is on and both angles are finite and within -360
// to 360; otherwise false with angles 0
void MSG_KpnpDirectionRow (msgk_entity_t *row, qboolean set, const float angles[2]);
qboolean MSG_KpnpRowDirection (const msgk_entity_t *row, float angles[2]);
// an entity row's shape (kind CM_ENTSHAPE_*, mins and maxs in the entity's frame), which MSG_KpnpEntityRow leaves
// unset. The reader is true only for a box or a ball with every length finite and within CM_ENTSHAPE_MAX of 0, each max
// above its min by 1/8 or more and a ball's three sides equal; otherwise false, with kind and lengths 0
void MSG_KpnpShapeRow (msgk_entity_t *row, int kind, const vec3_t mins, const vec3_t maxs);
qboolean MSG_KpnpRowShape (const msgk_entity_t *row, int *kind, vec3_t mins, vec3_t maxs);
// The player's position and velocity travel in pmw: the server's row takes them from pmw, not from ps; the client's
// reader gives them in pmw, and in ps cut to their low 16 bits.
qboolean MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw, const int sizes[RT_NUM]);
qboolean MSG_KpnpRowPlayer (const msgk_player_t *row, player_state_t *ps, pmwide_t *pmw);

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
} msgk_counts_t;

#endif
