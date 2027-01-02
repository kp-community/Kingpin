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
// the stub game: a small game library written from game/game.h for the tests (no game's own code). Clients connect,
// take a name and a skin from their userinfo, enter the game, move with the engine's Pmove and chat. On a map the game
// sets a status bar. Without a scene, the map's first inline model (when its entities name one) turns and slides back
// and forth, so every server frame changes something, the status bar's numbers change each frame and the game
// centre-prints every two seconds, so the client draws its HUD. With a scene (tests/README.md, "The client scenes")
// nothing moves by itself: the scene's sv lines say what the game does at which server frame of each map. When the
// server offers its movement extension (game/kp_move.h), a scene can declare a level wide, probe the wide calls and
// ask which movement types the server's module runs; likewise for wide tables (game/kp_tables.h).
// A scene's enttable line looks up the server's entity extension (game/kp_entity.h) for its level. Its dir, eshape,
// touching, sweepent, trigger, partlayout, elayout, lightdef and lightset lines then make the extension's calls, and its
// dirprobe, shapeprobe, capprobe, layoutprobe and lightprobe lines run the probe checklists of the direction, shape,
// capsule, layout and light calls. Its soundext and soundprobe lines look up and call the server's sound extension
// (game/kp_sound.h), and its spawntext line prints the length and hash of the entity text SpawnEntities was given.
// When the server offers a game's HUD elements and stat bindings (game/kp_hud.h), a scene's level can look the
// extension up and probe it.
#include <limits.h>

#include "../../game/q_shared.h"
#include "../../game/game.h"
#include "../../game/kp_object_bounds.h"
#include "../../game/kp_collision.h"
#include "../../game/kp_file.h"
#include "../../game/kp_move.h"
#include "../../game/kp_tables.h"
#include "../../game/kp_entity.h"
#include "../../game/kp_sound.h"
#include "../../game/kp_hud.h"
#include "../host/host.h"

#define TAG_GAME	765		// freed when the game ends
#define TAG_LEVEL	766		// freed at each map
#define MAX_BOUNDS	0x800	// the game's bounds array, as large as the server fills (Kingpin 1.21's size)
#define CENTER_FRAMES	20		// a centre print every 20 server frames
// the numbers of the messages the game writes itself (qcommon/qcommon.h)
#define SVC_MUZZLEFLASH	1
#define SVC_MUZZLEFLASH2	2
#define SVC_MUZZLEFLASH3	3
#define SVC_TEMP_ENTITY	4
#define SVC_LAYOUT		5
#define SVC_INVENTORY	6
#define SVC_PRINT		12
#define SVC_STUFFTEXT	13

// the client's layout commands (client/cl_scrn.c): health and armour, ammunition with its icon (stat 2), cash, a
// string, a scoreboard string, a picture, and a number drawn while stat 14 (the frags) is not 0
static char statusbar[] =
	"hnum anum 2 frags "
	"xv 0 yb -24 string \"gen_rooms\" "
	"xl 8 yt 40 dmstr 999 \"generated\" "
	"xl 8 yt 64 picn /pics/gen_icon.tga "
	"if 14 xr -64 yt 40 num 3 14 endif";

// a client as a game lays it out (game.h): ps and ping, which the engine reads, then the game-feature fields; the server
// writes framerate under GMF_VARIABLE_FPS (and reads pov, team and noents only under bits the stub never sets)
typedef struct
{
	player_state_t		ps;
	int					ping;
	gclient_features_t	features;
} game_client_t;
_Static_assert (offsetof (game_client_t, ping) == offsetof (struct gclient_s, ping), "ping where the engine reads it");
_Static_assert (offsetof (game_client_t, features) == offsetof (struct gclient_s, ping) + sizeof (int),
	"the game-feature fields straight after ping");
// the hash files' trace lines hold the size the game allocates for its clients (gi TagMalloc)
_Static_assert (sizeof(game_client_t) == sizeof(struct gclient_s) + 16,
	"the traces hold the clients' size: gclient_s and 16 bytes");

static game_import_t	gi;
static game_export_t	ge;
// what cmdlog told of each client, and each client's name (not in game_client_t: the engine's trace holds the size the
// game allocates for it)
static struct { short forward, side, up; byte buttons; } cmdlast[64];
static char				names[64][16];
static int				scene_features;	// the scene's `features N` line: the feature bits the game sets in its Init (0: none)
static int				scene_edicts;	// the scene's `edicts N` line: the entity limit the game sets in its first Init (0: MAX_EDICTS)
static int				features;		// the feature bits the game set in g_features (Game_SetFeatures)
static int				cmdlog;			// the scene's `cmdlog 1` line: the moves and impulses of the client's commands are told to it and team chat is marked
static int				guns;			// the scene's `guns 1` line: a client's attack fires a shot (Game_Shoot)
static byte				attacklast[64];	// each client's buttons at its last command, for guns
static edict_t			*edicts;
static game_client_t	*clients;
static int				maxclients;
static int				framenum;
static int				numbounds;		// the blocks gi.GetObjectBounds put in bounds this map
static void				*bounds[MAX_BOUNDS];
static unsigned			spawn_text_length;	// the length of the entity text the level's SpawnEntities was given
static unsigned			spawn_text_hash;	// and its 32-bit FNV-1a hash
static kp_get_extension_t	get_extension;	// the server's lookup, from Game_SetExtensions until Shutdown (NULL: none)
static const kp_entity_draft1_t	*entity_table;	// the server's entity table, from the level's enttable line, or NULL
static edict_t			*mover;
static edict_t			*pm_passent;
static int				ammo_icon;

static game_client_t *Client (edict_t *ent)
{
	return &clients[ent - edicts - 1];
}

static char *Name (edict_t *ent)
{
	return names[(ent - edicts) & 63];
}

// GMF_VARIABLE_FPS: `framerate ENT N`, the frames a second the server sends the client, as it wrote them
static void PrintRate (edict_t *ent)
{
	if (features & GMF_VARIABLE_FPS)
		(gi.dprintf) ("framerate %d %d\n", (int)(ent - edicts), Client (ent)->features.framerate);
}

// where a client starts: the origin and the move type
static void Place (edict_t *ent)
{
	gclient_t	*client = ent->client;

	VectorSet (ent->s.origin, 128, 128, 32);
	client->ps.pmove.pm_type = PM_SPECTATOR;
	client->ps.pmove.origin[0] = 128 * 8;
	client->ps.pmove.origin[1] = 128 * 8;
	client->ps.pmove.origin[2] = 32 * 8;
}

/*
==============================================================================

WIDE MOVEMENT

The wide calls of the movement extension KP_DRAFT_MOVE_1 (game/kp_move.h), when the server offers it. A scene's wide
line asks for the next level to be declared wide, with its bounds; on a wide level the clients move through WidePmove,
each with its wide state kept here, and a wideprobe line runs the wide calls' probe checklist. A classic level takes
the classic path.

==============================================================================
*/

static void Game_LogCommand (edict_t *ent, usercmd_t *ucmd);

static const kp_move_draft1_t		*move_table;		// the server's movement table, or NULL
static kp_move_wide_level_t			wide_bounds;		// the wide line's bounds
static qboolean						wide_pending;		// a wide line asked for the next level
static qboolean						level_wide;			// WideDeclareLevel answered OK for this level
static kp_move_wide_state_t			wide_state[MAX_CLIENTS];	// each client's, on a wide level

static int Wide_Slot (edict_t *ent)
{
	return (int)(ent - edicts) - 1;
}

// a trace record of the extension from the game's trace
static void Wide_Record (const trace_t *tr, kp_move_wide_trace_t *out)
{
	int		i;

	out->allsolid = tr->allsolid ? 1 : 0;
	out->startsolid = tr->startsolid ? 1 : 0;
	out->fraction = tr->fraction;
	for (i = 0; i < 3; i++)
	{
		out->endpos[i] = tr->endpos[i];
		out->normal[i] = tr->plane.normal[i];
	}
	out->dist = tr->plane.dist;
	out->surface_flags = tr->surface ? tr->surface->flags : 0;
	out->contents = tr->contents;
	out->entity = tr->ent ? (int32_t)(tr->ent - edicts) : KP_MOVE_WIDE_NO_ENTITY;
}

// the world's callbacks: the game's trace (as Game_PmTrace, the moving client being user) and its point contents
static void KP_EXT_CALL Wide_Trace (void *user, const float start[3], const float mins[3], const float maxs[3],
	const float end[3], kp_move_wide_trace_t *out)
{
	trace_t	tr = gi.trace ((float *)start, (float *)mins, (float *)maxs, (float *)end, (edict_t *)user, MASK_PLAYERSOLID);

	Wide_Record (&tr, out);
}

static int32_t KP_EXT_CALL Wide_Contents (void *user, const float point[3])
{
	return gi.pointcontents ((float *)point);
}

// the fields of the player state a wide library keeps in ps.pmove, into its wide state and back
static void Wide_FromPs (kp_move_wide_state_t *w, const pmove_state_t *ps)
{
	int		i;

	w->pm_type = ps->pm_type;
	w->pm_flags = ps->pm_flags;
	w->pm_time = ps->pm_time;
	w->gravity = ps->gravity;
	w->runscale = ps->runscale;
	for (i = 0; i < 3; i++)
		w->delta_angles[i] = ps->delta_angles[i];
}

static void Wide_ToPs (const kp_move_wide_state_t *w, pmove_state_t *ps)
{
	int		i;

	ps->pm_type = (pmtype_t)w->pm_type;
	ps->pm_flags = w->pm_flags;
	ps->pm_time = w->pm_time;
	ps->gravity = w->gravity;
	for (i = 0; i < 3; i++)
		ps->delta_angles[i] = w->delta_angles[i];
}

// a move's input: the client's wide state with the fields ps.pmove keeps, and the command
static void Wide_Input (edict_t *ent, const usercmd_t *ucmd, kp_move_wide_pmove_t *pm)
{
	int		i;

	memset (pm, 0, sizeof(*pm));
	pm->s = wide_state[Wide_Slot (ent)];
	Wide_FromPs (&pm->s, &ent->client->ps.pmove);
	if (!ucmd)
		return;
	for (i = 0; i < 3; i++)
		pm->cmd.angles[i] = ucmd->angles[i];
	pm->cmd.forwardmove = ucmd->forwardmove;
	pm->cmd.sidemove = ucmd->sidemove;
	pm->cmd.upmove = ucmd->upmove;
	pm->cmd.msec = ucmd->msec;
	pm->cmd.buttons = ucmd->buttons;
	pm->cmd.impulse = ucmd->impulse;
	pm->cmd.lightlevel = ucmd->lightlevel;
}

// the client's wide position, given to the server: `wide setpos SLOT STATUS`
static void Wide_SetPos (edict_t *ent)
{
	int		slot = Wide_Slot (ent);

	(gi.dprintf) ("wide setpos %d %d\n", slot, (int)move_table->WideSetPos (slot, &wide_state[slot].pos));
}

// a client enters a wide level: its wide state from its player state
static void Wide_Begin (edict_t *ent)
{
	kp_move_wide_state_t	*w = &wide_state[Wide_Slot (ent)];
	pmove_state_t			*ps = &ent->client->ps.pmove;
	int						i;

	memset (w, 0, sizeof(*w));
	Wide_FromPs (w, ps);
	for (i = 0; i < 3; i++)
	{
		w->pos.origin[i] = ps->origin[i];
		w->pos.velocity[i] = ps->velocity[i];
	}
	Wide_SetPos (ent);
}

// the game put a client at its origin (teleport, ps origin): standing still there
static void Wide_Place (edict_t *ent)
{
	kp_move_wide_state_t	*w = &wide_state[Wide_Slot (ent)];
	int						i;

	for (i = 0; i < 3; i++)
	{
		w->pos.origin[i] = (int32_t)(ent->s.origin[i] * 8);
		w->pos.velocity[i] = 0;
	}
	Wide_SetPos (ent);
}

// a client's command on a wide level, as Game_ClientThink's classic move; a move the extension refuses leaves the
// player where it was
static void Wide_Think (edict_t *ent, usercmd_t *ucmd)
{
	gclient_t				*client = ent->client;
	kp_move_wide_pmove_t	pm;
	kp_move_wide_world_t	move_world = { ent, Wide_Trace, Wide_Contents };
	int						i, status;

	Wide_Input (ent, ucmd, &pm);
	status = move_table->WidePmove (Wide_Slot (ent), &pm, &move_world);
	if (cmdlog)
		Game_LogCommand (ent, ucmd);
	if (status != KP_MOVE_OK)
		return;
	wide_state[Wide_Slot (ent)] = pm.s;
	Wide_ToPs (&pm.s, &client->ps.pmove);		// the client predicts from them
	for (i = 0; i < 3; i++)
	{
		ent->s.origin[i] = pm.s.pos.origin[i] * 0.125f;
		client->ps.viewangles[i] = pm.viewangles[i];
	}
	client->ps.viewoffset[2] = pm.viewheight;
	gi.linkentity (ent);
}

// the wide line's declaration, at the end of SpawnEntities: a declaration with mins equal to maxs and one with a bound
// out of range first, then the line's; `wide declare EQUAL RANGE STATUS`, the three answers
static void Wide_Declare (void)
{
	kp_move_wide_level_t	bad;
	int						equal, range, status;

	if (!wide_pending)
		return;
	wide_pending = false;
	if (!KP_MOVE_HAS (move_table, WidePmove))
	{
		(gi.dprintf) ("wide declare: no table\n");
		return;
	}
	bad = wide_bounds;
	bad.maxs[0] = bad.mins[0];
	equal = move_table->WideDeclareLevel (&bad);
	bad = wide_bounds;
	bad.maxs[0] = KP_MOVE_WIDE_BOUND + 1;
	range = move_table->WideDeclareLevel (&bad);
	status = move_table->WideDeclareLevel (&wide_bounds);
	level_wide = status == KP_MOVE_OK;
	(gi.dprintf) ("wide declare %d %d %d\n", equal, range, status);
}

// ---- the probe (wideprobe): `wideprobe CHECK STATUS ok`, or FAIL when the status is not the one the rules give ----

static int						probe_inner;		// what a WidePmove called from inside a Trace answered
static kp_move_wide_pmove_t		probe_inner_pm;
static kp_move_wide_world_t		probe_world;

static void Probe_Line (const char *check, int status, int expect)
{
	(gi.dprintf) ("wideprobe %s %d %s\n", check, status, status == expect ? "ok" : "FAIL");
}

// a Trace that names an entity the server has not got
static void KP_EXT_CALL Probe_FarTrace (void *user, const float start[3], const float mins[3], const float maxs[3],
	const float end[3], kp_move_wide_trace_t *out)
{
	Wide_Trace (user, start, mins, maxs, end, out);
	out->entity = 5000;
}

// a Trace that calls WidePmove, once
static void KP_EXT_CALL Probe_InsideTrace (void *user, const float start[3], const float mins[3], const float maxs[3],
	const float end[3], kp_move_wide_trace_t *out)
{
	if (probe_inner < 0)
		probe_inner = move_table->WidePmove (-1, &probe_inner_pm, &probe_world);
	Wide_Trace (user, start, mins, maxs, end, out);
}

// the checks of a wide level's WideSetPos (the probe's client is ent, slot slot)
static void Probe_SetPos (edict_t *ent, int slot)
{
	kp_move_wide_pos_t	pos;
	int					empty;

	memset (&pos, 0, sizeof(pos));
	Probe_Line ("setpos_minus1", move_table->WideSetPos (-1, &pos), KP_MOVE_BAD_CLIENT);
	Probe_Line ("setpos_maxclients", move_table->WideSetPos (maxclients, &pos), KP_MOVE_BAD_CLIENT);
	for (empty = 0; empty < maxclients && edicts[empty + 1].inuse; empty++)
		;
	if (empty < maxclients)
		Probe_Line ("setpos_empty", move_table->WideSetPos (empty, &pos), KP_MOVE_BAD_CLIENT);
	else
		(gi.dprintf) ("wideprobe setpos_empty skipped\n");
	Probe_Line ("setpos_null", move_table->WideSetPos (slot, NULL), KP_MOVE_BAD_VALUE);
	pos.origin[0] = 0x7fffffff;		// past any bound a level can declare
	Probe_Line ("setpos_outside", move_table->WideSetPos (slot, &pos), KP_MOVE_OK);
	Wide_SetPos (ent);				// its own position again
}

// the checks of a wide level's WidePmove
static void Probe_Pmove (edict_t *ent, int slot)
{
	kp_move_wide_world_t	move_world = { ent, Wide_Trace, Wide_Contents }, bad;
	kp_move_wide_pmove_t	pm;
	int						status;

	Wide_Input (ent, NULL, &pm);
	Probe_Line ("pmove_null_pm", move_table->WidePmove (-1, NULL, &move_world), KP_MOVE_BAD_VALUE);
	Probe_Line ("pmove_null_world", move_table->WidePmove (-1, &pm, NULL), KP_MOVE_BAD_VALUE);
	bad = move_world;
	bad.Trace = NULL;
	Probe_Line ("pmove_null_trace", move_table->WidePmove (-1, &pm, &bad), KP_MOVE_BAD_VALUE);
	bad = move_world;
	bad.PointContents = NULL;
	Probe_Line ("pmove_null_contents", move_table->WidePmove (-1, &pm, &bad), KP_MOVE_BAD_VALUE);
	pm.s.pm_type = PM_FREEZE + 1;
	Probe_Line ("pmove_pm_type", move_table->WidePmove (-1, &pm, &move_world), KP_MOVE_BAD_VALUE);
	Wide_Input (ent, NULL, &pm);
	pm.s.pm_type = PM_NORMAL;		// a move that traces, whatever the player's own type
	bad = move_world;
	bad.Trace = Probe_FarTrace;
	Probe_Line ("pmove_entity", move_table->WidePmove (-1, &pm, &bad), KP_MOVE_BAD_VALUE);
	Wide_Input (ent, NULL, &pm);
	pm.s.pm_type = PM_NORMAL;
	probe_inner_pm = pm;
	probe_world = move_world;
	probe_inner = -1;
	bad.Trace = Probe_InsideTrace;
	status = move_table->WidePmove (-1, &pm, &bad);
	Probe_Line ("pmove_inside", probe_inner, KP_MOVE_BAD_TIME);
	Probe_Line ("pmove_outside", status, KP_MOVE_OK);
	Wide_Input (ent, NULL, &pm);
	Probe_Line ("pmove_minus1", move_table->WidePmove (-1, &pm, &move_world), KP_MOVE_OK);
	Wide_Input (ent, NULL, &pm);
	status = move_table->WidePmove (slot, &pm, &move_world);
	Probe_Line ("pmove_slot", status, KP_MOVE_OK);
	if (status == KP_MOVE_OK)
		wide_state[slot] = pm.s;	// the slot's position is the move's
}

// wideprobe: calls the wide calls with what each refuses and prints every status, from a server frame, for the scene's
// player ent
static void Wide_Probe (edict_t *ent)
{
	kp_move_wide_world_t	move_world = { ent, Wide_Trace, Wide_Contents };
	kp_move_wide_pmove_t	pm;
	int						slot = Wide_Slot (ent);

	if (!KP_MOVE_HAS (move_table, WidePmove))
	{
		(gi.dprintf) ("wideprobe: no table\n");
		return;
	}
	Probe_Line ("declare_time", move_table->WideDeclareLevel (&wide_bounds), KP_MOVE_BAD_TIME);
	if (!level_wide)
	{
		Wide_Input (ent, NULL, &pm);
		Probe_Line ("setpos_classic", move_table->WideSetPos (slot, &wide_state[slot].pos), KP_MOVE_NOT_WIDE);
		Probe_Line ("pmove_classic", move_table->WidePmove (slot, &pm, &move_world), KP_MOVE_NOT_WIDE);
		return;
	}
	Probe_SetPos (ent, slot);
	Probe_Pmove (ent, slot);
}

/*
==============================================================================

THE SCENE

A scene is a text file the host hands over (Host_Scene). The game reads its sv lines, "sv <frame> <verb> <args>", and
runs each at that server frame of the map (frame 0: as the map is spawned, before any client is in, so what it spawns
is in the baselines). The frames of a map's lines go up; "changemap" or "load" ends the map, and the lines after it
belong to the next. Strings with spaces are quoted; in them \n is a new line and \" a double quote. What a line asks
for is checked: a wrong line ends the map with a game error that names it.

==============================================================================
*/

typedef struct
{
	vec3_t	move, turn;		// added to the origin and the angles each frame
	int		frames;			// frames left
} glide_t;

typedef struct
{
	char	*text;
	int		number;			// its line number in the file
} scene_line_t;

