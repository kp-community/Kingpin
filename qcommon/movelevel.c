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
	int			player;			// the client number of the player whose command runs; -1: none
	const int	*values;		// the movement values of the player whose command runs (borrowed from its slot); NULL: none
	pmstate_t	*state;			// its movement state record (borrowed from its slot); NULL: none
	struct
	{
		int		values[PM_NUM_VALUES];
		int		state[PM_STATE_WORDS];
	} local;					// the movement values and state words of the last protocol 32 frame sent to the
								// local client
} ml_server;

// PM_Step, with the vehicle angles 0 for a step of a movement type whose ground probes set none (all but the hovercar
// on the ground and the bike): pm_vehicle_vec still holds the last ones set, by any player's step
static void Movelevel_PMStep (pmove_t *pm, pmstep_t *step)
{
	PM_Step (pm, step);
	if (pm->s.pm_type != PM_HOVERCAR_GROUND && pm->s.pm_type != PM_BIKE)
		VectorClear (step->vehicle_vec);
}

// the engine's own step as a step function: without a module no step reads or keeps a record
static void Movelevel_Native (pmove_t *pm, pmstep_t *step, pmstate_t *state)
{
	Movelevel_PMStep (pm, step);
}

static struct
{
	mlmodule_t	m;				// the module the level named
	pmstepfn_t	move;			// what the client predicts with when it does not run the server's module
	qboolean	local;			// the connection is to the local server
} ml_client = { { NULL, 0 }, Movelevel_Native, false };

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

// one step in m of the player whose record is state (NULL: none): a movement type the module does not run is PM_Step's;
// the module steps a copy of the record, which becomes the record only when the step succeeds; a failed step holds the
// player in place, and a line says so at the first failure and then each time the count doubles. Which ran: "pmove",
// "module" or "held"
static const char *Movelevel_Run (mlmodule_t *m, int area, pmove_t *pm, pmstep_t *step, pmstate_t *state)
{
	char		why[MOVELEVEL_WHY];
	pmstate_t	stepped;

	Movelevel_StateFor (state, pm->s.pm_type);
	if (!Movecode_Runs (m->code, pm->s.pm_type))
	{
		Movelevel_PMStep (pm, step);
		return "pmove";
	}
	if (state)
		stepped = *state;
	if (Movecode_Run (m->code, pm, step, state ? &stepped : NULL, why, sizeof(why)))
	{
		if (state)
			*state = stepped;
		return "module";
	}
	Movelevel_Held (pm, step);
	m->failures++;
	if (!(m->failures & (m->failures - 1)))
		Com_PrintfArea (area, "Movement module: a step failed on the %s (%u so far), the player is held in place for it: %s\n",
			area == LA_SERVER ? "server" : "client", m->failures, why);
	return "held";
}

/*
==============================================================================

THE SERVER'S STUCK WATCH

After each server step of a player, a position test of the box where the step left it. The first step of a run that
ends inside a solid gives one move.stuck event with everything the step had and did, the first that ends clear again
one move.free event; the steps between give none.

==============================================================================
*/

typedef struct
{
	int			steps;			// steps in a row that ended inside a solid; 0: the last one ended clear
	int			msec;			// their command time
	vec3_t		origin;			// where the first of them ended
	vec3_t		mins, maxs;		// the box the player's last step left
	qboolean	boxed;			// mins and maxs hold one
} mlstuck_t;

// a step's player as it was before the step
typedef struct
{
	vec3_t		origin, velocity;
	int			pm_type;
	qboolean	ground;
} mlbefore_t;

static mlstuck_t	ml_stuck[MAX_CLIENTS];

// the step's position (velocity: its velocity) in units: step->wide's, else pm->s's
static void Movelevel_Vec (const pmove_t *pm, const pmstep_t *step, qboolean velocity, vec3_t out)
{
	int		i;

	for (i = 0 ; i < 3 ; i++)
		if (velocity)
			out[i] = (step->wide ? step->wide->velocity[i] : pm->s.velocity[i]) * 0.125f;
		else
			out[i] = (step->wide ? step->wide->origin[i] : pm->s.origin[i]) * 0.125f;
}

// the box mins..maxs at origin in the step's world (what is solid for this player)
static trace_t Movelevel_Test (pmove_t *pm, const vec3_t origin, const vec3_t mins, const vec3_t maxs)
{
	vec3_t	o, a, b;

	VectorCopy (origin, o);
	VectorCopy (mins, a);
	VectorCopy (maxs, b);
	return pm->trace (o, a, b, o);
}

