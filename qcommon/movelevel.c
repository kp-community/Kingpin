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
// movelevel.c: which player movement each side runs (movelevel.h)
#include "qcommon.h"
#include "movelevel.h"
#include "movecode.h"
#include "kpmovecode.h"

#define MOVELEVEL_WHY	256		// a refusal's reason, at most

// a module one side runs
typedef struct
{
	movecode_t	*code;
	unsigned	failures;		// steps it failed since it was loaded
} mlmodule_t;

// one load of a module, for its event and its line
typedef struct
{
	int			area;			// LA_SERVER or LA_CLIENT
	const char	*side;			// "server" or "client"
	const char	*source;		// the file's path
	int			bytes;			// its length, -1 when it was not read
	byte		hash[SHA256_BYTES];
	char		why[MOVELEVEL_WHY];
	double		start;			// KPLog_Time when the load began
} mlload_t;

static struct
{
	mlmodule_t	m;
	byte		*file;			// the module's bytes as read (FS_LoadFile), for the clients that fetch it
	int			length;
	byte		hash[SHA256_BYTES];
	pmshapefn_t	trace_shape;	// the server's world for the module's shaped traces; NULL: none
	movewatch_player_t	who;			// the player whose command runs, for the movement watch; who.record NULL: none
	const int	*values;		// the movement values of the player whose command runs (borrowed from its slot); NULL: none
	pmstate_t	*state;			// its movement state record (borrowed from its slot); NULL: none
	struct
	{
		int		values[PM_NUM_VALUES];
		int		state[PM_STATE_WORDS];
	} local;					// the movement values and state words of the last protocol 32 frame sent to the
								// local client
} ml_server;

// the engine's own step as a step function; it reads and keeps no state record and traces no shape. Only
// the hovercar on the ground and the bike set the vehicle angles: for any other type PM_Step copies what an
// earlier vehicle step left, so they are cleared
static void Movelevel_Native (pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world)
{
	PM_Step (pm, step);
	if (pm->s.pm_type != PM_HOVERCAR_GROUND && pm->s.pm_type != PM_BIKE)
		VectorClear (step->vehicle_vec);
}

// the local words of a step the client predicted (Movelevel_ClientLocalWords)
typedef struct
{
	qboolean			valid;		// the last step ran in the module, succeeded and left local words
	int					mode;		// the movement type it ran
	movecode_local_t	local;		// a copy of them; words is allocated for the largest count seen
	int					room;		// the words local.words has room for
} mllocal_t;

static struct
{
	mlmodule_t	m;				// the module the level named
	pmstepfn_t	move;			// what the client predicts with when it does not run the server's module
	qboolean	local;			// the connection is to the local server
	mllocal_t	kept;			// the local words of the client's last step: a copy, since on a local connection the
								// server's steps run the same module
} ml_client = { { NULL, 0 }, Movelevel_Native, false, { 0 } };

/*
==================
Movelevel_Held

What a failed step gives, on both sides: Pmove's answer for the player with no time passed (the box, view height, ground
and water where it stands, the view angles from the command), with pm's state and command kept, and on a wide step the
position and velocity in step->wide. A jump is dropped, as it would leave the ground for a step that did not happen. The
ground probes did not run, so the vehicle angles are 0
==================
*/
static void Movelevel_Held (pmove_t *pm, pmstep_t *step)
{
	pmove_t		held = *pm;
	pmwide_t	w;

	held.cmd.msec = 0;
	if (held.cmd.upmove > 0)
		held.cmd.upmove = 0;
	if (step->wide)
	{
		w = *step->wide;
		PM_MoveState (&held, &w, false);
	}
	else
		Pmove (&held);
	held.s = pm->s;
	held.cmd = pm->cmd;
	*pm = held;
	VectorClear (step->vehicle_vec);
}

// the owner rule: a record of another movement type than pm_type becomes zeros of pm_type (NULL: none)
static void Movelevel_StateFor (pmstate_t *state, int pm_type)
{
	if (!state || state->mode == pm_type)
		return;
	memset (state->words, 0, sizeof(state->words));
	state->mode = pm_type;
}

void Movelevel_StateWords (const pmstate_t *state, int pm_type, int *words)
{
	pmstate_t	copy = *state;

	Movelevel_StateFor (&copy, pm_type);
	memcpy (words, copy.words, sizeof(copy.words));
}