static scene_line_t	*scene_lines;
static char		*scene_cut, **scene_argv;	// a copy of a line that Scene_Split cuts, and its words (Scene_Load sizes them)
static int		scene_count, scene_next, scene_line;	// the lines, the next to run, the one running (for errors)
static qboolean	scene_on;			// a scene is played (it may have no sv lines)
static qboolean	scene_halted;		// a changemap or load ran: nothing more until the next map
static int		scene_player = 1;	// the client the player verbs address (player)
static char		scene_beginstuff[1024];	// text stuffed to each client that enters the game (beginstuff; "": none)
static glide_t	glides[MAX_EDICTS];
static short	inventory[MAX_ITEMS];

static void Scene_Error (const char *what, const char *arg)
{
	gi.error ("scene line %d: %s %s", scene_line, what, arg);
}

// splits a line into words; a quoted string is one word, without its quotes. A line of n characters has at most n / 2 + 1
// words (a word and the blank after it, or a quoted empty word, take two)
static int Scene_Split (char *s, char **argv)
{
	int		argc = 0;
	char	*d;

	for (;;)
	{
		while (*s == ' ' || *s == '\t')
			s++;
		if (!*s || *s == '#')
			return argc;
		if (*s != '"')
		{
			argv[argc++] = s;
			while (*s && *s != ' ' && *s != '\t')
				s++;
			if (*s)
				*s++ = 0;
			continue;
		}
		argv[argc++] = d = ++s;
		for (; *s && *s != '"'; d++)
		{
			if (s[0] == '\\' && (s[1] == 'n' || s[1] == '"'))
			{
				*d = s[1] == 'n' ? '\n' : '"';
				s += 2;
			}
			else
				*d = *s++;
		}
		if (!*s)
			Scene_Error ("no closing quote in", argv[argc - 1]);
		s++;
		*d = 0;
	}
}

static int Scene_Int (const char *s, int lo, int hi)
{
	char	*end;
	long	v = strtol (s, &end, 10);

	if (end == s || *end || v < lo || v > hi)
	{
		Scene_Error ("number out of range:", s);
		return lo;
	}
	return (int)v;
}

// a value of the flags in mask
static int Scene_Flags (const char *s, int mask)
{
	int		v = Scene_Int (s, 0, mask);

	if (v & ~mask)
		Scene_Error ("a flag a scene does not set:", s);
	return v;
}

static float Scene_Float (const char *s)
{
	char	*end;
	float	v = strtof (s, &end);

	if (end == s || *end || v < -65536 || v > 65536)
		Scene_Error ("not a value:", s);
	return v;
}

static void Scene_Vector (char **argv, vec3_t v)
{
	int		i;

	for (i = 0; i < 3; i++)
		v[i] = Scene_Float (argv[i]);
}

// the number of words a verb takes after the verb itself
static void Scene_Need (int argc, int words, const char *verb)
{
	if (argc != words + 3)
		Scene_Error ("not the number of words for", verb);
}

// whether a verb ends its map, so that the lines after it are the next map's, from its frame 0
static qboolean Scene_EndsMap (const char *verb)
{
	return !strcmp (verb, "changemap") || !strcmp (verb, "load");
}

// an entity a scene may change: the mover, or one after it
static edict_t *Scene_Entity (const char *s)
{
	edict_t	*ent = &edicts[Scene_Int (s, maxclients + 1, ge.max_edicts - 1)];

	ent->s.number = (int)(ent - edicts);
	if (ent->s.number >= ge.num_edicts)
		ge.num_edicts = ent->s.number + 1;
	return ent;
}

// the client a scene's ps, print and layout lines are for: the first unless player says another, once it is in the
// game
static edict_t *Scene_Player (const char *verb)
{
	if (!edicts[scene_player].inuse)
		Scene_Error ("the client is not in the game for", verb);
	return &edicts[scene_player];
}

// an entity that is in use, a client or not
static edict_t *Scene_Any (const char *s)
{
	edict_t	*ent = &edicts[Scene_Int (s, 1, ge.num_edicts - 1)];

	if (!ent->inuse)
		Scene_Error ("the entity is not in use:", s);
	return ent;
}

// a client that is in the game, by its slot
static edict_t *Scene_Slot (const char *s)
{
	edict_t	*ent = &edicts[Scene_Int (s, 1, maxclients)];

	if (!ent->inuse)
		Scene_Error ("the client is not in the game:", s);
	return ent;
}

static int Scene_Model (const char *name)
{
	if (!name[0] || name[0] == '*' || strlen (name) >= MAX_QPATH)
		Scene_Error ("not a model name:", name);
	return gi.modelindex ((char *)name);
}

// an entity's model part: its index, model and skin (every object's), from argv[0] to argv[2]; num_parts reaches it
static void Scene_Part (entity_state_t *s, char **argv)
{
	int		i = Scene_Int (argv[0], 0, MAX_MODEL_PARTS - 1);

	s->model_parts[i].modelindex = Scene_Model (argv[1]);
	memset (s->model_parts[i].skinnum, Scene_Int (argv[2], 0, 255), sizeof(s->model_parts[i].skinnum));
	if (s->num_parts < i + 1)
		s->num_parts = i + 1;
}

static int Scene_Sound (const char *name)
{
	if (!name[0] || strlen (name) >= MAX_QPATH)
		Scene_Error ("not a sound name:", name);
	return gi.soundindex ((char *)name);
}

// a number from lo to hi
static float Scene_Range (const char *s, float lo, float hi)
{
	float	v = Scene_Float (s);

	if (v < lo || v > hi)
		Scene_Error ("number out of range:", s);
	return v;
}

// the configstrings a scene may set, by name and number: the level's name, the fog, the sky, the status bar, the
// light styles, the sounds and the general strings
static const struct
{
	const char	*name;
	int			first, count;
} scene_cs[] =
{
	{ "name", CS_NAME, 1 },
	{ "density", CS_DENSITY, 1 },
	{ "fogval", CS_FOGVAL, 1 },
	{ "density2", CS_DENSITY2, 1 },
	{ "fogval2", CS_FOGVAL2, 1 },
	{ "sky", CS_SKY, 1 },
	{ "statusbar", CS_STATUSBAR, CS_AIRACCEL - CS_STATUSBAR },
	{ "light", CS_LIGHTS, MAX_LIGHTSTYLES },
	{ "sound", CS_SOUNDS, MAX_SOUNDS },
	{ "lightflare", CS_LIGHTFLARES, MAX_LIGHTFLARES },
	{ "junior", CS_JUNIORS, MAX_JUNIOR_STRINGS },
	{ "general", CS_GENERAL, MAX_GENERAL }
};

// the status bar's own slot runs on through the later ones: the longest string the server sets there is its
// SV_MAX_CONFIGSTRING (server/server.h), below the room of the slots up to CS_AIRACCEL
#define SCENE_STATUSBAR_MAX	1357

static void Scene_Configstring (int argc, char **argv)
{
	int		i, index;
	size_t	longest;

	Scene_Need (argc, 3, "cs");
	for (i = 0; i < (int)(sizeof(scene_cs) / sizeof(scene_cs[0])); i++)
	{
		if (strcmp (argv[3], scene_cs[i].name))
			continue;
		index = scene_cs[i].first + Scene_Int (argv[4], 0, scene_cs[i].count - 1);
		longest = index == CS_STATUSBAR ? SCENE_STATUSBAR_MAX : MAX_QPATH - 1;
		if (strlen (argv[5]) > longest)
			Scene_Error ("too long for a configstring:", argv[5]);
		gi.configstring (index, argv[5]);
		return;
	}
	Scene_Error ("not a configstring a scene sets:", argv[3]);
}

// the vector a set line names: the origin, the old origin (for that frame: the next starts from the origin again) or
// the angles; NULL for another field
static float *Scene_VectorField (entity_state_t *s, const char *field)
{
	if (!strcmp (field, "origin"))
		return s->origin;
	if (!strcmp (field, "old_origin"))
		return s->old_origin;
	return strcmp (field, "angles") ? NULL : s->angles;
}

static void Scene_Set (int argc, char **argv)
{
	edict_t			*ent;
	entity_state_t	*s;
	const char		*field;
	float			*v;

	if (argc < 5)
		Scene_Error ("too few words for", "set");
	ent = Scene_Entity (argv[3]);
	s = &ent->s;
	field = argv[4];
	if ((v = Scene_VectorField (s, field)) && argc == 8)
		Scene_Vector (argv + 5, v);
	else if (!strcmp (field, "model") && argc == 6)
		s->modelindex = strcmp (argv[5], "255") ? Scene_Model (argv[5]) : 255;	// 255: drawn as a custom player
	else if (!strcmp (field, "frame") && argc == 6)
		s->frame = Scene_Int (argv[5], 0, 255);
	else if (!strcmp (field, "skin") && argc == 6)
		s->skinnum = Scene_Int (argv[5], 0, 255);
	else if (!strcmp (field, "effects") && argc == 6)
		s->effects = Scene_Flags (argv[5], EF_ROTATE | EF_POWERSCREEN | EF_COLOR_SHELL | EF_ANIM01 | EF_ANIM23
			| EF_ANIM_ALL | EF_ANIM_ALLFAST);
	else if (!strcmp (field, "renderfx") && argc == 6)
		s->renderfx = Scene_Flags (argv[5], RF_MINLIGHT | RF_FULLBRIGHT | RF_TRANSLUCENT | RF_BEAM | RF_GLOW | RF_SHELL_RED
			| RF_SHELL_GREEN | RF_SHELL_BLUE);
	else if (!strcmp (field, "renderfx2") && argc == 6)
		s->renderfx2 = Scene_Flags (argv[5], RF2_FLAMESHOOTER | RF2_PASSLIGHT | RF2_FLAMETHROWER | RF2_MONEYBAG);
	else if (!strcmp (field, "alpha") && argc == 6)
		s->alpha = Scene_Float (argv[5]);
	else if (!strcmp (field, "scale") && argc == 6)
		s->scale = Scene_Float (argv[5]);
	else if (!strcmp (field, "sound") && argc == 6)
		s->sound = Scene_Sound (argv[5]);
	else if (!strcmp (field, "part") && argc == 8)
		Scene_Part (s, argv + 5);
	else if (!strcmp (field, "lighting") && argc <= 5 + MAX_MODEL_DIR_LIGHTS)
	{
		int		i;

		s->model_lighting.num_dir_lights = argc - 5;
		for (i = 0; i < argc - 5; i++)
			s->model_lighting.light_indexes[i] = Scene_Int (argv[5 + i], 0, 1022);
	}
	else
		Scene_Error ("not a field set takes, or not its number of values:", field);
	gi.linkentity (ent);
}

// puts a client at the origin of three words
static void Scene_Origin (edict_t *ent, char **argv)
{
	int		i;

	Scene_Vector (argv, ent->s.origin);
	for (i = 0; i < 3; i++)
		ent->client->ps.pmove.origin[i] = (short)(ent->s.origin[i] * 8);
	if (level_wide)
		Wide_Place (ent);
	gi.linkentity (ent);
}

// a movement type: normal, spectator, freeze, or its number from 0 to 255 (from 16 on, a movement module's own)
static pmtype_t Scene_PmType (const char *s)
{
	if (!strcmp (s, "normal"))
		return PM_NORMAL;
	if (!strcmp (s, "spectator"))
		return PM_SPECTATOR;
	if (!strcmp (s, "freeze"))
		return PM_FREEZE;
	return (pmtype_t)Scene_Int (s, 0, 255);
}

static void Scene_Ps (int argc, char **argv)
{
	edict_t			*ent;
	player_state_t	*ps;
	const char		*field;
	int				i;

	if (argc < 5)
		Scene_Error ("too few words for", "ps");
	ent = Scene_Player ("ps");
	ps = &ent->client->ps;
	field = argv[3];
	if (!strcmp (field, "origin") && argc == 7)
		Scene_Origin (ent, argv + 4);
	else if (!strcmp (field, "pm_type") && argc == 5)
		ps->pmove.pm_type = Scene_PmType (argv[4]);
	else if (!strcmp (field, "pm_flags") && argc == 5)
		ps->pmove.pm_flags = (byte)Scene_Flags (argv[4], PMF_CHASECAM | PMF_NO_PREDICTION);
	else if (!strcmp (field, "gravity") && argc == 5)
		ps->pmove.gravity = (short)Scene_Int (argv[4], 0, 2000);
	else if (!strcmp (field, "fov") && argc == 5)
		ps->fov = Scene_Float (argv[4]);
	else if (!strcmp (field, "kick") && argc == 7)
		Scene_Vector (argv + 4, ps->kick_angles);
	else if (!strcmp (field, "gunoffset") && argc == 7)
		Scene_Vector (argv + 4, ps->gunoffset);
	else if (!strcmp (field, "gunangles") && argc == 7)
		Scene_Vector (argv + 4, ps->gunangles);
	else if (!strcmp (field, "gun") && argc == 5)
		ps->gunindex = argv[4][0] ? Scene_Model (argv[4]) : 0;
	else if (!strcmp (field, "gunframe") && argc == 5)
		ps->gunframe = Scene_Int (argv[4], 0, 255);
	else if (!strcmp (field, "part") && argc == 6)
		ps->model_parts[Scene_Int (argv[4], 0, MAX_MODEL_PARTS - 1)].modelindex = argv[5][0] ? Scene_Model (argv[5]) : 0;
	else if (!strcmp (field, "entpart") && argc == 7)
		Scene_Part (&ent->s, argv + 4);	// a model part of the player's entity, as set's part
	else if (!strcmp (field, "blend") && argc == 8)
	{
		for (i = 0; i < 4; i++)
			ps->blend[i] = Scene_Float (argv[4 + i]);
	}
	else if (!strcmp (field, "rdflags") && argc == 5)
		ps->rdflags = Scene_Flags (argv[4], RDF_UNDERWATER);
	else if (!strcmp (field, "stat") && argc == 6)
		ps->stats[Scene_Int (argv[4], 0, MAX_STATS - 1)] = (short)Scene_Int (argv[5], -32768, 32767);
	else
		Scene_Error ("not a field ps takes, or not its values:", field);
}

/*
==============================================================================

WIDE TABLES

The extension KP_DRAFT_TABLES_1 (game/kp_tables.h), when the server offers it. A scene's frame-0 line `tables M S
I` makes the game declare tables of M models, S sounds and I images for the map it belongs to, at the start of that map's
SpawnEntities (before the game registers a name), after the declarations the extension refuses; `register` then names
generated models, sounds and pictures, and a tablesprobe line runs the extension's probe checklist. A level without a
tables line declares nothing.

==============================================================================
*/

#define TABLES_MANY_MODELS	600		// models/gen/many/c000.md2 on
#define TABLES_MANY_SOUNDS	500		// sound/gen/many/w000.wav on
#define TABLES_MANY_IMAGES	900		// pics/gen/many/p000.tga on

static const kp_tables_draft1_t	*wtab;				// the server's table, or NULL
static int					tables_size[3];		// the tables line's models, sounds and images
static qboolean				tables_asked;		// the level's lines ask for wide tables
static qboolean				tables_pending;		// a tables line of a later frame asked for them for the next level
static qboolean				level_tables;		// SizesDeclare answered OK for this level

// prints `tablesprobe CHECK STATUS ok`, or FAIL in place of ok when the check did not answer as the extension's rules say
static void Tables_Result (const char *check, int status, qboolean ok)
{
	(gi.dprintf) ("tablesprobe %s %d %s\n", check, status, ok ? "ok" : "FAIL");
}

// the same for a check whose status must be expect
static void Tables_Line (const char *check, int status, int expect)
{
	Tables_Result (check, status, status == expect);
}

// the same for a check that also reads a value
static void Tables_ValueLine (const char *check, int status, int expect, const char *got, const char *want)
{
	Tables_Result (check, status, status == expect && !strcmp (got, want));
}

// the declarations the extension refuses, from the start of SpawnEntities: a sound table below its classic size, a model
// table one below what the map's brush models take, and a sum one past the bound
static void Tables_Refused (const int size[3])
{
	kp_tables_info_t		info;
	int						need = KP_TABLES_CLASSIC_MODELS;

	Tables_Line ("declare_low", wtab->SizesDeclare (size[0], KP_TABLES_CLASSIC_SOUNDS - 1, size[2]),
		KP_TABLES_BAD_VALUE);
	if (wtab->SizesGet (&info) == KP_TABLES_OK && info.brush_models + 3 > need)
		need = info.brush_models + 3;
	Tables_Line ("declare_brush", wtab->SizesDeclare (need - 1, size[1], size[2]), KP_TABLES_BAD_VALUE);
	Tables_Line ("declare_big", wtab->SizesDeclare (20000, 12000, KP_TABLES_MAX_ENTRIES - 1952 - 2 * 20000 - 12000 + 1),
		KP_TABLES_BAD_VALUE);
}

// declares size[0] models, size[1] sounds and size[2] images and prints `WHAT STATUS M S I` (`WHAT: no table` without
// the table). The declarations the extension refuses run before it, and a second with fewer models after it is accepted
static void Tables_DeclareSizes (const char *what, const int size[3])
{
	int		status;

	if (!wtab)
	{
		(gi.dprintf) ("%s: no table\n", what);
		return;
	}
	Tables_Refused (size);
	status = wtab->SizesDeclare (size[0], size[1], size[2]);
	(gi.dprintf) ("%s %d %d %d %d\n", what, status, size[0], size[1], size[2]);
	if (status != KP_TABLES_OK)
		return;		// (after a refusal a second call is refused the same way)
	level_tables = true;
	Tables_Line ("declare_shrink", wtab->SizesDeclare (size[0] - 1, size[1], size[2]), KP_TABLES_BAD_VALUE);
}

// the level's declaration, from its tables line (`tables declare STATUS M S I`)
static void Tables_Declare (void)
{
	if (tables_asked)
		Tables_DeclareSizes ("tables declare", tables_size);
}

// tables M S I. A frame-0 line was used when its map spawned (Tables_Ask) and does nothing here; a line of a later frame
// is the declaration of the next level that spawns with no tables line of its own, such as the one a load spawns
static void Scene_Tables (int argc, char **argv)
{
	Scene_Need (argc, 3, argv[2]);
	if (!atoi (argv[1]))
		return;
	tables_size[0] = Scene_Int (argv[3], 1, 1000000);
	tables_size[1] = Scene_Int (argv[4], 1, 1000000);
	tables_size[2] = Scene_Int (argv[5], 1, 1000000);
	tables_pending = true;
}

// `declaretables M S I`, a frame-0 line: declares the level's tables where the line stands, after the frame-0 lines
// above it have run, and prints `declaretables STATUS M S I`
static void Scene_DeclareTables (int argc, char **argv)
{
	int		size[3];

	Scene_Need (argc, 3, argv[2]);
	size[0] = Scene_Int (argv[3], 1, 1000000);
	size[1] = Scene_Int (argv[4], 1, 1000000);
	size[2] = Scene_Int (argv[5], 1, 1000000);
	Tables_DeclareSizes ("declaretables", size);
}

// true, with the sizes in tables_size, when the map about to spawn has a frame-0 tables line: looks from the next line to
// run up to the next changemap or load, or the first line of a later frame
static qboolean Tables_Ask (void)
{
	int		n, argc;

	for (n = scene_next; n < scene_count; n++)
	{
		strcpy (scene_cut, scene_lines[n].text);
		argc = Scene_Split (scene_cut, scene_argv);
		if (atoi (scene_argv[1]) > 0 || Scene_EndsMap (scene_argv[2]))
			return false;
		if (strcmp (scene_argv[2], "tables"))
			continue;
		scene_line = scene_lines[n].number;
		Scene_Need (argc, 3, "tables");
		tables_size[0] = Scene_Int (scene_argv[3], 1, 1000000);
		tables_size[1] = Scene_Int (scene_argv[4], 1, 1000000);
		tables_size[2] = Scene_Int (scene_argv[5], 1, 1000000);
		return true;
	}
	return false;
}

