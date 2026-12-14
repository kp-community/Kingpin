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
 * gitrace.c: the game-interface trace (tests/README.md, "The server log"). The game is handed a table of wrappers in
 * place of the engine's game_import_t, and its game_export_t is patched in place, so that every call across the
 * interface is a line of text, in the log's own form (rrtext.h):
 *   ge NAME fields             a call into the game, written when it is made
 *   ge NAME -> fields          what an export that returns something returned
 *   gi NAME fields [-> fields] a call the game made, written when it returns, with its result
 * Entities are written as their numbers, allocations as running numbers, never as addresses. The wrapper uses nothing
 * of the server's variables: it takes the engine's table and the game's entry point and hands lines to a function.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../qcommon/qcommon.h"
#include "../../game/game.h"
#include "../../qcommon/sha256.h"
#include "../replay/rrtext.h"
#include "../replay/rrfields.h"
#include "gitrace.h"

// every slot of game_import_t, in its order (game/game.h)
#define GI_SLOTS(X) X(bprintf) X(dprintf) X(cprintf) X(centerprintf) X(sound) X(positioned_sound) X(configstring) \
	X(error) X(modelindex) X(soundindex) X(imageindex) X(skinindex) X(setmodel) X(trace) X(pointcontents) X(inPVS) \
	X(inPHS) X(SetAreaPortalState) X(AreasConnected) X(linkentity) X(unlinkentity) X(BoxEdicts) X(Pmove) X(multicast) \
	X(unicast) X(WriteChar) X(WriteByte) X(WriteShort) X(WriteLong) X(WriteFloat) X(WriteString) X(WritePosition) \
	X(WriteDir) X(WriteAngle) X(TagMalloc) X(TagFree) X(FreeTags) X(ClearObjectBoundsCached) X(StopRender) X(cvar) \
	X(cvar_set) X(cvar_forceset) X(argc) X(argv) X(args) X(AddCommandString) X(DebugGraph) X(GetObjectBounds) \
	X(SaveCurrentGame)
// every function slot of game_export_t (apiversion and the four values after them are data)
#define GE_SLOTS(X) X(Init) X(Shutdown) X(SpawnEntities) X(WriteGame) X(ReadGame) X(WriteLevel) X(ReadLevel) \
	X(ClientConnect) X(ClientBegin) X(ClientUserinfoChanged) X(ClientDisconnect) X(ClientCommand) X(ClientThink) \
	X(RunFrame) X(ServerCommand) X(GetNumObjectBounds) X(GetObjectBoundsPointer) X(GetNumJuniors)

#define COUNT(name)	+ 1
#define SLOT		sizeof (void (*) (void))
_Static_assert (sizeof (game_import_t) == (0 GI_SLOTS (COUNT)) * SLOT, "a game_import_t slot that GI_SLOTS lacks");
_Static_assert (offsetof (game_export_t, edicts) - offsetof (game_export_t, Init) == (0 GE_SLOTS (COUNT)) * SLOT,
	"a game_export_t function slot that GE_SLOTS lacks");
_Static_assert (sizeof (game_export_t) - offsetof (game_export_t, max_edicts) <= sizeof (void *),
	"a game_export_t slot after max_edicts");

#define MSG_SIZE		1024		// what the engine formats the game's prints into
#define BROADCAST_SIZE	2048		// SV_BroadcastPrintf's

typedef struct
{
	void	*p;
	int		number, tag;
} block_t;

static game_import_t	engine;			// the engine's table
static game_export_t	*game;			// the game's table
static game_export_t	original;		// the game's functions
static void				(*write_line) (const char *);
static rr_buf_t			line;
static block_t			*blocks;
static int				num_blocks, max_blocks, next_block;
static const char		*home;

static const rr_field_t pmove_in_fields[] =
{
	RRN (pmove_t, "in.pm_type", s.pm_type, RR_I32, 1),
	RRN (pmove_t, "in.origin", s.origin, RR_I16, 3),
	RRN (pmove_t, "in.velocity", s.velocity, RR_I16, 3),
	RRN (pmove_t, "in.pm_flags", s.pm_flags, RR_U8, 1),
	RRN (pmove_t, "in.pm_time", s.pm_time, RR_U8, 1),
	RRN (pmove_t, "in.gravity", s.gravity, RR_I16, 1),
	RRN (pmove_t, "in.delta_angles", s.delta_angles, RR_I16, 3),
	RRN (pmove_t, "in.runscale", s.runscale, RR_U8, 1),
	{ NULL }
};

