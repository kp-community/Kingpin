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
// the stub game as a game library of its own, for kphost --game-library: its export, and what the stub game and
// game/q_shared.c take from the host when it is linked in. It plays a scene without sv lines, as kphost plays a
// scenario with a game library.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../game/q_shared.h"
#include "../../game/game.h"
#include "../../game/kp_ext.h"
#include "../../game/kp_file.h"
#include "../../game/kp_collision.h"
#include <math.h>
#include "../host/host.h"

const char *Host_Scene (void)
{
	return "";
}

void Com_Printf (char *msg, ...)
{
	va_list	ap;

	va_start (ap, msg);
	vprintf (msg, ap);
	va_end (ap);
}

/*
===============
The probe of KP-RFC 0001, the module's side. GetGameExtensions checks what the server's table gives and may not call
the game's imports, so it records the first check that failed; the game's Init then reports it with the import error,
which ends the scenario. The environment variable KP_EXTPROBE chooses what the module answers: nothing (a valid table),
"large" (a valid table larger than the revision's) or "decline" (NULL); "off" answers a valid table and probes nothing,
for the engine's own program, which has no test extension (host.dedicated_console).
===============
*/
static const kp_engine_base_t	*engine;
static const char				*probe_failed;
static int						probe_declined;
static const char				*probe_file;
static void						(*probe_error) (char *fmt, ...);
static void						(*game_init) (void);
static void						(*game_shutdown) (void);

static const kp_game_base_t	valid_base = { sizeof(kp_game_base_t), KP_EXT_SPEC_VERSION };
static const struct
{
	kp_game_base_t	base;
	uint32_t		member_of_a_later_revision;
} large_base = { { sizeof(large_base), KP_EXT_SPEC_VERSION }, 7 };

static void Probe (int ok, const char *what)
{
	if (!ok && !probe_failed)
		probe_failed = what;
}

/*
The file service extension on the real search path of a game folder tests/server/fileprobe.py made: the
pak file pak9.pak holds kp_probe/in_pak.txt and kp_probe/dup.txt, the folder kp_probe has loose.txt, empty.txt, dup.txt,
max.bin (64 MiB), big.bin (64 MiB and a byte) and huge.bin (4 GiB and 5 bytes). Returns the first check that failed, NULL when all passed. One buffer
is left outstanding on purpose: kphost checks that the server released it.
*/
#define	FILE_CHECK(cond, text)	do { if (!(cond)) return text; } while (0)

static int Equal (const void *data, uint32_t size, const char *text)
{
	return size == strlen (text) && !memcmp (data, text, size) && ((const char *)data)[size] == 0;
}