// the checks of a level with wide tables
static void Tables_ProbeWide (void)
{
	kp_tables_info_t		info;
	char					out[KP_TABLES_VALUE_BYTES], own[KP_TABLES_VALUE_BYTES], small[3];
	char					value[KP_TABLES_VALUE_BYTES + 1];
	int						status;

	Tables_Line ("get_null", wtab->SizesGet (NULL), KP_TABLES_BAD_VALUE);
	status = wtab->SizesGet (&info);
	(gi.dprintf) ("tablesprobe get_ok %d %s sizes=%d,%d,%d brush=%d\n", status,
		status == KP_TABLES_OK && info.models == tables_size[0] && info.sounds == tables_size[1]
		&& info.images == tables_size[2] ? "ok" : "FAIL", info.models, info.sounds, info.images, info.brush_models);
	Tables_Line ("set_table0", wtab->EntrySet (0, 1, "x"), KP_TABLES_BAD_VALUE);
	Tables_Line ("set_table5", wtab->EntrySet (5, 1, "x"), KP_TABLES_BAD_VALUE);
	Tables_Line ("set_index0", wtab->EntrySet (KP_TABLES_MODELS, 0, "x"), KP_TABLES_BAD_VALUE);
	Tables_Line ("set_index_end", wtab->EntrySet (KP_TABLES_MODELS, info.models, "x"), KP_TABLES_BAD_VALUE);
	Tables_Line ("set_reserved", wtab->EntrySet (KP_TABLES_MODELS, KP_TABLES_PLAYER_MODEL, "x"),
		KP_TABLES_BAD_VALUE);
	Tables_Line ("set_reserved_skins", wtab->EntrySet (KP_TABLES_MODELSKINS, KP_TABLES_PLAYER_MODEL, "x"),
		KP_TABLES_BAD_VALUE);
	strcpy (out, "x");
	status = wtab->EntryGet (KP_TABLES_MODELS, KP_TABLES_PLAYER_MODEL, out, sizeof(out));
	Tables_ValueLine ("get_reserved", status, KP_TABLES_OK, out, "");
	Tables_Line ("set_null", wtab->EntrySet (KP_TABLES_MODELS, 1, NULL), KP_TABLES_BAD_VALUE);
	memset (value, 'a', KP_TABLES_VALUE_BYTES);
	value[KP_TABLES_VALUE_BYTES] = 0;
	Tables_Line ("set_long", wtab->EntrySet (KP_TABLES_MODELS, 1, value), KP_TABLES_BAD_VALUE);
	Tables_Line ("set_wide", wtab->EntrySet (KP_TABLES_MODELSKINS, info.models - 1, "abc"), KP_TABLES_OK);
	status = wtab->EntryGet (KP_TABLES_MODELSKINS, info.models - 1, out, sizeof(out));
	Tables_ValueLine ("get_wide", status, KP_TABLES_OK, out, "abc");
	memset (small, 'x', sizeof(small));
	status = wtab->EntryGet (KP_TABLES_MODELSKINS, info.models - 1, small, sizeof(small));
	Tables_Result ("get_small", status, status == KP_TABLES_BAD_VALUE && !memcmp (small, "xxx", sizeof(small)));
	Tables_Line ("get_null_out", wtab->EntryGet (KP_TABLES_MODELSKINS, info.models - 1, NULL, 64),
		KP_TABLES_BAD_VALUE);
	own[0] = 0;
	wtab->EntryGet (KP_TABLES_SOUNDS, 1, own, sizeof(own));
	Tables_Line ("set_classic", wtab->EntrySet (KP_TABLES_SOUNDS, 1, own), KP_TABLES_OK);
}

// the checks of a level without them: the entries refused, and the classic sizes
static void Tables_ProbeClassic (void)
{
	kp_tables_info_t		info;
	char					out[KP_TABLES_VALUE_BYTES];
	int						status;

	Tables_Line ("set_notwide", wtab->EntrySet (KP_TABLES_MODELS, 1, "x"), KP_TABLES_NOT_WIDE);
	Tables_Line ("get_notwide", wtab->EntryGet (KP_TABLES_MODELS, 1, out, sizeof(out)), KP_TABLES_NOT_WIDE);
	status = wtab->SizesGet (&info);
	(gi.dprintf) ("tablesprobe get_classic %d %s sizes=%d,%d,%d brush=%d\n", status,
		status == KP_TABLES_OK && info.models >= KP_TABLES_CLASSIC_MODELS
		&& info.sounds == KP_TABLES_CLASSIC_SOUNDS && info.images == KP_TABLES_CLASSIC_IMAGES ? "ok" : "FAIL",
		info.models, info.sounds, info.images, info.brush_models);
}

// the extension's probe checklist (game/kp_tables.h, Conformance), run from a server frame
static void Tables_Probe (void)
{
	if (!wtab)
	{
		(gi.dprintf) ("tablesprobe: no table\n");
		return;
	}
	Tables_Line ("declare_time", wtab->SizesDeclare (KP_TABLES_MAX_ENTRIES, KP_TABLES_MAX_ENTRIES,
		KP_TABLES_MAX_ENTRIES), KP_TABLES_BAD_TIME);
	if (tables_asked)
		Tables_ProbeWide ();
	else
		Tables_ProbeClassic ();
}

// register models|sounds|images N: the first N generated names of the kind, the models printing each index past 250 (so
// the reserved index 255 is seen to be skipped), the others their first and last
static void Tables_Register (int argc, char **argv)
{
	char	name[MAX_QPATH];
	int		kind, n, i, index, first = 0, last = 0;
	static const char	*const kinds[] = { "models", "sounds", "images" };
	static const int	most[] = { TABLES_MANY_MODELS, TABLES_MANY_SOUNDS, TABLES_MANY_IMAGES };

	Scene_Need (argc, 2, argv[2]);
	for (kind = 0; kind < 3 && strcmp (argv[3], kinds[kind]); kind++)
		;
	if (kind == 3)
	{
		Scene_Error ("not a table to register in:", argv[3]);
		return;
	}
	n = Scene_Int (argv[4], 1, most[kind]);
	for (i = 0; i < n; i++)
	{
		if (kind == 0)
			snprintf (name, sizeof(name), "models/gen/many/c%03d.md2", i);
		else if (kind == 1)
			snprintf (name, sizeof(name), "gen/many/w%03d.wav", i);
		else
			snprintf (name, sizeof(name), "/pics/gen/many/p%03d.tga", i);
		index = kind == 0 ? gi.modelindex (name) : kind == 1 ? gi.soundindex (name) : gi.imageindex (name);
		if (kind == 0 && index > 250)
			(gi.dprintf) ("register models %d %s\n", index, name);
		if (!i)
			first = index;
		last = index;
	}
	if (kind)
		(gi.dprintf) ("register %s first=%d last=%d\n", kinds[kind], first, last);
}

// wide MINX MINY MINZ MAXX MAXY MAXZ: the level that spawns next is declared wide with these bounds (units)
static void Scene_Wide (int argc, char **argv)
{
	int		i;

	Scene_Need (argc, 6, "wide");
	for (i = 0; i < 3; i++)
	{
		wide_bounds.mins[i] = Scene_Int (argv[3 + i], -0x7fffffff, 0x7fffffff);
		wide_bounds.maxs[i] = Scene_Int (argv[6 + i], -0x7fffffff, 0x7fffffff);
	}
	wide_pending = true;
}

// wideprobe: the extension's probe checklist for the player
static void Scene_WideProbe (int argc, char **argv)
{
	Scene_Need (argc, 0, argv[2]);
	Wide_Probe (Scene_Player (argv[2]));
}

// the client's inventory: the items named, the others empty
static void Scene_Inventory (int argc, char **argv)
{
	int		i;

	if ((argc - 3) % 2)
		Scene_Error ("not item and count pairs for", "inventory");
	memset (inventory, 0, sizeof(inventory));
	for (i = 3; i + 1 < argc; i += 2)
		inventory[Scene_Int (argv[i], 0, MAX_ITEMS - 1)] = (short)Scene_Int (argv[i + 1], 0, 32767);
	gi.WriteByte (SVC_INVENTORY);
	for (i = 0; i < MAX_ITEMS; i++)
		gi.WriteShort (inventory[i]);
	gi.unicast (Scene_Player ("inventory"), true);
}

// sends the message just written to the clients a target names: a multicast_t from the origin, or the player alone
static void Scene_Send (const char *target, vec3_t origin, const char *verb)
{
	static const struct
	{
		const char	*name;
		int			to;			// a multicast_t, or -1 for a unicast to the player
		qboolean	reliable;
	} targets[] =
	{
		{ "all", MULTICAST_ALL, false }, { "phs", MULTICAST_PHS, false }, { "pvs", MULTICAST_PVS, false },
		{ "all_r", MULTICAST_ALL_R, true }, { "phs_r", MULTICAST_PHS_R, true }, { "pvs_r", MULTICAST_PVS_R, true },
		{ "unicast", -1, false }, { "unicast_r", -1, true }
	};
	int		i;

	for (i = 0; i < (int)(sizeof(targets) / sizeof(targets[0])) && strcmp (target, targets[i].name); i++)
		;
	if (i == (int)(sizeof(targets) / sizeof(targets[0])))
		gi.error ("scene line %d: not a target of %s: %s", scene_line, verb, target);
	if (targets[i].to < 0)
		gi.unicast (Scene_Player (verb), targets[i].reliable);
	else
		gi.multicast (origin, (multicast_t)targets[i].to);
}

// text for a client's command buffer, as a game's stuffcmd
static void Scene_Stuff (edict_t *ent, char *text)
{
	gi.WriteByte (SVC_STUFFTEXT);
	gi.WriteString (text);
	gi.unicast (ent, true);
}

// the text stuffed to each client as it enters the game, from then on; "" for none
static void Scene_BeginStuff (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	if (strlen (argv[3]) >= sizeof(scene_beginstuff))
		Scene_Error ("too long for", argv[2]);
	strcpy (scene_beginstuff, argv[3]);
}

// a temporary entity (an explosion) at a point, sent to the clients its target names
static void Scene_TempEntity (int argc, char **argv)
{
	vec3_t	origin, up = { 0, 0, 1 };

	Scene_Need (argc, 4, "tent");
	Scene_Vector (argv + 4, origin);
	gi.WriteByte (SVC_TEMP_ENTITY);
	gi.WriteByte (TE_EXPLOSION1);
	gi.WritePosition (origin);
	gi.WriteDir (up);
	gi.WriteByte (10);		// the client reads a count and a size after the direction
	gi.WriteByte (10);
	Scene_Send (argv[3], origin, "tent");
}

// each coordinate within -bound to bound
static qboolean Scene_InRange (const vec3_t v, double bound)
{
	return fabsf (v[0]) <= bound && fabsf (v[1]) <= bound && fabsf (v[2]) <= bound;
}

// writes a layout's position field from the three words at argv[word], which must be within the level's range, and
// gives it in v
static void Scene_MessagePos (int argc, char **argv, int word, const char *layout, vec3_t v)
{
	if (word + 3 > argc)
		Scene_Error ("the layout has more fields than words:", layout);
	Scene_Vector (argv + word, v);
	if (!Scene_InRange (v, level_wide ? KP_MOVE_WIDE_BOUND : 4095))
		Scene_Error ("a position outside the level's range in", layout);
	gi.WritePosition (v);
}

// the te and msg verbs: a message written field by field, one field for each letter of the layout (tests/README.md)
// from the words that follow. first is a message number written before the fields (te: SVC_TEMP_ENTITY), or -1
// for none (msg, whose first field is the number)
static void Scene_Message (int argc, char **argv, int first)
{
	const char	*layout;
	edict_t		*player;
	vec3_t		origin, v;
	qboolean	placed = false;
	int			word = 5, i;

	if (argc < 6)
		Scene_Error ("not the number of words for", argv[2]);
	layout = argv[4];
	if (layout[0] != 'b')
		Scene_Error ("a layout starts with b (the number or the type), not:", layout);
	player = Scene_Player (argv[2]);
	VectorCopy (player->s.origin, origin);
	if (first >= 0)
		gi.WriteByte (first);
	for (i = 0; layout[i]; i++)
	{
		if (word >= argc)
			Scene_Error ("the layout has more fields than words:", layout);
		switch (layout[i])
		{
		case 'b':
			gi.WriteByte (Scene_Int (argv[word++], 0, 255));
			break;
		case 's':
			gi.WriteShort (Scene_Int (argv[word++], -32768, 32767));
			break;
		case 'd':
			gi.WriteByte (Scene_Int (argv[word++], 0, 161));
			break;
		case 'a':
			gi.WriteAngle (Scene_Float (argv[word++]));
			break;
		case 'z':
			gi.WriteString (argv[word++]);
			break;
		case 'p':
			Scene_MessagePos (argc, argv, word, layout, v);
			word += 3;
			if (!placed)
				VectorCopy (v, origin);
			placed = true;
			break;
		default:
			Scene_Error ("not a letter of a layout:", layout);
		}
	}
	if (word != argc)
		Scene_Error ("the layout has fewer fields than words:", layout);
	Scene_Send (argv[3], origin, argv[2]);
}

// a muzzle flash (kind 1 svc_muzzleflash, 2 svc_muzzleflash2, 3 svc_muzzleflash3) of an entity: its number and a
// weapon byte
static void Scene_MuzzleFlash (int argc, char **argv)
{
	static const int	svc[] = { SVC_MUZZLEFLASH, SVC_MUZZLEFLASH2, SVC_MUZZLEFLASH3 };
	vec3_t	origin;
	edict_t	*from;
	int		kind, ent;

	Scene_Need (argc, 4, "mflash");
	kind = Scene_Int (argv[4], 1, 3);
	ent = Scene_Int (argv[5], 1, MAX_EDICTS - 1);
	from = ent < ge.num_edicts ? &edicts[ent] : Scene_Player ("mflash");
	VectorCopy (from->s.origin, origin);
	gi.WriteByte (svc[kind - 1]);
	gi.WriteShort (ent);
	gi.WriteByte (Scene_Int (argv[6], 0, 255));
	Scene_Send (argv[3], origin, "mflash");
}

// a client's health goes down; at 0 it is dead, with the print and a frag for the one that did it
static void Scene_Damage (int argc, char **argv)
{
	edict_t	*ent, *by;
	short	*stats;

	Scene_Need (argc, 3, "damage");
	ent = Scene_Slot (argv[3]);
	stats = ent->client->ps.stats;
	stats[STAT_HEALTH] -= (short)Scene_Int (argv[4], 0, 1000);
	by = Scene_Slot (argv[5]);
	if (stats[STAT_HEALTH] > 0 || ent->client->ps.pmove.pm_type == PM_DEAD)
		return;
	stats[STAT_HEALTH] = 0;
	ent->client->ps.pmove.pm_type = PM_DEAD;
	gi.bprintf (PRINT_MEDIUM, "%s was killed by %s\n", Name (ent), Name (by));
	by->client->ps.stats[STAT_FRAGS]++;
}

static void Scene_Respawn (int argc, char **argv)
{
	edict_t	*ent;

	Scene_Need (argc, 1, "respawn");
	ent = Scene_Slot (argv[3]);
	Place (ent);
	ent->client->ps.stats[STAT_HEALTH] = 100;
	gi.linkentity (ent);
	gi.bprintf (PRINT_MEDIUM, "%s respawned\n", Name (ent));
}

// the server's object bounds extension (game/kp_object_bounds.h), or NULL
static const kp_object_bounds_draft1_t *Scene_ObjectBounds (void)
{
	return get_extension ? get_extension (KP_OBJECT_BOUNDS_DRAFT1) : NULL;
}

// `bounds FILE...`: gi.GetObjectBounds on each MDX file, then `bounds FILE slots=A,B,... frames=X,Y,...`, the slots
// it set in the part and the frame count the server's extension gives for each (`frames=-` without the extension)
static void Scene_Bounds (int argc, char **argv)
{
	const kp_object_bounds_draft1_t	*ext = Scene_ObjectBounds ();
	model_part_t	part;
	char			slots[128], frames[128];
	int				i, a;

	if (argc < 4)
		Scene_Error ("no file for", argv[2]);
	for (a = 3; a < argc; a++)
	{
		memset (&part, 0, sizeof(part));
		gi.GetObjectBounds (argv[a], &part);
		slots[0] = frames[0] = 0;
		for (i = 0; i < MAX_MODELPART_OBJECTS && part.object_bounds[i]; i++)
		{
			snprintf (slots + strlen (slots), sizeof(slots) - strlen (slots), "%s%d", i ? "," : "", part.object_bounds[i]);
			if (ext)
				snprintf (frames + strlen (frames), sizeof(frames) - strlen (frames), "%s%d", i ? "," : "",
					(int)ext->FrameCount (part.object_bounds[i]));
		}
		(gi.dprintf) ("bounds %s slots=%s frames=%s\n", argv[a], i ? slots : "-", ext && i ? frames : "-");
	}
}

// `boundsframes SLOT...`: `boundsframes SLOT=N ...`, the frame count the server's extension gives for each slot (`-`
// without the extension)
static void Scene_BoundsFrames (int argc, char **argv)
{
	const kp_object_bounds_draft1_t	*ext = Scene_ObjectBounds ();
	char	text[256];
	int		a, slot;

	if (argc < 4)
		Scene_Error ("no slot for", argv[2]);
	snprintf (text, sizeof(text), "boundsframes");
	for (a = 3; a < argc; a++)
	{
		slot = Scene_Int (argv[a], -0x10000, 0x10000);
		if (ext)
			snprintf (text + strlen (text), sizeof(text) - strlen (text), " %d=%d", slot, (int)ext->FrameCount (slot));
		else
			snprintf (text + strlen (text), sizeof(text) - strlen (text), " %d=-", slot);
	}
	(gi.dprintf) ("%s\n", text);
}

// the server's collision extension (game/kp_collision.h); a scene that uses it fails without it
static const kp_collision_draft1_t *Scene_Collision (const char *verb)
{
	const kp_collision_draft1_t	*ext = get_extension ? get_extension (KP_COLLISION_DRAFT1) : NULL;

	if (!ext)
		Scene_Error ("no collision extension for", verb);
	return ext;
}

// `shape ENT KIND X Y Z YAW *1` or `shape ENT KIND X Y Z YAW MINS MAXS`: the entity in use at the origin, turned by the
// yaw, solid as KIND says (not, trigger, bbox or bsp), shaped by the map's inline model *1 or by the box, and linked
static void Scene_Shape (int argc, char **argv)
{
	static const char *const	kinds[] = {"not", "trigger", "bbox", "bsp"};	// SOLID_NOT to SOLID_BSP
	edict_t	*ent;
	int		kind;

	if (argc != 10 && argc != 15)
		Scene_Error ("not the number of words for", argv[2]);
	ent = Scene_Entity (argv[3]);
	for (kind = 0; kind < 4 && strcmp (argv[4], kinds[kind]); kind++)
		;
	if (kind == 4)
		Scene_Error ("not a solid:", argv[4]);
	gi.unlinkentity (ent);
	ent->inuse = true;
	ent->svflags = 0;
	ent->solid = (solid_t)kind;
	Scene_Vector (argv + 5, ent->s.origin);
	VectorSet (ent->s.angles, 0, Scene_Float (argv[8]), 0);
	if (argc == 10)
	{
		if (strcmp (argv[9], "*1"))
			Scene_Error ("not the inline model *1:", argv[9]);
		gi.setmodel (ent, "*1");
	}
	else
	{
		ent->s.modelindex = 0;
		Scene_Vector (argv + 9, ent->mins);
		Scene_Vector (argv + 12, ent->maxs);
	}
	gi.linkentity (ent);
}

// a vector as a scene's line writes it: two decimals, and no "-0.00"
static void Scene_FormatVector (char *out, size_t size, const float *v)
{
	float	r[3];
	int		i;

	for (i = 0; i < 3; i++)
		r[i] = fabsf (v[i]) < 0.005f ? 0 : v[i];
	snprintf (out, size, "%.2f,%.2f,%.2f", r[0], r[1], r[2]);
}

// `VERB ENT mask=MASK status=S allsolid=A startsolid=B fraction=F endpos=X,Y,Z normal=X,Y,Z contents=C entity=E
// surface=NAME/FLAGS/VALUE` (NAME - for none): a collision extension's result r for entity ENT
static void Scene_PrintTrace (const char *verb, int entity, int mask, int status, const kp_trace_draft1_t *r)
{
	char	endpos[64], normal[64];

	Scene_FormatVector (endpos, sizeof(endpos), r->endpos);
	Scene_FormatVector (normal, sizeof(normal), r->plane_normal);
	(gi.dprintf) ("%s %d mask=%d status=%d allsolid=%d startsolid=%d fraction=%.3f endpos=%s normal=%s contents=%d entity=%d "
		"surface=%s/%d/%d\n", verb, entity, mask, status, (int)r->allsolid, (int)r->startsolid, r->fraction, endpos, normal,
		(int)r->contents, (int)r->entity, r->surface_name[0] ? r->surface_name : "-", (int)r->surface_flags,
		(int)r->surface_value);
}

// `traceent ENT MASK START END [HALF]`: the extension's TraceEntity of a point (or of a cube HALF units each way)
// through entity ENT, then its result (Scene_PrintTrace)
static void Scene_TraceEntity (int argc, char **argv)
{
	const kp_collision_draft1_t	*c = Scene_Collision (argv[2]);
	kp_trace_draft1_t	r;
	vec3_t	start, end, mins, maxs;
	int		entity, mask, status;
	float	half;

	if (argc != 11 && argc != 12)
		Scene_Error ("not the number of words for", argv[2]);
	entity = Scene_Int (argv[3], 0, ge.max_edicts - 1);
	Scene_Vector (argv + 5, start);
	Scene_Vector (argv + 8, end);
	half = argc == 12 ? Scene_Float (argv[11]) : 0;
	VectorSet (mins, -half, -half, -half);
	VectorSet (maxs, half, half, half);
	mask = Scene_Int (argv[4], -1, 0x7fffffff);
	status = c->TraceEntity (start, argc == 12 ? mins : NULL, argc == 12 ? maxs : NULL, end, entity, mask, &r);
	Scene_PrintTrace ("traceent", entity, mask, status, &r);
}