static const rr_field_t pmove_cmd_fields[] =
{
	RRN (pmove_t, "cmd.msec", cmd.msec, RR_U8, 1),
	RRN (pmove_t, "cmd.buttons", cmd.buttons, RR_U8, 1),
	RRN (pmove_t, "cmd.angles", cmd.angles, RR_I16, 3),
	RRN (pmove_t, "cmd.forwardmove", cmd.forwardmove, RR_I16, 1),
	RRN (pmove_t, "cmd.sidemove", cmd.sidemove, RR_I16, 1),
	RRN (pmove_t, "cmd.upmove", cmd.upmove, RR_I16, 1),
	RRN (pmove_t, "cmd.impulse", cmd.impulse, RR_U8, 1),
	RRN (pmove_t, "cmd.lightlevel", cmd.lightlevel, RR_U8, 1),
	RRN (pmove_t, "snapinitial", snapinitial, RR_I32, 1),
	{ NULL }
};

static const rr_field_t pmove_out_fields[] =
{
	RRN (pmove_t, "out.pm_type", s.pm_type, RR_I32, 1),
	RRN (pmove_t, "out.origin", s.origin, RR_I16, 3),
	RRN (pmove_t, "out.velocity", s.velocity, RR_I16, 3),
	RRN (pmove_t, "out.pm_flags", s.pm_flags, RR_U8, 1),
	RRN (pmove_t, "out.pm_time", s.pm_time, RR_U8, 1),
	RRN (pmove_t, "out.gravity", s.gravity, RR_I16, 1),
	RRN (pmove_t, "out.delta_angles", s.delta_angles, RR_I16, 3),
	RRN (pmove_t, "out.runscale", s.runscale, RR_U8, 1),
	RRN (pmove_t, "numtouch", numtouch, RR_I32, 1),
	RRN (pmove_t, "viewangles", viewangles, RR_F32, 3),
	RRN (pmove_t, "viewheight", viewheight, RR_F32, 1),
	RRN (pmove_t, "mins", mins, RR_F32, 3),
	RRN (pmove_t, "maxs", maxs, RR_F32, 3),
	RRN (pmove_t, "watertype", watertype, RR_I32, 1),
	RRN (pmove_t, "waterlevel", waterlevel, RR_I32, 1),
	RRN (pmove_t, "footsteptype", footsteptype, RR_I32, 1),
	RRN (pmove_t, "wall_collision", wall_collision, RR_I32, 1),
	{ NULL }
};

// ---- the text of a line ----

// the line is written: a newline, and out it goes
static void Emit (rr_buf_t *b)
{
	RR_Printf (b, "\n");
	write_line (b->p);
	b->len = 0;
}

// an entity's number in the game's array, "-" for NULL, "?" for a pointer that is not in it
static void EntNum (rr_buf_t *b, const edict_t *e)
{
	uintptr_t	at = (uintptr_t)e, base;
	size_t		size;

	if (!e)
	{
		RR_Printf (b, "-");
		return;
	}
	base = game ? (uintptr_t)game->edicts : 0;
	size = game && game->edict_size > 0 ? (size_t)game->edict_size : 0;
	if (base && size && at >= base && (at - base) % size == 0 && (at - base) / size < (size_t)game->max_edicts)
	{
		RR_Printf (b, "%d", (int)((at - base) / size));
		return;
	}
	fprintf (stderr, "kphost: gitrace: a pointer outside the edicts\n");
	RR_Printf (b, "?");
}

static void Ent (rr_buf_t *b, const char *name, const edict_t *e)
{
	RR_Printf (b, " %s=", name);
	EntNum (b, e);
}

static void Int (rr_buf_t *b, const char *name, int v)
{
	RR_Printf (b, " %s=%d", name, v);
}