static const char *Movelevel_V (const float *v)
{
	static char	buf[8][64];
	static int	n;
	char		*b = buf[n++ & 7];

	snprintf (b, sizeof(buf[0]), "%g,%g,%g", v[0], v[1], v[2]);
	return b;
}

// count ints, comma-separated, hex when hex
static const char *Movelevel_Ints (const int *v, int count, qboolean hex, char *buf, int size)
{
	int		i, len = 0;

	buf[0] = 0;
	for (i = 0 ; i < count && len < size ; i++)
		len += snprintf (buf + len, (size_t)(size - len), hex ? "%s%x" : "%s%d", i ? "," : "", (unsigned)v[i]);
	return count ? buf : "-";
}

// the move.stuck event: the step that left player inside a solid (tr, the test where it ended)
static void Movelevel_Stuck (pmove_t *pm, const pmstep_t *step, const pmstate_t *state, int player, const mlbefore_t *b,
	const char *how, const vec3_t origin, const trace_t *tr)
{
	const mlstuck_t		*s = &ml_stuck[player];
	movecode_traces_t	t;
	vec3_t				velocity, angles;
	trace_t				was = { 0 }, grown = { 0 };
	int					nvalues = 0, nwords = 0, i;
	char				values[PM_NUM_VALUES * 12], words[PM_STATE_WORDS * 9];

	Movelevel_Vec (pm, step, true, velocity);
	for (i = 0 ; i < 3 ; i++)
		angles[i] = SHORT2ANGLE (pm->cmd.angles[i]);
	if (s->boxed)
	{	// was the step's start clear in the box the player had, and in the box the step left?
		was = Movelevel_Test (pm, b->origin, s->mins, s->maxs);
		grown = Movelevel_Test (pm, b->origin, pm->mins, pm->maxs);
	}
	memset (&t, 0, sizeof(t));
	if (!strcmp (how, "module"))
		Movecode_Traces (ml_server.m.code, &t);
	Movelevel_ServerRecords (&nvalues, &nwords);
	KPLOG (LA_SERVER, LL_INFO, "move.stuck",
		"player=%d map=%s step=%s type=%d>%d msec=%d fwd=%d side=%d up=%d buttons=%d angles=%s "
		"from=%s to=%s vel=%s>%s ground=%d>%d mins=%s maxs=%s was_mins=%s was_maxs=%s from_clear=%s from_clear_newbox=%s "
		"solid=%d%d contents=0x%x surface=%s "
		"traces=%d startsolid=%d allsolid=%d stop=%d stop_from=%s stop_to=%s stop_box=%s..%s stop_at=%s stop_frac=%g "
		"stop_normal=%s stop_dist=%g stop_contents=0x%x values=%s words=%s",
		player, KPLog_Q (Cvar_VariableString ("mapname")), how, b->pm_type, pm->s.pm_type, pm->cmd.msec,
		pm->cmd.forwardmove, pm->cmd.sidemove, pm->cmd.upmove, pm->cmd.buttons, Movelevel_V (angles),
		Movelevel_V (b->origin), Movelevel_V (origin), Movelevel_V (b->velocity), Movelevel_V (velocity), b->ground,
		pm->groundentity != NULL, Movelevel_V (pm->mins), Movelevel_V (pm->maxs),
		s->boxed ? Movelevel_V (s->mins) : "-", s->boxed ? Movelevel_V (s->maxs) : "-",
		s->boxed ? (was.startsolid ? "0" : "1") : "-", s->boxed ? (grown.startsolid ? "0" : "1") : "-",
		tr->startsolid != 0, tr->allsolid != 0, tr->contents,
		KPLog_Q (tr->surface && tr->surface->name[0] ? tr->surface->name : "-"),
		t.traces, t.startsolid, t.allsolid, t.stopped, Movelevel_V (t.start), Movelevel_V (t.end), Movelevel_V (t.mins),
		Movelevel_V (t.maxs), Movelevel_V (t.endpos), t.fraction, Movelevel_V (t.normal), t.dist, t.contents,
		Movelevel_Ints (step->values, nvalues, false, values, sizeof(values)),
		state ? Movelevel_Ints (state->words, nwords, true, words, sizeof(words)) : "-");
}