// `trace MASK START END`: gi.trace of a point, then `trace mask=MASK fraction=F entity=E end=X,Y,Z` (END as given)
static void Scene_Trace (int argc, char **argv)
{
	trace_t	tr;
	vec3_t	start, end;
	char	to[64];
	int		mask;

	Scene_Need (argc, 7, argv[2]);
	mask = Scene_Int (argv[3], -1, 0x7fffffff);
	Scene_Vector (argv + 4, start);
	Scene_Vector (argv + 7, end);
	tr = gi.trace (start, NULL, NULL, end, NULL, mask);
	Scene_FormatVector (to, sizeof(to), end);
	(gi.dprintf) ("trace mask=%d fraction=%.3f entity=%d end=%s\n", mask, tr.fraction, tr.ent ? (int)(tr.ent - edicts) : -1,
		to);
}

// the result TraceEntity gives for an argument it refuses or an entity it skips: nothing hit, the sweep ended at end
static qboolean Scene_ClearTrace (const kp_trace_draft1_t *r, const float *end)
{
	kp_trace_draft1_t	clear;

	memset (&clear, 0, sizeof(clear));
	clear.fraction = 1;
	if (end)
		VectorCopy (end, clear.endpos);
	clear.entity = -1;
	return !memcmp (r, &clear, sizeof(clear));
}

// `tracebad ENT`: TraceEntity through entity ENT with each argument it refuses, then `tracebad null_start=S null_end=S
// null_out=S nan_start=S nan_end=S inf_mins=S inverted=S negative=S past=S clear=C nullbox=N overlap=O`: the statuses,
// C 1 when every refusal left a clear trace, N 1 when NULL mins and maxs gave what a box of zeros gives, and O 1 when a
// sweep that starts at the last result's endpos, with that result as out, gave what a sweep from a copy of it gives
static void Scene_TraceBad (int argc, char **argv)
{
	const kp_collision_draft1_t	*c = Scene_Collision (argv[2]);
	const float	start[3] = {300, 128, 48}, end[3] = {500, 128, 48}, near[3] = {350, 128, 48}, zero[3] = {0, 0, 0};
	const float	mn[3] = {-1, -1, -1}, mx[3] = {1, 1, 1}, notfinite[3] = {300, NAN, 48}, infinite[3] = {-INFINITY, -1, -1};
	kp_trace_draft1_t	r, z;
	vec3_t	from;
	int		s[9], entity, clear = 1, nullbox, overlap;

	Scene_Need (argc, 1, argv[2]);
	entity = Scene_Int (argv[3], 0, ge.max_edicts - 1);
	s[0] = c->TraceEntity (NULL, NULL, NULL, end, entity, MASK_ALL, &r);
	clear &= Scene_ClearTrace (&r, end);
	s[1] = c->TraceEntity (start, NULL, NULL, NULL, entity, MASK_ALL, &r);
	clear &= Scene_ClearTrace (&r, NULL);
	s[2] = c->TraceEntity (start, NULL, NULL, end, entity, MASK_ALL, NULL);
	s[3] = c->TraceEntity (notfinite, NULL, NULL, end, entity, MASK_ALL, &r);
	clear &= Scene_ClearTrace (&r, end);
	s[4] = c->TraceEntity (start, NULL, NULL, notfinite, entity, MASK_ALL, &r);
	clear &= Scene_ClearTrace (&r, NULL);		// an end that is not finite is not copied
	s[5] = c->TraceEntity (start, infinite, mx, end, entity, MASK_ALL, &r);
	clear &= Scene_ClearTrace (&r, end);
	s[6] = c->TraceEntity (start, mx, mn, end, entity, MASK_ALL, &r);
	clear &= Scene_ClearTrace (&r, end);
	s[7] = c->TraceEntity (start, NULL, NULL, end, -1, MASK_ALL, &r);
	clear &= Scene_ClearTrace (&r, end);
	s[8] = c->TraceEntity (start, NULL, NULL, end, ge.num_edicts, MASK_ALL, &r);
	clear &= Scene_ClearTrace (&r, end);

	c->TraceEntity (start, NULL, NULL, end, entity, MASK_ALL, &r);
	c->TraceEntity (start, zero, zero, end, entity, MASK_ALL, &z);
	nullbox = !memcmp (&r, &z, sizeof(r));

	c->TraceEntity (start, NULL, NULL, near, entity, MASK_ALL, &r);
	VectorCopy (r.endpos, from);
	c->TraceEntity (from, NULL, NULL, end, entity, MASK_ALL, &z);
	c->TraceEntity (r.endpos, NULL, NULL, end, entity, MASK_ALL, &r);
	overlap = !memcmp (&r, &z, sizeof(r)) && r.fraction < 1;

	(gi.dprintf) ("tracebad null_start=%d null_end=%d null_out=%d nan_start=%d nan_end=%d inf_mins=%d inverted=%d "
		"negative=%d past=%d clear=%d nullbox=%d overlap=%d\n", s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7], s[8], clear,
		nullbox, overlap);
}

// the server's sound extension (game/kp_sound.h). A level declares kp.sound's KP_sound fields only when the game has
// looked the name up, so only the soundext and soundprobe lines look it up
static const kp_sound_draft1_t *Scene_SoundTable (void)
{
	return get_extension ? get_extension (KP_SOUND_DRAFT1) : NULL;
}

// `soundext`: looks the sound extension up, then `soundext table=T start=S` (T 1 when the server has the table, S 1
// when Start is in it)
static void Scene_SoundExt (int argc, char **argv)
{
	const kp_sound_draft1_t	*t;

	Scene_Need (argc, 0, argv[2]);
	t = Scene_SoundTable ();
	(gi.dprintf) ("soundext table=%d start=%d\n", t != NULL, KP_SOUND_HAS (t, Start) ? 1 : 0);
}

// a whole number of a soundprobe line, any int
static int Scene_AnyInt (const char *s)
{
	return Scene_Int (s, INT_MIN, INT_MAX);
}

// a value of a soundprobe line, any float: nan and inf included
static float Scene_AnyFloat (const char *s)
{
	char	*end;
	float	v = strtof (s, &end);

	if (end == s || *end)
		Scene_Error ("not a value:", s);
	return v;
}

// `soundprobe LABEL SIZE ENT CHANNEL SOUND VOLUME ATTEN TIMEOFS POSITIONED X Y Z FLAGS START_MS LOWPASS DRY`: the sound
// extension's Start with that record, then `soundprobe LABEL status=S`. SOUND is a sound's name, or a number: that
// index. SIZE is the record's size: sizeof (kp_sound_t) as this game is built, or another, up to 64 bytes past it,
// which are zero. Every value is passed as given, so that a line can ask for each refusal
static void Scene_SoundProbe (int argc, char **argv)
{
	const kp_sound_draft1_t	*t = Scene_SoundTable ();
	struct { kp_sound_t s; byte tail[64]; }	rec;		// a record longer than this game's, for a SIZE past it
	char	*end;

	Scene_Need (argc, 16, argv[2]);
	if (!KP_SOUND_HAS (t, Start))
	{
		(gi.dprintf) ("soundprobe %s: no table\n", argv[3]);
		return;
	}
	memset (&rec, 0, sizeof(rec));
	rec.s.size = Scene_Int (argv[4], 0, (int)sizeof(rec));
	rec.s.entity = Scene_AnyInt (argv[5]);
	rec.s.channel = Scene_AnyInt (argv[6]);
	(void)strtol (argv[7], &end, 10);		// a whole number, or a name
	rec.s.sound = *end ? Scene_Sound (argv[7]) : Scene_AnyInt (argv[7]);
	rec.s.volume = Scene_AnyFloat (argv[8]);
	rec.s.attenuation = Scene_AnyFloat (argv[9]);
	rec.s.timeofs = Scene_AnyFloat (argv[10]);
	rec.s.positioned = Scene_AnyInt (argv[11]);
	rec.s.origin[0] = Scene_AnyFloat (argv[12]);
	rec.s.origin[1] = Scene_AnyFloat (argv[13]);
	rec.s.origin[2] = Scene_AnyFloat (argv[14]);
	rec.s.flags = (uint32_t)Scene_AnyInt (argv[15]);
	rec.s.start_ms = Scene_AnyInt (argv[16]);
	rec.s.lowpass_hz = Scene_AnyInt (argv[17]);
	rec.s.dry = Scene_AnyInt (argv[18]);
	(gi.dprintf) ("soundprobe %s status=%d\n", argv[3], (int)t->Start (&rec.s));
}

// the server's file service (game/kp_file.h); a scene that uses it fails without it
static const kp_file_draft1_t *Scene_FileService (const char *verb)
{
	const kp_file_draft1_t	*ext = get_extension ? get_extension (KP_FILE_DRAFT1) : NULL;

	if (!ext)
		Scene_Error ("no file service for", verb);
	return ext;
}

// `fileload PATH...`: the file service's Load of each path, then `fileload [PATH] status=S size=N zero=Z text=T`: the
// zero byte after the file's bytes (1 when it is there), and the first 24 bytes with '.' for one that is not printable
// (- for no buffer); the buffer is freed again
static void Scene_FileLoad (int argc, char **argv)
{
	const kp_file_draft1_t	*f = Scene_FileService (argv[2]);
	char		text[32];
	void		*data;
	uint32_t	size, i;
	int			a, status;

	if (argc < 4)
		Scene_Error ("no path for", argv[2]);
	for (a = 3; a < argc; a++)
	{
		status = f->Load (argv[a], &data, &size);
		snprintf (text, sizeof(text), "-");
		for (i = 0; data && i < size && i < 24; i++)
		{
			const char	c = ((const char *)data)[i];

			text[i] = c >= ' ' && c <= '~' ? c : '.';
			text[i + 1] = 0;
		}
		(gi.dprintf) ("fileload [%s] status=%d size=%u zero=%d text=%s\n", argv[a], status, size,
			data && !((const char *)data)[size], text);
		f->Free (data);
	}
}

// `filekeep PATH`: Load, and the buffer is kept: the server releases it when the game ends
static void Scene_FileKeep (int argc, char **argv)
{
	void		*data;
	uint32_t	size;

	Scene_Need (argc, 1, argv[2]);
	(gi.dprintf) ("filekeep [%s] status=%d\n", argv[3], Scene_FileService (argv[2])->Load (argv[3], &data, &size));
}

// `filesource PATH SIZE`: the file service's Source of the path into SIZE bytes (0 to 64) of a buffer of 'x's, then
// `filesource [PATH] size=SIZE status=S name=NAME beyond=B` (NAME - for none; B 1 when no byte past SIZE was written)
static void Scene_FileSource (int argc, char **argv)
{
	const kp_file_draft1_t	*f = Scene_FileService (argv[2]);
	char	name[80];
	int		size, status, beyond;

	Scene_Need (argc, 2, argv[2]);
	size = Scene_Int (argv[4], 0, 64);
	memset (name, 'x', sizeof(name));
	status = f->Source (argv[3], name, (uint32_t)size);
	for (beyond = size; beyond < (int)sizeof(name) && name[beyond] == 'x'; beyond++)
		;
	(gi.dprintf) ("filesource [%s] size=%d status=%d name=%s beyond=%d\n", argv[3], size, status,
		size && name[0] ? name : "-", beyond == (int)sizeof(name));
}

// `filebad`: Load and Source with each NULL argument, then `filebad load=S,S,S source=S,S`; Free of NULL and of a
// pointer the service never gave
static void Scene_FileBad (int argc, char **argv)
{
	const kp_file_draft1_t	*f = Scene_FileService (argv[2]);
	char		name[64];
	void		*data;
	uint32_t	size;

	Scene_Need (argc, 0, argv[2]);
	f->Free (NULL);
	f->Free (name);
	(gi.dprintf) ("filebad load=%d,%d,%d source=%d,%d\n", f->Load (NULL, &data, &size), f->Load ("a.txt", NULL, &size),
		f->Load ("a.txt", &data, NULL), f->Source (NULL, name, sizeof(name)), f->Source ("a.txt", NULL, sizeof(name)));
}

/*
==============================================================================

HUD ELEMENTS

The extension KP_DRAFT_HUD_1 (game/kp_hud.h), when the server offers it. A scene's hudtable line looks it up for its
level; the other hud verbs call the table and print what it answered, so that a scene can probe every call.

==============================================================================
*/

static const kp_hud_draft1_t	*hud;	// the server's HUD table, from the level's hudtable line, or NULL

// any 32-bit number: the extension refuses bad values itself, and a scene may pass one to see that
static int32_t Scene_Int32 (const char *s)
{
	return Scene_Int (s, INT32_MIN, INT32_MAX);
}

// an unsigned 32-bit value: decimal, or hexadecimal after 0x
static uint32_t Scene_Unsigned (const char *s)
{
	const int			hex = s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
	const char			*digits = s + (hex ? 2 : 0);
	char				*end;
	unsigned long long	v = strtoull (digits, &end, hex ? 16 : 10);

	if (end == digits || *end || !strspn (digits, "0123456789abcdefABCDEF") || v > UINT32_MAX)
		Scene_Error ("not an unsigned value:", s);
	return (uint32_t)v;
}

// `hudtable`: the level looks up the server's HUD table on frame 0, as the map spawns, so that the server declares the
// HUD's classes for the level. A level without the line has no table
static void Scene_HudTable (int argc, char **argv)
{
	Scene_Need (argc, 0, argv[2]);
	if (Scene_Int (argv[1], 0, 100000))
		Scene_Error ("hudtable is a line of frame 0:", argv[1]);
	hud = get_extension ? get_extension (KP_HUD_DRAFT1) : NULL;
}

// a table's column from a word "X:ALIGN", cut at the colon while it is read
static void Hud_Column (char *s, int16_t *x, uint8_t *align)
{
	char	*colon = strchr (s, ':');

	if (!colon)
	{
		Scene_Error ("not a column X:ALIGN:", s);
		return;
	}
	*colon = 0;
	*x = (int16_t)Scene_Int (s, INT16_MIN, INT16_MAX);
	*align = (uint8_t)Scene_Int (colon + 1, 0, UINT8_MAX);
	*colon = ':';
}

// `hudshown SLOT KIND`
static int32_t Hud_Shown (int argc, char **argv)
{
	const int32_t	client = Scene_Int32 (argv[3]), kind = Scene_Int32 (argv[4]);

	return hud->Shown (client, kind);
}

// `hudset SLOT ID KIND ANCHOR X Y W H DEPTH COLOUR ALIGN SCALE FLAGS PICTURE [X:ALIGN ...]`: the element, its size set,
// and the table's columns in order
static int32_t Hud_Set (int argc, char **argv)
{
	kp_hud_element_t	e;
	int32_t *const		fields[] = {&e.kind, &e.anchor, &e.x, &e.y, &e.width, &e.height, &e.depth};
	int32_t				client, id;
	int					i;

	if (argc < 17 || argc > 17 + KP_HUD_COLUMNS)
		Scene_Error ("not the number of words for", argv[2]);
	client = Scene_Int32 (argv[3]);
	id = Scene_Int32 (argv[4]);
	memset (&e, 0, sizeof(e));
	e.size = (int32_t)sizeof(e);
	for (i = 0; i < (int)(sizeof(fields) / sizeof(fields[0])); i++)
		*fields[i] = Scene_Int32 (argv[5 + i]);
	e.colour = Scene_Unsigned (argv[12]);
	e.align = Scene_Int32 (argv[13]);
	e.text_scale = Scene_Int32 (argv[14]);
	e.flags = Scene_Unsigned (argv[15]);
	e.picture = Scene_Int32 (argv[16]);
	for (i = 17; i < argc; i++)
		Hud_Column (argv[i], &e.column_x[i - 17], &e.column_align[i - 17]);
	return hud->Set (client, id, &e);
}

// `hudtext SLOT ID N TEXT`
static int32_t Hud_Text (int argc, char **argv)
{
	const int32_t	client = Scene_Int32 (argv[3]), id = Scene_Int32 (argv[4]), slot = Scene_Int32 (argv[5]);

	return hud->Text (client, id, slot, argv[6]);
}

// `hudvalue SLOT ID N SOURCE NUMBER`
static int32_t Hud_Value (int argc, char **argv)
{
	const int32_t	client = Scene_Int32 (argv[3]), id = Scene_Int32 (argv[4]), slot = Scene_Int32 (argv[5]);
	const int32_t	source = Scene_Int32 (argv[6]), number = Scene_Int32 (argv[7]);

	return hud->Value (client, id, slot, source, number);
}

// `hudremove SLOT ID`
static int32_t Hud_Remove (int argc, char **argv)
{
	const int32_t	client = Scene_Int32 (argv[3]), id = Scene_Int32 (argv[4]);

	return hud->Remove (client, id);
}

// `hudclear SLOT`
static int32_t Hud_Clear (int argc, char **argv)
{
	const int32_t	client = Scene_Int32 (argv[3]);

	return hud->Clear (client);
}

// `hudfill SLOT COUNT BYTES`: sets hidden TEXT elements with ids 0 to COUNT - 1, each with BYTES bytes of text in its
// slot 0, and stops at the first call that is refused. Returns that call's status, or OK
static int32_t Hud_Fill (int argc, char **argv)
{
	char				text[KP_HUD_TEXT_MAX + 1];
	const int32_t		client = Scene_Int32 (argv[3]);
	const int			count = Scene_Int (argv[4], 0, 4096), bytes = Scene_Int (argv[5], 0, KP_HUD_TEXT_MAX);
	kp_hud_element_t	e;
	int32_t				id, status = KP_HUD_OK;

	memset (&e, 0, sizeof(e));
	e.size = (int32_t)sizeof(e);
	e.kind = KP_HUD_KIND_TEXT;
	e.colour = 0xffffffffu;
	e.text_scale = 16;
	e.flags = KP_HUD_FLAG_HIDDEN;		// kept and sent, never drawn
	for (id = 0; id < count && status == KP_HUD_OK; id++)
	{
		memset (text, 'a' + id % 26, bytes);
		text[bytes] = 0;
		status = hud->Set (client, id, &e);
		if (status == KP_HUD_OK)
			status = hud->Text (client, id, 0, text);
	}
	return status;
}

// `hudbind BINDING STAT MODE SOURCE INDEX KIND FACTOR BASE LEVELS LIMIT HOLD` (the floats as decimals), or `hudbind
// BINDING -` for NULL: the level's stat binding. A table without Bind answers UNAVAILABLE
static int32_t Hud_Bind (int argc, char **argv)
{
	kp_hud_binding_t	b;
	int32_t				binding;

	if (argc != 5 && argc != 14)
		Scene_Error ("not the number of words for", argv[2]);
	binding = Scene_Int32 (argv[3]);
	if (!KP_HUD_HAS (hud, Bind))
		return KP_HUD_UNAVAILABLE;
	if (argc == 5)
	{
		if (strcmp (argv[4], "-"))
			Scene_Error ("not - after the binding:", argv[4]);
		return hud->Bind (binding, NULL);
	}
	memset (&b, 0, sizeof(b));
	b.size = (int32_t)sizeof(b);
	b.stat = Scene_Int32 (argv[4]);
	b.mode = Scene_Int32 (argv[5]);
	b.source = Scene_Int32 (argv[6]);
	b.index = Scene_Int32 (argv[7]);
	b.kind = Scene_Int32 (argv[8]);
	b.factor = Scene_Float (argv[9]);
	b.base = Scene_Int32 (argv[10]);
	b.levels = Scene_Int32 (argv[11]);
	b.limit = Scene_Float (argv[12]);
	b.hold = Scene_Float (argv[13]);
	return hud->Bind (binding, &b);
}

// the hud verbs. words: the words after the verb (-1: the call checks them); text_word: the word printed as its length
// (0: none)
static const struct
{
	const char	*name;
	int			words, text_word;
	int32_t		(*call) (int argc, char **argv);
} hud_verbs[] =
{
	{ "hudshown", 2, 0, Hud_Shown },
	{ "hudset", -1, 0, Hud_Set },
	{ "hudtext", 4, 6, Hud_Text },
	{ "hudvalue", 5, 0, Hud_Value },
	{ "hudremove", 2, 0, Hud_Remove },
	{ "hudclear", 1, 0, Hud_Clear },
	{ "hudfill", 3, 0, Hud_Fill },
	{ "hudbind", -1, 0, Hud_Bind }
};