static void Mask (rr_buf_t *b, const char *name, int v)
{
	RR_Printf (b, " %s=0x%x", name, (unsigned)v);
}

static void Flt (rr_buf_t *b, const char *name, float v)
{
	RR_Printf (b, " %s=%.9g", name, v);
}

static void Vec (rr_buf_t *b, const char *name, const float *v)
{
	if (v)
		RR_Printf (b, " %s=%.9g,%.9g,%.9g", name, v[0], v[1], v[2]);
	else
		RR_Printf (b, " %s=-", name);
}

// a quoted string; one that starts with the home folder is written with that part as ~
static void Str (rr_buf_t *b, const char *name, const char *s)
{
	size_t	n = home ? strlen (home) : 0;
	char	*under;

	RR_Printf (b, " %s=", name);
	if (!s)
		RR_Printf (b, "-");
	else if (n && !strncmp (s, home, n) && (s[n] == '/' || !s[n]))
	{
		under = malloc (strlen (s) - n + 2);
		if (!under)
			Sys_Error ("gitrace: out of memory");
		sprintf (under, "~%s", s + n);
		RR_PutString (b, under);
		free (under);
	}
	else
		RR_PutString (b, s);
}

// ---- allocations ----

// the running number of a live block, 0 for one that is not known
static int BlockNumber (const void *p)
{
	int		i;

	for (i = 0; i < num_blocks; i++)
		if (blocks[i].p == p)
			return blocks[i].number;
	return 0;
}

static void BlockAdd (void *p, int tag)
{
	block_t	*grown;
	int		i;

	for (i = 0; i < num_blocks; i++)
		if (!blocks[i].p || blocks[i].p == p)
			break;
	if (i == num_blocks)
	{
		if (num_blocks == max_blocks)
		{
			max_blocks = max_blocks ? max_blocks * 2 : 256;
			grown = realloc (blocks, max_blocks * sizeof(*blocks));
			if (!grown)
				Sys_Error ("gitrace: out of memory");
			blocks = grown;
		}
		num_blocks++;
	}
	blocks[i].p = p;
	blocks[i].number = ++next_block;
	blocks[i].tag = tag;
}

static void Block (rr_buf_t *b, const char *name, const void *p)
{
	int		n = p ? BlockNumber (p) : -1;

	if (n < 0)
		RR_Printf (b, " %s=-", name);
	else if (n)
		RR_Printf (b, " %s=#%d", name, n);
	else
		RR_Printf (b, " %s=#?", name);
}

// ---- what the game calls ----

static void Gi_bprintf (int printlevel, char *fmt, ...)
{
	char	msg[BROADCAST_SIZE];
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (msg, sizeof(msg), fmt, ap);
	va_end (ap);
	engine.bprintf (printlevel, "%s", msg);
	RR_Printf (&line, "gi bprintf");
	Int (&line, "level", printlevel);
	Str (&line, "text", msg);
	Emit (&line);
}

static void Gi_dprintf (char *fmt, ...)
{
	char	msg[MSG_SIZE];
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (msg, sizeof(msg), fmt, ap);
	va_end (ap);
	engine.dprintf ("%s", msg);
	RR_Printf (&line, "gi dprintf");
	Str (&line, "text", msg);
	Emit (&line);
}

static void Gi_cprintf (edict_t *ent, int printlevel, char *fmt, ...)
{
	char	msg[MSG_SIZE];
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (msg, sizeof(msg), fmt, ap);
	va_end (ap);
	engine.cprintf (ent, printlevel, "%s", msg);
	RR_Printf (&line, "gi cprintf");
	Ent (&line, "ent", ent);
	Int (&line, "level", printlevel);
	Str (&line, "text", msg);
	Emit (&line);
}

static void Gi_centerprintf (edict_t *ent, char *fmt, ...)
{
	char	msg[MSG_SIZE];
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (msg, sizeof(msg), fmt, ap);
	va_end (ap);
	engine.centerprintf (ent, "%s", msg);
	RR_Printf (&line, "gi centerprintf");
	Ent (&line, "ent", ent);
	Str (&line, "text", msg);
	Emit (&line);
}