static const char *FileProbe (void)
{
	const kp_file_draft1_t	*f = (const kp_file_draft1_t *)engine->GetExtension (KP_FILE_EXTENSION);
	static const char		*refused[] = {"../maps/x.bsp", "/etc/passwd", "c:/x", "a\\b", "defs//x.txt", "defs/x.txt/", "nul.txt", "",
		"a/../b", "COM1", "dir/lpt9.txt", "Aux.dat", "conin$", "nul .txt", "x.", "dir/x ",
		"123456789012345678901234567890123456789012345678901234567890123x"};
	void		*data;
	uint32_t	size, i;
	char		name[64];

	FILE_CHECK (f && f->Load && f->Free && f->Source, "the file service table");
	FILE_CHECK (engine->GetExtension (KP_FILE_EXTENSION) == (const void *)f, "the same file service table twice");

	// checks 2 and 3: the files, in another letter case too; a pak file before a loose file; a folder is not found
	FILE_CHECK (f->Load ("kp_probe/in_pak.txt", &data, &size) == KP_FILE_OK && Equal (data, size, "in the pak\n"), "a file of a pak file");
	f->Free (data);
	FILE_CHECK (f->Load ("KP_Probe/IN_PAK.TXT", &data, &size) == KP_FILE_OK && Equal (data, size, "in the pak\n"), "a pak file's file in another case");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/loose.txt", &data, &size) == KP_FILE_OK && Equal (data, size, "loose\n"), "a loose file");
	f->Free (data);
	FILE_CHECK (f->Load ("KP_PROBE/Loose.Txt", &data, &size) == KP_FILE_OK && Equal (data, size, "loose\n"), "a loose file in another case");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/empty.txt", &data, &size) == KP_FILE_OK && size == 0 && data && ((char *)data)[0] == 0, "an empty file");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/dup.txt", &data, &size) == KP_FILE_OK && Equal (data, size, "pak"), "the pak file before the loose file");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/nothing.txt", &data, &size) == KP_FILE_NOT_FOUND && !data && !size, "a file that is not there");
	FILE_CHECK (f->Load ("kp_probe", &data, &size) == KP_FILE_NOT_FOUND && !data && !size, "a folder");

	// check 4: 64 MiB is read, a byte more is not
	FILE_CHECK (f->Load ("kp_probe/max.bin", &data, &size) == KP_FILE_OK && size == KP_FILE_MAX_SIZE
		&& ((char *)data)[size] == 0 && ((char *)data)[size - 1] == 'm', "a file of 64 MiB");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/big.bin", &data, &size) == KP_FILE_TOO_LARGE && !data && !size, "a file of 64 MiB and a byte");
	FILE_CHECK (f->Load ("kp_probe/huge.bin", &data, &size) == KP_FILE_TOO_LARGE && !data && !size, "a file of 4 GiB and 5 bytes");

	// checks 5 and 6: the refusals, with NULL and 0 after each
	for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
	{
		data = (void *)1;
		size = 9;
		FILE_CHECK (f->Load (refused[i], &data, &size) == KP_FILE_REFUSED && !data && !size, "a refused path");
		FILE_CHECK (f->Source (refused[i], name, sizeof(name)) == KP_FILE_REFUSED && name[0] == 0, "Source of a refused path");
	}
	FILE_CHECK (f->Load (NULL, &data, &size) == KP_FILE_REFUSED, "a NULL path");
	FILE_CHECK (f->Source (NULL, name, sizeof(name)) == KP_FILE_REFUSED, "Source of a NULL path");
	FILE_CHECK (f->Source ("kp_probe/loose.txt", NULL, 64) == KP_FILE_REFUSED, "Source with a NULL name");
	f->Free (NULL);

	// checks 10 to 16: the source names, the size against the name, no change beyond the size
	memset (name, 0x55, sizeof(name));
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/pak9.pak"), "the source of a pak file's file");
	FILE_CHECK (f->Source ("kp_probe/dup.txt", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/pak9.pak"), "the source of a file in both");
	FILE_CHECK (f->Source ("KP_PROBE/LOOSE.TXT", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/-"), "the source of a loose file");
	FILE_CHECK (f->Source ("kp_probe/empty.txt", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/-"), "the source of an empty file");
	FILE_CHECK (f->Source ("kp_probe/big.bin", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/-"), "Source ignores the size limit");
	FILE_CHECK (f->Source ("kp_probe/nothing.txt", name, sizeof(name)) == KP_FILE_NOT_FOUND && name[0] == 0, "Source of a file that is not there");
	FILE_CHECK (f->Source ("kp_probe", name, sizeof(name)) == KP_FILE_NOT_FOUND, "Source of a folder");
	memset (name, 0x55, sizeof(name));
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, 22) == KP_FILE_OK && name[21] == 0 && name[22] == 0x55, "a size of the name's length and 1");
	memset (name, 0x55, sizeof(name));
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, 21) == KP_FILE_NO_FIT && name[0] == 0 && name[21] == 0x55, "a size of the name's length");
	memset (name, 0x55, sizeof(name));
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, 1) == KP_FILE_NO_FIT && name[0] == 0 && name[1] == 0x55, "a size of 1");
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, 0) == KP_FILE_NO_FIT, "a size of 0");
	// check 8: a buffer is left outstanding for the server to release
	FILE_CHECK (f->Load ("kp_probe/in_pak.txt", &data, &size) == KP_FILE_OK, "the buffer left outstanding");
	return NULL;
}