// prints a hud verb's line: its words as the scene gave them (a text as its length), then the status, or - without the
// table
static void Hud_Print (int argc, char **argv, int text_word, int32_t status)
{
	char	line[512];
	size_t	n = 0;
	int		i, w;

	line[0] = 0;
	for (i = 2; i < argc; i++)
	{
		if (i == text_word)
			w = snprintf (line + n, sizeof(line) - n, "%u ", (unsigned)strlen (argv[i]));
		else
			w = snprintf (line + n, sizeof(line) - n, "%s ", argv[i]);
		if (w < 0 || (size_t)w >= sizeof(line) - n)
		{
			Scene_Error ("too long a line for", argv[2]);
			return;
		}
		n += (size_t)w;
	}
	if (!hud)
		gi.cprintf (NULL, PRINT_HIGH, "%s-\n", line);
	else
		gi.cprintf (NULL, PRINT_HIGH, "%s%d\n", line, (int)status);
}

// `hudtable` or a hud verb: the extension's call with the line's words (none without the table), then the line the
// verb prints (Hud_Print). A verb's SLOT is the client number, from 0
static void Scene_Hud (int argc, char **argv)
{
	int		i;

	if (!strcmp (argv[2], "hudtable"))
	{
		Scene_HudTable (argc, argv);
		return;
	}
	for (i = 0; i < (int)(sizeof(hud_verbs) / sizeof(hud_verbs[0])); i++)
	{
		if (strcmp (argv[2], hud_verbs[i].name))
			continue;
		if (hud_verbs[i].words >= 0)
			Scene_Need (argc, hud_verbs[i].words, argv[2]);
		Hud_Print (argc, argv, hud_verbs[i].text_word, hud ? hud_verbs[i].call (argc, argv) : KP_HUD_OK);
		return;
	}
	Scene_Error ("not a verb:", argv[2]);
}

// prints `movedeclares frame=N null=!STATUS`, the status ModuleDeclares gives a NULL count, then the three counts it
// answers, or `refused`
static void Scene_MoveDeclares (void)
{
	int32_t		values = -1, floats = -1, ints = -1, refused;

	if (!KP_MOVE_HAS (move_table, ModuleDeclares))
	{
		(gi.dprintf) ("movedeclares: no call\n");
		return;
	}
	refused = move_table->ModuleDeclares (&values, NULL, &ints);
	if (move_table->ModuleDeclares (&values, &floats, &ints) == KP_MOVE_OK)
		(gi.dprintf) ("movedeclares frame=%d null=!%d values=%d floats=%d ints=%d\n", framenum, (int)refused,
			(int)values, (int)floats, (int)ints);
	else
		(gi.dprintf) ("movedeclares frame=%d null=!%d refused\n", framenum, (int)refused);
}

// moverun: prints `moverun frame=N` and, for each type in the list, TYPE=1 when the server's module runs it, TYPE=0
// when the engine does, or TYPE=!STATUS when ModuleRuns refuses; then the movedeclares line
static void Scene_MoveRun (int argc, char **argv)
{
	static const int	types[] = { -1, 0, 9, 10, 15, 16, 17, 18, 255, 256 };
	char				line[160];
	size_t				used;
	int32_t				runs, status;
	int					i;

	Scene_Need (argc, 0, argv[2]);
	if (!KP_MOVE_HAS (move_table, ModuleRuns))
	{
		(gi.dprintf) ("moverun: no table\n");
		return;
	}
	used = (size_t)snprintf (line, sizeof(line), "moverun frame=%d", framenum);
	for (i = 0; i < (int)(sizeof(types) / sizeof(types[0])) && used < sizeof(line); i++)
	{
		status = move_table->ModuleRuns (types[i], &runs);
		if (status == KP_MOVE_OK)
			used += (size_t)snprintf (line + used, sizeof(line) - used, " %d=%d", types[i], (int)runs);
		else
			used += (size_t)snprintf (line + used, sizeof(line) - used, " %d=!%d", types[i], (int)status);
	}
	(gi.dprintf) ("%s\n", line);
	Scene_MoveDeclares ();
}

// `enttable`: the level looks up KP_DRAFT_ENTITY_1 (game/kp_entity.h). On frame 0 the line runs as the map spawns, so
// the level declares every group's fields; on a later frame the table is there at once and the fields come from the
// next level on. A level without the line has no table
static void Scene_EntityTable (int argc, char **argv)
{
	Scene_Need (argc, 0, argv[2]);
	entity_table = get_extension ? get_extension (KP_ENTITY_DRAFT1) : NULL;
	if (entity_table && !KP_ENTITY_HAS (entity_table, LayoutSet))
		entity_table = NULL;		// the game uses every call up to LayoutSet
}

// true, after printing `VERB: no table`, when the level has no entity table (no enttable line, or a server without the
// extension)
static qboolean Scene_NoEntityTable (const char *verb)
{
	if (entity_table)
		return false;
	(gi.dprintf) ("%s: no table\n", verb);
	return true;
}

// true, after printing `VERB: no table`, when the level has no entity table or its table has no ShapeSetCapsule
static qboolean Scene_NoCapsuleCall (const char *verb)
{
	if (KP_ENTITY_HAS (entity_table, ShapeSetCapsule))
		return false;
	(gi.dprintf) ("%s: no table\n", verb);
	return true;
}

// `dir ENT YAW PITCH` or `dir ENT clear`: DirectionSet or DirectionClear of entity ENT, a client or not (the table's
// own checks decide whether it may have one), then `dir ENT STATUS`
static void Scene_Direction (int argc, char **argv)
{
	int		ent, status;
	float	yaw, pitch;

	if (argc != 5 && argc != 6)
		Scene_Error ("not the number of words for", argv[2]);
	ent = Scene_Int (argv[3], 1, ge.max_edicts - 1);
	if (argc == 5 && strcmp (argv[4], "clear"))
		Scene_Error ("not a direction:", argv[4]);
	if (Scene_NoEntityTable (argv[2]))
		return;
	if (argc == 5)
		status = entity_table->DirectionClear (ent);
	else
	{
		yaw = Scene_Float (argv[4]);
		pitch = Scene_Float (argv[5]);
		status = entity_table->DirectionSet (ent, yaw, pitch);
	}
	(gi.dprintf) ("dir %d %d\n", ent, status);
}

// `VERB CHECK STATUS ok`, or FAIL when the check did not answer as the rules give: a line of a probe checklist
static void Probe_Result (const char *verb, const char *check, int status, qboolean ok)
{
	(gi.dprintf) ("%s %s %d %s\n", verb, check, status, ok ? "ok" : "FAIL");
}

// a dirprobe line for a check whose status must be expect
static void Dirprobe_Line (const char *check, int status, int expect)
{
	Probe_Result ("dirprobe", check, status, status == expect);
}

// a dirprobe line for DirectionSet of ent with each yaw and pitch of values: ok when every call answers BAD_VALUE (the
// line's status is the first call's)
static void Dirprobe_Values (const char *check, int ent, const float values[][2], int count)
{
	int			i, first = entity_table->DirectionSet (ent, values[0][0], values[0][1]);
	qboolean	ok = first == KP_ENTITY_BAD_VALUE;

	for (i = 1; i < count; i++)
		if (entity_table->DirectionSet (ent, values[i][0], values[i][1]) != KP_ENTITY_BAD_VALUE)
			ok = false;
	Probe_Result ("dirprobe", check, first, ok);
}

// the first entity below num_edicts that is not in use, for a probe's refusals; the probe of verb fails without one
static int Scene_UnusedEntity (const char *verb)
{
	int		e;

	for (e = 1; e < ge.num_edicts && edicts[e].inuse; e++)
		;
	if (e == ge.num_edicts)
		Scene_Error ("no entity out of use below num_edicts for", verb);
	return e;
}

// `dirprobe ENT OTHER`: the direction calls' checklist, one line for each check in the order of their rules (a refused
// call changes nothing); ENT and OTHER are entities in use, and ENT keeps the direction 5 -10 of set_big
static void Scene_DirectionProbe (int argc, char **argv)
{
	static const float	nans[2][2] = { { NAN, 0 }, { 0, NAN } };
	static const float	infs[4][2] = { { INFINITY, 0 }, { -INFINITY, 0 }, { 0, INFINITY }, { 0, -INFINITY } };
	int		ent, other, unused;

	Scene_Need (argc, 2, argv[2]);
	ent = Scene_Int (argv[3], 1, ge.max_edicts - 1);
	other = Scene_Int (argv[4], 1, ge.max_edicts - 1);
	if (Scene_NoEntityTable (argv[2]))
		return;
	unused = Scene_UnusedEntity (argv[2]);
	Dirprobe_Line ("set_world", entity_table->DirectionSet (0, 0, 0), KP_ENTITY_BAD_ENTITY);
	Dirprobe_Line ("set_negative", entity_table->DirectionSet (-1, 0, 0), KP_ENTITY_BAD_ENTITY);
	Dirprobe_Line ("set_past", entity_table->DirectionSet (ge.num_edicts, 0, 0), KP_ENTITY_BAD_ENTITY);
	Dirprobe_Line ("set_unused", entity_table->DirectionSet (unused, 0, 0), KP_ENTITY_BAD_ENTITY);
	Dirprobe_Values ("set_nan", ent, nans, 2);
	Dirprobe_Values ("set_inf", ent, infs, 4);
	Dirprobe_Line ("set_ok", entity_table->DirectionSet (ent, 30, 10), KP_ENTITY_OK);
	Dirprobe_Line ("set_big", entity_table->DirectionSet (ent, 725, -370), KP_ENTITY_OK);
	Dirprobe_Line ("clear_unused", entity_table->DirectionClear (unused), KP_ENTITY_BAD_ENTITY);
	Dirprobe_Line ("clear_ok", entity_table->DirectionClear (other), KP_ENTITY_OK);
}

// makes entity ent's shape call for kind (1 box, 2 ball, 3 capsule, any other clear) with its numbers v and returns
// its status
static int Scene_ShapeCall (int ent, int kind, const float *v)
{
	switch (kind)
	{
	case 1:
		return entity_table->ShapeSetBox (ent, v, v + 3);
	case 2:
		return entity_table->ShapeSetBall (ent, v, v[3]);
	case 3:
		return entity_table->ShapeSetCapsule (ent, v, v + 3, v[6]);
	}
	return entity_table->ShapeClear (ent);
}

// `eshape ENT box MINX MINY MINZ MAXX MAXY MAXZ`, `eshape ENT ball CX CY CZ R`,
// `eshape ENT capsule AX AY AZ BX BY BZ R` or `eshape ENT clear`: the shape call of entity ENT (the table's own checks
// decide whether it may), then `eshape ENT STATUS`
static void Scene_EntityShape (int argc, char **argv)
{
	static const struct
	{
		const char	*name;
		int			values;		// the numbers after the kind
	} kinds[] = { {"clear", 0}, {"box", 6}, {"ball", 4}, {"capsule", 7} };
	const int	numkinds = (int)(sizeof(kinds) / sizeof(kinds[0]));
	float		v[7] = { 0 };
	int			ent, kind, i;

	if (argc < 5)
		Scene_Error ("too few words for", argv[2]);
	ent = Scene_Int (argv[3], 0, ge.max_edicts - 1);
	for (kind = 0; kind < numkinds && strcmp (argv[4], kinds[kind].name); kind++)
		;
	if (kind == numkinds)
	{
		Scene_Error ("not a shape:", argv[4]);
		return;
	}
	Scene_Need (argc, 2 + kinds[kind].values, argv[2]);
	for (i = 0; i < kinds[kind].values; i++)
		v[i] = Scene_Float (argv[5 + i]);
	if (kind == 3 ? Scene_NoCapsuleCall (argv[2]) : Scene_NoEntityTable (argv[2]))
		return;
	(gi.dprintf) ("eshape %d %d\n", ent, Scene_ShapeCall (ent, kind, v));
}

// `touching A B`: ShapeTouching of entities A and B, then `touching A B STATUS VALUE`
static void Scene_Touching (int argc, char **argv)
{
	int		a, b, status;
	int32_t	touching = -1;

	Scene_Need (argc, 2, argv[2]);
	a = Scene_Int (argv[3], 0, ge.max_edicts - 1);
	b = Scene_Int (argv[4], 0, ge.max_edicts - 1);
	if (Scene_NoEntityTable (argv[2]))
		return;
	status = entity_table->ShapeTouching (a, b, &touching);
	(gi.dprintf) ("touching %d %d %d %d\n", a, b, status, (int)touching);
}

// `sweepent ENT EX EY EZ MASK`: ShapeSweep of entity ENT to the end, then its result (Scene_PrintTrace, as
// `sweepent ENT mask=MASK status=S ...`)
static void Scene_SweepEntity (int argc, char **argv)
{
	kp_trace_draft1_t	r;
	vec3_t				end;
	int					ent, mask, status;

	Scene_Need (argc, 5, argv[2]);
	ent = Scene_Int (argv[3], 0, ge.max_edicts - 1);
	Scene_Vector (argv + 4, end);
	mask = Scene_Int (argv[7], -1, 0x7fffffff);
	if (Scene_NoEntityTable (argv[2]))
		return;
	status = entity_table->ShapeSweep (ent, end, mask, &r);
	Scene_PrintTrace ("sweepent", ent, mask, status, &r);
}

// `pangles PITCH YAW ROLL`: the angles of the player's own entity (the client the player line names), which the game
// sets nowhere else
static void Scene_PlayerAngles (int argc, char **argv)
{
	Scene_Need (argc, 3, argv[2]);
	Scene_Vector (argv + 3, Scene_Player (argv[2])->s.angles);
}

// verb's line for one check of count calls: ok when every status in s is expect and out_ok is true (the caller's
// word on their outputs); the line shows the first call's status
static void Probe_Statuses (const char *verb, const char *check, const int *s, int count, int expect, qboolean out_ok)
{
	int		i;

	for (i = 0; i < count; i++)
		if (s[i] != expect)
			out_ok = false;
	Probe_Result (verb, check, s[0], out_ok);
}

// a shapeprobe line for one check of count calls (Probe_Statuses)
static void Shapeprobe_Line (const char *check, const int *s, int count, int expect, qboolean out_ok)
{
	Probe_Statuses ("shapeprobe", check, s, count, expect, out_ok);
}

// a capprobe line for one check of count calls whose statuses must all be expect
static void Capprobe_Line (const char *check, const int *s, int count, int expect)
{
	Probe_Statuses ("capprobe", check, s, count, expect, true);
}

// ShapeSetBox's, ShapeSetBall's and ShapeClear's checks in the order of their statuses: numbers that are not entities
// the library may name (with bad values too), refused values, then ENT given a box, then a ball, then cleared
static void Shapeprobe_Set (int ent, int unused)
{
	const float	mn[3] = { -8, -8, -8 }, mx[3] = { 8, 8, 8 }, nan_v[3] = { 0, NAN, 0 }, inf_v[3] = { INFINITY, 8, 8 };
	const float	ninf_v[3] = { -8, -8, -INFINITY }, past[3] = { -4096.01f, -8, -8 }, flat[3] = { 8, -8, 8 };
	const float	thin[3] = { 8, -7.94f, 8 }, edge[3] = { 0, 4000, 0 };
	int			s[6];

	s[0] = entity_table->ShapeSetBox (0, mn, mx);
	s[1] = entity_table->ShapeSetBox (-1, mn, mx);
	s[2] = entity_table->ShapeSetBox (ge.num_edicts, mn, mx);
	s[3] = entity_table->ShapeSetBox (unused, NULL, NULL);
	Shapeprobe_Line ("setbox_entity", s, 4, KP_ENTITY_BAD_ENTITY, true);
	s[0] = entity_table->ShapeSetBox (ent, NULL, mx);
	s[1] = entity_table->ShapeSetBox (ent, mn, NULL);
	s[2] = entity_table->ShapeSetBox (ent, nan_v, mx);
	s[3] = entity_table->ShapeSetBox (ent, mn, inf_v);
	s[4] = entity_table->ShapeSetBox (ent, ninf_v, mx);
	s[5] = entity_table->ShapeSetBox (ent, past, mx);
	Shapeprobe_Line ("setbox_value", s, 6, KP_ENTITY_BAD_VALUE, true);
	s[0] = entity_table->ShapeSetBox (ent, mn, flat);		// a max equal to its min
	s[1] = entity_table->ShapeSetBox (ent, mn, thin);		// 0.06 above it: equal once rounded
	Shapeprobe_Line ("setbox_thin", s, 2, KP_ENTITY_BAD_VALUE, true);
	s[0] = entity_table->ShapeSetBox (ent, mn, mx);
	Shapeprobe_Line ("setbox_ok", s, 1, KP_ENTITY_OK, true);
	s[0] = entity_table->ShapeSetBall (unused, NULL, NAN);
	s[1] = entity_table->ShapeSetBall (0, mn, 4);
	Shapeprobe_Line ("setball_entity", s, 2, KP_ENTITY_BAD_ENTITY, true);
	s[0] = entity_table->ShapeSetBall (ent, NULL, 4);
	s[1] = entity_table->ShapeSetBall (ent, nan_v, 4);
	s[2] = entity_table->ShapeSetBall (ent, mn, NAN);
	s[3] = entity_table->ShapeSetBall (ent, mn, 0.06f);	// rounds to 0
	s[4] = entity_table->ShapeSetBall (ent, edge, 100);	// its cube past the bound
	Shapeprobe_Line ("setball_value", s, 5, KP_ENTITY_BAD_VALUE, true);
	s[0] = entity_table->ShapeSetBall (ent, mn, 4);
	Shapeprobe_Line ("setball_ok", s, 1, KP_ENTITY_OK, true);
	s[0] = entity_table->ShapeClear (unused);
	s[1] = entity_table->ShapeClear (ge.num_edicts);
	Shapeprobe_Line ("clear_entity", s, 2, KP_ENTITY_BAD_ENTITY, true);
	s[0] = entity_table->ShapeClear (ent);
	Shapeprobe_Line ("clear_ok", s, 1, KP_ENTITY_OK, true);
}

// ShapeTouching's and ShapeSweep's checks in the order of their statuses. A refused ShapeTouching must set *touching to
// 0, and a refused ShapeSweep must set its result to a trace that hit nothing
static void Shapeprobe_Query (int ent, int other, int bsp, int unused)
{
	const float			end[3] = { 1, 2, 3 }, nan_v[3] = { 0, NAN, 0 };
	kp_trace_draft1_t	r[2];
	int32_t				v[4] = { -1, -1, -1, -1 };
	int					s[4];

	s[0] = entity_table->ShapeTouching (0, other, &v[0]);
	s[1] = entity_table->ShapeTouching (ent, unused, &v[1]);
	s[2] = entity_table->ShapeTouching (ent, ge.num_edicts, &v[2]);
	s[3] = entity_table->ShapeTouching (ent, ent, &v[3]);
	Shapeprobe_Line ("touching_entity", s, 4, KP_ENTITY_BAD_ENTITY, !v[0] && !v[1] && !v[2] && !v[3]);
	s[0] = entity_table->ShapeTouching (ent, other, NULL);
	Shapeprobe_Line ("touching_value", s, 1, KP_ENTITY_BAD_VALUE, true);
	v[0] = -1;
	s[0] = entity_table->ShapeTouching (bsp, ent, &v[0]);
	Shapeprobe_Line ("touching_solid", s, 1, KP_ENTITY_BAD_SOLID, !v[0]);
	s[0] = entity_table->ShapeTouching (ent, other, &v[0]);
	Shapeprobe_Line ("touching_ok", s, 1, KP_ENTITY_OK, v[0] == 0 || v[0] == 1);
	s[0] = entity_table->ShapeSweep (unused, end, MASK_ALL, &r[0]);
	Shapeprobe_Line ("sweep_entity", s, 1, KP_ENTITY_BAD_ENTITY, Scene_ClearTrace (&r[0], end));
	s[0] = entity_table->ShapeSweep (ent, NULL, MASK_ALL, &r[0]);
	s[1] = entity_table->ShapeSweep (ent, nan_v, MASK_ALL, &r[1]);
	s[2] = entity_table->ShapeSweep (ent, end, MASK_ALL, NULL);
	Shapeprobe_Line ("sweep_value", s, 3, KP_ENTITY_BAD_VALUE,
		Scene_ClearTrace (&r[0], NULL) && Scene_ClearTrace (&r[1], NULL));
	s[0] = entity_table->ShapeSweep (bsp, end, MASK_ALL, &r[0]);
	Shapeprobe_Line ("sweep_solid", s, 1, KP_ENTITY_BAD_SOLID, Scene_ClearTrace (&r[0], end));
	s[0] = entity_table->ShapeSweep (ent, edicts[ent].s.origin, MASK_ALL, &r[0]);
	Shapeprobe_Line ("sweep_ok", s, 1, KP_ENTITY_OK, true);
}