static void Gi_sound (edict_t *ent, int channel, int soundindex, float volume, float attenuation, float timeofs)
{
	engine.sound (ent, channel, soundindex, volume, attenuation, timeofs);
	RR_Printf (&line, "gi sound");
	Ent (&line, "ent", ent);
	Int (&line, "channel", channel);
	Int (&line, "soundindex", soundindex);
	Flt (&line, "volume", volume);
	Flt (&line, "attenuation", attenuation);
	Flt (&line, "timeofs", timeofs);
	Emit (&line);
}

static void Gi_positioned_sound (vec3_t origin, edict_t *ent, int channel, int soundindex, float volume,
	float attenuation, float timeofs)
{
	engine.positioned_sound (origin, ent, channel, soundindex, volume, attenuation, timeofs);
	RR_Printf (&line, "gi positioned_sound");
	Vec (&line, "origin", origin);
	Ent (&line, "ent", ent);
	Int (&line, "channel", channel);
	Int (&line, "soundindex", soundindex);
	Flt (&line, "volume", volume);
	Flt (&line, "attenuation", attenuation);
	Flt (&line, "timeofs", timeofs);
	Emit (&line);
}

static void Gi_configstring (int num, char *string)
{
	engine.configstring (num, string);
	RR_Printf (&line, "gi configstring");
	Int (&line, "num", num);
	Str (&line, "s", string);
	Emit (&line);
}

static void Gi_error (char *fmt, ...)
{
	char	msg[MSG_SIZE];
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (msg, sizeof(msg), fmt, ap);
	va_end (ap);
	RR_Printf (&line, "gi error");
	Str (&line, "text", msg);
	Emit (&line);
	engine.error ("%s", msg);
}

static int Gi_modelindex (char *name)
{
	int		index = engine.modelindex (name);

	RR_Printf (&line, "gi modelindex");
	Str (&line, "name", name);
	RR_Printf (&line, " ->");
	Int (&line, "index", index);
	Emit (&line);
	return index;
}

static int Gi_soundindex (char *name)
{
	int		index = engine.soundindex (name);

	RR_Printf (&line, "gi soundindex");
	Str (&line, "name", name);
	RR_Printf (&line, " ->");
	Int (&line, "index", index);
	Emit (&line);
	return index;
}

static int Gi_imageindex (char *name)
{
	int		index = engine.imageindex (name);

	RR_Printf (&line, "gi imageindex");
	Str (&line, "name", name);
	RR_Printf (&line, " ->");
	Int (&line, "index", index);
	Emit (&line);
	return index;
}

static int Gi_skinindex (int modelindex, char *name)
{
	int		index = engine.skinindex (modelindex, name);

	RR_Printf (&line, "gi skinindex");
	Int (&line, "modelindex", modelindex);
	Str (&line, "name", name);
	RR_Printf (&line, " ->");
	Int (&line, "index", index);
	Emit (&line);
	return index;
}

static void Gi_setmodel (edict_t *ent, char *name)
{
	engine.setmodel (ent, name);
	RR_Printf (&line, "gi setmodel");
	Ent (&line, "ent", ent);
	Str (&line, "name", name);
	Emit (&line);
}

static trace_t Gi_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, edict_t *passent, int contentmask)
{
	trace_t	tr = engine.trace (start, mins, maxs, end, passent, contentmask);

	RR_Printf (&line, "gi trace");
	Vec (&line, "start", start);
	Vec (&line, "mins", mins);
	Vec (&line, "maxs", maxs);
	Vec (&line, "end", end);
	Ent (&line, "pass", passent);
	Mask (&line, "mask", contentmask);
	RR_Printf (&line, " ->");
	Flt (&line, "frac", tr.fraction);
	Vec (&line, "endpos", tr.endpos);
	Vec (&line, "normal", tr.plane.normal);
	Flt (&line, "dist", tr.plane.dist);
	if (tr.surface)
		Str (&line, "surf", tr.surface->name);
	else
		RR_Printf (&line, " surf=-");
	Int (&line, "flags", tr.surface ? tr.surface->flags : 0);
	Int (&line, "value", tr.surface ? tr.surface->value : 0);
	Mask (&line, "contents", tr.contents);
	Ent (&line, "ent", tr.ent);
	Int (&line, "allsolid", tr.allsolid);
	Int (&line, "startsolid", tr.startsolid);
	Emit (&line);
	return tr;
}