static const host_test_extension_t *TestExtension (void)
{
	return engine ? (const host_test_extension_t *)engine->GetExtension (HOST_TEST_EXTENSION) : NULL;
}

const kp_game_base_t *KP_EXT_CALL GetGameExtensions (const kp_engine_base_t *e)
{
	const char	*mode = getenv ("KP_EXTPROBE");
	char		unterminated[KP_EXT_NAME_BYTES];
	const host_test_extension_t	*table;

	if (mode && !strcmp (mode, "off"))
		return &valid_base;
	engine = e;
	Probe (e && e->struct_size >= sizeof(kp_engine_base_t) && e->spec_version == KP_EXT_SPEC_VERSION && e->GetExtension,
		"the server's base table");
	if (!e || !e->GetExtension)
		return NULL;

	table = TestExtension ();
	Probe (table && table->magic == HOST_TEST_MAGIC, "the registered extension");
	Probe (TestExtension () == table, "the same pointer for the same name");
	Probe (!e->GetExtension ("KP_DRAFT_TEST_2"), "NULL for an unknown name");
	Probe (!e->GetExtension ("KP_COLLISION__V1"), "NULL for an invalid name");
	Probe (!e->GetExtension (""), "NULL for an empty name");
	memset (unterminated, 'A', sizeof(unterminated));
	Probe (!e->GetExtension (unterminated), "NULL for a name with no end within 64 bytes");

	if (mode && !strcmp (mode, "decline"))
	{
		probe_declined = 1;
		return NULL;
	}
	return mode && !strcmp (mode, "large") ? &large_base.base : &valid_base;
}

static void ProbeInit (void)
{
	if (probe_declined)
		Probe (!TestExtension (), "no table after the module declined");
	else if (engine && getenv ("KP_EXTPROBE") && !strcmp (getenv ("KP_EXTPROBE"), "file"))
	{
		probe_file = FileProbe ();
		Probe (!probe_file, probe_file);
	}
	else if (engine)
		Probe (TestExtension () != NULL, "the table in Init");
	if (probe_failed)
		probe_error ("extension probe failed: %s", probe_failed);
	game_init ();
}


/*
The entity collision query extension on the generated map, whose one inline model *1 is a door (a solid brush
from (248, 96, 0) to (264, 160, 96)): the probe sets up entities from it, in the first frame, and sweeps through each with
TraceEntity, comparing with gi.trace where the entity is the nearest thing. The stub game's own mover is put out of the way.
*/
static game_import_t	probe_gi;
static game_export_t	*probe_game;
static void				(*game_runframe) (void);
static int				collision_done;

static edict_t *SpawnProbe (solid_t solid, int svflags, const char *model, float x, float y, float z, float yaw)
{
	edict_t	*e = (edict_t *)((byte *)probe_game->edicts + probe_game->edict_size * probe_game->num_edicts);

	memset (e, 0, probe_game->edict_size);
	e->inuse = true;
	e->s.number = probe_game->num_edicts;
	e->solid = solid;
	e->svflags = svflags;
	VectorSet (e->s.origin, x, y, z);
	VectorSet (e->s.angles, 0, yaw, 0);
	if (model)
		probe_gi.setmodel (e, (char *)model);
	else
	{
		VectorSet (e->mins, -16, -16, -24);
		VectorSet (e->maxs, 16, 16, 32);
	}
	probe_game->num_edicts++;
	if (solid != SOLID_NOT || model)
		probe_gi.linkentity (e);
	return e;
}

static int Near (float a, float b)
{
	return fabsf (a - b) < 0.05f;		// the clip stops 1/32 of a unit short of a surface
}