/*
==================
Movelevel_Failed

Counts a failed step in m; at the 1st, 2nd, 4th, 8th... failure it prints a line and logs move.fail. server: the step
was the server's; who: its player (NULL: none, and the event has no player keys)
==================
*/
static void Movelevel_Failed (mlmodule_t *m, const pmove_t *pm, const pmstep_t *step, const pmstate_t *state,
	qboolean server, const movewatch_player_t *who, const char *why)
{
	char	keys[MOVEWATCH_KEYS] = "", mode[16] = "-";
	vec3_t	pos;

	m->failures++;
	if (m->failures & (m->failures - 1))
		return;
	Com_PrintfArea (server ? LA_SERVER : LA_CLIENT, "Movement module: a step failed on the %s (%u so far), the player is "
		"held in place for it: %s\n", server ? "server" : "client", m->failures, why);
	if (state)
		snprintf (mode, sizeof(mode), "%d", state->mode);
	if (!server)
	{
		KPLOG (LA_MOVE, LL_INFO, "move.fail", "side=client srv_frame=%d failures=%u why=%s type=%d mode=%s", perf_srv_frame,
			m->failures, KPLog_Q (why), pm->s.pm_type, mode);
		return;
	}
	if (who && who->record)
		Movewatch_Keys (who, keys, sizeof(keys));
	Movewatch_Origin (pm, step, pos);
	KPLOG (LA_MOVE, LL_INFO, "move.fail", "side=server%s%s failures=%u why=%s type=%d mode=%s pos=%.12g,%.12g,%.12g",
		keys[0] ? " " : "", keys, m->failures, KPLog_Q (why), pm->s.pm_type, mode, pos[0], pos[1], pos[2]);
}

// runs one step in m and returns which kind ran. A movement type the module does not run gets the engine's own step.
// The module steps a copy of state (NULL: none), kept only if the step succeeds; a failed step holds the player in
// place. The module's shaped traces go through world (NULL: they trap)
static movewatch_ran_t Movelevel_Run (mlmodule_t *m, pmove_t *pm, pmstep_t *step, pmstate_t *state, qboolean server,
	const movewatch_player_t *who, const pmworld_t *world)
{
	char		why[MOVELEVEL_WHY];
	pmstate_t	stepped;

	Movelevel_StateFor (state, pm->s.pm_type);
	if (!Movecode_Runs (m->code, pm->s.pm_type))
	{
		Movelevel_Native (pm, step, state, world);
		return MOVEWATCH_PMOVE;
	}
	if (state)
		stepped = *state;
	if (Movecode_Run (m->code, pm, step, state ? &stepped : NULL, world, why, sizeof(why)))
	{
		if (state)
			*state = stepped;
		return MOVEWATCH_MODULE;
	}
	Movelevel_Held (pm, step);
	Movelevel_Failed (m, pm, step, state, server, who, why);
	return MOVEWATCH_HELD;
}

// runs one server step and shows it to the movement watch if who names a watched player (who and who->record not NULL)
static void Movelevel_ServerRun (pmove_t *pm, pmstep_t *step, pmstate_t *state, const movewatch_player_t *who)
{
	movewatch_step_t	s;
	pmworld_t			world = { ml_server.trace_shape, who && who->record ? who->slot : -1 };

	if (!who || !who->record)
	{
		Movelevel_Run (&ml_server.m, pm, step, state, true, who, &world);
		return;
	}
	Movewatch_Before (&s, pm, step, state);
	s.ran = Movelevel_Run (&ml_server.m, pm, step, state, true, who, &world);
	if (s.ran != MOVEWATCH_PMOVE)
		s.traces = Movecode_Traces (ml_server.m.code);
	Movelevel_ServerRecords (&s.values, &s.words);
	Movewatch_After (who, &s);
}

static void Movelevel_Release (mlmodule_t *m)
{
	Movecode_Close (m->code);
	m->code = NULL;
	m->failures = 0;
}

static void Movelevel_LoadBegin (mlload_t *load, int area, const char *side, const char *source)
{
	memset (load, 0, sizeof(*load));
	load->area = area;
	load->side = side;
	load->source = source;
	load->bytes = -1;
	load->start = KPLog_Time ();
}

static void Movelevel_Hash (mlload_t *load, const byte *data, int length)
{
	sha256_t	c;

	SHA256_Init (&c);
	SHA256_Update (&c, data, length);
	SHA256_Final (&c, load->hash);
	load->bytes = length;
}

// why the client does not predict (module: the path of a module that was refused, or NULL): the line, and reason copied
// into why (whysize bytes); false
static qboolean Movelevel_NoPrediction (const char *module, const char *reason, char *why, int whysize)
{
	if (module)
		Com_PrintfArea (LA_CLIENT, "No movement prediction for this level: the module %s was refused: %s\n", module, reason);
	else
		Com_PrintfArea (LA_CLIENT, "No movement prediction for this level: %s\n", reason);
	snprintf (why, (size_t)whysize, "%s", reason);
	return false;
}