static int Gi_pointcontents (vec3_t point)
{
	int		contents = engine.pointcontents (point);

	RR_Printf (&line, "gi pointcontents");
	Vec (&line, "point", point);
	RR_Printf (&line, " ->");
	Mask (&line, "contents", contents);
	Emit (&line);
	return contents;
}

static qboolean Gi_inPVS (vec3_t p1, vec3_t p2)
{
	qboolean	r = engine.inPVS (p1, p2);

	RR_Printf (&line, "gi inPVS");
	Vec (&line, "p1", p1);
	Vec (&line, "p2", p2);
	RR_Printf (&line, " ->");
	Int (&line, "r", r);
	Emit (&line);
	return r;
}

static qboolean Gi_inPHS (vec3_t p1, vec3_t p2)
{
	qboolean	r = engine.inPHS (p1, p2);

	RR_Printf (&line, "gi inPHS");
	Vec (&line, "p1", p1);
	Vec (&line, "p2", p2);
	RR_Printf (&line, " ->");
	Int (&line, "r", r);
	Emit (&line);
	return r;
}

static void Gi_SetAreaPortalState (int portalnum, qboolean open)
{
	engine.SetAreaPortalState (portalnum, open);
	RR_Printf (&line, "gi SetAreaPortalState");
	Int (&line, "portalnum", portalnum);
	Int (&line, "open", open);
	Emit (&line);
}

static qboolean Gi_AreasConnected (int area1, int area2)
{
	qboolean	r = engine.AreasConnected (area1, area2);

	RR_Printf (&line, "gi AreasConnected");
	Int (&line, "area1", area1);
	Int (&line, "area2", area2);
	RR_Printf (&line, " ->");
	Int (&line, "r", r);
	Emit (&line);
	return r;
}

static void Gi_linkentity (edict_t *ent)
{
	engine.linkentity (ent);
	RR_Printf (&line, "gi linkentity");
	Ent (&line, "ent", ent);
	Emit (&line);
}

static void Gi_unlinkentity (edict_t *ent)
{
	engine.unlinkentity (ent);
	RR_Printf (&line, "gi unlinkentity");
	Ent (&line, "ent", ent);
	Emit (&line);
}

static int Gi_BoxEdicts (vec3_t mins, vec3_t maxs, edict_t **list, int maxcount, int areatype)
{
	int		n = engine.BoxEdicts (mins, maxs, list, maxcount, areatype), i;

	RR_Printf (&line, "gi BoxEdicts");
	Vec (&line, "mins", mins);
	Vec (&line, "maxs", maxs);
	Int (&line, "maxcount", maxcount);
	Int (&line, "areatype", areatype);
	RR_Printf (&line, " ->");
	Int (&line, "n", n);
	RR_Printf (&line, " list=");
	for (i = 0; i < n && i < maxcount; i++)
	{
		if (i)
			RR_Printf (&line, ",");
		EntNum (&line, list[i]);
	}
	if (!i)
		RR_Printf (&line, "-");
	Emit (&line);
	return n;
}

static void Gi_Pmove (pmove_t *pmove)
{
	pmove_t	in = *pmove;
	int		i;

	engine.Pmove (pmove);
	RR_Printf (&line, "gi Pmove");
	RR_PutStruct (&line, pmove_in_fields, &in, NULL, NULL);
	RR_PutStruct (&line, pmove_cmd_fields, &in, NULL, NULL);
	RR_Printf (&line, " ->");
	RR_PutStruct (&line, pmove_out_fields, pmove, NULL, NULL);
	RR_Printf (&line, " touch=");
	for (i = 0; i < pmove->numtouch && i < MAXTOUCH; i++)
	{
		if (i)
			RR_Printf (&line, ",");
		EntNum (&line, pmove->touchents[i]);
	}
	Ent (&line, "ground", pmove->groundentity);
	Emit (&line);
}