#define	COLL_CHECK(cond, text)	do { if (!(cond)) return text; } while (0)

static int32_t			last_status;
static kp_trace_v1_t	last_trace;		// the last sweep's result, for the message when a check fails

// a sweep of a point from s to e
static int32_t Sweep (const kp_collision_v1_t *c, int entity, int mask, const float *s, const float *e, kp_trace_v1_t *r)
{
	last_status = c->TraceEntity (s, NULL, NULL, e, entity, mask, r);
	last_trace = *r;
	return last_status;
}

static trace_t WorldTrace (vec3_t s, vec3_t e, int mask)
{
	return probe_gi.trace (s, NULL, NULL, e, NULL, mask);
}

#define	VEC(x, y, z)	((float[3]){x, y, z})

// the solid entities: the geometry, and gi.trace where the entity is the nearest thing; started inside, wholly inside, and a
// sweep that crosses the world first
static const char *ProbeSolid (const kp_collision_v1_t *c, const edict_t *box)
{
	kp_trace_v1_t	r;
	trace_t			t;
	edict_t			*brush, *rotated, *floor_box;
	int				number;
	float			mn[3] = {-1, -1, -1}, mx[3] = {1, 1, 1}, in[3] = {400, 128, 200}, out[3] = {405, 128, 200};

	brush = SpawnProbe (SOLID_BSP, 0, "*1", 0, 0, 0, 0);
	rotated = SpawnProbe (SOLID_BSP, 0, "*1", 256, 0, 0, 90);
	floor_box = SpawnProbe (SOLID_BBOX, 0, NULL, 128, 128, 60, 0);

	number = brush->s.number;
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (200, 128, 48), VEC (300, 128, 48), &r) == KP_COLLISION_TRACED, "a brush entity: traced");
	COLL_CHECK (Near (r.fraction, 0.48f) && Near (r.endpos[0], 248) && Near (r.plane_normal[0], -1) && r.entity == number
		&& r.contents == CONTENTS_SOLID && !r.allsolid && !r.startsolid, "a brush entity: the hit");
	t = WorldTrace (VEC (200, 128, 48), VEC (300, 128, 48), MASK_ALL);
	COLL_CHECK (t.ent == brush && Near (t.fraction, r.fraction) && Near (t.plane.normal[0], r.plane_normal[0]), "a brush entity: as gi.trace");
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (200, 128, 48), VEC (220, 128, 48), &r) == KP_COLLISION_TRACED && r.fraction == 1 && r.entity == -1
		&& Near (r.endpos[0], 220), "a brush entity: a miss");
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (256, 128, 48), VEC (300, 128, 48), &r) == KP_COLLISION_TRACED && r.startsolid == 1
		&& !r.allsolid && r.entity == number, "a brush entity: started inside");

	number = rotated->s.number;
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (128, 200, 48), VEC (128, 300, 48), &r) == KP_COLLISION_TRACED && Near (r.fraction, 0.48f)
		&& Near (r.endpos[1], 248) && Near (r.plane_normal[1], -1) && Near (r.plane_normal[0], 0) && r.entity == number,
		"a rotated brush entity: turned by its angles, the normal in the world frame");
	t = WorldTrace (VEC (128, 200, 48), VEC (128, 300, 48), MASK_ALL);
	COLL_CHECK (t.ent == rotated && Near (t.fraction, r.fraction), "a rotated brush entity: as gi.trace");
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (200, 128, 48), VEC (300, 128, 48), &r) == KP_COLLISION_TRACED && r.fraction == 1,
		"a rotated brush entity: not where it was before it turned");

	number = box->s.number;
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (300, 128, 200), VEC (500, 128, 200), &r) == KP_COLLISION_TRACED && Near (r.fraction, 0.42f)
		&& Near (r.plane_normal[0], -1) && r.contents == CONTENTS_MONSTER && r.surface_name[0] == 0 && r.surface_flags == 0
		&& r.entity == number, "a box entity: the hit");
	t = WorldTrace (VEC (300, 128, 200), VEC (500, 128, 200), MASK_ALL);
	COLL_CHECK (t.ent == box && Near (t.fraction, r.fraction), "a box entity: as gi.trace");
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (300, 128, 100), VEC (500, 128, 100), &r) == KP_COLLISION_TRACED && r.fraction == 1 && r.entity == -1,
		"a box entity: a miss");

	COLL_CHECK (c->TraceEntity (in, NULL, NULL, VEC (500, 128, 200), number, MASK_ALL, &r) == KP_COLLISION_TRACED
		&& r.startsolid == 1 && !r.allsolid && r.entity == number, "a box entity: started inside");
	COLL_CHECK (c->TraceEntity (in, mn, mx, out, number, MASK_ALL, &r) == KP_COLLISION_TRACED && r.allsolid == 1 && r.startsolid == 1
		&& r.fraction == 0 && r.entity == number && r.plane_normal[0] == 0 && r.contents == 0, "a box entity: wholly inside");
	number = floor_box->s.number;
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (128, 128, -50), VEC (128, 128, 100), &r) == KP_COLLISION_TRACED && Near (r.fraction, 86.0f / 150.0f)
		&& r.entity == number, "a sweep that crosses the floor of the world first still hits the entity");
	t = WorldTrace (VEC (128, 128, -50), VEC (128, 128, 100), MASK_ALL);
	COLL_CHECK (t.ent == probe_game->edicts, "gi.trace stops at the world");
	return NULL;
}