// after a server step of player: the stuck watch
static void Movelevel_Watch (pmove_t *pm, const pmstep_t *step, const pmstate_t *state, int player, const mlbefore_t *b,
	const char *how)
{
	mlstuck_t	*s = &ml_stuck[player];
	vec3_t		origin;
	trace_t		tr;

	Movelevel_Vec (pm, step, false, origin);
	tr = Movelevel_Test (pm, origin, pm->mins, pm->maxs);
	if (tr.startsolid || tr.allsolid)
	{
		if (!s->steps)
		{
			Movelevel_Stuck (pm, step, state, player, b, how, origin, &tr);
			VectorCopy (origin, s->origin);
			s->msec = 0;
		}
		s->steps++;
		s->msec += pm->cmd.msec;
	}
	else if (s->steps)
	{
		KPLOG (LA_SERVER, LL_INFO, "move.free", "player=%d map=%s step=%s type=%d steps=%d msec=%d stuck_at=%s free_at=%s",
			player, KPLog_Q (Cvar_VariableString ("mapname")), how, pm->s.pm_type, s->steps, s->msec,
			Movelevel_V (s->origin), Movelevel_V (origin));
		s->steps = 0;
	}
	VectorCopy (pm->mins, s->mins);
	VectorCopy (pm->maxs, s->maxs);
	s->boxed = true;
}

// one server step of player (-1: none, not watched)
static void Movelevel_ServerRun (pmove_t *pm, pmstep_t *step, pmstate_t *state, int player)
{
	mlbefore_t	b;
	const char	*how;
	qboolean	watch = player >= 0 && player < MAX_CLIENTS && KPLOG_ON (LA_SERVER, LL_INFO);

	if (watch)
	{
		Movelevel_Vec (pm, step, false, b.origin);
		Movelevel_Vec (pm, step, true, b.velocity);
		b.pm_type = pm->s.pm_type;
		b.ground = pm->groundentity != NULL;
	}
	how = Movelevel_Run (&ml_server.m, LA_SERVER, pm, step, state);
	if (watch)
		Movelevel_Watch (pm, step, state, player, &b, how);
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
	KPLOG (load->area, loaded ? LL_INFO : LL_WARN, "move.module", "side=%s source=%s bytes=%d sha256=%s result=%s reason=%s ms=%d",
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

pmovefn_t Movelevel_ServerStart (const char *path)
{
	mlload_t	load;
	qboolean	loaded;

	Movelevel_ServerStop ();
	if (!path[0])
		return Pmove;
	Movelevel_LoadBegin (&load, LA_SERVER, "server", path);
	loaded = Movelevel_ServerLoad (&load);
	Movelevel_LoadEnd (&load, loaded);
	return loaded ? Movelevel_Server : Pmove;
}

void Movelevel_ServerStop (void)
{
	Movelevel_Release (&ml_server.m);
	if (ml_server.file)
		FS_FreeFile (ml_server.file);
	ml_server.file = NULL;
	ml_server.length = 0;
	Movelevel_ServerPlayer (-1, false, NULL, NULL);
	memset (&ml_server.local, 0, sizeof(ml_server.local));
	memset (ml_stuck, 0, sizeof(ml_stuck));
}

void Movelevel_ServerPlayer (int player, qboolean snap_nearest, const int *values, pmstate_t *state)
{
	ml_server.player = player;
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
	Movelevel_ServerRun (pm, &step, ml_server.state, ml_server.player);
}

void Movelevel_ServerStep (pmove_t *pm, pmstep_t *step, pmstate_t *state)
{
	if (ml_server.m.code)
		Movelevel_ServerRun (pm, step, state, ml_server.player);
	else
		Movelevel_PMStep (pm, step);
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

// the module the client's step runs: the server's on a local connection while it has one, else the level's
static mlmodule_t *Movelevel_ClientModule (void)
{
	return Movelevel_LocalModule () ? &ml_server.m : &ml_client.m;
}

static void Movelevel_ClientStep (pmove_t *pm, pmstep_t *step, pmstate_t *state)
{
	Movelevel_Run (Movelevel_ClientModule (), LA_CLIENT, pm, step, state);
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
}

pmstepfn_t Movelevel_Client (qboolean predict)
{
	if (!predict)
		return NULL;
	if (Movelevel_LocalModule ())
		return Movelevel_ClientStep;
	return ml_client.move;
}

qboolean Movelevel_ClientModuleView (qboolean predict, int pm_type, int *view, int *heading_word)
{
	const mlmodule_t	*m = Movelevel_ClientModule ();

	*view = *heading_word = 0;
	if (Movelevel_Client (predict) != Movelevel_ClientStep || !m->code || !Movecode_Runs (m->code, pm_type))
		return false;
	*view = Movecode_View (m->code, pm_type, heading_word);
	return true;
}