static void Gi_multicast (vec3_t origin, multicast_t to)
{
	engine.multicast (origin, to);
	RR_Printf (&line, "gi multicast");
	Vec (&line, "origin", origin);
	Int (&line, "to", to);
	Emit (&line);
}

static void Gi_unicast (edict_t *ent, qboolean reliable)
{
	engine.unicast (ent, reliable);
	RR_Printf (&line, "gi unicast");
	Ent (&line, "ent", ent);
	Int (&line, "reliable", reliable);
	Emit (&line);
}

static void Gi_WriteChar (int c)
{
	engine.WriteChar (c);
	RR_Printf (&line, "gi WriteChar");
	Int (&line, "c", c);
	Emit (&line);
}

static void Gi_WriteByte (int c)
{
	engine.WriteByte (c);
	RR_Printf (&line, "gi WriteByte");
	Int (&line, "c", c);
	Emit (&line);
}

static void Gi_WriteShort (int c)
{
	engine.WriteShort (c);
	RR_Printf (&line, "gi WriteShort");
	Int (&line, "c", c);
	Emit (&line);
}

static void Gi_WriteLong (int c)
{
	engine.WriteLong (c);
	RR_Printf (&line, "gi WriteLong");
	Int (&line, "c", c);
	Emit (&line);
}

static void Gi_WriteFloat (float f)
{
	engine.WriteFloat (f);
	RR_Printf (&line, "gi WriteFloat");
	Flt (&line, "f", f);
	Emit (&line);
}

static void Gi_WriteString (char *s)
{
	engine.WriteString (s);
	RR_Printf (&line, "gi WriteString");
	Str (&line, "s", s);
	Emit (&line);
}

static void Gi_WritePosition (vec3_t pos)
{
	engine.WritePosition (pos);
	RR_Printf (&line, "gi WritePosition");
	Vec (&line, "pos", pos);
	Emit (&line);
}

static void Gi_WriteDir (vec3_t pos)
{
	engine.WriteDir (pos);
	RR_Printf (&line, "gi WriteDir");
	Vec (&line, "dir", pos);
	Emit (&line);
}

static void Gi_WriteAngle (float f)
{
	engine.WriteAngle (f);
	RR_Printf (&line, "gi WriteAngle");
	Flt (&line, "f", f);
	Emit (&line);
}

static void *Gi_TagMalloc (int size, int tag)
{
	void	*block = engine.TagMalloc (size, tag);

	if (block)
		BlockAdd (block, tag);
	RR_Printf (&line, "gi TagMalloc");
	Int (&line, "size", size);
	Int (&line, "tag", tag);
	RR_Printf (&line, " ->");
	Block (&line, "block", block);
	Emit (&line);
	return block;
}

static void Gi_TagFree (void *block)
{
	int		i;

	RR_Printf (&line, "gi TagFree");
	Block (&line, "block", block);
	for (i = 0; i < num_blocks; i++)
		if (block && blocks[i].p == block)
			blocks[i].p = NULL;
	engine.TagFree (block);
	Emit (&line);
}

static void Gi_FreeTags (int tag)
{
	int		i;

	for (i = 0; i < num_blocks; i++)
		if (blocks[i].p && blocks[i].tag == tag)
			blocks[i].p = NULL;
	engine.FreeTags (tag);
	RR_Printf (&line, "gi FreeTags");
	Int (&line, "tag", tag);
	Emit (&line);
}

static void Gi_ClearObjectBoundsCached (void)
{
	engine.ClearObjectBoundsCached ();
	RR_Printf (&line, "gi ClearObjectBoundsCached");
	Emit (&line);
}

static void Gi_StopRender (void)
{
	engine.StopRender ();
	RR_Printf (&line, "gi StopRender");
	Emit (&line);
}

static void CvarResult (const cvar_t *var)
{
	RR_Printf (&line, " ->");
	if (var)
		Str (&line, "string", var->string);
	else
		RR_Printf (&line, " string=-");
	Emit (&line);
}

static cvar_t *Gi_cvar (char *var_name, char *value, int flags)
{
	cvar_t	*var = engine.cvar (var_name, value, flags);

	RR_Printf (&line, "gi cvar");
	Str (&line, "name", var_name);
	Str (&line, "value", value);
	Int (&line, "flags", flags);
	CvarResult (var);
	return var;
}