// a trigger volume: gi.trace passes through, the mask decides, the angles do not matter; no special case for a dead body
static const char *ProbeTriggers (const kp_collision_v1_t *c)
{
	kp_trace_v1_t	r;
	trace_t			t;
	edict_t			*trigger, *trigger_rot, *trigger_box, *dead;
	int				number;

	trigger = SpawnProbe (SOLID_TRIGGER, 0, "*1", 0, 0, 300, 0);
	trigger_rot = SpawnProbe (SOLID_TRIGGER, 0, "*1", 0, 0, 500, 45);
	trigger_box = SpawnProbe (SOLID_TRIGGER, 0, NULL, 400, 128, 600, 0);
	dead = SpawnProbe (SOLID_BBOX, SVF_DEADMONSTER, NULL, 400, 128, 800, 0);

	number = trigger->s.number;
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (200, 128, 348), VEC (300, 128, 348), &r) == KP_COLLISION_TRACED && Near (r.fraction, 0.48f)
		&& r.entity == number && r.contents == CONTENTS_SOLID, "a trigger volume: hit with MASK_ALL");
	t = WorldTrace (VEC (200, 128, 348), VEC (300, 128, 348), MASK_ALL);
	COLL_CHECK (t.fraction == 1.0f, "a trigger volume: gi.trace passes through it");
	COLL_CHECK (Sweep (c, number, MASK_PLAYERSOLID, VEC (200, 128, 348), VEC (300, 128, 348), &r) == KP_COLLISION_TRACED && Near (r.fraction, 0.48f),
		"a trigger volume: hit with MASK_PLAYERSOLID");
	COLL_CHECK (Sweep (c, number, CONTENTS_WATER, VEC (200, 128, 348), VEC (300, 128, 348), &r) == KP_COLLISION_TRACED && r.fraction == 1 && r.entity == -1,
		"a trigger volume: not hit with a mask that does not match");
	number = trigger_rot->s.number;
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (200, 128, 548), VEC (300, 128, 548), &r) == KP_COLLISION_TRACED && Near (r.fraction, 0.48f)
		&& Near (r.plane_normal[0], -1), "a trigger volume whose angles are not zero is hit as if they were");
	number = trigger_box->s.number;
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (300, 128, 600), VEC (500, 128, 600), &r) == KP_COLLISION_TRACED && Near (r.fraction, 0.42f)
		&& r.contents == CONTENTS_MONSTER, "a trigger volume with no model is hit as a box");

	number = dead->s.number;
	COLL_CHECK (Sweep (c, number, CONTENTS_MONSTER, VEC (300, 128, 800), VEC (500, 128, 800), &r) == KP_COLLISION_TRACED && Near (r.fraction, 0.42f),
		"a dead body: hit with CONTENTS_MONSTER and not CONTENTS_DEADMONSTER");
	t = WorldTrace (VEC (300, 128, 800), VEC (500, 128, 800), CONTENTS_MONSTER);
	COLL_CHECK (t.fraction == 1.0f, "a dead body: gi.trace leaves it out with that mask");
	COLL_CHECK (Sweep (c, number, CONTENTS_DEADMONSTER, VEC (300, 128, 800), VEC (500, 128, 800), &r) == KP_COLLISION_TRACED && r.fraction == 1
		&& r.entity == -1, "a dead body: not hit with CONTENTS_DEADMONSTER alone, whose contents are CONTENTS_MONSTER");
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (300, 128, 800), VEC (500, 128, 800), &r) == KP_COLLISION_TRACED && Near (r.fraction, 0.42f),
		"a dead body: hit with MASK_ALL");
	return NULL;
}