// `shapeprobe ENT OTHER BSP`: the shape calls' checklist, one line for each check in the order of the header's rules
// (a refused call changes nothing); ENT and OTHER are entities in use that are not SOLID_BSP, BSP a SOLID_BSP one, and
// ENT ends with no shape
static void Scene_ShapeProbe (int argc, char **argv)
{
	int		ent, other, bsp, unused;

	Scene_Need (argc, 3, argv[2]);
	ent = Scene_Int (argv[3], 1, ge.max_edicts - 1);
	other = Scene_Int (argv[4], 1, ge.max_edicts - 1);
	bsp = Scene_Int (argv[5], 1, ge.max_edicts - 1);
	if (Scene_NoEntityTable (argv[2]))
		return;
	unused = Scene_UnusedEntity (argv[2]);
	Shapeprobe_Set (ent, unused);
	Shapeprobe_Query (ent, other, bsp, unused);
}

// `capprobe ENT`: ShapeSetCapsule's checklist, one line for each check in the order of the header's rules; ENT is an
// entity in use and ends with no shape
static void Scene_CapsuleProbe (int argc, char **argv)
{
	const float	a[3] = { -8, 0, 0 }, b[3] = { 8, 0, 0 }, nan_v[3] = { 0, NAN, 0 }, inf_v[3] = { INFINITY, 0, 0 };
	const float	past[3] = { -4096.01f, 0, 0 }, edge[3] = { 0, 4000, 0 }, origin[3] = { 0, 0, 0 };
	const float	near_origin[3] = { 0.03f, 0, 0 };
	int			ent, unused, s[8];

	Scene_Need (argc, 1, argv[2]);
	ent = Scene_Int (argv[3], 1, ge.max_edicts - 1);
	if (Scene_NoCapsuleCall (argv[2]))
		return;
	unused = Scene_UnusedEntity (argv[2]);
	s[0] = entity_table->ShapeSetCapsule (0, a, b, 4);
	s[1] = entity_table->ShapeSetCapsule (-1, a, b, 4);
	s[2] = entity_table->ShapeSetCapsule (ge.num_edicts, a, b, 4);
	s[3] = entity_table->ShapeSetCapsule (unused, NULL, NULL, NAN);
	Capprobe_Line ("setcapsule_entity", s, 4, KP_ENTITY_BAD_ENTITY);
	s[0] = entity_table->ShapeSetCapsule (ent, NULL, b, 4);
	s[1] = entity_table->ShapeSetCapsule (ent, a, NULL, 4);
	s[2] = entity_table->ShapeSetCapsule (ent, nan_v, b, 4);
	s[3] = entity_table->ShapeSetCapsule (ent, a, inf_v, 4);
	s[4] = entity_table->ShapeSetCapsule (ent, past, b, 4);
	s[5] = entity_table->ShapeSetCapsule (ent, a, b, NAN);
	s[6] = entity_table->ShapeSetCapsule (ent, a, b, 0.06f);	// rounds to 0
	s[7] = entity_table->ShapeSetCapsule (ent, a, edge, 100);	// edge plus the radius lies past the bound
	Capprobe_Line ("setcapsule_value", s, 8, KP_ENTITY_BAD_VALUE);
	s[0] = entity_table->ShapeSetCapsule (ent, a, b, 4);
	Capprobe_Line ("setcapsule_ok", s, 1, KP_ENTITY_OK);
	s[0] = entity_table->ShapeSetCapsule (ent, origin, near_origin, 4);	// 0.03 rounds to 0: a ball
	Capprobe_Line ("setcapsule_ball", s, 1, KP_ENTITY_OK);
	s[0] = entity_table->ShapeClear (ent);
	Capprobe_Line ("clear_ok", s, 1, KP_ENTITY_OK);
}

/*
==============================================================================

PART LAYOUTS

The layout calls of the entity table (game/kp_entity.h), on a level whose enttable line looked it up. A scene's
partlayout lines build the game's groups of a layout and define them (LayoutDefine is allowed only while the map spawns:
frame-0 lines), its elayout lines set an entity's layout number, and a layoutprobe line runs the layout calls' probe
checklist.

==============================================================================
*/

// each layout's groups as the game holds them, with room for one past the most a layout has (a call that
// LayoutDefine refuses), and their counts: emptied at each level
static kp_entity_layout_group_t	layout_groups[KP_ENTITY_LAYOUT_MAX + 1][KP_ENTITY_LAYOUT_GROUPS + 1];
static int						layout_counts[KP_ENTITY_LAYOUT_MAX + 1];

// a group from the sixteen words of a layout line: PARTS TURN YF PF YMIN YMAX PMIN PMAX PX PY PZ OX OY OZ FRULE FRAME
static void Layout_Group (char **w, kp_entity_layout_group_t *g)
{
	g->parts = Scene_Unsigned (w[0]);
	g->turn = Scene_Unsigned (w[1]);
	g->yaw_factor = Scene_Float (w[2]);
	g->pitch_factor = Scene_Float (w[3]);
	g->yaw_min = Scene_Float (w[4]);
	g->yaw_max = Scene_Float (w[5]);
	g->pitch_min = Scene_Float (w[6]);
	g->pitch_max = Scene_Float (w[7]);
	Scene_Vector (w + 8, g->pivot);
	Scene_Vector (w + 11, g->offset);
	g->frame_rule = Scene_Unsigned (w[14]);
	g->frame = Scene_Unsigned (w[15]);
}

// `partlayout L PARTS TURN YF PF YMIN YMAX PMIN PMAX PX PY PZ OX OY OZ FRULE FRAME` appends a group to the game's list
// of layout L and calls LayoutDefine with the list; `partlayout L clear` defines L with no groups. Both print
// `partlayout L STATUS` (`partlayout: no table` without the table), and a refused call leaves the list as it was
static void Scene_PartLayout (int argc, char **argv)
{
	int		layout, *count, status;

	if (argc != 5 && argc != 20)
		Scene_Error ("not the number of words for", argv[2]);
	layout = Scene_Int (argv[3], 0, KP_ENTITY_LAYOUT_MAX);
	if (argc == 5 && strcmp (argv[4], "clear"))
		Scene_Error ("not a part layout:", argv[4]);
	if (Scene_NoEntityTable (argv[2]))
		return;
	count = &layout_counts[layout];
	if (argc == 5)
	{
		status = entity_table->LayoutDefine (layout, NULL, 0);
		if (status == KP_ENTITY_OK)
			*count = 0;
	}
	else
	{
		Layout_Group (argv + 4, &layout_groups[layout][*count]);
		status = entity_table->LayoutDefine (layout, layout_groups[layout], *count + 1);
		if (status == KP_ENTITY_OK)
			(*count)++;
	}
	(gi.dprintf) ("partlayout %d %d\n", layout, status);
}

// `elayout ENT L`: LayoutSet of entity ENT, a client or not (the call's own checks decide whether it may have a
// number), then `elayout ENT STATUS`; `elayout: no table` when the level has no table
static void Scene_EntityLayout (int argc, char **argv)
{
	int		ent, layout;

	Scene_Need (argc, 2, argv[2]);
	ent = Scene_Int (argv[3], 0, ge.max_edicts - 1);
	layout = Scene_Int (argv[4], -65536, 65536);
	if (Scene_NoEntityTable (argv[2]))
		return;
	(gi.dprintf) ("elayout %d %d\n", ent, entity_table->LayoutSet (ent, layout));
}

// a layoutprobe line for a check whose status must be expect
static void Layoutprobe_Line (const char *check, int status, int expect)
{
	Probe_Result ("layoutprobe", check, status, status == expect);
}

// the probe's group: parts 0 and the model, turned by the direction within clamps, at fixed frame 1
static void Layoutprobe_Group (kp_entity_layout_group_t *g)
{
	memset (g, 0, sizeof(*g));
	g->parts = KP_ENTITY_LAYOUT_PART (0) | KP_ENTITY_LAYOUT_MODEL;
	g->turn = KP_ENTITY_LAYOUT_TURN_DIRECTION;
	g->yaw_factor = g->pitch_factor = 1;
	g->yaw_min = -60;
	g->yaw_max = 60;
	g->pitch_min = -45;
	g->pitch_max = 45;
	g->frame_rule = KP_ENTITY_LAYOUT_FRAME_FIXED;
	g->frame = 1;
}

// the KPNP table entries the level has left for its layouts: the bound less the configuration strings' and the four
// resource tables' at their sizes now (kp_tables.h's sum: 1952 and twice the models with the sounds and images)
static int Layoutprobe_Room (void)
{
	kp_tables_info_t	info;

	info.models = KP_TABLES_CLASSIC_MODELS;
	info.sounds = KP_TABLES_CLASSIC_SOUNDS;
	info.images = KP_TABLES_CLASSIC_IMAGES;
	if (wtab)
		wtab->SizesGet (&info);
	return KP_TABLES_MAX_ENTRIES - 1952 - 2 * info.models - info.sounds - info.images;
}

// the values LayoutDefine refuses with BAD_VALUE, a check each: a member of the probe's group set to a value its rules
// refuse
static const struct
{
	const char	*check;
	size_t		offset;
	float		value;
} layoutprobe_reals[] =
{
	{ "factor_nan", offsetof (kp_entity_layout_group_t, yaw_factor), NAN },
	{ "factor_past", offsetof (kp_entity_layout_group_t, pitch_factor), 16.5f },
	{ "clamp_inf", offsetof (kp_entity_layout_group_t, yaw_min), -INFINITY },
	{ "yaw_past", offsetof (kp_entity_layout_group_t, yaw_max), 181 },
	{ "pitch_past", offsetof (kp_entity_layout_group_t, pitch_min), -91 },
	{ "min_above_max", offsetof (kp_entity_layout_group_t, yaw_min), 61 },
	{ "pivot_past", offsetof (kp_entity_layout_group_t, pivot) + 2 * sizeof(float), 4097 },
	{ "offset_nan", offsetof (kp_entity_layout_group_t, offset), NAN }
};
static const struct
{
	const char	*check;
	size_t		offset;
	uint32_t	value;
} layoutprobe_words[] =
{
	{ "parts_zero", offsetof (kp_entity_layout_group_t, parts), 0 },
	{ "parts_past", offsetof (kp_entity_layout_group_t, parts), 0x400 },
	{ "turn_past", offsetof (kp_entity_layout_group_t, turn), 2 },
	{ "frame_rule_past", offsetof (kp_entity_layout_group_t, frame_rule), 2 },
	{ "frame_past", offsetof (kp_entity_layout_group_t, frame), 65536 }
};

// LayoutDefine's refusals of a bad count, bad groups and bad values. They use layout KP_ENTITY_LAYOUT_MAX, which has no
// room on a level at the bound, to show that the values are checked before the room
static void Layoutprobe_Values (void)
{
	kp_entity_layout_group_t	g[KP_ENTITY_LAYOUT_GROUPS + 1];
	size_t						i;

	for (i = 0; i < KP_ENTITY_LAYOUT_GROUPS + 1; i++)
		Layoutprobe_Group (&g[i]);
	Layoutprobe_Line ("count_past",
		entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX, g, KP_ENTITY_LAYOUT_GROUPS + 1), KP_ENTITY_BAD_VALUE);
	Layoutprobe_Line ("count_negative", entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX, g, -1), KP_ENTITY_BAD_VALUE);
	Layoutprobe_Line ("groups_null", entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX, NULL, 1), KP_ENTITY_BAD_VALUE);
	g[1].parts = KP_ENTITY_LAYOUT_PART (0);
	Layoutprobe_Line ("parts_shared", entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX, g, 2), KP_ENTITY_BAD_VALUE);
	for (i = 0; i < sizeof(layoutprobe_words) / sizeof(layoutprobe_words[0]); i++)
	{
		Layoutprobe_Group (&g[0]);
		memcpy ((byte *)&g[0] + layoutprobe_words[i].offset, &layoutprobe_words[i].value, sizeof(uint32_t));
		Layoutprobe_Line (layoutprobe_words[i].check, entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX, g, 1),
			KP_ENTITY_BAD_VALUE);
	}
	for (i = 0; i < sizeof(layoutprobe_reals) / sizeof(layoutprobe_reals[0]); i++)
	{
		Layoutprobe_Group (&g[0]);
		memcpy ((byte *)&g[0] + layoutprobe_reals[i].offset, &layoutprobe_reals[i].value, sizeof(float));
		Layoutprobe_Line (layoutprobe_reals[i].check, entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX, g, 1),
			KP_ENTITY_BAD_VALUE);
	}
}

// LayoutSet's checks in the order of its rules: the entity before the layout, then a layout that is not defined, and
// none
static void Layoutprobe_Entity (int ent, int unused)
{
	Layoutprobe_Line ("entity_world", entity_table->LayoutSet (0, 1), KP_ENTITY_BAD_ENTITY);
	Layoutprobe_Line ("entity_negative", entity_table->LayoutSet (-1, 1), KP_ENTITY_BAD_ENTITY);
	Layoutprobe_Line ("entity_past", entity_table->LayoutSet (ge.num_edicts, 1), KP_ENTITY_BAD_ENTITY);
	Layoutprobe_Line ("entity_unused", entity_table->LayoutSet (unused, 1), KP_ENTITY_BAD_ENTITY);
	Layoutprobe_Line ("entity_first", entity_table->LayoutSet (0, KP_ENTITY_LAYOUT_MAX + 1), KP_ENTITY_BAD_ENTITY);
	Layoutprobe_Line ("entity_layout_past", entity_table->LayoutSet (ent, KP_ENTITY_LAYOUT_MAX + 1),
		KP_ENTITY_BAD_LAYOUT);
	Layoutprobe_Line ("entity_layout_negative", entity_table->LayoutSet (ent, -1), KP_ENTITY_BAD_LAYOUT);
	Layoutprobe_Line ("entity_not_set", entity_table->LayoutSet (ent, KP_ENTITY_LAYOUT_MAX), KP_ENTITY_OK);
	Layoutprobe_Line ("entity_none", entity_table->LayoutSet (ent, 0), KP_ENTITY_OK);
}

// `layoutprobe ENT late`, of a frame after 0: LayoutDefine refused with BAD_TIME, before its other checks (late,
// late_first); LayoutSet of ENT still answers OK, set and then removed (entity_late)
static void Layoutprobe_Late (int ent)
{
	kp_entity_layout_group_t	g;
	int							set;

	Layoutprobe_Group (&g);
	Layoutprobe_Line ("late", entity_table->LayoutDefine (1, &g, 1), KP_ENTITY_BAD_TIME);
	Layoutprobe_Line ("late_first", entity_table->LayoutDefine (0, NULL, KP_ENTITY_LAYOUT_GROUPS + 1),
		KP_ENTITY_BAD_TIME);
	set = entity_table->LayoutSet (ent, 1);
	Probe_Result ("layoutprobe", "entity_late", set,
		set == KP_ENTITY_OK && entity_table->LayoutSet (ent, 0) == KP_ENTITY_OK);
}

// `layoutprobe ENT` (frame 0, before any layout is defined): the layout calls' checklist, one line for each check in
// the order of the header's rules; ENT ends with no number and the level with no layout. `layoutprobe ENT late`:
// Layoutprobe_Late. `layoutprobe: no table` without the table
static void Scene_LayoutProbe (int argc, char **argv)
{
	kp_entity_layout_group_t	g;
	int							ent, room;

	if (argc != 4 && (argc != 5 || strcmp (argv[4], "late")))
		Scene_Error ("not the words for", argv[2]);
	ent = Scene_Int (argv[3], 1, ge.max_edicts - 1);
	if (Scene_NoEntityTable (argv[2]))
		return;
	if (argc == 5)
	{
		Layoutprobe_Late (ent);
		return;
	}
	Layoutprobe_Group (&g);
	room = Layoutprobe_Room ();
	Layoutprobe_Line ("layout_zero", entity_table->LayoutDefine (0, &g, 1), KP_ENTITY_BAD_LAYOUT);
	Layoutprobe_Line ("layout_past", entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX + 1, &g, 1),
		KP_ENTITY_BAD_LAYOUT);
	Layoutprobe_Line ("layout_negative", entity_table->LayoutDefine (-1, &g, 1), KP_ENTITY_BAD_LAYOUT);
	Layoutprobe_Line ("layout_first", entity_table->LayoutDefine (0, NULL, KP_ENTITY_LAYOUT_GROUPS + 1),
		KP_ENTITY_BAD_LAYOUT);
	Layoutprobe_Values ();
	Layoutprobe_Line ("room", entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX, &g, 1),
		room > KP_ENTITY_LAYOUT_MAX ? KP_ENTITY_OK : KP_ENTITY_NO_ROOM);
	Layoutprobe_Line ("empty", entity_table->LayoutDefine (KP_ENTITY_LAYOUT_MAX, NULL, 0), KP_ENTITY_OK);
	Layoutprobe_Line ("set_ok", entity_table->LayoutDefine (1, &g, 1), room > 1 ? KP_ENTITY_OK : KP_ENTITY_NO_ROOM);
	Layoutprobe_Line ("clear_ok", entity_table->LayoutDefine (1, NULL, 0), KP_ENTITY_OK);
	Layoutprobe_Entity (ent, Scene_UnusedEntity (argv[2]));
}

/*
==============================================================================

LIGHTS

The light calls of the entity table (game/kp_entity.h), on a level whose enttable line looked it up and whose server's
table has them. A scene's lightdef lines define a light number's lights (LightDefine is allowed only while the map
spawns: frame-0 lines), its lightset lines set an entity's light number, and a lightprobe line runs the light calls'
probe checklist.

==============================================================================
*/

// true, after printing `VERB: no table`, when the level has no entity table or its table has no light calls
static qboolean Scene_NoLightCalls (const char *verb)
{
	if (entity_table && KP_ENTITY_HAS (entity_table, LightSet))
		return false;
	(gi.dprintf) ("%s: no table\n", verb);
	return true;
}

// `lightdef N "TEXT"`: LightDefine of light number N with TEXT, each ' in it read as " (a scene's word cannot hold a
// double quote), then `lightdef STATUS`
static void Scene_LightDefine (int argc, char **argv)
{
	char	*c;
	int		light;

	Scene_Need (argc, 2, argv[2]);
	light = Scene_Int (argv[3], -65536, 65536);
	if (Scene_NoLightCalls (argv[2]))
		return;
	for (c = argv[4]; *c; c++)
		if (*c == '\'')
			*c = '"';
	(gi.dprintf) ("lightdef %d\n", entity_table->LightDefine (light, argv[4]));
}

// `lightset ENT N`: LightSet of entity ENT, a client or not (the call's own checks decide whether it may have a
// number), then `lightset STATUS`
static void Scene_LightSet (int argc, char **argv)
{
	int		ent, light;

	Scene_Need (argc, 2, argv[2]);
	ent = Scene_Int (argv[3], 0, ge.max_edicts - 1);
	light = Scene_Int (argv[4], -65536, 65536);
	if (Scene_NoLightCalls (argv[2]))
		return;
	(gi.dprintf) ("lightset %d\n", entity_table->LightSet (ent, light));
}

// a lightprobe line for a check whose status must be expect
static void Lightprobe_Line (const char *check, int status, int expect)
{
	Probe_Result ("lightprobe", check, status, status == expect);
}

// the texts LightDefine refuses with BAD_VALUE, a check each: one for each kind of text the header's rules refuse
static const struct
{
	const char	*check;
	const char	*text;
} lightprobe_texts[] =
{
	{ "key_twice", "{ kind spot kind point }" },
	{ "key_unknown", "{ brightness 2 }" },
	{ "not_a_number", "{ range far }" },
	{ "range_past", "{ range 65537 }" },
	{ "cone_past", "{ kind spot cone 171 }" },
	{ "color_past", "{ color \"1 1 16.5\" }" },
	{ "cookie_dots", "{ kind spot cookie pics/../lens.png }" },
	{ "not_closed", "{ kind spot" },
	{ "outside", "kind spot" }
};

// count lights of LightDefine's defaults ("{ } " blocks: COM_Parse reads "{}" or "}{" as one word) into text, which
// holds 4 * count + 1 bytes
static const char *Lightprobe_Blocks (char *text, int count)
{
	int		i;

	for (i = 0; i < count; i++)
		memcpy (text + 4 * i, "{ } ", 4);
	text[4 * count] = 0;
	return text;
}