// the load's event, and on the server its line, what it loaded or refused (the client's line says why it does not predict)
static void Movelevel_LoadEnd (const mlload_t *load, qboolean loaded)
{
	char	hex[SHA256_HEX] = "none";

	if (load->bytes >= 0)
		SHA256_DigestHex (load->hash, hex);
	KPLOG (LA_MOVE, loaded ? LL_INFO : LL_WARN, "move.module", "side=%s source=%s bytes=%d sha256=%s result=%s reason=%s ms=%d",
		load->side, KPLog_Q (load->source), load->bytes, hex, loaded ? "loaded" : "refused", KPLog_Q (load->why),
		(int)((KPLog_Time () - load->start) * 1000.0 + 0.5));
	if (load->area == LA_CLIENT)
		return;
	if (loaded)
		Com_PrintfArea (load->area, "Movement module %s loaded (%d bytes, SHA-256 %s)\n", load->source, load->bytes, hex);
	else
		Com_PrintfArea (load->area, "Movement module %s refused on the server: %s\n", load->source, load->why);
}

/*
==================
Movelevel_ServerLoad

Reads the server's module once, refused from its length before it is read, and opens it from the same bytes
==================
*/
static qboolean Movelevel_ServerLoad (mlload_t *load)
{
	char	name[MAX_OSPATH];
	void	*file;
	int		length;

	if (snprintf (name, sizeof(name), "%s", load->source) >= (int)sizeof(name))
	{
		snprintf (load->why, sizeof(load->why), "the name is longer than %d characters", (int)sizeof(name) - 1);
		return false;
	}
	length = FS_LoadFile (name, NULL);
	if (length < 0)
	{
		snprintf (load->why, sizeof(load->why), "it is not found");
		return false;
	}
	if (length > KPM_MAX_FILE)
	{
		snprintf (load->why, sizeof(load->why), "it is %d bytes, more than %d", length, KPM_MAX_FILE);
		return false;
	}
	file = NULL;
	length = FS_LoadFile (name, &file);
	if (length < 0 || length > KPM_MAX_FILE)
	{
		if (file)
			FS_FreeFile (file);
		snprintf (load->why, sizeof(load->why), "it cannot be read, or it changed while it was read");
		return false;
	}
	Movelevel_Hash (load, file, length);
	ml_server.m.code = Movecode_Open (file, length, load->why, sizeof(load->why));
	if (!ml_server.m.code)
	{
		FS_FreeFile (file);
		return false;
	}
	ml_server.file = file;
	ml_server.length = length;
	memcpy (ml_server.hash, load->hash, SHA256_BYTES);
	return true;
}

pmovefn_t Movelevel_ServerStart (const char *path, pmshapefn_t trace_shape)
{
	mlload_t	load;
	qboolean	loaded;

	Movelevel_ServerStop ();
	if (!path[0])
		return Pmove;
	Movelevel_LoadBegin (&load, LA_SERVER, "server", path);
	loaded = Movelevel_ServerLoad (&load);
	Movelevel_LoadEnd (&load, loaded);
	ml_server.trace_shape = trace_shape;
	return loaded ? Movelevel_Server : Pmove;
}

void Movelevel_ServerStop (void)
{
	Movelevel_Release (&ml_server.m);
	if (ml_server.file)
		FS_FreeFile (ml_server.file);
	ml_server.file = NULL;
	ml_server.length = 0;
	ml_server.trace_shape = NULL;
	Movelevel_ServerPlayer (NULL, false, NULL, NULL);
	memset (&ml_server.local, 0, sizeof(ml_server.local));
}

void Movelevel_ServerPlayer (const movewatch_player_t *who, qboolean snap_nearest, const int *values, pmstate_t *state)
{
	if (who)
		ml_server.who = *who;
	else
		memset (&ml_server.who, 0, sizeof(ml_server.who));
	pm_snap_nearest = snap_nearest;
	ml_server.values = values;
	ml_server.state = state;
}

void Movelevel_ServerLocalRecords (const int *values, const int *state)
{
	memcpy (ml_server.local.values, values, sizeof(ml_server.local.values));
	memcpy (ml_server.local.state, state, sizeof(ml_server.local.state));
}

void Movelevel_Server (pmove_t *pm)
{
	pmstep_t	step;

	if (!ml_server.m.code)
	{	// a game library that moves a player after its module was let go (in its Shutdown)
		Pmove (pm);
		return;
	}
	memset (&step, 0, sizeof(step));
	step.snap_nearest = pm_snap_nearest;
	if (ml_server.values)
		memcpy (step.values, ml_server.values, sizeof(step.values));
	Movelevel_ServerRun (pm, &step, ml_server.state, &ml_server.who);
}

