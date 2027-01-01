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
 * svkpnp.c: the KPNP side of a scripted client with the option kpnp (svclient.c; tests/README.md, "The server
 * scenarios"), through libkpnp's client: the connect word, the answer, then the connection's datagrams both ways. It
 * binds the engine's four classes (MSG_KpnpBinds), enters each level it is sent, and once in the game it sends its
 * input file's moves as commands and its console and user info lines. It reads every snapshot, event and unit of game
 * bytes and writes a server log line (Svrec_Kpnp) for each, so that a scenario can say what the server sent:
 *
 *   accepted, connected, level serial= map= open=, class, table, tableset TABLE INDEX VALUE, ready serial=,
 *   layouts L TEXT, layouts L empty             an entry of KP_part_layouts (in place of its tableset line): its text,
 *                                               non-printable bytes as ?
 *   lights L len= TEXT                          an entry of KP_lights (in place of its tableset line): its length and
 *                                               as much of its text as a line holds, non-printable bytes as ?
 *   ext name=                                   an extension active on the connection (after connected)
 *   movement name= id=                          a level's movement, when it is not the engine's own (after level)
 *   entered serial=                             a level it entered; stale ready serial= a READY of a level that the
 *                                               server replaced before it was entered
 *   vis bytes=                                  the length of a snapshot's area bits, when it is not the last one's
 *   snap n= tick= input= ents= ps= list         a snapshot: its number, the tick, the newest command the server had
 *                                               applied, how many entities it holds, the player's origin and the first
 *                                               of them (number:model, frame and origin)
 *   stats INDEX=VALUE ...                       the player's stats that changed since the last snapshot
 *   class prefixed id= name= end-N=FIELD...     after a class line, the class's fields under the project's prefix,
 *                                               each with its declaration (name:form.encoding.param, ":exact" after an
 *                                               exact one) and its place counted from the class's end (end-1: the last)
 *   seen e= m= f= o=, gone e=                   an entity that appears in a snapshot, or leaves it
 *   dir e= set= x= y=                           an entity whose direction members (KP_direction.set, .x and .y) are not
 *                                               those of its last dir line (all 0 before the first; kept while the
 *                                               entity is away and across levels)
 *   shape e= kind= mins= maxs= [a= b=]          an entity whose shape members (KP_shape.kind, .mins, .maxs and, for a
 *                                               capsule, .a and .b, as sent) are not those of its last shape line
 *                                               (kept as the dir line's are)
 *   layout e= layout=                           an entity whose KP_part_layout is not that of its last layout line (kept
 *                                               as the dir line's are)
 *   light e= light=                             an entity whose KP_light is not that of its last light line (kept as
 *                                               the dir line's are)
 *   wide model e= m=, wide part e= part= m=     an entity that appears whose model, or a part's model, is above 255
 *   event sound entity= index= ...              a kp.sound event (its KP_sound values last, when one is not 0);
 *                                               event class= for any other
 *   legacy msgs= print= center= stuff= layout=  a unit of protocol 32 messages: their numbers and their texts
 *   gamedata ITEM... len=                       a unit of GAMEDATA items, and its length (GameDataEvent)
 *   diag NAME                                   a diagnostic of the library
 *   kpnp_stats snaps_received= ... NAME=n       the connection's statistics and every diagnostic it counted
 *   closed reason= cause= by_peer= text=
 *   fault ...                                   something the server sent that it should not have
 *
 * A level's manifest is answered as the options say (fetch=TEXT, skip=TEXT: an entry whose path holds TEXT, "*" every
 * one; every other entry is held): what it fetches it keeps in memory, by content, for the rest of the process, so that a
 * later connection resumes a part (the library's FILE_RESUME) or holds a whole file. stop=N ends the connection once N
 * bytes of a fetch are held, keeping only those N of a larger piece (as a connection lost there would), alter=TEXT appends a byte to the server's own file of the first entry whose path holds TEXT
 * (a file that changed after the manifest was made), damage flips the first byte of a held part before it is given back
 * for a resume (the library's check of the whole then fails), and files writes a line for each entry. The answers go to
 * the library in the order the entries came; one it has no room for waits, with those after it, while the events go on
 * being taken (the library makes room as they are):
 *
 *   file want path= serial= entry= size= hash= flags=     an entry of the manifest (hash: its first 8 hex digits)
 *   file marked path= size= hash= needed= in_band= flags=  after it, the entry whose hash is the identity of the
 *                                                         level's movement module (hash: all 64 hex digits)
 *   file answer path= serial= entry= have|skip|fetch from=   the answer
 *   file resume path= serial= entry= from=                the library asks for the bytes held
 *   file done path= bytes= serial= entry=, file failed path= why= serial= entry=, file stop path= held= serial= entry=,
 *   file altered path=, file damaged path=
 *   ready held serial=                                    READY with a fetch not over: entered when the last one ends
 *
 * The options table_entries=N (it states that it holds N table entries in all, in place of 65536), view=N (it
 * states max_entities N, up to the greatest a client can state), rate=N (it states a rate of N bytes a second, up to the greatest 4.5 allows, in place of the default 25000), idle (it sends no command),
 * garble (the first INPUT it sends carries a count of commands the protocol does not allow), signon (the console
 * command "say signon" is the fourteen sign-on and download commands of protocol 32 and a chat line in its place,
 * three of them with a byte 0xFF), marks (the console command "say marks" is marks no input file holds: with control and
 * 8-bit bytes, a lone quote, 1,000 characters of text, and the command in capitals), late=MS (it says
 * nothing until MS milliseconds after the server's answer, so it is connected but has not said hello) and word=TEXT
 * (its connect request carries TEXT as its connect word, which the library's client would not write) show what the
 * server does with a client that asks for little, says nothing, sends what protocol 32 sends or asks in a way the
 * library's client does not. The option movecode offers wide movement's and the movement modules' extensions
 * (Netkpnp_Extensions); the options modes, oriented and sphere each add one (KP_DRAFT_MOVE_MODES_1,
 * KP_DRAFT_MOVE_ORIENTED_1, KP_DRAFT_MOVE_SPHERE_1), and with all four it offers what the engine's client does with
 * movement modules on; the option wide offers only wide movement's extension, KP_DRAFT_MOVE_WIDE_1, which that client
 * offers with them off, as a client that can play a wide level. The option hud offers KP_DRAFT_HUD_1 with the room the
 * engine's client offers (and wide movement's extension, which every list of offers starts with), as a client that
 * draws a game's HUD elements. The option lab states the limits of libkpnp's lab clients (a rate of 1,000,000 bytes a
 * second and at most 4 parts to a snapshot) in place of the engine's (25000 and 32). The option stepbacks=N counts what
 * the hold-back does to the entities the client sees, with the entities 1 to N the players:
 *
 *   stepback e= dist= snaps= player= at=        an entity a snapshot showed with the row its base had, after the
 *                                               snapshot before showed it with another: on screen it jumps back by dist
 *                                               origin units, and stays at that row for snaps snapshots (a line when
 *                                               it ends); at is the number of the snapshot that began it
 *   gap e= dist= snaps= player= at=             an entity the snapshot before showed, absent from a snapshot whose base
 *                                               did not hold it and shown again at most 16 snapshots later: snaps
 *                                               snapshots absent, dist from where it was to where it came back
 *   counted stepbacks= step_snaps= step_players= gaps= gap_players= snaps= based= old_based= held=
 *                                               the totals, before the close line, with the snapshots counted, those
 *                                               with a base, those whose base is not the snapshot before, and the
 *                                               entity rows that are their base's
 *
 * svkpnp_null.c stands in for this file without libkpnp.
 */
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include "../../qcommon/qcommon.h"
#include "../../qcommon/msg_kpnp.h"
#include "../../qcommon/net_kpnp.h"
#include "../../qcommon/movelevel.h"
#include "../../qcommon/partlayout.h"
#include "../host/host.h"
#include "svclient.h"
#include "kpnp/kpnp.h"
#include "kpnp/diag.h"
#include "kpnp/codec.h"

#define	SK_TABLES		32			// the table numbers a client keeps names for
#define	SK_LINE			2048		// the longest log line
#define	SK_ENTITIES		MAX_EDICTS
#define	SK_SHOWN		12			// the entities of a snapshot a log line names
#define	SK_WORD			48			// the longest connect word of the option word
#define	SK_ENTRIES		1024		// the manifest entries a client tracks fetches of
#define	SK_STORE		64			// the contents it keeps
#define	SK_MATCHES		6			// the texts of the options fetch and skip
#define	SK_MATCH		48
#define	SK_PIECE		16384		// the bytes of a held part given back to the library in one call
#define	SK_SIGNON_MARK	"say signon"	// the console command of the input file that the option signon expands
#define	SK_MARKS_MARK	"say marks"		// and the one the option marks expands
#define	SK_HISTORY		64			// the snapshots kept for the step-back count (the library keeps at most 32 as bases)
#define	SK_GAP_MOST		16			// the snapshots an entity may be absent and be counted as a gap when it comes back
#define	SK_LAB_RATE		1000000		// the rate libkpnp's lab clients state, bytes a second
#define	SK_LAB_PARTS	4			// the parts to a snapshot they state
#define	SK_MOVE_ID		64			// the bytes of a level's movement identity its line shows
#define	SK_PREFIX		"KP_"		// the project's prefix of field names (KP-RFC 0003, Section 4.7)

// the options of a client: what it asks for and what it does to what it sends
typedef struct
{
	uint32_t	view;			// max_entities it states (0: the default)
	uint32_t	rate;			// the rate it states, bytes a second (0: the default)
	uint32_t	table_entries;	// the table entries in all it states it holds (0: the default, 65536)
	int			late;			// milliseconds after the server's answer before it says anything (0: at once)
	qboolean	garble;
	qboolean	signon;			// SK_SIGNON_MARK sends the sign-on and download commands of protocol 32
	qboolean	marks;			// SK_MARKS_MARK sends the marks no input file holds
	qboolean	idle;			// it sends no command
	char		word[SK_WORD];	// the connect word its request carries instead of the library's ("": the library's)
	qboolean	files;			// it writes a line for each manifest entry and its answer
	char		fetch[SK_MATCHES][SK_MATCH], skip[SK_MATCHES][SK_MATCH];	// the entries it fetches or skips by path
	int			nfetch, nskip;
	unsigned long long	stop;	// it ends the connection once this many bytes of a fetch are held (0: never)
	char		alter[SK_MATCH];	// it changes the server's file of the first entry whose path holds this
	qboolean	damage;			// it damages a held part before it gives it back for a resume
	qboolean	lab;			// it states the limits of libkpnp's lab clients, not the engine's
	qboolean	movecode;		// it offers the movement modules' extension, beside wide movement's
	qboolean	modes;			// with movecode, it offers the declaring movement modules' extension too
	qboolean	oriented;		// with movecode, it offers the oriented trace's extension too
	qboolean	sphere;			// with movecode, it offers the sphere trace's extension too
	qboolean	wide;			// it offers only the extension of wide movement, KP_DRAFT_MOVE_WIDE_1
	qboolean	hud;			// it offers KP_DRAFT_HUD_1 with the engine's client's room
	int			players;		// it counts step-backs and gaps (the option stepbacks=N), the entities 1 to this the players
} skopt_t;

// an entity's direction members as a snapshot row has them
typedef struct
{
	float		angles[2];		// KP_direction.x and .y
	byte		set;			// KP_direction.set
} skdir_t;

// an entity's shape members as a snapshot row has them
typedef struct
{
	byte		kind;			// KP_shape.kind
	float		mins[3], maxs[3];	// KP_shape.mins and .maxs
	float		a[3], b[3];			// KP_shape.a and .b
} skshape_t;

// the content a client fetched, by hash and length: kept for the process, so that a later connection resumes or holds it
typedef struct
{
	qboolean			used, done;
	byte				hash[32];
	unsigned long long	size, held;
	byte				*data;
	char				path[KPNP_PATH_MAX + 1];	// the path it was last fetched for, for the log
} skstore_t;

static skstore_t	store[SK_STORE];

// what a snapshot showed of each entity: whether it was there, a hash of its row and its origin
typedef struct
{
	unsigned long long	number;		// the snapshot's number (0: the slot holds none)
	byte				present[SK_ENTITIES];
	uint32_t			hash[SK_ENTITIES];
	float				origin[SK_ENTITIES][3];
} sksnap_t;

// an entity held at the row of a step-back
typedef struct
{
	uint32_t			hash;		// the row (0: not in a step-back)
	unsigned			snaps;		// the snapshots it has been shown at that row
	float				dist;
	unsigned long long	at;
} skback_t;

// an entity absent from the snapshots after one that showed it
typedef struct
{
	unsigned			absent;		// the snapshots (0: it is not absent)
	float				from[3];
	unsigned long long	at;
} skgap_t;

// the step-backs and gaps a client has counted
typedef struct
{
	sksnap_t			ring[SK_HISTORY];
	unsigned long long	last;		// the number of the snapshot before (0: none in this level)
	skback_t			back[SK_ENTITIES];
	skgap_t				gap[SK_ENTITIES];
	unsigned long long	backs, back_snaps, back_players, gaps, gap_players;
	unsigned long long	snaps, based, old_based;		// the snapshots, those with a base, and those whose base is not the one before
	unsigned long long	held;		// the entity rows that are the base's (an entity held back, or one that did not change)
} skcount_t;

// a held part of a fetch the library asked for, given back in pieces
typedef struct
{
	qboolean			on;
	unsigned			entry;
	kpnp_level_serial	serial;
	unsigned long long	sent, from;
	int					slot;
} skresume_t;

// what a client keeps of its connection
typedef struct
{
	kpnp_client		*client;
	int				number;
	skopt_t			opt;
	qboolean		entered, closing, garbled, started;
	int				answered;			// when it was accepted
	int				expand_next;		// the next of the commands Expand sends for the option signon or marks
	long			vis;				// the length of the last snapshot's area bits (-1: none in this level)
	unsigned long long	sent, applied;		// the newest command given and the newest the server applied
	short			stats[MAX_STATS];
	char			table_name[SK_TABLES][KPNP_NAME_MAX + 1];
	byte			*models, *sounds;	// the entries of kp.models and kp.sounds it was sent, as many as the level's table has
	uint32_t		num_models, num_sounds;
	byte			seen[SK_ENTITIES];
	skdir_t			dir[SK_ENTITIES];	// each entity's direction members as its last dir line gave them
	skshape_t		shape[SK_ENTITIES];	// each entity's shape members as its last shape line gave them
	byte			layout[SK_ENTITIES];	// each entity's part layout number as its last layout line gave it
	byte			light[SK_ENTITIES];		// each entity's light number as its last light line gave it
	msgk_player_t	player;
	msgk_row_t		*rows;
	kpnp_entity		*ents;
	kpnp_class_id	*class_of;
	size_t			capacity;
	unsigned long long	level;			// the serial of the level it was sent last
	short			fetch_of[SK_ENTRIES];	// the store slot (plus one) of an entry being fetched
	int				fetching;			// fetches not over
	qboolean		ready_held, altered, stopped;
	kpnp_level_serial	ready_serial;
	kpnp_file_answer	answers[SK_ENTRIES];	// the level's answers, in order; from taken on the library has not taken them
	int				num_answers, taken;
	skresume_t		resume;
	int				now;
	skcount_t		*count;			// the step-back count (the option stepbacks)
	byte			move_id[SK_MOVE_ID];	// the identity of the level's movement, move_idlen bytes (0: the engine's own)
	int				move_idlen;
} skc_t;

static skc_t	sk[SVCLIENT_MAX + 1];
static skopt_t	options[SVCLIENT_MAX + 1];		// kept when a client starts again

static kpnp_time_us Time (int now)
{
	return kpnp_time_of ((uint64_t)now * 1000u);
}

static void Logf (const skc_t *k, const char *fmt, ...) KP_PRINTF (2, 3);

static void Logf (const skc_t *k, const char *fmt, ...)
{
	char	text[SK_LINE];
	va_list	args;

	va_start (args, fmt);
	vsnprintf (text, sizeof(text), fmt, args);
	va_end (args);
	Svrec_Kpnp (k->number, text);
}

// appends text to buf, which holds size bytes, after the n it holds; what does not fit is left out
static void Append (char *buf, size_t size, size_t *n, const char *fmt, ...) KP_PRINTF (4, 5);

static void Append (char *buf, size_t size, size_t *n, const char *fmt, ...)
{
	va_list	args;
	int		w;

	va_start (args, fmt);
	w = vsnprintf (buf + *n, size - *n, fmt, args);
	va_end (args);
	if (w > 0)
		*n = (size_t)w < size - *n ? *n + (size_t)w : size - 1;
}

// a text of the server's as a log shows it: printable, at most size - 1 characters, without its final line feed
static void Show (char *out, size_t size, const void *text, size_t len)
{
	const byte	*s = text;
	size_t		i, n = 0;

	if (len && s[len - 1] == '\n')
		len--;
	for (i = 0; i < len && n + 1 < size; i++)
		out[n++] = s[i] >= 0x20 && s[i] < 0x7f && s[i] != '"' && s[i] != '\\' ? (char)s[i] : '?';
	out[n] = 0;
}

// frees the client's marks for the level's models and sounds (when a level begins, and when it ends)
static void FreeHeld (skc_t *k)
{
	free (k->models);
	free (k->sounds);
	k->models = k->sounds = NULL;
	k->num_models = k->num_sounds = 0;
}

static void FreeRows (skc_t *k)
{
	free (k->rows);
	free (k->ents);
	free (k->class_of);
	k->rows = NULL;
	k->ents = NULL;
	k->class_of = NULL;
	k->capacity = 0;
}

static void Destroy (skc_t *k)
{
	kpnp_client_destroy (k->client);
	FreeRows (k);
	FreeHeld (k);
	free (k->count);
	memset (k, 0, sizeof(*k));
}

qboolean Svkpnp_Available (void)
{
	return true;
}

// a whole number of decimal digits in text, from 1 to most; false for anything else
static qboolean Count (const char *text, long long most, long long *v)
{
	char	*end;

	*v = strtoll (text, &end, 10);
	return text[0] >= '0' && text[0] <= '9' && !*end && *v > 0 && *v <= most;
}

// the value of an option "name=VALUE" that fits a text of the options' (SK_MATCH), or NULL
static const char *MatchValue (const char *option, const char *name)
{
	size_t	n = strlen (name);

	return !strncmp (option, name, n) && option[n] && strlen (option + n) < SK_MATCH ? option + n : NULL;
}

// an option of a level's files (the client then writes a line for each entry); false: not one
static qboolean FileOption (skopt_t *o, const char *option)
{
	const char	*v;
	long long	n;

	if (!strcmp (option, "files"))
		return true;
	if (!strcmp (option, "damage"))
	{
		o->damage = true;
		return true;
	}
	if ((v = MatchValue (option, "fetch=")) && o->nfetch < SK_MATCHES)
		snprintf (o->fetch[o->nfetch++], SK_MATCH, "%s", v);
	else if ((v = MatchValue (option, "skip=")) && o->nskip < SK_MATCHES)
		snprintf (o->skip[o->nskip++], SK_MATCH, "%s", v);
	else if ((v = MatchValue (option, "alter=")))
		snprintf (o->alter, sizeof(o->alter), "%s", v);
	else if (!strncmp (option, "stop=", 5) && Count (option + 5, 1LL << 40, &n))
		o->stop = (unsigned long long)n;
	else
		return false;
	return true;
}

qboolean Svkpnp_Option (int number, const char *option)
{
	skopt_t		*o = &options[number];
	long long	v;

	if (!strcmp (option, "garble"))
		o->garble = true;
	else if (!strcmp (option, "lab"))
		o->lab = true;
	else if (!strcmp (option, "movecode"))
		o->movecode = true;
	else if (!strcmp (option, "modes"))
		o->modes = true;
	else if (!strcmp (option, "oriented"))
		o->oriented = true;
	else if (!strcmp (option, "sphere"))
		o->sphere = true;
	else if (!strcmp (option, "wide"))
		o->wide = true;
	else if (!strcmp (option, "hud"))
		o->hud = true;
	else if (!strncmp (option, "stepbacks=", 10) && Count (option + 10, SK_ENTITIES, &v))
		o->players = (int)v;
	else if (!strcmp (option, "signon"))
		o->signon = true;
	else if (!strcmp (option, "marks"))
		o->marks = true;
	else if (!strcmp (option, "idle"))
		o->idle = true;
	else if (!strncmp (option, "view=", 5) && Count (option + 5, KPNP_CLIENT_LIMIT_MAX, &v))
		o->view = (uint32_t)v;
	else if (!strncmp (option, "rate=", 5) && Count (option + 5, UINT32_MAX, &v))
		o->rate = (uint32_t)v;
	else if (!strncmp (option, "table_entries=", 14) && Count (option + 14, UINT32_MAX, &v))
		o->table_entries = (uint32_t)v;
	else if (!strncmp (option, "late=", 5) && Count (option + 5, INT_MAX / 2 - 1, &v))
		o->late = (int)v;
	else if (FileOption (o, option))
		o->files = true;
	else if (!strncmp (option, "word=", 5) && option[5] && strlen (option + 5) < SK_WORD)
		snprintf (o->word, sizeof(o->word), "%s", option + 5);
	else
		return false;
	return true;
}

// a new attempt: a new library client (the library serves one attempt each)
static qboolean Create (int number)
{
	skc_t				*k = &sk[number];
	kpnp_limits			limits;
	kpnp_allocator		alloc;
	kpnp_random			rnd;
	kpnp_client_config	cfg;
	kpnp_proto_ver		version = kpnp_proto_ver_of (1);
	const kpnp_class_bind	*binds;
	size_t				count;

	Destroy (k);
	k->number = number;
	k->opt = options[number];
	options[number].late = 0;		// the delay is of the first connection only
	if (k->opt.players && !(k->count = calloc (1, sizeof(*k->count))))
		Sys_Error ("svkpnp: out of memory");
	// the RFC's defaults (4.5), but what the client's option view says
	memset (&limits, 0, sizeof(limits));
	limits.size = sizeof(limits);
	limits.mtu = 1200;
	limits.rate = kpnp_rate_of (k->opt.lab ? SK_LAB_RATE : k->opt.rate ? k->opt.rate : 25000);
	limits.window = 65536;
	limits.max_message = 65536;
	limits.max_table_bytes = 4194304;
	limits.max_manifest = 1048576;
	limits.ack_delay = kpnp_dur_of_ms (25);
	limits.max_entities = k->opt.view ? k->opt.view : 2048;
	limits.max_classes = 256;
	limits.max_tables = 64;
	limits.max_table_entries = k->opt.table_entries ? k->opt.table_entries : 65536;
	limits.history = 32;
	limits.max_parts = k->opt.lab ? SK_LAB_PARTS : 32;
	Netkpnp_Ports (&alloc, &rnd);		// the engine's allocator and random source (aligned_alloc is not in every C library)
	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.random = &rnd;
	cfg.software = "kpsvclient";
	cfg.versions = &version;
	cfg.version_count = 1;
	if (k->opt.movecode || k->opt.wide || k->opt.hud)
		cfg.ext = Netkpnp_Extensions ((k->opt.movecode ? NETKPNP_OFFER_MOVECODE : 0)
			| (k->opt.modes ? NETKPNP_OFFER_MOVE_MODES : 0) | (k->opt.oriented ? NETKPNP_OFFER_MOVE_ORIENTED : 0)
			| (k->opt.sphere ? NETKPNP_OFFER_MOVE_SPHERE : 0) | (k->opt.hud ? NETKPNP_OFFER_HUD_CLIENT : 0),
			&cfg.ext_count);
	if (kpnp_client_create (&cfg, &k->client) != KPNP_OK)
		return false;
	binds = MSG_KpnpBinds (&count);
	if (kpnp_client_bind (k->client, binds, count) != KPNP_OK)
	{
		Destroy (k);
		return false;
	}
	return true;
}

void Svkpnp_Word (int number, size_t request_len, char *word, size_t size)
{
	kpnp_word	w;

	word[0] = 0;
	if (!Create (number))
		return;
	memset (&w, 0, sizeof(w));
	w.size = sizeof(w);
	if (kpnp_client_connect_word (sk[number].client, request_len, &w) != KPNP_OK || !w.len)
		return;
	snprintf (word, size, " %s", sk[number].opt.word[0] ? sk[number].opt.word : w.text);
}

svkpnp_answer_t Svkpnp_Answer (int number, const char *line, qboolean print, int now)
{
	skc_t			*k = &sk[number];
	kpnp_answer_in	in;
	kpnp_answer_out	out;

	if (!k->client)
		return SVKPNP_P32;
	memset (&in, 0, sizeof(in));
	in.size = sizeof(in);
	in.kind = print ? KPNP_AIN_PRINT : KPNP_AIN_CLIENT_CONNECT;
	in.line = line;
	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	if (kpnp_client_answer (k->client, &in, Time (now), &out) != KPNP_OK)
		return SVKPNP_STOP;
	switch (out.kind)
	{
	case KPNP_AOUT_KPNP:
		Logf (k, "accepted");
		k->answered = now;
		return SVKPNP_KPNP;
	case KPNP_AOUT_P32:
		return SVKPNP_P32;
	case KPNP_AOUT_IGNORED:
		return SVKPNP_IGNORED;
	default:
		Logf (k, "%s", out.kind == KPNP_AOUT_STOP ? "refused" : "abandoned");
		return SVKPNP_STOP;
	}
}

// ---- what the server sends ----

static void Fault (skc_t *k, const char *what)
{
	Logf (k, "fault %s", what);
}

// the client closes the connection for a fault of what it was sent
static void CloseWith (skc_t *k, unsigned reason, const char *text)
{
	kpnp_client_close (k->client, kpnp_close_reason_of (reason), text);
	k->closing = true;
}

// allocates the client's marks for kp.models or kp.sounds: one for each entry of the table the level declared
static void HoldTable (skc_t *k, const msgk_table_t *table, uint64_t entries)
{
	byte		**held;
	uint32_t	*count;

	if (!table || (table->first != CS_MODELS && table->first != CS_SOUNDS))
		return;
	held = table->first == CS_MODELS ? &k->models : &k->sounds;
	count = table->first == CS_MODELS ? &k->num_models : &k->num_sounds;
	free (*held);
	*count = (uint32_t)entries;
	if (!(*held = calloc (entries ? (size_t)entries : 1, 1)))
		Sys_Error ("svkpnp: out of memory");
}

static void TableEvent (skc_t *k, const kpnp_client_event *ev)
{
	char	name[KPNP_NAME_MAX + 1];
	size_t	n = ev->u.table.name.len;

	memcpy (name, ev->u.table.name.text, n);
	name[n] = 0;
	if (ev->u.table.id.v < SK_TABLES)
		memcpy (k->table_name[ev->u.table.id.v], name, n + 1);
	HoldTable (k, MSG_KpnpTableNamed (name), ev->u.table.entries);
	Logf (k, "table id=%u name=%s entries=%llu", ev->u.table.id.v, name, (unsigned long long)ev->u.table.entries);
}

// an entry of kp.models or kp.sounds the level set: the client keeps a mark for it; entry 255 of a models table that
// passes 256 is a fault
static void HoldEntry (skc_t *k, const msgk_table_t *table, unsigned index)
{
	if (table && table->first == CS_MODELS && index < k->num_models)
		k->models[index] = 1;
	else if (table && table->first == CS_SOUNDS && index < k->num_sounds)
		k->sounds[index] = 1;
	if (table && table->first == CS_MODELS && index == RT_PLAYER_MODEL && k->num_models > MAX_MODELS)
		Fault (k, "kp.models entry 255 is set on a level whose models pass 256");
}

// the line of an entry of KP_lights: its length and as much of its text as the line holds
static void LightsEntryLine (skc_t *k, unsigned index, const kpnp_span *value)
{
	static char	text[SK_LINE - 64];

	Show (text, sizeof(text), value->p, value->n);
	Logf (k, "lights %u len=%u %s", index, (unsigned)value->n, text);
}

static void TableSetEvent (skc_t *k, const kpnp_client_event *ev)
{
	const char	*name = ev->u.table_set.table.v < SK_TABLES ? k->table_name[ev->u.table_set.table.v] : "";
	unsigned	index = ev->u.table_set.index.v;
	const msgk_table_t	*table = MSG_KpnpTableNamed (name);
	char		value[56], text[PL_TEXT_MAX + 1];

	if (table && table->table == MSGK_T_PART_LAYOUTS)
	{
		Show (text, sizeof(text), ev->u.table_set.value.p, ev->u.table_set.value.n);
		Logf (k, "layouts %u %s", index, text[0] ? text : "empty");
		return;
	}
	if (table && table->table == MSGK_T_LIGHTS)
	{
		LightsEntryLine (k, index, &ev->u.table_set.value);
		return;
	}
	Show (value, sizeof(value), ev->u.table_set.value.p, ev->u.table_set.value.n);
	HoldEntry (k, table, index);
	Logf (k, "tableset %s %u len=%u %s", name[0] ? name : "unknown", index, (unsigned)ev->u.table_set.value.n, value);
}

// the line of a class's fields under the project's prefix, when it has any (KPNP's own names have none); none for a
// class of a level a later LEVEL has replaced, whose fields the library no longer holds (KPNP_E_STATE)
static void PrefixedLine (skc_t *k, const kpnp_client_event *ev, const char *name)
{
	kpnp_field_info	f;
	char			fields[SK_LINE / 2];
	size_t			i, n = 0, count = ev->u.cls.field_count;
	kpnp_result		r;

	fields[0] = 0;
	for (i = 0; i < count; i++)
	{
		memset (&f, 0, sizeof(f));
		f.size = sizeof(f);
		r = kpnp_client_class_field (k->client, ev->u.cls.id, i, &f);
		if (r == KPNP_E_STATE)
			return;
		if (r != KPNP_OK)
		{
			Logf (k, "fault class field id=%u index=%u result=%d", ev->u.cls.id.v, (unsigned)i, (int)r);
			return;
		}
		if (f.name.len >= strlen (SK_PREFIX) && !memcmp (f.name.text, SK_PREFIX, strlen (SK_PREFIX)))
			Append (fields, sizeof(fields), &n, " end-%u=%.*s:%llu.%llu.%llu%s", (unsigned)(count - i),
				(int)f.name.len, f.name.text, (unsigned long long)f.form, (unsigned long long)f.enc,
				(unsigned long long)f.param, (f.flags & KPNP_FIELD_EXACT) ? ":exact" : "");
	}
	if (fields[0])
		Logf (k, "class prefixed id=%u name=%s%s", ev->u.cls.id.v, name, fields);
}

static void ClassEvent (skc_t *k, const kpnp_client_event *ev)
{
	char	name[KPNP_NAME_MAX + 1];

	memcpy (name, ev->u.cls.name.text, ev->u.cls.name.len);
	name[ev->u.cls.name.len] = 0;
	Logf (k, "class id=%u name=%s kind=%llu fields=%u bound=%u", ev->u.cls.id.v, name,
		(unsigned long long)ev->u.cls.kind, (unsigned)ev->u.cls.field_count, ev->u.cls.bound);
	PrefixedLine (k, ev, name);
	if (!ev->u.cls.bound && ev->u.cls.kind >= 1 && ev->u.cls.kind <= 4)
	{
		Fault (k, "class not held");
		CloseWith (k, KPNP_CLOSE_CANNOT_HOLD, "class not held");
	}
}

// a line for an entity whose model, or a part whose model, is above 255 (beyond protocol 32's table), and a fault for
// a part whose model is not an entry of kp.models
static void WideModels (skc_t *k, unsigned number, const msgk_entity_t *row)
{
	entity_state_t	s;
	unsigned		lightbits;
	int				i, m;

	if (row->s.modelindex > RT_PLAYER_MODEL)
		Logf (k, "wide model e=%u m=%d", number, row->s.modelindex);
	if (!MSG_KpnpRowEntity (row, &s, &lightbits))
	{
		Fault (k, "kp.entity parts cannot be read");
		return;
	}
	for (i = 0; i < s.num_parts && i < MAX_MODEL_PARTS; i++)
	{
		m = s.model_parts[i].modelindex;
		if (m > RT_PLAYER_MODEL)
			Logf (k, "wide part e=%u part=%d m=%d", number, i, m);
		if (m < 0 || (unsigned)m >= k->num_models || (m && m != RT_PLAYER_MODEL && !k->models[m]))
			Logf (k, "fault part e=%u part=%d m=%d has no entry of kp.models", number, i, m);
	}
}

// a line for an entity whose direction members are not those of its last line
static void DirectionLine (skc_t *k, unsigned number, const msgk_entity_t *row)
{
	skdir_t	*d = &k->dir[number];

	if (d->set == row->direction_set && d->angles[0] == row->direction[0] && d->angles[1] == row->direction[1])
		return;
	d->set = row->direction_set;
	d->angles[0] = row->direction[0];
	d->angles[1] = row->direction[1];
	Logf (k, "dir e=%u set=%u x=%.9g y=%.9g", number, (unsigned)d->set, d->angles[0], d->angles[1]);
}

// a line for an entity whose shape members are not those of its last line
static void ShapeLine (skc_t *k, unsigned number, const msgk_entity_t *row)
{
	skshape_t	*h = &k->shape[number];

	if (h->kind == row->shape_kind && !memcmp (h->mins, row->shape_mins, sizeof(h->mins))
		&& !memcmp (h->maxs, row->shape_maxs, sizeof(h->maxs)) && !memcmp (h->a, row->shape_a, sizeof(h->a))
		&& !memcmp (h->b, row->shape_b, sizeof(h->b)))
		return;
	h->kind = row->shape_kind;
	memcpy (h->mins, row->shape_mins, sizeof(h->mins));
	memcpy (h->maxs, row->shape_maxs, sizeof(h->maxs));
	memcpy (h->a, row->shape_a, sizeof(h->a));
	memcpy (h->b, row->shape_b, sizeof(h->b));
	if (h->kind != CM_ENTSHAPE_CAPSULE)
		Logf (k, "shape e=%u kind=%u mins=%g,%g,%g maxs=%g,%g,%g", number, (unsigned)h->kind, h->mins[0], h->mins[1],
			h->mins[2], h->maxs[0], h->maxs[1], h->maxs[2]);
	else
		Logf (k, "shape e=%u kind=%u mins=%g,%g,%g maxs=%g,%g,%g a=%g,%g,%g b=%g,%g,%g", number, (unsigned)h->kind,
			h->mins[0], h->mins[1], h->mins[2], h->maxs[0], h->maxs[1], h->maxs[2], h->a[0], h->a[1], h->a[2],
			h->b[0], h->b[1], h->b[2]);
}

// a line for an entity whose part layout number is not that of its last line
static void LayoutLine (skc_t *k, unsigned number, const msgk_entity_t *row)
{
	if (k->layout[number] == row->part_layout)
		return;
	k->layout[number] = row->part_layout;
	Logf (k, "layout e=%u layout=%u", number, (unsigned)row->part_layout);
}

// a line for an entity whose light number is not that of its last line
static void LightLine (skc_t *k, unsigned number, const msgk_entity_t *row)
{
	if (k->light[number] == row->light)
		return;
	k->light[number] = row->light;
	Logf (k, "light e=%u light=%u", number, (unsigned)row->light);
}

// the entities a snapshot holds, against the ones the last held: the line for each that came and went, and one for the
// snapshot
static void SnapshotLine (skc_t *k, const kpnp_client_event *ev, const kpnp_rows_out *out)
{
	static byte		now_seen[SK_ENTITIES];
	msgk_entity_t	row;
	char			shown[SK_SHOWN * 40 + 16], stats[256];
	size_t			i, n = 0, s = 0;
	unsigned		number;
	int				j;

	memset (now_seen, 0, sizeof(now_seen));
	shown[0] = stats[0] = 0;
	for (i = 0; i < out->count; i++)
	{
		number = k->ents[i].v;
		if (number == 0 || number >= SK_ENTITIES || k->class_of[i].v != MSGK_ENTITY)
		{
			Fault (k, "entity number or class");
			continue;
		}
		row = k->rows[i].entity;
		now_seen[number] = 1;
		if (row.s.modelindex > 0 && (unsigned)row.s.modelindex < k->num_models && row.s.modelindex != RT_PLAYER_MODEL
			&& !k->models[row.s.modelindex])
			Logf (k, "fault model e=%u m=%d has no entry of kp.models", number, row.s.modelindex);
		if (!k->seen[number])
		{
			Logf (k, "seen e=%u m=%d f=%d o=%.3f,%.3f,%.3f", number, row.s.modelindex, row.s.frame, row.s.origin[0],
				row.s.origin[1], row.s.origin[2]);
			WideModels (k, number, &row);
		}
		DirectionLine (k, number, &row);
		ShapeLine (k, number, &row);
		LayoutLine (k, number, &row);
		LightLine (k, number, &row);
		if (i < SK_SHOWN)
			Append (shown, sizeof(shown), &n, " %u:m%df%d@%.3f,%.3f,%.3f", number, row.s.modelindex, row.s.frame,
				row.s.origin[0], row.s.origin[1], row.s.origin[2]);
	}
	for (number = 1; number < SK_ENTITIES; number++)
	{
		if (k->seen[number] && !now_seen[number])
			Logf (k, "gone e=%u", number);
		k->seen[number] = now_seen[number];
	}
	for (j = 0; j < MAX_STATS; j++)
	{
		if (k->player.ps.stats[j] != k->stats[j])
			Append (stats, sizeof(stats), &s, " %d=%d", j, k->player.ps.stats[j]);
		k->stats[j] = k->player.ps.stats[j];
	}
	if (stats[0])
		Logf (k, "stats%s", stats);
	Logf (k, "snap n=%llu tick=%llu input=%llu ents=%u ps=%.3f,%.3f,%.3f list%s",
		(unsigned long long)ev->u.snapshot.number.v, (unsigned long long)ev->u.snapshot.tick.v,
		(unsigned long long)ev->u.snapshot.input_applied.v, (unsigned)out->count,
		k->player.pmw.origin[0] * 0.125, k->player.pmw.origin[1] * 0.125, k->player.pmw.origin[2] * 0.125,
		shown[0] ? shown : " none");
}


// ---- the step-backs and gaps of the hold-back ----

static uint32_t RowHash (const msgk_entity_t *row)
{
	const byte	*b = (const byte *)row;
	uint32_t	h = 2166136261u;
	size_t		i;

	for (i = 0; i < sizeof(*row); i++)
		h = (h ^ b[i]) * 16777619u;
	return h ? h : 1;
}

static float Distance (const float *a, const float *b)
{
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// the snapshot's entities as the ring keeps them
static void CountFill (skc_t *k, sksnap_t *now, unsigned long long number, const kpnp_rows_out *out)
{
	msgk_entity_t	row;
	size_t			i;
	unsigned		e;

	memset (now, 0, sizeof(*now));
	now->number = number;
	for (i = 0; i < out->count; i++)
	{
		e = k->ents[i].v;
		if (e == 0 || e >= SK_ENTITIES || k->class_of[i].v != MSGK_ENTITY)
			continue;
		row = k->rows[i].entity;
		now->present[e] = 1;
		now->hash[e] = RowHash (&row);
		memcpy (now->origin[e], row.s.origin, sizeof(now->origin[e]));
	}
}

// an entity that was at the row of a step-back is not any more (or never again): the step-back's line
static void BackEnd (skc_t *k, unsigned e)
{
	skcount_t	*c = k->count;
	skback_t	*b = &c->back[e];
	qboolean	player = (int)e <= k->opt.players;

	Logf (k, "stepback e=%u dist=%.1f snaps=%u player=%d at=%llu", e, b->dist, b->snaps, player, b->at);
	c->backs++;
	c->back_snaps += b->snaps;
	c->back_players += player;
	memset (b, 0, sizeof(*b));
}

// an entity the snapshot before showed is absent from this one, whose base did not hold it: it may come back
static void GapStep (skc_t *k, unsigned e, const sksnap_t *prev, const sksnap_t *base, const sksnap_t *now)
{
	skcount_t	*c = k->count;
	skgap_t		*g = &c->gap[e];
	qboolean	player = (int)e <= k->opt.players;

	if (now->present[e])
	{
		if (g->absent)
		{
			Logf (k, "gap e=%u dist=%.1f snaps=%u player=%d at=%llu", e, Distance (g->from, now->origin[e]), g->absent,
				player, g->at);
			c->gaps++;
			c->gap_players += player;
		}
		memset (g, 0, sizeof(*g));
	}
	else if (g->absent)
	{
		if (++g->absent > SK_GAP_MOST)
			memset (g, 0, sizeof(*g));
	}
	else if (prev && prev->present[e] && base && !base->present[e])
	{
		g->absent = 1;
		g->at = now->number;
		memcpy (g->from, prev->origin[e], sizeof(g->from));
	}
}

// an entity's step-back: begun when this snapshot shows it at its base's row after the one before showed it elsewhere, and
// ended (with its line) when a snapshot shows it at another row or not at all
static void BackStep (skc_t *k, unsigned e, const sksnap_t *prev, const sksnap_t *base, const sksnap_t *now)
{
	skback_t	*back = &k->count->back[e];

	if (back->hash)
	{
		if (now->present[e] && now->hash[e] == back->hash)
			back->snaps++;
		else
			BackEnd (k, e);
	}
	if (!back->hash && prev && base && now->present[e] && base->present[e] && prev->present[e]
		&& now->hash[e] == base->hash[e] && prev->hash[e] != base->hash[e])
	{
		back->hash = now->hash[e];
		back->snaps = 1;
		back->dist = Distance (now->origin[e], prev->origin[e]);
		back->at = now->number;
	}
}

// a snapshot's step-backs and gaps against the snapshot before it and its base (each when the ring still has it)
static void CountSnapshot (skc_t *k, unsigned long long number, unsigned long long base, const kpnp_rows_out *out)
{
	skcount_t		*c = k->count;
	sksnap_t		*now = &c->ring[number % SK_HISTORY], *prev = NULL, *b = NULL;
	unsigned		e;

	if (c->last && c->last < number && number - c->last < SK_HISTORY)
		prev = &c->ring[c->last % SK_HISTORY];
	if (base && base < number && number - base < SK_HISTORY && c->ring[base % SK_HISTORY].number == base)
		b = &c->ring[base % SK_HISTORY];
	CountFill (k, now, number, out);
	c->snaps++;
	c->based += base != 0;
	c->old_based += base && c->last && base != c->last;
	for (e = 1; e < SK_ENTITIES; e++)
	{
		BackStep (k, e, prev, b, now);
		c->held += b && now->present[e] && b->present[e] && now->hash[e] == b->hash[e];
		GapStep (k, e, prev, b, now);
	}
	c->last = number;
}

// the level changed: no snapshot of the one before is a base, and what was held or absent is not carried over
static void CountLevel (skc_t *k)
{
	skcount_t	*c = k->count;
	unsigned	e;

	for (e = 1; e < SK_ENTITIES; e++)
		if (c->back[e].hash)
			BackEnd (k, e);
	memset (c->ring, 0, sizeof(c->ring));
	memset (c->gap, 0, sizeof(c->gap));
	c->last = 0;
}

// the connection ended: the step-backs still held, and the totals
static void CountClosed (skc_t *k)
{
	skcount_t	*c = k->count;

	CountLevel (k);
	Logf (k, "counted stepbacks=%llu step_snaps=%llu step_players=%llu gaps=%llu gap_players=%llu snaps=%llu "
		"based=%llu old_based=%llu held=%llu", c->backs, c->back_snaps, c->back_players, c->gaps, c->gap_players,
		c->snaps, c->based, c->old_based, c->held);
	c->backs = c->back_snaps = c->back_players = c->gaps = c->gap_players = 0;
	c->snaps = c->based = c->old_based = c->held = 0;
}

static void SnapshotEvent (skc_t *k, const kpnp_client_event *ev)
{
	kpnp_rows_out	out;
	kpnp_result		r;
	size_t			n = ev->u.snapshot.entities;
	unsigned long long	input = ev->u.snapshot.input_applied.v;

	if (n > SK_ENTITIES)
	{
		Fault (k, "snapshot holds more entities than the engine can");
		CloseWith (k, KPNP_CLOSE_CANNOT_HOLD, "too many entities");
		return;
	}
	if (n > k->capacity)
	{
		FreeRows (k);
		k->capacity = n;
		k->rows = calloc (n ? n : 1, sizeof(msgk_row_t));
		k->ents = calloc (n ? n : 1, sizeof(kpnp_entity));
		k->class_of = calloc (n ? n : 1, sizeof(kpnp_class_id));
		if (!k->rows || !k->ents || !k->class_of)
			Sys_Error ("svkpnp: out of memory");
	}
	else
		memset (k->rows, 0, n * sizeof(msgk_row_t));
	memset (&k->player, 0, sizeof(k->player));
	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	out.player_row = &k->player;
	out.entities = k->ents;
	out.class_of = k->class_of;
	out.rows = k->rows;
	out.row_stride = sizeof(msgk_row_t);
	out.capacity = n;
	r = kpnp_client_snapshot_read (k->client, ev->u.snapshot.number, &out);
	if (r != KPNP_OK)
	{
		Logf (k, "fault snapshot %llu not read result=%d", (unsigned long long)ev->u.snapshot.number.v, (int)r);
		if (r == KPNP_E_CANNOT_HOLD)
		{
			Fault (k, "snapshot cannot be held");
			CloseWith (k, KPNP_CLOSE_CANNOT_HOLD, "snapshot");
		}
		return;
	}
	if (input > k->sent || input < k->applied)
		Logf (k, "fault input_applied %llu after %llu with %llu sent", input, k->applied, k->sent);
	k->applied = input;
	if ((long)ev->u.snapshot.vis.n != k->vis)
		Logf (k, "vis bytes=%u", (unsigned)ev->u.snapshot.vis.n);
	k->vis = (long)ev->u.snapshot.vis.n;
	SnapshotLine (k, ev, &out);
	if (k->count)
		CountSnapshot (k, ev->u.snapshot.number.v, ev->u.snapshot.base.v, &out);
}

static void SoundEvent (skc_t *k, const kpnp_client_event *ev)
{
	msgk_sound_t	row;
	char			added[80] = "";		// the KP_sound values, when one is not 0

	if (ev->u.event.row.n < sizeof(row))
	{
		Fault (k, "kp.sound row too short");
		return;
	}
	memcpy (&row, ev->u.event.row.p, sizeof(row));
	if (row.index >= k->num_sounds || !k->sounds[row.index])
		Logf (k, "fault sound index=%u has no entry of kp.sounds", row.index);
	if (row.start_ms || row.lowpass_hz || row.dry || row.play_flags)
		snprintf (added, sizeof(added), " start=%u lowpass=%u dry=%u play_flags=%u", (unsigned)row.start_ms,
			(unsigned)row.lowpass_hz, (unsigned)row.dry, (unsigned)row.play_flags);
	Logf (k, "event sound entity=%u index=%u channel=%u flags=%u tick=%llu predicted=%llu origin=%.3f,%.3f,%.3f "
		"volume=%.3f attenuation=%.3f offset=%.3f%s", row.entity, row.index, row.channel, row.flags,
		(unsigned long long)ev->u.event.tick.v, (unsigned long long)ev->u.event.predicted.v, row.origin[0],
		row.origin[1], row.origin[2], row.volume, row.attenuation, row.offset, added);
}

static void EventEvent (skc_t *k, const kpnp_client_event *ev)
{
	if (ev->u.event.cls.v == MSGK_SOUND)
		SoundEvent (k, ev);
	else
		Logf (k, "event class=%u len=%u", ev->u.event.cls.v, (unsigned)ev->u.event.row.n);
}

// a unit of protocol 32's messages: their numbers and the texts of those that have one
static void LegacyEvent (skc_t *k, const kpnp_span unit)
{
	static byte		copy[65536];
	sizebuf_t		saved = net_message, in;
	char			msgs[160], text[SK_LINE - 400], part[300];
	size_t			len = unit.n < sizeof(copy) ? unit.n : sizeof(copy), m = 0, t = 0;
	const char		*s, *what;
	int				cmd, i;

	memcpy (copy, unit.p, len);
	SZ_Init (&in, copy, sizeof(copy));
	in.cursize = (int)len;
	net_message = in;
	msgs[0] = text[0] = 0;
	while (net_message.readcount < (int)len)
	{
		cmd = MSG_ReadByte (&net_message);
		Append (msgs, sizeof(msgs), &m, "%s%d", m ? "," : "", cmd);
		what = NULL;
		if (cmd == svc_print)
		{
			MSG_ReadByte (&net_message);
			what = "print";
		}
		else if (cmd == svc_centerprint)
			what = "center";
		else if (cmd == svc_stufftext)
			what = "stuff";
		else if (cmd == svc_layout)
			what = "layout";
		else if (cmd == svc_inventory)
		{
			for (i = 0; i < MAX_ITEMS; i++)
				MSG_ReadShort (&net_message);
		}
		else if (cmd == svc_muzzleflash || cmd == svc_muzzleflash2 || cmd == svc_muzzleflash3)
		{
			MSG_ReadShort (&net_message);
			MSG_ReadByte (&net_message);
		}
		else if (cmd != svc_nop)
		{
			Append (msgs, sizeof(msgs), &m, "?");
			break;
		}
		if (what)
		{
			s = MSG_ReadString (&net_message);
			Show (part, sizeof(part), s, strlen (s));
			Append (text, sizeof(text), &t, "%s%s=%s", t ? " " : "", what, part);
		}
	}
	net_message = saved;
	Logf (k, "legacy msgs=%s%s%s", msgs, t ? " " : "", text);
}

// a unit of GAMEDATA items (KP-RFC 0003 9.3), each as its kind's letter and its value: b byte, s short, l long, f float
// (its bits), t string, p position (eighths), d direction, a angle; "!" ends a body the codec refuses
static void GameDataEvent (skc_t *k, kpnp_span unit)
{
	static const char	letters[] = "?bslftpda";
	kpnp_gamedata_item	it;
	char				items[SK_LINE - 64], part[200];
	size_t				n = 0, used;
	kpnp_span			rest = unit;

	items[0] = 0;
	while (rest.n)
	{
		memset (&it, 0, sizeof(it));
		it.size = sizeof(it);
		if (kpnp_gamedata_read (rest, &it, &used) != KPNP_OK)
		{
			Append (items, sizeof(items), &n, " !");
			break;
		}
		if (it.kind == KPNP_GD_POSITION)
			snprintf (part, sizeof(part), "%lld,%lld,%lld", (long long)it.pos[0], (long long)it.pos[1],
				(long long)it.pos[2]);
		else if (it.kind == KPNP_GD_FLOAT)
			snprintf (part, sizeof(part), "%08x", it.f32);
		else if (it.kind == KPNP_GD_STRING)
			Show (part, sizeof(part), it.text.p, it.text.n);
		else
			snprintf (part, sizeof(part), "%lld", (long long)it.num);
		Append (items, sizeof(items), &n, " %c%s", letters[it.kind < sizeof(letters) - 1 ? it.kind : 0], part);
		rest.p += used;
		rest.n -= used;
	}
	Logf (k, "gamedata%s len=%u", items, (unsigned)unit.n);
}

// the connection ended: its statistics, then how
static void ClosedEvent (skc_t *k, const kpnp_client_event *ev)
{
	const kpnp_conn_summary	*sum = ev->u.closed.summary;
	const kpnp_diag_info	*info;
	char					text[SK_LINE], name[64];
	size_t					n = 0, d;

	if (k->count)
		CountClosed (k);
	text[0] = 0;
	if (sum && sum->stats)
	{
		Append (text, sizeof(text), &n, "kpnp_stats snaps_received=%llu events_dropped=%llu commands=%llu applied=%llu",
			(unsigned long long)sum->stats->snaps_received, (unsigned long long)sum->stats->events_dropped, k->sent,
			k->applied);
		for (d = 1; sum->diag_counts && d < sum->diag_code_count; d++)
		{
			info = kpnp_diag_info_of ((uint32_t)d);
			if (!sum->diag_counts[d] || !info)
				continue;
			snprintf (name, sizeof(name), "%.*s", (int)info->name.n, (const char *)info->name.p);
			Append (text, sizeof(text), &n, " %s=%llu", !strncmp (name, "KPNP_DIAG_", 10) ? name + 10 : name,
				(unsigned long long)sum->diag_counts[d]);
		}
		Svrec_Kpnp (k->number, text);
	}
	Show (text, sizeof(text), ev->u.closed.text.p, ev->u.closed.text.n);
	Logf (k, "closed reason=%llu cause=%u by_peer=%u text=%s", (unsigned long long)ev->u.closed.reason.v,
		ev->u.closed.cause, ev->u.closed.by_peer, text);
}

// ---- the files of a level ----

static qboolean Matches (char (*list)[SK_MATCH], int n, const char *path)
{
	int		i;

	for (i = 0; i < n; i++)
		if (!strcmp (list[i], "*") || strstr (path, list[i]))
			return true;
	return false;
}

static int StoreFind (const byte *hash, unsigned long long size)
{
	int		i;

	for (i = 0; i < SK_STORE; i++)
		if (store[i].used && store[i].size == size && !memcmp (store[i].hash, hash, 32))
			return i;
	return -1;
}

static int StoreAdd (const byte *hash, unsigned long long size)
{
	int		i;

	if (size > 64u * 1024 * 1024)
		return -1;
	for (i = 0; i < SK_STORE; i++)
		if (!store[i].used)
		{
			memset (&store[i], 0, sizeof(store[i]));
			store[i].data = calloc ((size_t)size + 1, 1);
			if (!store[i].data)
				return -1;
			store[i].used = true;
			store[i].size = size;
			memcpy (store[i].hash, hash, 32);
			return i;
		}
	return -1;
}

static void StoreDrop (int slot)
{
	free (store[slot].data);
	memset (&store[slot], 0, sizeof(store[slot]));
}

// gives the library the answers it has not taken, in order; false: it has no room for the next yet
static qboolean SendAnswers (skc_t *k)
{
	const kpnp_file_answer	*a;
	kpnp_result				r;

	for (; k->taken < k->num_answers; k->taken++)
	{
		a = &k->answers[k->taken];
		r = kpnp_client_file_answer (k->client, a);
		if (r == KPNP_E_BUFFER)
			return false;
		if (r == KPNP_E_STATE)		// the level was replaced since the entry was read
			Logf (k, "file answer stale serial=%llu entry=%u", (unsigned long long)a->serial.v, a->entry.v);
		else if (r == KPNP_E_CLOSED)	// the library closed the connection meanwhile (a needed entry lost): its CLOSED follows
			break;
		else if (r != KPNP_OK)
			Logf (k, "fault file answer refused result=%d", (int)r);
	}
	k->num_answers = k->taken = 0;
	return true;
}

// an answer for the library, after those it has not taken yet
static void QueueAnswer (skc_t *k, const kpnp_file_answer *a)
{
	if (k->num_answers == SK_ENTRIES)
	{
		Fault (k, "no room to keep an answer");
		return;
	}
	k->answers[k->num_answers++] = *a;
	SendAnswers (k);
}

// the first entry of the option alter: the server's own file gets one more byte, as a file that changed after the
// manifest was made
static void Alter (skc_t *k, const char *path)
{
	char	name[MAX_OSPATH];
	FILE	*f;

	if (!k->opt.alter[0] || k->altered || !strstr (path, k->opt.alter))
		return;
	k->altered = true;
	Com_sprintf (name, sizeof(name), "%s/%s", FS_Gamedir (), path);
	f = FS_fopen (name, "ab");
	if (!f)
	{
		Fault (k, "alter: the file cannot be opened");
		return;
	}
	fputc ('x', f);
	fclose (f);
	Logf (k, "file altered path=%s", path);
}

// the store slot an entry the options fetch goes into: -1 when the store holds the whole of it already (it is held),
// -2 when there is no room to keep it (the fault is logged)
static int FetchSlot (skc_t *k, const kpnp_client_event *ev, const char *shown)
{
	const byte			*hash = ev->u.file_want.hash.b;
	unsigned long long	size = ev->u.file_want.file_size;
	int					slot = StoreFind (hash, size);

	if (slot >= 0 && store[slot].done)
		return -1;
	if (slot < 0)
		slot = StoreAdd (hash, size);
	if (slot < 0 || ev->u.file_want.entry.v >= SK_ENTRIES)
	{
		Fault (k, "no room to keep a fetch");
		return -2;
	}
	snprintf (store[slot].path, sizeof(store[slot].path), "%s", shown);
	return slot;
}

// bytes as lower-case hex digits, as many as fit out
static void Hex (char *out, size_t size, const byte *b, size_t n)
{
	size_t	i;

	out[0] = 0;
	for (i = 0; i < n && 2 * i + 2 < size; i++)
		snprintf (out + 2 * i, size - 2 * i, "%02x", b[i]);
}

// an entry's lines (the option files): the want line, and the marked line for the level's movement module, the entry
// whose hash is the level's movement identity (a module's SHA-256)
static void WantLines (skc_t *k, const kpnp_client_event *ev, const char *shown)
{
	const byte			*hash = ev->u.file_want.hash.b;
	unsigned long long	flags = ev->u.file_want.flags, size = ev->u.file_want.file_size;
	char				hex[2 * sizeof(ev->u.file_want.hash.b) + 1];

	Logf (k, "file want path=%s serial=%llu entry=%u size=%llu hash=%02x%02x%02x%02x flags=%llu", shown,
		(unsigned long long)ev->u.file_want.serial.v, ev->u.file_want.entry.v, size, hash[0], hash[1], hash[2], hash[3],
		flags);
	if (k->move_idlen != (int)sizeof(ev->u.file_want.hash.b) || memcmp (hash, k->move_id, sizeof(ev->u.file_want.hash.b)))
		return;
	Hex (hex, sizeof(hex), hash, sizeof(ev->u.file_want.hash.b));
	Logf (k, "file marked path=%s size=%llu hash=%s needed=%d in_band=%d flags=%llu", shown, size, hex,
		(flags & KPNP_MANIFEST_NEEDED) != 0, (flags & KPNP_MANIFEST_IN_BAND) != 0, flags);
}

static void WantEvent (skc_t *k, const kpnp_client_event *ev)
{
	unsigned		entry = ev->u.file_want.entry.v;
	const char		*path = ev->u.file_want.path.text, *what = "have";
	char			shown[KPNP_PATH_MAX + 1], from[40];
	kpnp_file_answer	a;
	int				slot;

	if (ev->u.file_want.serial.v != k->level)
		return;
	Show (shown, sizeof(shown), path, ev->u.file_want.path.len);
	from[0] = 0;
	if (k->opt.files)
		WantLines (k, ev, shown);
	Alter (k, shown);
	memset (&a, 0, sizeof(a));
	a.size = sizeof(a);
	a.entry = ev->u.file_want.entry;
	a.serial = ev->u.file_want.serial;
	a.answer = KPNP_FILE_HAVE;
	slot = -1;
	if (Matches (k->opt.skip, k->opt.nskip, shown) || (Matches (k->opt.fetch, k->opt.nfetch, shown)
		&& (slot = FetchSlot (k, ev, shown)) == -2))
	{
		a.answer = KPNP_FILE_SKIP;
		what = "skip";
	}
	else if (slot >= 0)
	{
		a.answer = KPNP_FILE_FETCH;
		a.from = kpnp_file_off_of (store[slot].held);
		what = "fetch";
		snprintf (from, sizeof(from), " from=%llu", store[slot].held);
		k->fetch_of[entry] = (short)(slot + 1);
		k->fetching++;
	}
	if (k->opt.files)
		Logf (k, "file answer path=%s serial=%llu entry=%u %s%s", shown, (unsigned long long)a.serial.v, entry, what,
			from);
	QueueAnswer (k, &a);
}

// the library asks for the bytes held of a part, from offset 0, which it hashes with the rest
static qboolean ResumePump (skc_t *k)
{
	skresume_t		*r = &k->resume;
	kpnp_file_chunk	ck;
	unsigned long long	n;
	kpnp_result		res;

	while (r->on && r->sent < r->from)
	{
		n = r->from - r->sent < SK_PIECE ? r->from - r->sent : SK_PIECE;
		memset (&ck, 0, sizeof(ck));
		ck.size = sizeof(ck);
		ck.entry = kpnp_entry_ix_of (r->entry);
		ck.serial = r->serial;
		ck.offset = kpnp_file_off_of (r->sent);
		ck.data = kpnp_span_of (store[r->slot].data + r->sent, (size_t)n);
		res = kpnp_client_file_bytes (k->client, &ck);
		if (res == KPNP_E_BUFFER)
			return false;
		if (res != KPNP_OK && res != KPNP_E_STATE)
			Logf (k, "fault file bytes refused result=%d", (int)res);
		if (res != KPNP_OK)
		{
			r->on = false;
			break;
		}
		r->sent += n;
	}
	r->on = false;
	return true;
}

static void ResumeEvent (skc_t *k, const kpnp_client_event *ev)
{
	unsigned	entry = ev->u.file_resume.entry.v;
	int			slot = entry < SK_ENTRIES ? k->fetch_of[entry] - 1 : -1;

	if (ev->u.file_resume.serial.v != k->level)
		return;
	if (slot < 0 || ev->u.file_resume.from.v > store[slot].held)
	{
		Fault (k, "resume of a part it does not hold");
		return;
	}
	if (k->opt.files)
		Logf (k, "file resume path=%s serial=%llu entry=%u from=%llu", store[slot].path,
			(unsigned long long)ev->u.file_resume.serial.v, entry, (unsigned long long)ev->u.file_resume.from.v);
	if (k->opt.damage && ev->u.file_resume.from.v)
	{
		store[slot].data[0] ^= 0xff;
		Logf (k, "file damaged path=%s", store[slot].path);
	}
	k->resume.on = true;
	k->resume.entry = entry;
	k->resume.serial = ev->u.file_resume.serial;
	k->resume.sent = 0;
	k->resume.from = ev->u.file_resume.from.v;
	k->resume.slot = slot;
	ResumePump (k);
}

static void Enter (skc_t *k, kpnp_level_serial serial)
{
	kpnp_result	r = kpnp_client_enter (k->client, serial);

	if (r == KPNP_OK)
	{
		k->entered = true;
		Logf (k, "entered serial=%llu", (unsigned long long)serial.v);
	}
	else if (r == KPNP_E_STATE)	// a later LEVEL, read already, replaced the level before it was entered
		Logf (k, "stale ready serial=%llu", (unsigned long long)serial.v);
	else if (r != KPNP_E_CLOSED)	// (closed: the library ended the connection over a needed entry; its CLOSED follows)
		Fault (k, "enter refused");
}

// a fetch is over: the held READY goes when it was the last
static void FetchOver (skc_t *k)
{
	if (k->fetching > 0)
		k->fetching--;
	if (!k->fetching && k->ready_held)
	{
		k->ready_held = false;
		if (!k->closing)
			Enter (k, k->ready_serial);
	}
}

static void DataEvent (skc_t *k, const kpnp_client_event *ev)
{
	unsigned	entry = ev->u.file_data.entry.v;
	int			slot = entry < SK_ENTRIES ? k->fetch_of[entry] - 1 : -1;
	size_t		n = ev->u.file_data.data.n;
	skstore_t	*c;

	if (ev->u.file_data.serial.v != k->level)
		return;
	if (slot < 0)
	{
		Fault (k, "file data of an entry it did not fetch");
		return;
	}
	c = &store[slot];
	if (ev->u.file_data.offset.v != c->held || c->held + n > c->size)
	{
		Logf (k, "fault file data entry=%u offset=%llu held=%llu", entry, (unsigned long long)ev->u.file_data.offset.v,
			c->held);
		return;
	}
	if (k->opt.stop && !k->stopped && c->held + n > k->opt.stop && k->opt.stop < c->size)
		n = c->held < k->opt.stop ? (size_t)(k->opt.stop - c->held) : 0;	// (what a connection lost there holds)
	memcpy (c->data + c->held, ev->u.file_data.data.p, n);
	c->held += n;
	if (k->opt.stop && !k->stopped && c->held >= k->opt.stop && c->held < c->size)
	{
		k->stopped = true;
		Logf (k, "file stop path=%s held=%llu serial=%llu entry=%u", c->path, c->held,
			(unsigned long long)ev->u.file_data.serial.v, entry);
		CloseWith (k, KPNP_CLOSE_FINISHED, "");
	}
}

static void DoneEvent (skc_t *k, const kpnp_client_event *ev)
{
	unsigned	entry = ev->u.file_done.entry.v;
	int			slot = entry < SK_ENTRIES ? k->fetch_of[entry] - 1 : -1;

	if (ev->u.file_done.serial.v != k->level || slot < 0 || store[slot].held != store[slot].size)
		return;		// (a DONE the library read before a stop's close: the bytes past the stop were not kept)
	store[slot].done = true;
	k->fetch_of[entry] = 0;
	if (k->opt.files)
		Logf (k, "file done path=%s bytes=%llu serial=%llu entry=%u", store[slot].path, store[slot].held,
			(unsigned long long)ev->u.file_done.serial.v, entry);
	FetchOver (k);
}

static void FailedEvent (skc_t *k, const kpnp_client_event *ev)
{
	unsigned	entry = ev->u.file_failed.entry.v;
	int			slot = entry < SK_ENTRIES ? k->fetch_of[entry] - 1 : -1;
	char		why[96];

	if (ev->u.file_failed.serial.v != k->level)
		return;
	Show (why, sizeof(why), ev->u.file_failed.why.p, ev->u.file_failed.why.n);
	if (k->opt.files)
		Logf (k, "file failed path=%s why=%s serial=%llu entry=%u", slot >= 0 ? store[slot].path : "-", why,
			(unsigned long long)ev->u.file_failed.serial.v, entry);
	if (slot < 0)
		return;
	StoreDrop (slot);
	k->fetch_of[entry] = 0;
	FetchOver (k);
}

// a level's movement: its identity kept for the marked line, and when it is not the engine's own a line with its name
// and identity (a movement module's SHA-256) in hex
static void MovementLine (skc_t *k, const kpnp_client_event *ev)
{
	char	name[KPNP_NAME_MAX + 1], id[2 * SK_MOVE_ID + 1];

	k->move_idlen = 0;
	Show (name, sizeof(name), ev->u.level.movement.text, ev->u.level.movement.len);
	if (!strcmp (name, MOVELEVEL_PMOVE))
		return;
	k->move_idlen = ev->u.level.move_id.n < SK_MOVE_ID ? (int)ev->u.level.move_id.n : SK_MOVE_ID;
	if (k->move_idlen)
		memcpy (k->move_id, ev->u.level.move_id.p, (size_t)k->move_idlen);
	Hex (id, sizeof(id), ev->u.level.move_id.p, ev->u.level.move_id.n);
	Logf (k, "movement name=%s id=%s", name, id);
}

// LEVEL: what the client kept of the level before goes
static void LevelEvent (skc_t *k, const kpnp_client_event *ev)
{
	char	map[160];

	Show (map, sizeof(map), ev->u.level.map.p, ev->u.level.map.n);
	Logf (k, "level serial=%llu map=%s open=%u", (unsigned long long)ev->u.level.serial.v, map,
		(unsigned)((ev->u.level.flags & KPNP_LEVEL_OPEN) != 0));
	MovementLine (k, ev);
	k->vis = -1;
	if (k->count)
		CountLevel (k);
	k->level = ev->u.level.serial.v;
	memset (k->fetch_of, 0, sizeof(k->fetch_of));
	k->fetching = 0;
	k->ready_held = false;
	k->resume.on = false;
	k->num_answers = k->taken = 0;
	FreeHeld (k);
	memset (k->seen, 0, sizeof(k->seen));
	k->entered = false;
}

// READY: the level is entered, or once its fetches are over (FetchOver)
static void ReadyEvent (skc_t *k, const kpnp_client_event *ev)
{
	Logf (k, "ready serial=%llu", (unsigned long long)ev->u.ready.serial.v);
	if (k->closing)
		return;
	if (!k->fetching)
	{
		Enter (k, ev->u.ready.serial);
		return;
	}
	k->ready_held = true;
	k->ready_serial = ev->u.ready.serial;
	Logf (k, "ready held serial=%llu", (unsigned long long)ev->u.ready.serial.v);
}

// the file events; false for any other kind
static qboolean FileEvent (skc_t *k, const kpnp_client_event *ev)
{
	switch (ev->kind)
	{
	case KPNP_CEV_FILE_WANT:
		WantEvent (k, ev);
		return true;
	case KPNP_CEV_FILE_RESUME:
		ResumeEvent (k, ev);
		return true;
	case KPNP_CEV_FILE_DATA:
		DataEvent (k, ev);
		return true;
	case KPNP_CEV_FILE_DONE:
		DoneEvent (k, ev);
		return true;
	case KPNP_CEV_FILE_FAILED:
		FailedEvent (k, ev);
		return true;
	default:
		return false;
	}
}

static void DiagnosticEvent (skc_t *k, const kpnp_client_event *ev)
{
	const kpnp_diag_info	*info = kpnp_diag_info_of (ev->u.diagnostic.diag);
	char					text[56];

	Show (text, sizeof(text), info ? info->name.p : (const byte *)"?", info ? info->name.n : 1);
	Logf (k, "diag %s", !strncmp (text, "KPNP_DIAG_", 10) ? text + 10 : text);
}

// the extensions active on the connection, a line each (none: no line)
static void ExtLines (skc_t *k, const kpnp_ev_hello *hello)
{
	size_t	i;

	for (i = 0; i < hello->ext_count; i++)
	{
		const kpnp_ext_info	*e = kpnp_strided_at (hello->ext, i);

		Logf (k, "ext name=%s", e->name.text);
	}
}

// takes the library's events: enters each level, and says when the connection is over
static svkpnp_state_t Events (skc_t *k)
{
	kpnp_client_event	ev;
	svkpnp_state_t		state = SVKPNP_LIVE;

	for (;;)
	{
		SendAnswers (k);		// (one the library had no room for: it makes room as its events are taken)
		memset (&ev, 0, sizeof(ev));
		ev.size = sizeof(ev);
		if (kpnp_client_next_event (k->client, &ev) != KPNP_OK)
			return state;
		if (FileEvent (k, &ev))
			continue;
		switch (ev.kind)
		{
		case KPNP_CEV_CONNECTED:
			Logf (k, "connected");
			ExtLines (k, &ev.u.connected);
			break;
		case KPNP_CEV_LEVEL:
			LevelEvent (k, &ev);
			break;
		case KPNP_CEV_CLASS:
			ClassEvent (k, &ev);
			break;
		case KPNP_CEV_TABLE:
			TableEvent (k, &ev);
			break;
		case KPNP_CEV_TABLE_SET:
			TableSetEvent (k, &ev);
			break;
		case KPNP_CEV_READY:
			ReadyEvent (k, &ev);
			break;
		case KPNP_CEV_SNAPSHOT:
			SnapshotEvent (k, &ev);
			break;
		case KPNP_CEV_EVENT:
			EventEvent (k, &ev);
			break;
		case KPNP_CEV_GAME_BYTES:
			if (ev.u.game_bytes.kind == KPNP_GB_LEGACY)
				LegacyEvent (k, ev.u.game_bytes.unit);
			else
				GameDataEvent (k, ev.u.game_bytes.unit);
			break;
		case KPNP_CEV_DIAGNOSTIC:
			DiagnosticEvent (k, &ev);
			break;
		case KPNP_CEV_CLOSED:
			ClosedEvent (k, &ev);
			state = ev.u.closed.reason.v == KPNP_CLOSE_RESTART ? SVKPNP_AGAIN : SVKPNP_ENDED;
			break;
		default:
			break;
		}
	}
}

void Svkpnp_Receive (int number, const byte *data, int len, int now)
{
	kpnp_span	d;

	if (!sk[number].client)
		return;
	d.p = data;
	d.n = (size_t)len;
	kpnp_client_datagram (sk[number].client, d, Time (now));
}

// ---- what it does to what it sends ----

// the first INPUT with a command gets a count above 32 (the protocol's limit): its body is the level, the newest
// snapshot, the newest command and the count, each a varint; the count is changed where it lies when it takes one byte
static qboolean Garble (skc_t *k, byte *body, size_t len)
{
	uint64_t	v;
	size_t		at = 0, used;
	int			i;

	for (i = 0; i < 4; i++)
	{
		if (kpnp_varint_decode (kpnp_span_of (body + at, len - at), &v, &used) != KPNP_OK)
			return false;
		if (i < 3)
			at += used;
	}
	if (used != 1 || !v)
		return false;
	body[at] = 33;
	k->garbled = true;
	Logf (k, "garbled");
	return true;
}

// a datagram about to leave: damaged as the client's options say
static void Tamper (skc_t *k, byte *d, size_t len)
{
	kpnp_frame_iter	it;
	kpnp_msg_view	m;
	size_t			head = d[0] & KPNP_HEADER_ACK ? KPNP_HEADER_WITH_ACK : KPNP_HEADER_MIN;

	if (len < head)
		return;
	if (!k->opt.garble || k->garbled)
		return;
	memset (&it, 0, sizeof(it));
	it.size = sizeof(it);
	if (kpnp_frame_begin (&it, kpnp_span_of (d + head, len - head)) != KPNP_OK)
		return;
	for (;;)
	{
		memset (&m, 0, sizeof(m));
		m.size = sizeof(m);
		if (kpnp_frame_next (&it, &m) != KPNP_OK)
			return;
		if (m.type.v == KPNP_MSG_INPUT && Garble (k, d + (m.body.p - d), m.body.n))
			return;
	}
}

svkpnp_state_t Svkpnp_Frame (int number, int now)
{
	static byte		buf[KPNP_MTU_MAX];
	skc_t			*k = &sk[number];
	kpnp_outgoing	out;
	svkpnp_state_t	state;

	if (!k->client)
		return SVKPNP_ENDED;
	if (!k->started && k->opt.late && (!k->answered || now < k->answered + k->opt.late))
		return SVKPNP_LIVE;		// the option late: not a datagram until late after the answer, so no hello
	k->started = true;
	k->now = now;
	if (k->resume.on)
		ResumePump (k);
	for (;;)
	{
		memset (&out, 0, sizeof(out));
		out.size = sizeof(out);
		out.buf.p = buf;
		out.buf.n = sizeof(buf);
		if (kpnp_client_poll (k->client, Time (now), &out) != KPNP_OK)
			break;
		Tamper (k, buf, out.len);
		Svclient_Send (number, (int)out.len, buf);
	}
	state = Events (k);
	if (state != SVKPNP_LIVE)
		Destroy (k);
	return state;
}

int Svkpnp_NextDue (int number)
{
	uint64_t	wake;

	if (!sk[number].client)
		return INT_MAX;
	if (sk[number].taken < sk[number].num_answers || sk[number].resume.on)
		return sk[number].now + 1;		// the library had no room: ask again
	if (!sk[number].started && sk[number].opt.late)
		return sk[number].answered ? sk[number].answered + sk[number].opt.late : INT_MAX;
	wake = kpnp_client_wake (sk[number].client).v;
	return wake == KPNP_TIME_NEVER || wake / 1000 >= INT_MAX ? INT_MAX : (int)((wake + 999) / 1000);
}

// ---- what the input file asks it to send ----

qboolean Svkpnp_Plays (int number)
{
	return sk[number].client && sk[number].entered && !sk[number].closing && !sk[number].opt.idle;
}

// false: the library has no room now, ask again; any other refusal is logged and the item passed over
static qboolean Sent (skc_t *k, const char *what, kpnp_result r)
{
	if (r == KPNP_E_BUFFER)
		return false;
	if (r != KPNP_OK)
		Logf (k, "fault %s refused result=%d", what, (int)r);
	return true;
}

qboolean Svkpnp_Command (int number, const usercmd_t *cmd, int now)
{
	skc_t		*k = &sk[number];
	kpnp_cmd_num	num;
	kpnp_result	r;

	if (!Svkpnp_Plays (number))
		return false;
	r = kpnp_client_command (k->client, cmd, Time (now), &num);
	if (r == KPNP_OK)
		k->sent = num.v;
	return Sent (k, "command", r);
}

// the sign-on and download commands of protocol 32, which the engine's table of commands ignores from a KPNP client:
// the twelve it lists, and "begin" twice more with a byte 0xFF, before it and in front of its argument; then a chat
// line with that byte inside. No input file holds such a byte, and libkpnp's client sends a command as given; the
// server cuts each at the byte, where protocol 32's reader ends a string
static const char *const signon_commands[] =
{
	"new", "configstrings 0", "baselines 0", "begin", "spawnack", "download maps/x.bsp", "nextdl", "download2",
	"download3", "download4", "download5 maps/x.bsp", "nextdl2", "\xff" "begin 7", "begin\xff" "5", "say xy\xff" "zw"
};

#define	SK_TEN(x)	x x x x x x x x x x

// marks no input file holds: control and 8-bit bytes in the text, a lone quote, 1,000 characters of text, and the
// command in capitals
static const char *const mark_commands[] =
{
	"mark 21 a\x01" "b\x1f" "c\x7f" "d\x80" "e\xe9" "f\xfe" "g", "mark 22 ab\"cd",
	"mark 23 " SK_TEN (SK_TEN ("abcdefghi ")), "MARK 24 capitals"
};

// sends the commands that one console command of an input file stands for (commands no input file can hold), from the
// next unsent one on; what is the word its log line starts with. Returns false if the library has no room: call again
static qboolean Expand (skc_t *k, const char *what, const char *const *commands, int count)
{
	while (k->expand_next < count)
	{
		if (!Sent (k, what, kpnp_client_console (k->client, commands[k->expand_next])))
			return false;
		k->expand_next++;
	}
	Logf (k, "%s sent=%d", what, count);
	k->expand_next = 0;
	return true;
}

qboolean Svkpnp_Console (int number, const char *text)
{
	skc_t	*k = &sk[number];

	if (!Svkpnp_Plays (number))
		return false;
	if (k->opt.signon && !strcmp (text, SK_SIGNON_MARK))
		return Expand (k, "signon", signon_commands, (int)(sizeof(signon_commands) / sizeof(signon_commands[0])));
	if (k->opt.marks && !strcmp (text, SK_MARKS_MARK))
		return Expand (k, "marks", mark_commands, (int)(sizeof(mark_commands) / sizeof(mark_commands[0])));
	return Sent (k, "console command", kpnp_client_console (k->client, text));
}

qboolean Svkpnp_Userinfo (int number, const char *text)
{
	return Svkpnp_Plays (number) && Sent (&sk[number], "user info", kpnp_client_userinfo (sk[number].client, text));
}

void Svkpnp_Close (int number)
{
	if (!sk[number].client)
		return;
	kpnp_client_close (sk[number].client, kpnp_close_reason_of (KPNP_CLOSE_FINISHED), "");
	sk[number].closing = true;
}

void Svkpnp_Shutdown (void)
{
	int		n;

	for (n = 0; n <= SVCLIENT_MAX; n++)
		Destroy (&sk[n]);
	for (n = 0; n < SK_STORE; n++)
		if (store[n].used)
			StoreDrop (n);
	memset (options, 0, sizeof(options));
}