static cvar_t *Gi_cvar_set (char *var_name, char *value)
{
	cvar_t	*var = engine.cvar_set (var_name, value);

	RR_Printf (&line, "gi cvar_set");
	Str (&line, "name", var_name);
	Str (&line, "value", value);
	CvarResult (var);
	return var;
}

static cvar_t *Gi_cvar_forceset (char *var_name, char *value)
{
	cvar_t	*var = engine.cvar_forceset (var_name, value);

	RR_Printf (&line, "gi cvar_forceset");
	Str (&line, "name", var_name);
	Str (&line, "value", value);
	CvarResult (var);
	return var;
}

static int Gi_argc (void)
{
	int		n = engine.argc ();

	RR_Printf (&line, "gi argc ->");
	Int (&line, "n", n);
	Emit (&line);
	return n;
}

static char *Gi_argv (int n)
{
	char	*s = engine.argv (n);

	RR_Printf (&line, "gi argv");
	Int (&line, "n", n);
	RR_Printf (&line, " ->");
	Str (&line, "s", s);
	Emit (&line);
	return s;
}

static char *Gi_args (void)
{
	char	*s = engine.args ();

	RR_Printf (&line, "gi args ->");
	Str (&line, "s", s);
	Emit (&line);
	return s;
}

static void Gi_AddCommandString (char *text)
{
	engine.AddCommandString (text);
	RR_Printf (&line, "gi AddCommandString");
	Str (&line, "text", text);
	Emit (&line);
}

static void Gi_DebugGraph (float value, int color)
{
	engine.DebugGraph (value, color);
	RR_Printf (&line, "gi DebugGraph");
	Flt (&line, "value", value);
	Int (&line, "color", color);
	Emit (&line);
}

// what the engine put in the part holds its own numbers and is not written; only how many boxes it found
static void Gi_GetObjectBounds (char *mdx_filename, model_part_t *model_part)
{
	int		i, found = 0;

	engine.GetObjectBounds (mdx_filename, model_part);
	for (i = 0; i < MAX_MODELPART_OBJECTS; i++)
		found += model_part->object_bounds[i] != 0;
	RR_Printf (&line, "gi GetObjectBounds");
	Str (&line, "filename", mdx_filename);
	RR_Printf (&line, " ->");
	Int (&line, "found", found);
	Emit (&line);
}

static void Gi_SaveCurrentGame (void)
{
	engine.SaveCurrentGame ();
	RR_Printf (&line, "gi SaveCurrentGame");
	Emit (&line);
}

#define WRAP(name)	.name = Gi_##name,
static game_import_t	wrapped = { GI_SLOTS (WRAP) };

// ---- what the engine calls ----

static void Ge_Init (void)
{
	RR_Printf (&line, "ge Init");
	Emit (&line);
	original.Init ();
}

static void Ge_Shutdown (void)
{
	RR_Printf (&line, "ge Shutdown");
	Emit (&line);
	original.Shutdown ();
}

static void Ge_SpawnEntities (char *mapname, char *entstring, char *spawnpoint)
{
	char	hex[SHA256_HEX];
	size_t	len = entstring ? strlen (entstring) : 0;

	SHA256_Of (entstring ? entstring : "", len, hex);
	hex[16] = 0;
	RR_Printf (&line, "ge SpawnEntities");
	Str (&line, "mapname", mapname);
	RR_Printf (&line, " entities=%u:%s", (unsigned)len, hex);
	Str (&line, "spawnpoint", spawnpoint);
	Emit (&line);
	original.SpawnEntities (mapname, entstring, spawnpoint);
}

static void Ge_WriteGame (char *filename, qboolean autosave)
{
	RR_Printf (&line, "ge WriteGame");
	Str (&line, "filename", filename);
	Int (&line, "autosave", autosave);
	Emit (&line);
	original.WriteGame (filename, autosave);
}

static void Ge_ReadGame (char *filename)
{
	RR_Printf (&line, "ge ReadGame");
	Str (&line, "filename", filename);
	Emit (&line);
	original.ReadGame (filename);
}