void Movelevel_ServerStep (pmove_t *pm, pmstep_t *step, pmstate_t *state, const movewatch_player_t *who)
{
	if (ml_server.m.code)
		Movelevel_ServerRun (pm, step, state, who);
	else
		Movelevel_Native (pm, step, state, NULL);
}

qboolean Movelevel_ServerRecords (int *values, int *words)
{
	if (!ml_server.m.code)
	{
		*values = 0;
		*words = 0;
		return false;
	}
	Movecode_Records (ml_server.m.code, values, words);
	return true;
}

int Movelevel_ServerStateRefused (const int *words)
{
	return ml_server.m.code ? Movecode_StateRefused (ml_server.m.code, words) : -1;
}

qboolean Movelevel_ServerDeclares (void)
{
	return ml_server.m.code && Movecode_Declares (ml_server.m.code);
}

qboolean Movelevel_ServerRuns (int pm_type)
{
	return ml_server.m.code && Movecode_Runs (ml_server.m.code, pm_type);
}

int Movelevel_ServerStateFloats (void)
{
	return ml_server.m.code ? Movecode_StateFloats (ml_server.m.code) : 0;
}

qboolean Movelevel_ServerImports (const char *name)
{
	return ml_server.m.code && Movecode_Imports (ml_server.m.code, name);
}

qboolean Movelevel_ServerPresents (void)
{
	return ml_server.m.code && Movecode_Presents (ml_server.m.code);
}

const char *Movelevel_ServerMovement (const byte **id, int *idlen)
{
	if (!ml_server.m.code)
	{
		*id = NULL;
		*idlen = 0;
		return MOVELEVEL_PMOVE;
	}
	*id = ml_server.hash;
	*idlen = SHA256_BYTES;
	return MOVELEVEL_MODULE;
}

void Movelevel_ServerLevel (const mllevel_t *level)
{
	char		hex[SHA256_HEX] = "none", list[KPM_MAX_MODES * 12] = "-";
	int			modes[KPM_MAX_MODES], count = 0, values = 0, words = 0, i, len = 0, idlen;
	const byte	*id;
	const char	*movement = Movelevel_ServerMovement (&id, &idlen);

	if (ml_server.m.code)
	{
		SHA256_DigestHex (ml_server.hash, hex);
		count = Movecode_Modes (ml_server.m.code, modes);
		Movecode_Records (ml_server.m.code, &values, &words);
	}
	for (i = 0; i < count; i++)
		len += snprintf (list + len, sizeof(list) - (size_t)len, "%s%d", i ? "," : "", modes[i]);
	KPLOG (LA_MOVE, LL_INFO, "move.level", "lev=%d map=%s fps=%d game_frame_offset=%d movement=%s sha256=%s modes=%s "
		"values=%d words=%d", level->lev, KPLog_Q (level->map), level->fps, level->game_frame_offset, movement, hex, list,
		values, words);
}

const byte *Movelevel_ServerFile (int *length, const byte **hash)
{
	*length = ml_server.length;
	*hash = ml_server.file ? ml_server.hash : NULL;
	return ml_server.file;
}

// the client is connected to the local server while it runs a module: the client predicts with that module
static qboolean Movelevel_LocalModule (void)
{
	return ml_client.local && ml_server.m.code != NULL;
}

qboolean Movelevel_ClientRunsModule (void)
{
	return Movelevel_LocalModule () || ml_client.m.code != NULL;
}

// the module the client's step runs: the server's on a local connection while it has one, else the level's
static mlmodule_t *Movelevel_ClientModule (void)
{
	return Movelevel_LocalModule () ? &ml_server.m : &ml_client.m;
}

// keeps a copy of local, the local words of a client step of movement type mode (NULL: the step left none)
static void Movelevel_KeepLocal (const movecode_local_t *local, int mode)
{
	mllocal_t	*kept = &ml_client.kept;
	int			count;

	kept->valid = local != NULL;
	kept->mode = mode;
	if (!local)
		return;
	count = local->floats + local->ints;
	if (count > kept->room)
	{
		if (kept->local.words)
			Z_Free (kept->local.words);
		kept->local.words = Z_Malloc (count * (int)sizeof(int32_t));
		kept->room = count;
	}
	kept->local.floats = local->floats;
	kept->local.ints = local->ints;
	memcpy (kept->local.words, local->words, (size_t)count * sizeof(int32_t));
}