// LightDefine's refusals of a bad text, on light number KP_ENTITY_LIGHT_MAX, which has no room on a level at the
// bound, to show that the text is checked before the room; then of an entry past KP_ENTITY_LIGHT_ENTRY_MAX on light
// number 1 (256 lights of 256 bytes each), and the longest entry the engine's protocol library sends today (127
// lights). Both numbers end with no lights
static void Lightprobe_Values (int room)
{
	static char	blocks[4 * 256 + 1];
	size_t		i;

	Lightprobe_Line ("text_null", entity_table->LightDefine (KP_ENTITY_LIGHT_MAX, NULL), KP_ENTITY_BAD_VALUE);
	for (i = 0; i < sizeof(lightprobe_texts) / sizeof(lightprobe_texts[0]); i++)
		Lightprobe_Line (lightprobe_texts[i].check,
			entity_table->LightDefine (KP_ENTITY_LIGHT_MAX, lightprobe_texts[i].text), KP_ENTITY_BAD_VALUE);
	Lightprobe_Line ("entry_past", entity_table->LightDefine (1, Lightprobe_Blocks (blocks, 256)), KP_ENTITY_NO_ROOM);
	Lightprobe_Line ("entry_bound", entity_table->LightDefine (1, Lightprobe_Blocks (blocks, 127)),
		room > 1 ? KP_ENTITY_OK : KP_ENTITY_NO_ROOM);
	Lightprobe_Line ("entry_empty", entity_table->LightDefine (1, ""), KP_ENTITY_OK);
}

// LightSet's checks in the order of its rules: the entity before the light number, then a number that is not defined,
// and none
static void Lightprobe_Entity (int ent, int unused)
{
	Lightprobe_Line ("entity_world", entity_table->LightSet (0, 1), KP_ENTITY_BAD_ENTITY);
	Lightprobe_Line ("entity_negative", entity_table->LightSet (-1, 1), KP_ENTITY_BAD_ENTITY);
	Lightprobe_Line ("entity_past", entity_table->LightSet (ge.num_edicts, 1), KP_ENTITY_BAD_ENTITY);
	Lightprobe_Line ("entity_unused", entity_table->LightSet (unused, 1), KP_ENTITY_BAD_ENTITY);
	Lightprobe_Line ("entity_first", entity_table->LightSet (0, KP_ENTITY_LIGHT_MAX + 1), KP_ENTITY_BAD_ENTITY);
	Lightprobe_Line ("entity_light_past", entity_table->LightSet (ent, KP_ENTITY_LIGHT_MAX + 1), KP_ENTITY_BAD_LIGHT);
	Lightprobe_Line ("entity_light_negative", entity_table->LightSet (ent, -1), KP_ENTITY_BAD_LIGHT);
	Lightprobe_Line ("entity_not_set", entity_table->LightSet (ent, KP_ENTITY_LIGHT_MAX), KP_ENTITY_OK);
	Lightprobe_Line ("entity_none", entity_table->LightSet (ent, 0), KP_ENTITY_OK);
}

// `lightprobe ENT late`, of a frame after 0: LightDefine refused with BAD_TIME, before its other checks (late,
// late_first); LightSet of ENT still answers OK, set and then removed (entity_late)
static void Lightprobe_Late (int ent)
{
	int		set;

	Lightprobe_Line ("late", entity_table->LightDefine (1, "{ }"), KP_ENTITY_BAD_TIME);
	Lightprobe_Line ("late_first", entity_table->LightDefine (0, NULL), KP_ENTITY_BAD_TIME);
	set = entity_table->LightSet (ent, 1);
	Probe_Result ("lightprobe", "entity_late", set,
		set == KP_ENTITY_OK && entity_table->LightSet (ent, 0) == KP_ENTITY_OK);
}

// `lightprobe ENT` (frame 0, before any light or layout is defined): the light calls' checklist, one line for each
// check in the order of the header's rules; ENT ends with no number and the level with no light. `lightprobe ENT late`:
// Lightprobe_Late. `lightprobe: no table` without the light calls
static void Scene_LightProbe (int argc, char **argv)
{
	int		ent, room;

	if (argc != 4 && (argc != 5 || strcmp (argv[4], "late")))
		Scene_Error ("not the words for", argv[2]);
	ent = Scene_Int (argv[3], 1, ge.max_edicts - 1);
	if (Scene_NoLightCalls (argv[2]))
		return;
	if (argc == 5)
	{
		Lightprobe_Late (ent);
		return;
	}
	room = Layoutprobe_Room ();
	Lightprobe_Line ("light_zero", entity_table->LightDefine (0, "{ }"), KP_ENTITY_BAD_LIGHT);
	Lightprobe_Line ("light_past", entity_table->LightDefine (KP_ENTITY_LIGHT_MAX + 1, "{ }"), KP_ENTITY_BAD_LIGHT);
	Lightprobe_Line ("light_negative", entity_table->LightDefine (-1, "{ }"), KP_ENTITY_BAD_LIGHT);
	Lightprobe_Line ("light_first", entity_table->LightDefine (0, NULL), KP_ENTITY_BAD_LIGHT);
	Lightprobe_Values (room);
	Lightprobe_Line ("room", entity_table->LightDefine (KP_ENTITY_LIGHT_MAX, "{ }"),
		room > KP_ENTITY_LIGHT_MAX ? KP_ENTITY_OK : KP_ENTITY_NO_ROOM);
	Lightprobe_Line ("empty", entity_table->LightDefine (KP_ENTITY_LIGHT_MAX, ""), KP_ENTITY_OK);
	Lightprobe_Line ("set_ok", entity_table->LightDefine (1, "{ }"), room > 1 ? KP_ENTITY_OK : KP_ENTITY_NO_ROOM);
	Lightprobe_Line ("clear_ok", entity_table->LightDefine (1, ""), KP_ENTITY_OK);
	Lightprobe_Entity (ent, Scene_UnusedEntity (argv[2]));
}

// `spawntext`: the length and FNV-1a hash of the entity text the level's SpawnEntities was given, as `spawntext LENGTH
// HASH`, for a scenario to compare with the map's entity lump
static void Scene_SpawnText (int argc, char **argv)
{
	Scene_Need (argc, 0, argv[2]);
	(gi.dprintf) ("spawntext %u %08x\n", spawn_text_length, spawn_text_hash);
}

#define MAX_WATCHED		4

// the triggers the level's trigger lines watch: for each player, whether the last frame found the trigger in the
// player's box (bit 0) and touching the player (bit 1)
static struct
{
	int		entity;
	byte	in[64];
} watched[MAX_WATCHED];
static int	numwatched;

// `trigger ENT`: from the next frame on the game tests trigger ENT against every player in the game as a game finds its
// triggers' touches (Scene_Triggers)
static void Scene_Trigger (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	if (numwatched == MAX_WATCHED)
		Scene_Error ("too many triggers for", argv[2]);
	memset (&watched[numwatched], 0, sizeof(watched[0]));
	watched[numwatched++].entity = Scene_Int (argv[3], maxclients + 1, ge.max_edicts - 1);
}

// whether gi.BoxEdicts finds trigger among the triggers in the bounds of ent
static qboolean Trigger_InBox (edict_t *ent, const edict_t *trigger)
{
	static edict_t	*list[MAX_EDICTS];
	int				i, n = gi.BoxEdicts (ent->absmin, ent->absmax, list, MAX_EDICTS, AREA_TRIGGERS);

	for (i = 0; i < n; i++)
		if (list[i] == trigger)
			return true;
	return false;
}

// `VERB TRIGGER PLAYER` when a test's answer became true, `unVERB TRIGGER PLAYER` when it became false
static void Trigger_Print (const char *verb, int trigger, int player, int was, int now)
{
	if (was != now)
		(gi.dprintf) ("%s%s %d %d\n", now ? "" : "un", verb, trigger, player);
}

// each frame, each watched trigger against each player: gi.BoxEdicts of the player's bounds (`touchbox`), then, when it
// finds the trigger and the level has the entity table, ShapeTouching of the player and the trigger (`touch`)
static void Scene_Triggers (void)
{
	int		w, p, now, t;
	int32_t	touching;

	for (w = 0; w < numwatched; w++)
	{
		t = watched[w].entity;
		for (p = 1; p <= maxclients && p < 64; p++)
		{
			if (!edicts[p].inuse)
				continue;
			now = Trigger_InBox (&edicts[p], &edicts[t]);
			if (now && entity_table && entity_table->ShapeTouching (p, t, &touching) == KP_ENTITY_OK && touching)
				now |= 2;
			Trigger_Print ("touchbox", t, p, watched[w].in[p] & 1, now & 1);
			Trigger_Print ("touch", t, p, watched[w].in[p] >> 1, now >> 1);
			watched[w].in[p] = (byte)now;
		}
	}
}

static void Scene_Spawn (int argc, char **argv)
{
	edict_t	*ent;

	Scene_Need (argc, 5, argv[2]);
	ent = Scene_Entity (argv[3]);
	ent->inuse = true;
	ent->s.modelindex = Scene_Model (argv[4]);
	Scene_Vector (argv + 5, ent->s.origin);
	VectorCopy (ent->s.origin, ent->s.old_origin);
	gi.linkentity (ent);
}

static void Scene_Remove (int argc, char **argv)
{
	edict_t	*ent;

	Scene_Need (argc, 1, argv[2]);
	ent = Scene_Entity (argv[3]);
	gi.unlinkentity (ent);
	ent->inuse = false;
	memset (&ent->s, 0, sizeof(ent->s));
	memset (&glides[ent - edicts], 0, sizeof(glide_t));
}

static void Scene_Glide (int argc, char **argv)
{
	glide_t	*g;

	Scene_Need (argc, 8, argv[2]);
	g = &glides[Scene_Entity (argv[3]) - edicts];
	Scene_Vector (argv + 4, g->move);
	Scene_Vector (argv + 7, g->turn);
	g->frames = Scene_Int (argv[10], 1, 1000);
}

static void Scene_Precache (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	Scene_Model (argv[3]);
}

static void Scene_Image (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	if (strlen (argv[3]) >= MAX_QPATH)
		Scene_Error ("not a picture name:", argv[3]);
	gi.imageindex (argv[3]);
}

static void Scene_Print (int argc, char **argv)
{
	Scene_Need (argc, 2, argv[2]);
	gi.bprintf (Scene_Int (argv[3], PRINT_LOW, PRINT_CHAT), "%.200s\n", argv[4]);
}

static void Scene_ClientPrint (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	gi.cprintf (Scene_Player (argv[2]), PRINT_HIGH, "%.200s\n", argv[3]);
}

static void Scene_Flood (int argc, char **argv)
{
	edict_t	*ent;
	int		i, count;

	Scene_Need (argc, 3, argv[2]);
	ent = Scene_Slot (argv[3]);
	count = Scene_Int (argv[4], 1, 200);
	for (i = 0; i < count; i++)
		gi.cprintf (ent, PRINT_HIGH, "%.200s\n", argv[5]);
}

static void Scene_Center (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	gi.centerprintf (Scene_Player (argv[2]), "%.200s", argv[3]);
}

// layout, or layout_u: the same sent unreliable
static void Scene_Layout (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	gi.WriteByte (SVC_LAYOUT);
	gi.WriteString (argv[3]);
	gi.unicast (Scene_Player (argv[2]), !strcmp (argv[2], "layout"));
}

// cprint_u: a print to the player sent unreliable, its text as given (the scene ends it with a new line)
static void Scene_ClientPrintUnreliable (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	gi.WriteByte (SVC_PRINT);
	gi.WriteByte (PRINT_HIGH);
	gi.WriteString (argv[3]);
	gi.unicast (Scene_Player (argv[2]), false);
}

static void Scene_PlayerStuff (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	Scene_Stuff (Scene_Player (argv[2]), argv[3]);
}

static void Scene_SetPlayer (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	scene_player = Scene_Int (argv[3], 1, maxclients);
}

static void Scene_EntitySound (int argc, char **argv)
{
	edict_t	*ent;

	Scene_Need (argc, 6, argv[2]);
	ent = Scene_Any (argv[3]);
	gi.sound (ent, Scene_Int (argv[4], 0, 255), Scene_Sound (argv[5]), Scene_Range (argv[6], 0, 1),
		Scene_Range (argv[7], 0, 4), Scene_Range (argv[8], 0, 0.255f));
}

static void Scene_PositionedSound (int argc, char **argv)
{
	vec3_t	origin;

	Scene_Need (argc, 7, argv[2]);
	Scene_Vector (argv + 3, origin);
	gi.positioned_sound (origin, &edicts[0], Scene_Int (argv[6], 0, 255), Scene_Sound (argv[7]),
		Scene_Range (argv[8], 0, 1), Scene_Range (argv[9], 0, 4), 0);
}

static void Scene_TempEntityMessage (int argc, char **argv)
{
	Scene_Message (argc, argv, SVC_TEMP_ENTITY);
}

static void Scene_AnyMessage (int argc, char **argv)
{
	Scene_Message (argc, argv, -1);
}

static void Scene_CommandLog (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	cmdlog = Scene_Int (argv[3], 0, 1);
}

static void Scene_Guns (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	guns = Scene_Int (argv[3], 0, 1);
}

static void Scene_Teleport (int argc, char **argv)
{
	edict_t	*ent;

	Scene_Need (argc, 3, argv[2]);
	ent = Scene_Player (argv[2]);
	Scene_Origin (ent, argv + 3);
	ent->s.event = EV_PLAYER_TELEPORT;
}

static void Scene_Event (int argc, char **argv)
{
	edict_t	*ent;

	Scene_Need (argc, 2, argv[2]);
	ent = Scene_Entity (argv[3]);
	ent->inuse = true;
	ent->s.event = Scene_Int (argv[4], EV_ITEM_RESPAWN, EV_OTHER_TELEPORT);
	gi.linkentity (ent);
}

static void Scene_Rates (int argc, char **argv)
{
	int		i;

	Scene_Need (argc, 0, argv[2]);
	for (i = 1; i <= maxclients; i++)
		if (edicts[i].inuse)
			PrintRate (&edicts[i]);
}

static void Scene_Idle (int argc, char **argv)
{
	Scene_Need (argc, 0, argv[2]);
	gi.cvar_forceset ("g_idle", "1");
}

static void Scene_TablesProbe (int argc, char **argv)
{
	Scene_Need (argc, 0, argv[2]);
	Tables_Probe ();
}

static void Scene_Portal (int argc, char **argv)
{
	Scene_Need (argc, 2, argv[2]);
	gi.SetAreaPortalState (Scene_Int (argv[3], 1, 1), !strcmp (argv[4], "open"));
}

static void Scene_BoundsClear (int argc, char **argv)
{
	Scene_Need (argc, 0, argv[2]);
	gi.ClearObjectBoundsCached ();
	numbounds = 0;
}

static void Scene_Dead (int argc, char **argv)
{
	edict_t	*ent;

	Scene_Need (argc, 1, argv[2]);
	ent = Scene_Entity (argv[3]);
	ent->svflags |= SVF_DEADMONSTER;
	gi.linkentity (ent);
}

// the solid changes and the entity is not linked again, as a game may do
static void Scene_Solid (int argc, char **argv)
{
	Scene_Need (argc, 2, argv[2]);
	Scene_Entity (argv[3])->solid = (solid_t)Scene_Int (argv[4], SOLID_NOT, SOLID_BSP);
}

static void Scene_Unlink (int argc, char **argv)
{
	Scene_Need (argc, 1, argv[2]);
	gi.unlinkentity (Scene_Entity (argv[3]));
}

// ends the map, changemap MAP by the command gamemap MAP and load NAME by the command load NAME (the save's level is the
// next map): nothing more runs until the next
static void Scene_ChangeMap (int argc, char **argv)
{
	char	text[MAX_QPATH + 16];

	Scene_Need (argc, 1, argv[2]);
	if (strlen (argv[3]) >= MAX_QPATH)
		Scene_Error ("not a map or save name:", argv[3]);
	snprintf (text, sizeof(text), "%s %s\n", strcmp (argv[2], "load") ? "gamemap" : "load", argv[3]);
	gi.AddCommandString (text);
	scene_halted = true;
}

// the sv verbs (tests/README.md, "The client scenes", lists them with their words): each runs its line, argv[2] the verb
static const struct
{
	const char	*name;
	void		(*run) (int argc, char **argv);
} scene_verbs[] =
{
	{ "spawn", Scene_Spawn },
	{ "remove", Scene_Remove },
	{ "set", Scene_Set },
	{ "glide", Scene_Glide },
	{ "cs", Scene_Configstring },
	{ "model", Scene_Precache },
	{ "image", Scene_Image },
	{ "print", Scene_Print },
	{ "cprint", Scene_ClientPrint },
	{ "flood", Scene_Flood },
	{ "center", Scene_Center },
	{ "layout", Scene_Layout },
	{ "layout_u", Scene_Layout },
	{ "cprint_u", Scene_ClientPrintUnreliable },
	{ "inventory", Scene_Inventory },
	{ "stuff", Scene_PlayerStuff },
	{ "beginstuff", Scene_BeginStuff },
	{ "player", Scene_SetPlayer },
	{ "sound", Scene_EntitySound },
	{ "psound", Scene_PositionedSound },
	{ "tent", Scene_TempEntity },
	{ "te", Scene_TempEntityMessage },
	{ "msg", Scene_AnyMessage },
	{ "mflash", Scene_MuzzleFlash },
	{ "damage", Scene_Damage },
	{ "respawn", Scene_Respawn },
	{ "cmdlog", Scene_CommandLog },
	{ "guns", Scene_Guns },
	{ "teleport", Scene_Teleport },
	{ "event", Scene_Event },
	{ "rates", Scene_Rates },
	{ "idle", Scene_Idle },
	{ "ps", Scene_Ps },
	{ "wide", Scene_Wide },
	{ "wideprobe", Scene_WideProbe },
	{ "moverun", Scene_MoveRun },
	{ "tables", Scene_Tables },
	{ "register", Tables_Register },
	{ "tablesprobe", Scene_TablesProbe },
	{ "portal", Scene_Portal },
	{ "bounds", Scene_Bounds },
	{ "boundsframes", Scene_BoundsFrames },
	{ "boundsclear", Scene_BoundsClear },
	{ "shape", Scene_Shape },
	{ "dead", Scene_Dead },
	{ "solid", Scene_Solid },
	{ "unlink", Scene_Unlink },
	{ "traceent", Scene_TraceEntity },
	{ "trace", Scene_Trace },
	{ "tracebad", Scene_TraceBad },
	{ "soundext", Scene_SoundExt },
	{ "soundprobe", Scene_SoundProbe },
	{ "fileload", Scene_FileLoad },
	{ "filekeep", Scene_FileKeep },
	{ "filesource", Scene_FileSource },
	{ "filebad", Scene_FileBad },
	{ "hudtable", Scene_Hud },
	{ "hudshown", Scene_Hud },
	{ "hudset", Scene_Hud },
	{ "hudtext", Scene_Hud },
	{ "hudvalue", Scene_Hud },
	{ "hudremove", Scene_Hud },
	{ "hudclear", Scene_Hud },
	{ "hudfill", Scene_Hud },
	{ "hudbind", Scene_Hud },
	{ "enttable", Scene_EntityTable },
	{ "dir", Scene_Direction },
	{ "dirprobe", Scene_DirectionProbe },
	{ "eshape", Scene_EntityShape },
	{ "touching", Scene_Touching },
	{ "sweepent", Scene_SweepEntity },
	{ "pangles", Scene_PlayerAngles },
	{ "shapeprobe", Scene_ShapeProbe },
	{ "capprobe", Scene_CapsuleProbe },
	{ "partlayout", Scene_PartLayout },
	{ "elayout", Scene_EntityLayout },
	{ "layoutprobe", Scene_LayoutProbe },
	{ "lightdef", Scene_LightDefine },
	{ "lightset", Scene_LightSet },
	{ "lightprobe", Scene_LightProbe },
	{ "spawntext", Scene_SpawnText },
	{ "trigger", Scene_Trigger },
	{ "declaretables", Scene_DeclareTables },
	{ "changemap", Scene_ChangeMap },
	{ "load", Scene_ChangeMap }
};

// runs one sv line
static void Scene_Run (int argc, char **argv)
{
	int		i;

	for (i = 0; i < (int)(sizeof(scene_verbs) / sizeof(scene_verbs[0])); i++)
		if (!strcmp (argv[2], scene_verbs[i].name))
		{
			scene_verbs[i].run (argc, argv);
			return;
		}
	Scene_Error ("not a verb:", argv[2]);
}

// runs the lines of the map up to this frame
static void Scene_Frame (void)
{
	int		argc;

	while (!scene_halted && scene_next < scene_count)
	{
		strcpy (scene_cut, scene_lines[scene_next].text);
		argc = Scene_Split (scene_cut, scene_argv);
		if (Scene_Int (scene_argv[1], 0, 100000) > framenum)
			return;
		scene_line = scene_lines[scene_next++].number;
		Scene_Run (argc, scene_argv);
	}
}