static void Ge_WriteLevel (char *filename)
{
	RR_Printf (&line, "ge WriteLevel");
	Str (&line, "filename", filename);
	Emit (&line);
	original.WriteLevel (filename);
}

static void Ge_ReadLevel (char *filename)
{
	RR_Printf (&line, "ge ReadLevel");
	Str (&line, "filename", filename);
	Emit (&line);
	original.ReadLevel (filename);
}

static qboolean Ge_ClientConnect (edict_t *ent, char *userinfo)
{
	qboolean	ok;

	RR_Printf (&line, "ge ClientConnect");
	Ent (&line, "ent", ent);
	Str (&line, "userinfo", userinfo);
	Emit (&line);
	ok = original.ClientConnect (ent, userinfo);
	RR_Printf (&line, "ge ClientConnect ->");
	Int (&line, "ok", ok);
	Str (&line, "userinfo", userinfo);
	Emit (&line);
	return ok;
}

static void Ge_ClientBegin (edict_t *ent)
{
	RR_Printf (&line, "ge ClientBegin");
	Ent (&line, "ent", ent);
	Emit (&line);
	original.ClientBegin (ent);
}

static void Ge_ClientUserinfoChanged (edict_t *ent, char *userinfo)
{
	RR_Printf (&line, "ge ClientUserinfoChanged");
	Ent (&line, "ent", ent);
	Str (&line, "userinfo", userinfo);
	Emit (&line);
	original.ClientUserinfoChanged (ent, userinfo);
}

static void Ge_ClientDisconnect (edict_t *ent)
{
	RR_Printf (&line, "ge ClientDisconnect");
	Ent (&line, "ent", ent);
	Emit (&line);
	original.ClientDisconnect (ent);
}

static void Ge_ClientCommand (edict_t *ent)
{
	RR_Printf (&line, "ge ClientCommand");
	Ent (&line, "ent", ent);
	Emit (&line);
	original.ClientCommand (ent);
}

static void Ge_ClientThink (edict_t *ent, usercmd_t *cmd)
{
	RR_Printf (&line, "ge ClientThink");
	Ent (&line, "ent", ent);
	RR_PutStruct (&line, rr_usercmd_fields, cmd, NULL, NULL);
	Emit (&line);
	original.ClientThink (ent, cmd);
}

static void Ge_RunFrame (void)
{
	RR_Printf (&line, "ge RunFrame");
	Emit (&line);
	original.RunFrame ();
}

static void Ge_ServerCommand (void)
{
	RR_Printf (&line, "ge ServerCommand");
	Emit (&line);
	original.ServerCommand ();
}

static int *Ge_GetNumObjectBounds (void)
{
	int		*n;

	RR_Printf (&line, "ge GetNumObjectBounds");
	Emit (&line);
	n = original.GetNumObjectBounds ();
	RR_Printf (&line, "ge GetNumObjectBounds ->");
	if (n)
		Int (&line, "n", *n);
	else
		RR_Printf (&line, " n=-");
	Emit (&line);
	return n;
}

static void *Ge_GetObjectBoundsPointer (void)
{
	void	*p;

	RR_Printf (&line, "ge GetObjectBoundsPointer");
	Emit (&line);
	p = original.GetObjectBoundsPointer ();
	RR_Printf (&line, "ge GetObjectBoundsPointer ->");
	Int (&line, "set", p != NULL);
	Emit (&line);
	return p;
}

static int Ge_GetNumJuniors (void)
{
	int		n;

	RR_Printf (&line, "ge GetNumJuniors");
	Emit (&line);
	n = original.GetNumJuniors ();
	RR_Printf (&line, "ge GetNumJuniors ->");
	Int (&line, "n", n);
	Emit (&line);
	return n;
}

// ---- the wrapper ----

#define PATCH(name)	original.name = game->name; game->name = Ge_##name;

struct game_export_s *Gitrace_Wrap (struct game_import_s *import, gitrace_getapi_t get_api, void (*write) (const char *))
{
	engine = *import;
	write_line = write;
	home = getenv ("HOME");
	game = get_api (&wrapped);
	if (game && game->Init != Ge_Init)
	{
		GE_SLOTS (PATCH)
	}
	return game;
}