// the entities that are skipped and the arguments that are refused, each with a clear trace
static const char *ProbeRefused (const kp_collision_v1_t *c, const edict_t *box)
{
	kp_trace_v1_t	r, z;
	edict_t			*e;
	int				number;
	float			nan = (float)NAN, bad[3] = {0, 0, 0}, zero[3] = {0, 0, 0}, mn[3] = {-1, -1, -1}, mx[3] = {1, 1, 1};
	float			in[3] = {400, 128, 200}, out[3] = {405, 128, 200};

	e = SpawnProbe (SOLID_BBOX, 0, NULL, 700, 128, 200, 0);
	e->inuse = false;
	number = e->s.number;
	COLL_CHECK (Sweep (c, number, MASK_ALL, VEC (600, 128, 200), VEC (800, 128, 200), &r) == KP_COLLISION_SKIPPED && r.fraction == 1 && r.entity == -1
		&& Near (r.endpos[0], 800), "a free entity is skipped");
	e = SpawnProbe (SOLID_BBOX, 0, NULL, 700, 128, 200, 0);
	probe_gi.unlinkentity (e);
	COLL_CHECK (Sweep (c, e->s.number, MASK_ALL, VEC (600, 128, 200), VEC (800, 128, 200), &r) == KP_COLLISION_SKIPPED, "an unlinked entity is skipped");
	e = SpawnProbe (SOLID_NOT, 0, NULL, 700, 128, 200, 0);
	probe_gi.linkentity (e);
	COLL_CHECK (Sweep (c, e->s.number, MASK_ALL, VEC (600, 128, 200), VEC (800, 128, 200), &r) == KP_COLLISION_SKIPPED, "a SOLID_NOT entity is skipped");
	e = SpawnProbe (SOLID_BSP, 0, NULL, 700, 128, 200, 0);
	COLL_CHECK (Sweep (c, e->s.number, MASK_ALL, VEC (600, 128, 200), VEC (800, 128, 200), &r) == KP_COLLISION_SKIPPED, "a SOLID_BSP entity with no model is skipped");
	COLL_CHECK (Sweep (c, 0, MASK_ALL, VEC (600, 128, 200), VEC (800, 128, 200), &r) == KP_COLLISION_SKIPPED && r.entity == -1, "entity 0 is skipped");

	number = box->s.number;
	COLL_CHECK (c->TraceEntity (NULL, NULL, NULL, out, number, MASK_ALL, &r) == KP_COLLISION_INVALID && r.fraction == 1, "a NULL start");
	bad[1] = nan;
	COLL_CHECK (c->TraceEntity (bad, NULL, NULL, out, number, MASK_ALL, &r) == KP_COLLISION_INVALID, "a NaN coordinate");
	COLL_CHECK (c->TraceEntity (in, mx, mn, out, number, MASK_ALL, &r) == KP_COLLISION_INVALID, "an inverted box");
	COLL_CHECK (Sweep (c, -1, MASK_ALL, VEC (0, 0, 0), VEC (1, 1, 1), &r) == KP_COLLISION_INVALID, "a negative entity number");
	COLL_CHECK (Sweep (c, probe_game->num_edicts, MASK_ALL, VEC (0, 0, 0), VEC (1, 1, 1), &r) == KP_COLLISION_INVALID, "a number past num_edicts");
	COLL_CHECK (c->TraceEntity (in, NULL, NULL, out, number, MASK_ALL, &r) == KP_COLLISION_TRACED && r.startsolid == 1, "NULL mins and maxs");
	COLL_CHECK (c->TraceEntity (in, zero, zero, out, number, MASK_ALL, &z) == KP_COLLISION_TRACED && !memcmp (&r, &z, sizeof(r)),
		"NULL mins and maxs are a box of zeros");
	return NULL;
}