// the glides, and each entity's old origin, which the client starts an entity it had not seen from
static void Scene_Move (void)
{
	edict_t	*ent;
	glide_t	*g;
	int		i;

	for (i = maxclients + 1; i < ge.num_edicts; i++)
	{
		ent = &edicts[i];
		if (!ent->inuse)
			continue;
		VectorCopy (ent->s.origin, ent->s.old_origin);
		g = &glides[i];
		if (!g->frames)
			continue;
		VectorAdd (ent->s.origin, g->move, ent->s.origin);
		VectorAdd (ent->s.angles, g->turn, ent->s.angles);
		g->frames--;
		gi.linkentity (ent);
	}
}

// keeps the scene's sv lines, once for the run (the game starts again when a server does), and checks their frames
static void Scene_Load (void)
{
	static char	*text;
	const char	*scene = Host_Scene (), *t;
	char		*s, *end;
	int			n, argc, frame, last = 0;
	size_t		lines = 0, longest = 0, len;

	if (text || !scene)
		return;
	scene_on = true;
	if (!*scene)
		return;		// nothing to keep (a game library's scene): the copy would outlive the library, which kphost unloads
	for (t = scene; *t; t += len + (t[len] == '\n'), lines++)
	{	// the lines and the longest, for the sizes of what keeps and splits them
		len = strcspn (t, "\n");
		longest = len > longest ? len : longest;
	}
	text = malloc (strlen (scene) + 1);
	scene_lines = malloc (lines * sizeof(*scene_lines));
	scene_cut = malloc (longest + 1);
	scene_argv = malloc ((longest / 2 + 1) * sizeof(*scene_argv));
	if (!text || !scene_lines || !scene_cut || !scene_argv)
	{
		gi.error ("scene: out of memory");
		return;
	}
	strcpy (text, scene);
	for (s = text, n = 1; *s; s = end, n++)
	{
		end = s + strcspn (s, "\n");
		if (*end)
			*end++ = 0;
		s[strcspn (s, "\r")] = 0;
		while (*s == ' ' || *s == '\t')
			s++;
		if (strncmp (s, "sv ", 3))
			continue;
		scene_line = n;
		strcpy (scene_cut, s);
		argc = Scene_Split (scene_cut, scene_argv);
		if (argc < 3)
		{
			Scene_Error ("no frame or no verb:", s);
			continue;
		}
		frame = Scene_Int (scene_argv[1], 0, 100000);
		if (frame < last)
			Scene_Error ("its frame is before the line above's:", scene_argv[1]);
		if (!strcmp (scene_argv[2], "features"))
		{	// read here, not at its frame: the game sets its features in its Init, before the map is spawned
			Scene_Need (argc, 1, scene_argv[2]);
			if (frame)
				Scene_Error ("features is a line of frame 0:", scene_argv[1]);
			scene_features = Scene_Flags (scene_argv[3], GMF_VARIABLE_FPS);
			continue;
		}
		if (!strcmp (scene_argv[2], "edicts"))
		{	// read here, not at its frame: the game sets its entity limit in its Init
			Scene_Need (argc, 1, scene_argv[2]);
			if (frame)
				Scene_Error ("edicts is a line of frame 0:", scene_argv[1]);
			scene_edicts = Scene_Int (scene_argv[3], 1, 0x10000);
			continue;
		}
		last = Scene_EndsMap (scene_argv[2]) ? 0 : frame;
		scene_lines[scene_count].text = s;
		scene_lines[scene_count++].number = n;
	}
}

static void Game_ClientUserinfoChanged (edict_t *ent, char *userinfo)
{
	char	*name = Name (ent);
	char	skin[MAX_QPATH];

	snprintf (name, sizeof(names[0]), "%s", Info_ValueForKey (userinfo, "name"));
	snprintf (skin, sizeof(skin), "%s\\%s", name, Info_ValueForKey (userinfo, "skin"));
	gi.configstring (CS_PLAYERSKINS + (int)(ent - edicts) - 1, skin);
}

static qboolean Game_ClientConnect (edict_t *ent, char *userinfo)
{
	// a client named "refused" is refused, as a game refuses a banned player, with the reason in rejmsg (kpded2)
	if (!strcmp (Info_ValueForKey (userinfo, "name"), "refused"))
	{
		Info_SetValueForKey (userinfo, "rejmsg", "refused by the stub game");
		return false;
	}
	ent->client = (gclient_t *)Client (ent);
	memset (Client (ent), 0, sizeof(game_client_t));
	Game_ClientUserinfoChanged (ent, userinfo);
	return true;
}

static void Game_ClientBegin (edict_t *ent)
{
	gclient_t	*client = ent->client;

	ent->inuse = true;
	ent->s.modelindex = 255;
	ent->solid = SOLID_BBOX;
	ent->clipmask = MASK_PLAYERSOLID;
	VectorSet (ent->mins, -16, -16, -24);
	VectorSet (ent->maxs, 16, 16, 48);
	Place (ent);
	client->ps.fov = 90;
	gi.linkentity (ent);
	if (scene_beginstuff[0])
		Scene_Stuff (ent, scene_beginstuff);
	gi.bprintf (PRINT_HIGH, "%s entered the game\n", Name (ent));
	PrintRate (ent);
	if (level_wide)
		Wide_Begin (ent);
}

static void Game_ClientDisconnect (edict_t *ent)
{
	if (!ent->client)
		return;
	gi.unlinkentity (ent);
	ent->inuse = false;
	ent->solid = SOLID_NOT;
	ent->s.modelindex = 0;
	gi.configstring (CS_PLAYERSKINS + (int)(ent - edicts) - 1, "");
}

static trace_t Game_PmTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	return gi.trace (start, mins, maxs, end, pm_passent, MASK_PLAYERSOLID);
}

// cmdlog: a line when the moves of a client's command change (`move FORWARD SIDE UP BUTTONS`) and for each impulse (`impulse N`)
static void Game_LogCommand (edict_t *ent, usercmd_t *ucmd)
{
	int		n = (int)(ent - edicts) & 63;

	if (ucmd->forwardmove != cmdlast[n].forward || ucmd->sidemove != cmdlast[n].side || ucmd->upmove != cmdlast[n].up ||
		ucmd->buttons != cmdlast[n].buttons)
	{
		cmdlast[n].forward = ucmd->forwardmove;
		cmdlast[n].side = ucmd->sidemove;
		cmdlast[n].up = ucmd->upmove;
		cmdlast[n].buttons = ucmd->buttons;
		gi.cprintf (ent, PRINT_HIGH, "move %d %d %d %d\n", ucmd->forwardmove, ucmd->sidemove, ucmd->upmove, ucmd->buttons);
	}
	if (ucmd->impulse)
		gi.cprintf (ent, PRINT_HIGH, "impulse %d\n", ucmd->impulse);
}

// guns: a point trace that players stop (MASK_SHOT) from the client's eye along its view, told on the console as
// `shot SHOOTER HIT X Y Z` (HIT 0: the world or nothing; the end rounded)
static void Game_Shoot (edict_t *ent)
{
	vec3_t	start, forward, end;
	trace_t	tr;

	VectorAdd (ent->s.origin, ent->client->ps.viewoffset, start);
	AngleVectors (ent->client->ps.viewangles, forward, NULL, NULL);
	VectorMA (start, 8192, forward, end);
	tr = gi.trace (start, vec3_origin, vec3_origin, end, ent, MASK_SHOT);
	// in parentheses: with _FORTIFY_SOURCE, glibc's <stdio.h> defines dprintf as a function-like macro
	(gi.dprintf) ("shot %d %d %d %d %d\n", (int)(ent - edicts), tr.ent ? (int)(tr.ent - edicts) : 0,
		(int)floorf (tr.endpos[0] + 0.5f), (int)floorf (tr.endpos[1] + 0.5f), (int)floorf (tr.endpos[2] + 0.5f));
}

// guns: a shot when the attack button goes down
static void Game_Guns (edict_t *ent, usercmd_t *ucmd)
{
	int		n = (int)(ent - edicts) & 63;

	if (guns && (ucmd->buttons & BUTTON_ATTACK) && !(attacklast[n] & BUTTON_ATTACK))
		Game_Shoot (ent);
	attacklast[n] = ucmd->buttons;
}

static void Game_ClientThink (edict_t *ent, usercmd_t *ucmd)
{
	gclient_t	*client = ent->client;
	pmove_t		pm;
	int			i;

	if (level_wide)
	{
		Wide_Think (ent, ucmd);
		Game_Guns (ent, ucmd);
		return;
	}
	memset (&pm, 0, sizeof(pm));
	pm.s = client->ps.pmove;
	pm.cmd = *ucmd;
	pm.trace = Game_PmTrace;
	pm.pointcontents = gi.pointcontents;
	pm_passent = ent;
	gi.Pmove (&pm);
	if (cmdlog)
		Game_LogCommand (ent, ucmd);

	client->ps.pmove = pm.s;
	for (i = 0; i < 3; i++)
	{
		ent->s.origin[i] = pm.s.origin[i] * 0.125f;
		client->ps.viewangles[i] = pm.viewangles[i];
	}
	client->ps.viewoffset[2] = pm.viewheight;
	gi.linkentity (ent);
	Game_Guns (ent, ucmd);
}

// a mark as the game reads it (tests/server/svscenes.py's mark scenarios): its arguments, its whole text with each '"'
// shown as ' (a console expectation cannot hold one), and the level's serial the server set
static void Game_Mark (void)
{
	char	args[512], *n, *text;
	int		i, argc, lev;

	// one call at a time: the trace of the game's calls is then the same whatever order a compiler gives arguments
	argc = gi.argc ();
	n = gi.argv (1);
	text = gi.argv (2);
	snprintf (args, sizeof(args), "%s", gi.args ());
	for (i = 0; args[i]; i++)
		if (args[i] == '"')
			args[i] = '\'';
	lev = (int)gi.cvar ("sv_lev", "0", 0)->value;
	(gi.dprintf) ("mark argc=%d n=[%s] text=[%s] args=[%s] lev=%d\n", argc, n, text, args, lev);
}

// a client command's text as an answer shows it: every byte below 32, and byte 127, as '?'
static void Game_PrintableText (const char *in, char *out, size_t size)
{
	size_t	i;

	for (i = 0; in[i] && i < size - 1; i++)
		out[i] = (byte)in[i] < 32 || (byte)in[i] == 127 ? '?' : in[i];
	out[i] = 0;
}

// the answer to a check word (a command that starts with kpcheck or with byte 127): its name and arguments as the game
// got them
static void Game_CheckWord (edict_t *ent)
{
	char	name[256], args[512];

	Game_PrintableText (gi.argv (0), name, sizeof(name));
	Game_PrintableText (gi.args (), args, sizeof(args));
	gi.cprintf (ent, PRINT_HIGH, "check name=[%s] args=[%s]\n", name, args);
}

static void Game_ClientCommand (edict_t *ent)
{
	char	*cmd = gi.argv (0);
	int		i;

	if (!strcmp (cmd, "say") || !strcmp (cmd, "say_team"))
		gi.bprintf (PRINT_CHAT, "%s%s: %s\n", cmdlog && cmd[3] == '_' ? "(team) " : "", Name (ent), gi.args ());
	else if (!strcmp (cmd, "players"))
	{
		for (i = 1; i <= maxclients; i++)
			if (edicts[i].inuse)
				gi.cprintf (ent, PRINT_HIGH, "%d %s\n", i, Name (&edicts[i]));
	}
	else if (!strcmp (cmd, "mark"))
		Game_Mark ();
	else if (!strcmp (cmd, "nudge"))
	{	// the player 16 units up at once, a place no prediction foresees (tests/host/kpnpmove.py)
		ent->client->ps.pmove.origin[2] += 16 * 8;
		ent->s.origin[2] += 16;
		gi.linkentity (ent);
	}
	else if (!strncmp (cmd, "kpcheck", 7) || cmd[0] == 127)
		Game_CheckWord (ent);
	else
		gi.cprintf (ent, PRINT_HIGH, "Unknown command \"%s\"\n", cmd);
}

// finds a brush entity in the entity string (one with "model" "*N"): the first, or with class the first of that
// classname. Gives its model name and its "origin" key (origin is left as it is without one); false when there is none
static qboolean Game_BrushEntity (const char *entities, const char *class, char *name, vec3_t origin)
{
	static const char	key[] = "\"model\" \"*";
	char				marker[80];
	const char			*model, *start, *end, *at, *org;
	size_t				len;

	snprintf (marker, sizeof(marker), "\"classname\" \"%s\"", class ? class : "");
	for (model = entities; (model = strstr (model, key)); model += sizeof(key) - 1)
	{
		for (start = model; start > entities && *start != '{'; start--)
			;
		end = strchr (model, '}');
		at = class ? strstr (start, marker) : model;
		if (end && at && at < end)
			break;
	}
	if (!model)
		return false;
	model += sizeof(key) - 2;		// the star
	len = strcspn (model, "\"");
	if (len >= MAX_QPATH)
		return false;
	memcpy (name, model, len);
	name[len] = 0;
	org = strstr (start, "\"origin\" \"");
	if (org && org < end)
		sscanf (org + 10, "%f %f %f", &origin[0], &origin[1], &origin[2]);
	return true;
}

// a brush entity that stays where the entity string puts it
static void Game_SpawnBrush (edict_t *ent, const char *name)
{
	ent->inuse = true;
	ent->s.number = (int)(ent - edicts);
	ent->solid = SOLID_BSP;
	gi.setmodel (ent, (char *)name);
	VectorCopy (ent->s.origin, ent->s.old_origin);
	gi.linkentity (ent);
	ge.num_edicts = ent->s.number + 1;
}

static void Game_SpawnEntities (char *mapname, char *entities, char *spawnpoint)
{
	char	text[16], name[MAX_QPATH];
	const char	*c;
	int		i;

	spawn_text_hash = 2166136261u;
	for (c = entities; *c; c++)
		spawn_text_hash = (spawn_text_hash ^ (byte)*c) * 16777619u;
	spawn_text_length = (unsigned)(c - entities);
	entity_table = NULL;	// until the level's enttable line
	memset (layout_counts, 0, sizeof(layout_counts));
	gi.FreeTags (TAG_LEVEL);
	numbounds = 0;		// the server's blocks were level memory
	level_wide = false;		// every level starts classic
	level_tables = false;
	tables_asked = false;
	hud = NULL;			// until the level's hudtable line
	memset (edicts, 0, ge.max_edicts * sizeof(edict_t));
	for (i = 0; i < maxclients; i++)
		edicts[i + 1].client = (gclient_t *)&clients[i];
	edicts[0].inuse = true;
	edicts[0].solid = SOLID_BSP;
	snprintf (text, sizeof(text), "%d", maxclients);
	gi.configstring (CS_MAXCLIENTS, text);

	ge.num_edicts = maxclients + 1;
	mover = NULL;
	framenum = 0;
	if (!entities[0])
		return;		// a demo or a cinematic: no map

	if (scene_on)
		tables_asked = Tables_Ask () || tables_pending;
	tables_pending = false;
	Tables_Declare ();

	gi.configstring (CS_STATUSBAR, statusbar);
	ammo_icon = gi.imageindex ("/pics/gen_icon.tga");

	mover = &edicts[maxclients + 1];
	mover->inuse = true;
	mover->s.number = maxclients + 1;
	mover->solid = SOLID_BSP;
	if (strstr (entities, "\"*1\""))
		gi.setmodel (mover, "*1");
	else if (Game_BrushEntity (entities, NULL, name, mover->s.origin))
		gi.setmodel (mover, name);
	else
		mover->solid = SOLID_NOT;		// a map with no inline model (the generated limit maps)
	gi.linkentity (mover);
	ge.num_edicts = maxclients + 2;
	if (Game_BrushEntity (entities, "gen_brush", name, edicts[maxclients + 2].s.origin))
		Game_SpawnBrush (&edicts[maxclients + 2], name);

	memset (glides, 0, sizeof(glides));
	numwatched = 0;
	scene_halted = false;
	scene_player = 1;
	if (scene_on)
		Scene_Frame ();
	Wide_Declare ();
}

// the stats the status bar draws: they count up or down each frame, the health past the 25 below which it blinks
static void Game_SetStats (edict_t *ent)
{
	short	*stats = ent->client->ps.stats;

	stats[STAT_HEALTH] = (short)(100 - framenum % 100);
	stats[STAT_AMMO_ICON] = (short)ammo_icon;
	stats[STAT_AMMO] = (short)(framenum % 50);
	stats[STAT_ARMOR3] = (short)(framenum % 100);
	stats[STAT_CASH] = (short)(framenum * 10 % 1000);
	stats[STAT_FRAGS] = (short)(framenum / 10 % 100);
	if (framenum % CENTER_FRAMES == CENTER_FRAMES / 2)
		gi.centerprintf (ent, "generated\nframe %d", framenum);
}

static void Game_RunFrame (void)
{
	int		i;

	framenum++;
	if (!mover)
		return;
	if (scene_on)
	{
		Scene_Move ();
		Scene_Triggers ();
		Scene_Frame ();
		return;
	}
	for (i = 1; i <= maxclients; i++)
	{
		if (edicts[i].inuse)
			Game_SetStats (&edicts[i]);
	}
	mover->s.origin[0] = (float)(framenum % 40 < 20 ? framenum % 20 : 20 - framenum % 20) * 4;
	mover->s.angles[1] = (float)(framenum * 9 % 360);
	gi.linkentity (mover);
}

// the feature bits of the scene's features line that the server offers in sv_features go into g_features; with none,
// g_features stays as the server set it
static void Game_SetFeatures (void)
{
	char	text[16];

	features = scene_features;
	if (features)
		features &= (int)gi.cvar ("sv_features", "0", 0)->value;
	if (!features)
		return;
	snprintf (text, sizeof(text), "%d", features);
	gi.cvar_forceset ("g_features", text);
}

static void Game_Init (void)
{
	maxclients = (int)gi.cvar ("maxclients", "1", 0)->value;
	Scene_Load ();
	Game_SetFeatures ();
	cmdlog = 0;
	guns = 0;
	memset (attacklast, 0, sizeof(attacklast));
	ge.max_edicts = scene_edicts ? scene_edicts : MAX_EDICTS;
	scene_edicts = 0;		// the game started again (by the operator's map) allows MAX_EDICTS
	ge.edict_size = sizeof(edict_t);
	edicts = gi.TagMalloc (ge.max_edicts * sizeof(edict_t), TAG_GAME);
	clients = gi.TagMalloc (maxclients * sizeof(game_client_t), TAG_GAME);
	ge.edicts = edicts;
	ge.num_edicts = maxclients + 1;
}

static void Game_Shutdown (void)
{
	get_extension = NULL;
	gi.FreeTags (TAG_LEVEL);
	gi.FreeTags (TAG_GAME);
	move_table = NULL;		// the table is not used from here (KP-RFC 0002, Section 5)
	wtab = NULL;
	entity_table = NULL;
	hud = NULL;
	level_wide = false;
	level_tables = false;
}

static void Game_WriteGame (char *filename, qboolean autosave)
{
}

static void Game_NoFile (char *filename)
{
}

static void Game_ServerCommand (void)
{
	gi.cprintf (NULL, PRINT_HIGH, "sv %s\n", gi.args ());
}

static int *Game_GetNumObjectBounds (void)
{
	return &numbounds;
}

static void *Game_GetObjectBoundsPointer (void)
{
	return bounds;
}

static int Game_GetNumJuniors (void)
{
	return 0;
}

// the stub game's SetGameExtensions: the host's for the stub game linked in (sys_unix.c), gamelib.c's for the library
void KP_EXT_CALL Game_SetExtensions (kp_get_extension_t GetExtension)
{
	get_extension = GetExtension;
	move_table = GetExtension ? GetExtension (KP_MOVE_DRAFT1) : NULL;
	wtab = GetExtension ? GetExtension (KP_TABLES_DRAFT1) : NULL;
}

game_export_t *Game_GetAPI (game_import_t *import)
{
	gi = *import;
	memset (&ge, 0, sizeof(ge));
	ge.apiversion = GAME_API_VERSION;
	ge.Init = Game_Init;
	ge.Shutdown = Game_Shutdown;
	ge.SpawnEntities = Game_SpawnEntities;
	ge.WriteGame = Game_WriteGame;
	ge.ReadGame = Game_NoFile;
	ge.WriteLevel = Game_NoFile;
	ge.ReadLevel = Game_NoFile;
	ge.ClientConnect = Game_ClientConnect;
	ge.ClientBegin = Game_ClientBegin;
	ge.ClientUserinfoChanged = Game_ClientUserinfoChanged;
	ge.ClientDisconnect = Game_ClientDisconnect;
	ge.ClientCommand = Game_ClientCommand;
	ge.ClientThink = Game_ClientThink;
	ge.RunFrame = Game_RunFrame;
	ge.ServerCommand = Game_ServerCommand;
	ge.GetNumObjectBounds = Game_GetNumObjectBounds;
	ge.GetObjectBoundsPointer = Game_GetObjectBoundsPointer;
	ge.GetNumJuniors = Game_GetNumJuniors;
	return &ge;
}