static void Movelevel_ClientStep (pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world)
{
	mlmodule_t	*m = Movelevel_ClientModule ();
	int			mode = pm->s.pm_type;

	if (Movelevel_Run (m, pm, step, state, false, NULL, world) == MOVEWATCH_MODULE)
		Movelevel_KeepLocal (Movecode_Local (m->code), mode);
	else
		Movelevel_KeepLocal (NULL, mode);
}

void Movelevel_ClientLocal (qboolean local)
{
	Movelevel_ClientClear ();
	ml_client.local = local;
	memset (&ml_server.local, 0, sizeof(ml_server.local));
}

void Movelevel_ClientLocalRecords (int *values, int *state)
{
	if (ml_client.local)
	{
		memcpy (values, ml_server.local.values, sizeof(ml_server.local.values));
		memcpy (state, ml_server.local.state, sizeof(ml_server.local.state));
	}
	else
	{
		memset (values, 0, sizeof(ml_server.local.values));
		memset (state, 0, sizeof(ml_server.local.state));
	}
}

// the level's module, read from the game folder only: its SHA-256 must be id. NULL: load->why says why
static movecode_t *Movelevel_ClientLoad (mlload_t *load, const byte *id)
{
	void		*file;
	int			length;
	movecode_t	*code = NULL;

	length = FS_LoadGameFolderFile (load->source, KPM_MAX_FILE, &file);
	if (length < 0)
	{
		snprintf (load->why, sizeof(load->why), "it is not in the game folder, cannot be read or is over %d bytes", KPM_MAX_FILE);
		return NULL;
	}
	Movelevel_Hash (load, file, length);
	if (memcmp (load->hash, id, SHA256_BYTES))
		snprintf (load->why, sizeof(load->why), "its SHA-256 is not the one the level names");
	else
		code = Movecode_Open (file, length, load->why, sizeof(load->why));
	FS_FreeFile (file);
	return code;
}

qboolean Movelevel_ClientSelect (const char *movement, const byte *id, int idlen, qboolean offered, char *why, int whysize)
{
	mlload_t	load;
	char		path[MAX_QPATH];

	Movelevel_Release (&ml_client.m);
	ml_client.move = Movelevel_Native;
	ml_client.kept.valid = false;
	if ((!strcmp (movement, MOVELEVEL_PMOVE) && !idlen) || Movelevel_LocalModule ())
		return true;
	ml_client.move = NULL;
	if (strcmp (movement, MOVELEVEL_MODULE))
		return Movelevel_NoPrediction (NULL, "the level names a movement this client does not know", why, whysize);
	if (!offered)
		return Movelevel_NoPrediction (NULL, "the level names a movement module, and this client did not ask for them", why,
			whysize);
	if (idlen != SHA256_BYTES)
		return Movelevel_NoPrediction (NULL, "the level's movement module is not named by a SHA-256", why, whysize);
	Movecode_StorePath (id, path, sizeof(path));
	Movelevel_LoadBegin (&load, LA_CLIENT, "client", path);
	ml_client.m.code = Movelevel_ClientLoad (&load, id);
	Movelevel_LoadEnd (&load, ml_client.m.code != NULL);
	if (!ml_client.m.code)
		return Movelevel_NoPrediction (path, load.why, why, whysize);
	ml_client.move = Movelevel_ClientStep;
	return true;
}

void Movelevel_ClientClear (void)
{
	Movelevel_Release (&ml_client.m);
	ml_client.move = Movelevel_Native;
	ml_client.local = false;
	if (ml_client.kept.local.words)
		Z_Free (ml_client.kept.local.words);
	memset (&ml_client.kept, 0, sizeof(ml_client.kept));
}

pmstepfn_t Movelevel_Client (qboolean predict)
{
	if (!predict)
		return NULL;
	if (Movelevel_LocalModule ())
		return Movelevel_ClientStep;
	return ml_client.move;
}

qboolean Movelevel_ClientModuleView (qboolean predict, int pm_type, movecode_view_t *view)
{
	const mlmodule_t	*m = Movelevel_ClientModule ();

	memset (view, 0, sizeof(*view));
	if (Movelevel_Client (predict) != Movelevel_ClientStep || !m->code || !Movecode_Runs (m->code, pm_type))
		return false;
	Movecode_View (m->code, pm_type, view);
	return true;
}

const movecode_local_t *Movelevel_ClientLocalWords (int *mode)
{
	*mode = ml_client.kept.mode;
	return ml_client.kept.valid && Movelevel_ClientModule ()->code ? &ml_client.kept.local : NULL;
}