static const char *CollisionProbe (void)
{
	const kp_collision_v1_t	*c = (const kp_collision_v1_t *)engine->GetExtension (KP_COLLISION_EXTENSION);
	const char		*failed;
	edict_t			*box, *e;
	int				maxclients = (int)probe_gi.cvar ("maxclients", "1", 0)->value;

	COLL_CHECK (c && c->TraceEntity, "the collision table");
	COLL_CHECK (engine->GetExtension (KP_COLLISION_EXTENSION) == (const void *)c, "the same collision table twice");
	// the stub game's mover (a SOLID_BSP entity of the same model) is out of the way
	e = (edict_t *)((byte *)probe_game->edicts + probe_game->edict_size * (maxclients + 1));
	if (e->solid == SOLID_BSP)
	{
		e->solid = SOLID_NOT;
		probe_gi.unlinkentity (e);
	}

	box = SpawnProbe (SOLID_BBOX, 0, NULL, 400, 128, 200, 0);
	failed = ProbeSolid (c, box);
	if (!failed)
		failed = ProbeTriggers (c);
	if (!failed)
		failed = ProbeRefused (c, box);
	return failed;
}

static void ProbeRunFrame (void)
{
	const char	*mode = getenv ("KP_EXTPROBE");

	if (!collision_done && engine && mode && !strcmp (mode, "collision") && probe_game->num_edicts > 1)
	{
		collision_done = 1;
		probe_file = CollisionProbe ();
		if (probe_file)
			probe_error ("collision probe failed: %s (the last sweep: status %d, allsolid %d, startsolid %d, fraction %g, endpos %g %g %g, normal %g %g %g, contents %d, entity %d, surface \"%s\")",
				probe_file, (int)last_status, last_trace.allsolid, last_trace.startsolid, last_trace.fraction, last_trace.endpos[0], last_trace.endpos[1],
				last_trace.endpos[2], last_trace.plane_normal[0], last_trace.plane_normal[1], last_trace.plane_normal[2], last_trace.contents, last_trace.entity,
				last_trace.surface_name);
	}
	game_runframe ();
}

// the server's table is gone when it calls Shutdown (KP-RFC 0001, Section 5)
static void ProbeShutdown (void)
{
	if (engine && engine->GetExtension (HOST_TEST_EXTENSION))
		probe_error ("extension probe failed: the table is still there in Shutdown");
	game_shutdown ();
}

game_export_t *GetGameAPI (game_import_t *import)
{
	game_export_t	*game = Game_GetAPI (import);

	probe_error = import->error;
	probe_gi = *import;
	probe_game = game;
	game_runframe = game->RunFrame;
	game->RunFrame = ProbeRunFrame;
	game_init = game->Init;
	game->Init = ProbeInit;
	game_shutdown = game->Shutdown;
	game->Shutdown = ProbeShutdown;
	return game;
}
