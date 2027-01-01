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
// The collision map's queries on a case (tests/README.md, "The loader tests": the ctrace kind). The case's queries file
// holds one query a line; each is run through the public interface of qcommon/cmodel.c (qcommon.h and the surface table
// it declares) and answered with one line, "KIND key=value ...". Floats are written as the bits of the IEEE single
// (%08x, a word for each component), so the answer shows every bit; integers are decimal, contents and flags hex. The
// counters the queries move (c_traces and the others) are not part of an answer. A query that ends in ERR_DROP is
// answered "KIND drop=1 msg=..." and the next query runs on what the drop left. The language (the first word of a line;
// # starts a comment):
//
//   load FILE [cl=0|1] [flush=0|1]   CM_LoadMap; FILE is . (the case's map), - (the empty name), NULL or a name
//   trace S E MINS MAXS head=H mask=M      CM_BoxTrace         ttrace: the same with org=O ang=A (CM_TransformedBoxTrace)
//   otrace S E MINS MAXS A0 A1 A2 head=H mask=M    CM_ShapeTrace, the box MINS..MAXS along its axes A0, A1 and A2,
//                                          answered as a trace is; totrace: the same with org=O ang=A
//                                          (CM_TransformedShapeTrace)
//   strace S E R head=H mask=M             CM_ShapeTrace, the sphere of radius R, answered as a trace is; tstrace: the
//                                          same with org=O ang=A (CM_TransformedShapeTrace)
//   etrace S E MOVER kind=box|ball MINS MAXS org=O ang=A mask=M    CM_EntityShapeTrace: MOVER (point, box MINS MAXS,
//                                          obox MINS MAXS A0 A1 A2 or sphere R) swept against an entity's own shape
//                                          (a box, or a ball as its cube MINS..MAXS, in the frame of the entity at O
//                                          turned by A), answered as a trace is
//   point P head=H                         CM_PointContents    tpoint: with org=O ang=A (CM_TransformedPointContents)
//   leaf P                                 CM_PointLeafnum
//   leafs MINS MAXS n=N top=1|0            CM_BoxLeafnums with room for N leaves, the world's head node or NULL as topnode
//   box MINS MAXS                          CM_HeadnodeForBox (its answer is the head node H "box" names afterwards)
//   pvs C | phs C                          CM_ClusterPVS, CM_ClusterPHS
//   selfvis C                              whether cluster C has its own bit set in its PVS row and in its PHS row
//   cluster L | area L                     CM_LeafCluster, CM_LeafArea
//   conn A B | portal N V | areabits A     CM_AreasConnected, CM_SetAreaPortalState, CM_WriteAreaBits
//   hvis NODE HEXBYTES                     CM_HeadnodeVisible on the bytes
//   inline NAME|-|kept [keep=1]            CM_InlineModel (- is NULL); keep=1 keeps the model it gives for later
//                                          queries; kept: that model as it is now (no call)
//   counts | surfaces                      the counts, the entity string; the surface table
//   wportal | rportal N:V,N:V,... | -      CM_WritePortalState (the nonzero words; words=W after them when there are not
//     [words=W]                            1,024), CM_ReadPortalState from a block of W words (1,024 without words=) of
//                                          zeros with those words set
//   rows KIND C KIND C                     two rows asked for in a row (pvs or phs): whether they are one row of memory
//   repeat N QUERY                         the query N times, answered once
//   cvar NAME VALUE                        Cvar_Set
//
// A vector is x,y,z; a number is decimal (a float must be exactly one) or #xxxxxxxx, the bits of a float. H is world,
// model:N (that inline model's head node), kept (the head node of the kept model as it is when the query runs),
// box (the last box answer) or a number.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../qcommon/qcommon.h"
#include "../../qcommon/sha256.h"
#include "cmquery.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

#define MAX_WORDS	24
#define GUARD_BYTES	8			// after a row of area bits: CM_WriteAreaBits writes none of them
#define PORTAL_WORDS	1024	// the portal state of a map of up to 1,024 area portals
#define SINK_BUFFER	(1 << 20)	// the answers of a repeated run stay in this buffer while its queries are timed

static FILE			*out;
static const char	*query_line;	// the query being run, for the messages of a broken queries file
static const char	*case_map;		// the name the case's map is loaded under
static cmodel_t		*world;
static cmodel_t		*kept;			// inline keep=1: a model as CM_InlineModel gave it, read by later queries
static int			box_head;
static char			*words[MAX_WORDS];
static char			empty_word[] = "";
static int			nwords;
static int			repeat;			// CmQuery_SetRepeat
static double		query_seconds;	// the time the repeated runs' queries took, loads left out

static void Fail (const char *what)
{
	Sys_Error ("cmquery: %s in: %s", what, query_line);
}

// ---- reading arguments ----

static float ParseFloat (const char *s)
{
	if (s[0] == '#')
	{
		unsigned	bits = (unsigned)strtoul (s + 1, NULL, 16);
		float		f;

		memcpy (&f, &bits, sizeof (f));
		return f;
	}
	return (float)strtod (s, NULL);
}

static void ParseVec (const char *s, vec3_t v)
{
	char	copy[128], *part = copy, *comma;
	int		i;

	snprintf (copy, sizeof (copy), "%s", s);
	for (i = 0; i < 3; i++)
	{
		comma = strchr (part, ',');
		if ((i < 2) != (comma != NULL))
			Sys_Error ("cmquery: %s is not a vector", s);
		if (comma)
			*comma = 0;
		v[i] = ParseFloat (part);
		if (comma)
			part = comma + 1;
	}
}

// the word "key=value" of the line; the value, or NULL
static const char *Key (const char *key)
{
	size_t	n = strlen (key);
	int		i;

	for (i = 1; i < nwords; i++)
		if (!strncmp (words[i], key, n) && words[i][n] == '=')
			return words[i] + n + 1;
	return NULL;
}

static int KeyInt (const char *key, int fallback)
{
	const char	*v = Key (key);

	return v ? (int)strtol (v, NULL, 0) : fallback;
}

static int Head (void)
{
	const char	*v = Key ("head");

	if (!v)
		Fail ("no head=");
	if (!strcmp (v, "world"))
		return world->headnode;
	if (!strncmp (v, "model:", 6))
	{
		char	name[32];

		snprintf (name, sizeof (name), "*%s", v + 6);
		return CM_InlineModel (name)->headnode;
	}
	if (!strcmp (v, "box"))
		return box_head;
	if (!strcmp (v, "kept"))
	{
		if (!kept)
			Fail ("no kept model");
		return kept->headnode;
	}
	return (int)strtol (v, NULL, 0);
}

// ---- writing answers ----

static void Bits (float f)
{
	unsigned	u;

	memcpy (&u, &f, sizeof (u));
	fprintf (out, "%08x", u);
}

static void BitsVec (const float *v)
{
	Bits (v[0]);
	fputc (',', out);
	Bits (v[1]);
	fputc (',', out);
	Bits (v[2]);
}

static void Hex (const byte *b, int n)
{
	int	i;

	for (i = 0; i < n; i++)
		fprintf (out, "%02x", b[i]);
	if (!n)
		fputc ('-', out);
}

// a row of bytes: all of it up to 64 bytes, else its length, the start of its SHA-256 and its first and last 16 bytes
static void Row (const byte *b, int n)
{
	char	hex[SHA256_HEX];

	if (n <= 64)
	{
		Hex (b, n);
		return;
	}
	SHA256_Of (b, n, hex);
	fprintf (out, "len%d:%.16s:", n, hex);
	Hex (b, 16);
	fputc ('.', out);
	Hex (b + n - 16, 16);
}

// text for a quoted value: no quote, backslash or line end in it, and the case's own file name written as MAP (its number
// depends on the case's place in its group)
static const char *Quote (const char *s)
{
	static char	q[512];
	size_t		i = 0, n = case_map ? strlen (case_map) : 0;

	while (*s && i + 4 < sizeof (q))
	{
		if (n && !strncmp (s, case_map, n))
		{
			memcpy (q + i, "MAP", 3);
			i += 3;
			s += n;
			continue;
		}
		q[i++] = *s == '"' ? '\'' : *s == '\\' ? '/' : *s == '\n' ? ' ' : *s;
		s++;
	}
	q[i] = 0;
	return q;
}

// ---- the queries ----

// the place of the model of a transformed query: org= and ang= (0,0,0 for one the line lacks)
static void Placement (vec3_t origin, vec3_t angles)
{
	ParseVec (Key ("org") ? Key ("org") : "0,0,0", origin);
	ParseVec (Key ("ang") ? Key ("ang") : "0,0,0", angles);
}

// the answer line of a trace of this kind
static void TraceAnswer (const char *kind, const trace_t *tr)
{
	const cplane_t	*p = &tr->plane;

	fprintf (out, "%s ss=%d as=%d fr=", kind, tr->startsolid, tr->allsolid);
	Bits (tr->fraction);
	fprintf (out, " end=");
	BitsVec (tr->endpos);
	fprintf (out, " pn=");
	BitsVec (p->normal);
	fprintf (out, " pd=");
	Bits (p->dist);
	fprintf (out, " pt=%d ps=%d pr=%02x%02x:%x:%x:%02x%02x", p->type, p->signbits, p->pad[0], p->pad[1],
		(unsigned)p->spec_updateframe, (unsigned)p->spec_updateframe_backface, p->spec_render, p->spec_render_back);
	fprintf (out, " sn=\"%s\" sf=%x sv=%d ct=%x ent=%d\n", tr->surface ? Quote (tr->surface->name) : "(null)",
		tr->surface ? (unsigned)tr->surface->flags : 0, tr->surface ? tr->surface->value : 0, (unsigned)tr->contents,
		tr->ent != NULL);
}

static void Trace (qboolean transformed)
{
	vec3_t	start, end, mins, maxs, origin, angles;
	int		head, mask = KeyInt ("mask", 0);
	trace_t	tr;

	if (nwords < 5)
		Fail ("a trace needs S E MINS MAXS");
	head = Head ();
	ParseVec (words[1], start);
	ParseVec (words[2], end);
	ParseVec (words[3], mins);
	ParseVec (words[4], maxs);
	if (transformed)
	{
		Placement (origin, angles);
		tr = CM_TransformedBoxTrace (start, end, mins, maxs, head, mask, origin, angles);
	}
	else
		tr = CM_BoxTrace (start, end, mins, maxs, head, mask);
	TraceAnswer (transformed ? "ttrace" : "trace", &tr);
}

// the box MINS..MAXS along the axes A0, A1, A2 (otrace), through a model's place (totrace)
static void OrientedTrace (qboolean transformed)
{
	vec3_t		start, end, origin, angles;
	cmobox_t	box;
	cmshape_t	shape = { &box, 0 };
	int			head, mask = KeyInt ("mask", 0), i;
	trace_t		tr;

	if (nwords < 8)
		Fail ("an oriented trace needs S E MINS MAXS A0 A1 A2");
	head = Head ();
	ParseVec (words[1], start);
	ParseVec (words[2], end);
	ParseVec (words[3], box.mins);
	ParseVec (words[4], box.maxs);
	for (i = 0; i < 3; i++)
		ParseVec (words[5 + i], box.axis[i]);
	if (transformed)
	{
		Placement (origin, angles);
		tr = CM_TransformedShapeTrace (start, end, &shape, head, mask, origin, angles);
	}
	else
		tr = CM_ShapeTrace (start, end, &shape, head, mask);
	TraceAnswer (transformed ? "totrace" : "otrace", &tr);
}

// the sphere of radius R (strace), through a model's place (tstrace)
static void SphereTrace (qboolean transformed)
{
	vec3_t		start, end, origin, angles;
	cmshape_t	shape = { NULL, 0 };
	int			head, mask = KeyInt ("mask", 0);
	trace_t		tr;

	if (nwords < 4)
		Fail ("a sphere trace needs S E R");
	head = Head ();
	ParseVec (words[1], start);
	ParseVec (words[2], end);
	shape.radius = ParseFloat (words[3]);
	if (transformed)
	{
		Placement (origin, angles);
		tr = CM_TransformedShapeTrace (start, end, &shape, head, mask, origin, angles);
	}
	else
		tr = CM_ShapeTrace (start, end, &shape, head, mask);
	TraceAnswer (transformed ? "tstrace" : "strace", &tr);
}

// reads an entity trace's mover (point, box MINS MAXS, obox MINS MAXS A0 A1 A2 or sphere R) from w into shape, a box's
// geometry into box; returns the number of words read
static int Mover (char **w, int n, cmshape_t *shape, cmobox_t *box)
{
	vec3_t	mins, maxs;
	int		i;

	shape->box = NULL;
	shape->radius = 0;
	shape->segment = NULL;
	if (n >= 1 && !strcmp (w[0], "point"))
		return 1;
	if (n >= 2 && !strcmp (w[0], "sphere"))
	{
		shape->radius = ParseFloat (w[1]);
		return 2;
	}
	if (n >= 3 && !strcmp (w[0], "box"))
	{
		ParseVec (w[1], mins);
		ParseVec (w[2], maxs);
		CMO_Upright (box, mins, maxs);
		shape->box = box;
		return 3;
	}
	if (n < 6 || strcmp (w[0], "obox"))
		Fail ("a mover is point, box MINS MAXS, obox MINS MAXS A0 A1 A2 or sphere R");
	ParseVec (w[1], box->mins);
	ParseVec (w[2], box->maxs);
	for (i = 0; i < 3; i++)
		ParseVec (w[3 + i], box->axis[i]);
	shape->box = box;
	return 6;
}

// the mover (Mover's words) swept against an entity's shape: kind=box|ball, the shape's MINS MAXS in the entity's
// frame, the entity at org=O turned by ang=A
static void EntityTrace (void)
{
	char			*args[MAX_WORDS];
	const char		*kind = Key ("kind");
	vec3_t			start, end, origin, angles;
	cmobox_t		box;
	cmshape_t		shape;
	cmentshape_t	entity;
	trace_t			tr;
	int				n = 0, i, used;

	for (i = 1; i < nwords; i++)
		if (!strchr (words[i], '='))
			args[n++] = words[i];
	if (n < 3)
		Fail ("an entity trace needs S E MOVER MINS MAXS");
	ParseVec (args[0], start);
	ParseVec (args[1], end);
	used = Mover (args + 2, n - 2, &shape, &box);
	if (n != 2 + used + 2)
		Fail ("an entity trace needs the shape's MINS MAXS after the mover");
	memset (&entity, 0, sizeof (entity));
	if (kind && !strcmp (kind, "box"))
		entity.kind = CM_ENTSHAPE_BOX;
	else if (kind && !strcmp (kind, "ball"))
		entity.kind = CM_ENTSHAPE_BALL;
	else
		Fail ("kind= is box or ball");
	ParseVec (args[2 + used], entity.mins);
	ParseVec (args[3 + used], entity.maxs);
	Placement (origin, angles);
	tr = CM_EntityShapeTrace (start, end, &shape, &entity, origin, angles, KeyInt ("mask", 0));
	TraceAnswer ("etrace", &tr);
}

static void Point (qboolean transformed)
{
	vec3_t	p, origin, angles;
	int		head = Head (), c;

	ParseVec (words[1], p);
	if (transformed)
	{
		Placement (origin, angles);
		c = CM_TransformedPointContents (p, head, origin, angles);
	}
	else
		c = CM_PointContents (p, head);
	fprintf (out, "%s ct=%x\n", transformed ? "tpoint" : "point", (unsigned)c);
}

static void Leafs (void)
{
	vec3_t	mins, maxs;
	int		list[1100], n = KeyInt ("n", 0), top = 0, count, i, shown;

	if (n > (int)(sizeof (list) / sizeof (list[0])))
		Fail ("leafs n= is more than the list holds");
	ParseVec (words[1], mins);
	ParseVec (words[2], maxs);
	count = CM_BoxLeafnums (mins, maxs, list, n, KeyInt ("top", 1) ? &top : NULL);
	shown = count < n ? count : n;
	fprintf (out, "leafs n=%d top=%d list=", count, top);
	for (i = 0; i < shown; i++)
		fprintf (out, "%s%d", i ? "," : "", list[i]);
	if (!shown)
		fputc ('-', out);
	fputc ('\n', out);
}

// the cluster's row of the visibility (kind pvs) or of the hearing (kind phs)
static const byte *ClusterRow (const char *kind, const char *cluster)
{
	return !strcmp (kind, "phs") ? CM_ClusterPHS (atoi (cluster)) : CM_ClusterPVS (atoi (cluster));
}

static void Visibility (const char *kind)
{
	fprintf (out, "%s row=", kind);
	Row (ClusterRow (kind, words[1]), (CM_NumClusters () + 7) >> 3);
	fputc ('\n', out);
}

// the row of the map's areas, and whether the bytes after it are as they were
static void AreaBits (void)
{
	int		size = ((CM_NumAreas () + 7) >> 3) + GUARD_BYTES, n, i, untouched = 1;
	byte	*buffer = malloc ((size_t)size);

	if (!buffer)
		Sys_Error ("cmquery: no memory for %d bytes of area bits", size);
	memset (buffer, 0xaa, (size_t)size);
	n = CM_WriteAreaBits (buffer, atoi (words[1]));
	for (i = n; i < size; i++)
		if (buffer[i] != 0xaa)
			untouched = 0;
	fprintf (out, "areabits n=%d bits=", n);
	Row (buffer, n);
	fprintf (out, " guard=%s\n", untouched ? "ok" : "written");
	free (buffer);
}

// the visibility row given in hex (the clusters past its end are not visible)
static void HeadnodeVisible (void)
{
	byte	bits[4096] = {0};
	int		n = 0;
	const char	*s = words[2];

	for ( ; s[0] && s[1] && n < (int)sizeof (bits); s += 2, n++)
	{
		char	pair[3] = {s[0], s[1], 0};

		bits[n] = (byte)strtoul (pair, NULL, 16);
	}
	fprintf (out, "hvis vis=%d\n", CM_HeadnodeVisible (atoi (words[1]), bits));
}

static void Inline (void)
{
	cmodel_t	*m;

	if (!strcmp (words[1], "kept"))
	{
		if (!kept)
			Fail ("no kept model");
		m = kept;
	}
	else
		m = CM_InlineModel (strcmp (words[1], "-") ? words[1] : NULL);
	if (KeyInt ("keep", 0))
		kept = m;

	fprintf (out, "inline mins=");
	BitsVec (m->mins);
	fprintf (out, " maxs=");
	BitsVec (m->maxs);
	fprintf (out, " origin=");
	BitsVec (m->origin);
	fprintf (out, " head=%d\n", m->headnode);
}

static void Counts (void)
{
	char	hex[SHA256_HEX];
	char	*ents = CM_EntityString ();

	SHA256_Of (ents, strlen (ents), hex);
	fprintf (out, "counts clusters=%d models=%d entlen=%d entsha=%.16s texinfo=%d\n", CM_NumClusters (),
		CM_NumInlineModels (), (int)strlen (ents), hex, numtexinfo);
}

static void Surfaces (void)
{
	int	i;

	fprintf (out, "surfaces n=%d", numtexinfo);
	for (i = 0; i < numtexinfo; i++)
		fprintf (out, " s%d=%s:%s:%x:%d", i, Quote (map_surfaces[i].c.name),
			map_surfaces[i].rname[0] ? map_surfaces[i].rname : "-", (unsigned)map_surfaces[i].c.flags,
			map_surfaces[i].c.value);
	fputc ('\n', out);
}

// the words of the portal state, as the nonzero ones (index:value) and the digest of all of them; their count when it is
// not 1,024
static void WritePortals (void)
{
	FILE	*f = tmpfile ();
	byte	*block;
	char	hex[SHA256_HEX];
	long	size;
	int		i, first = 1;

	if (!f)
		Sys_Error ("cmquery: no temporary file");
	CM_WritePortalState (f);
	if ((size = ftell (f)) <= 0 || size % 4 || fseek (f, 0, SEEK_SET) || !(block = malloc ((size_t)size))
		|| fread (block, 1, (size_t)size, f) != (size_t)size)
		Sys_Error ("cmquery: the portal state is not whole words");
	fclose (f);
	SHA256_Of (block, (size_t)size, hex);
	fprintf (out, "wportal sha=%.16s nz=", hex);
	for (i = 0; i < size / 4; i++)
	{
		unsigned	v = (unsigned)block[4 * i] | (unsigned)block[4 * i + 1] << 8 | (unsigned)block[4 * i + 2] << 16 |
					(unsigned)block[4 * i + 3] << 24;

		if (v)
		{
			fprintf (out, "%s%d:%d", first ? "" : ",", i, (int)v);
			first = 0;
		}
	}
	if (first)
		fputc ('-', out);
	if (size / 4 != PORTAL_WORDS)
		fprintf (out, " words=%ld", size / 4);
	fputc ('\n', out);
	free (block);
}

static void ReadPortals (void)
{
	FILE		*f = tmpfile ();
	int			count = KeyInt ("words", PORTAL_WORDS), *block;
	const char	*s = words[1];

	if (!f || count < 1 || !(block = calloc ((size_t)count, sizeof (*block))))
		Sys_Error ("cmquery: no temporary file or no block of %d words", count);
	while (strcmp (s, "-") && *s)
	{
		const char	*colon = strchr (s, ':');
		int			index = atoi (s), value;

		if (!colon)
			Sys_Error ("cmquery: the portal word %s is not N:V", s);
		value = atoi (colon + 1);

		if (index < 0 || index >= count)
			Sys_Error ("cmquery: portal %d is not in the block", index);
		block[index] = value;
		s = strchr (s, ',') ? strchr (s, ',') + 1 : "";
	}
	if (fwrite (block, sizeof (*block), (size_t)count, f) != (size_t)count || fseek (f, 0, SEEK_SET))
		Sys_Error ("cmquery: cannot write the portal state");
	CM_ReadPortalState (f);
	fclose (f);
	free (block);
	fprintf (out, "rportal ok\n");
}

// two rows asked for one after the other (kind pvs or phs, then the cluster, twice): whether they are the same row of
// memory, and the first as it is after the second call
static void Rows (void)
{
	const byte	*a, *b;
	int			n = (CM_NumClusters () + 7) >> 3;

	a = ClusterRow (words[1], words[2]);
	b = ClusterRow (words[3], words[4]);
	fprintf (out, "rows same=%d first=", a == b);
	Row (a, n);
	fprintf (out, " second=");
	Row (b, n);
	fputc ('\n', out);
}

static void Load (void)
{
	unsigned	checksum = 0;
	const char	*name = words[1];

	Cvar_Set ("flushmap", KeyInt ("flush", 1) ? "1" : "0");
	if (!strcmp (name, "."))
		name = case_map;
	else if (!strcmp (name, "-"))
		name = "";
	else if (!strcmp (name, "NULL"))
		name = NULL;
	world = CM_LoadMap ((char *)name, KeyInt ("cl", 0) != 0, &checksum);
	fprintf (out, "load ok checksum=%u\n", checksum);
}

static void Leaf (void)
{
	vec3_t	p;

	ParseVec (words[1], p);
	fprintf (out, "leaf n=%d\n", CM_PointLeafnum (p));
}

static void BoxHull (void)
{
	vec3_t	mins, maxs;

	ParseVec (words[1], mins);
	ParseVec (words[2], maxs);
	box_head = CM_HeadnodeForBox (mins, maxs);
	fprintf (out, "box head=%d\n", box_head);
}

// whether a cluster's own bit is set in its PVS row and in its PHS row
static void SelfVisible (void)
{
	int			cluster = atoi (words[1]);
	const byte	*pvs = CM_ClusterPVS (cluster);
	int			in_pvs = cluster >= 0 && (pvs[cluster >> 3] >> (cluster & 7) & 1);
	const byte	*phs = CM_ClusterPHS (cluster);
	int			in_phs = cluster >= 0 && (phs[cluster >> 3] >> (cluster & 7) & 1);

	fprintf (out, "selfvis pvs=%d phs=%d\n", in_pvs, in_phs);
}

static void LeafCluster (void)
{
	fprintf (out, "cluster n=%d\n", CM_LeafCluster (atoi (words[1])));
}

static void LeafArea (void)
{
	fprintf (out, "area n=%d\n", CM_LeafArea (atoi (words[1])));
}

static void Connected (void)
{
	fprintf (out, "conn c=%d\n", CM_AreasConnected (atoi (words[1]), atoi (words[2])));
}

static void SetPortal (void)
{
	CM_SetAreaPortalState (atoi (words[1]), atoi (words[2]));
	fprintf (out, "portal ok\n");
}

static void SetCvar (void)
{
	Cvar_Set (words[1], words[2]);
	fprintf (out, "cvar ok\n");
}

static void TraceQuery (void) { Trace (false); }
static void TransformedTrace (void) { Trace (true); }
static void OrientedQuery (void) { OrientedTrace (false); }
static void TransformedOriented (void) { OrientedTrace (true); }
static void SphereQuery (void) { SphereTrace (false); }
static void TransformedSphere (void) { SphereTrace (true); }
static void PointQuery (void) { Point (false); }
static void TransformedPoint (void) { Point (true); }
static void PvsQuery (void) { Visibility ("pvs"); }
static void PhsQuery (void) { Visibility ("phs"); }

static const struct
{
	const char	*name;
	void		(*run) (void);
} queries[] =
{
	{"load", Load}, {"trace", TraceQuery}, {"ttrace", TransformedTrace}, {"point", PointQuery},
	{"tpoint", TransformedPoint}, {"leaf", Leaf}, {"leafs", Leafs}, {"box", BoxHull}, {"pvs", PvsQuery},
	{"phs", PhsQuery}, {"rows", Rows}, {"cluster", LeafCluster}, {"area", LeafArea}, {"conn", Connected},
	{"portal", SetPortal}, {"areabits", AreaBits}, {"hvis", HeadnodeVisible}, {"inline", Inline},
	{"counts", Counts}, {"surfaces", Surfaces}, {"wportal", WritePortals}, {"rportal", ReadPortals}, {"cvar", SetCvar},
	{"selfvis", SelfVisible}, {"otrace", OrientedQuery}, {"totrace", TransformedOriented}, {"strace", SphereQuery},
	{"tstrace", TransformedSphere}, {"etrace", EntityTrace},
};

// one query; an ERR_DROP leaves it through the abortframe of the caller
static void Query (void)
{
	size_t	i;

	for (i = 0; i < sizeof (queries) / sizeof (queries[0]); i++)
		if (!strcmp (words[0], queries[i].name))
		{
			queries[i].run ();
			return;
		}
	Fail ("unknown query");
}

// one query with its drop caught (the answer then says so)
static void Guarded (void)
{
	int	i;

	for (i = nwords; i < MAX_WORDS; i++)		// a word the line lacks is empty (a bad argument), not one of an earlier line
		words[i] = empty_word;
	if (setjmp (abortframe))
	{
		fprintf (out, "%s drop=1 msg=\"%s\"\n", words[0], Quote (com_drop_msg));
		return;
	}
	Query ();
}

// the words of a query line into words (the line is copied)
static void Split (const char *line)
{
	static char	copy[512];
	char		*p;

	snprintf (copy, sizeof (copy), "%s", line);
	query_line = line;
	nwords = 0;
	for (p = copy; *p && nwords < MAX_WORDS; )
	{
		words[nwords++] = p;
		p += strcspn (p, " ");
		if (*p)
			*p++ = 0;
	}
}

// "repeat N QUERY ...": the query N - 1 times with its answers going nowhere, and the words left as those of the query,
// whose last run is answered
static void Repeat (void)
{
	FILE	*sink = tmpfile (), *real = out;
	int		count = atoi (words[1]), k;

	if (!sink)
		Sys_Error ("cmquery: no temporary file");
	memmove (words, words + 2, (size_t)(nwords - 2) * sizeof (words[0]));
	nwords -= 2;
	out = sink;
	for (k = 1; k < count; k++)
		Guarded ();
	out = real;
	fclose (sink);
}

// a monotonic clock, in seconds
static double Seconds (void)
{
#ifdef _WIN32
	static LARGE_INTEGER	rate;
	LARGE_INTEGER			now;

	if (!rate.QuadPart)
		QueryPerformanceFrequency (&rate);
	QueryPerformanceCounter (&now);
	return (double)now.QuadPart / (double)rate.QuadPart;
#else
	struct timespec	now;

	clock_gettime (CLOCK_MONOTONIC, &now);
	return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
#endif
}

// one run of the queries of the file from its start, an answer line each into out; with timed, the time of each query
// but a load is added to query_seconds. The number of queries.
static int RunQueries (FILE *f, const char *name, qboolean timed)
{
	char	line[512];
	int		ran = 0;
	double	start;

	if (fseek (f, 0, SEEK_SET))
		Sys_Error ("cmquery: cannot read the queries file from its start");
	world = NULL;
	kept = NULL;
	box_head = 0;
	Cvar_Set ("map_noareas", "0");		// a case that sets it does not leave it set for the next one
	while (fgets (line, sizeof (line), f))
	{
		line[strcspn (line, "\r\n")] = 0;
		if (line[0] == '#' || !line[0])
			continue;
		Split (line);
		start = Seconds ();
		if (nwords > 2 && !strcmp (words[0], "repeat"))
			Repeat ();
		fprintf (out, "answer %s %d ", name, ran);
		Guarded ();
		if (timed && strcmp (words[0], "load"))
			query_seconds += Seconds () - start;
		ran++;
	}
	return ran;
}

// the queries of the file on the map, an answer line each, then the repeated runs into a buffer that is not written out;
// the number of queries, or -1 when there is no such file
static int Run (FILE *results, const char *name, const char *map, const char *queries_path)
{
	FILE	*f = fopen (queries_path, "r"), *sink = NULL;
	int		ran, k;

	if (!f)
		return -1;
	case_map = map;
	out = results;
	ran = RunQueries (f, name, false);
	query_seconds = 0;
	if (repeat && (!(sink = tmpfile ()) || setvbuf (sink, NULL, _IOFBF, SINK_BUFFER)))
		Sys_Error ("cmquery: no temporary file");
	for (k = 0; k < repeat; k++)
	{
		if (fseek (sink, 0, SEEK_SET))
			Sys_Error ("cmquery: cannot write the temporary file from its start");
		out = sink;
		RunQueries (f, name, true);
	}
	out = results;
	if (sink)
		fclose (sink);
	fclose (f);
	return ran;
}

void CmQuery_SetRepeat (int times)
{
	repeat = times;
}

// the compiler and architecture this program was built for: the name of a platform's own pinned answers, where its
// arithmetic gives other bits than the common answer's (CASE N@PLATFORM in the answers file, tests/README.md)
static const char *Platform (void)
{
#if defined(_MSC_VER) && defined(_M_IX86)
	return "msvc-x86";
#elif defined(_MSC_VER) && defined(_M_X64)
	return "msvc-x64";
#elif defined(__clang__)
	return "clang";
#elif defined(__GNUC__)
	return "gcc";
#else
	return "other";
#endif
}

// the queries file is the map's name with the extension queries, in the game folder main
void CmQuery_RunCase (FILE *results, const char *name, const char *file)
{
	char		queries[512];
	const char	*dot = strrchr (file, '.');
	int			n;

	// the program runs in the game folder
	snprintf (queries, sizeof (queries), "main/%.*s.queries", dot ? (int)(dot - file) : (int)strlen (file), file);
	n = Run (results, name, file, queries);
	if (n < 0)
		fprintf (results, "result %s verdict=harness msg=\"no queries file\"\n", name);
	else if (repeat)
		fprintf (results, "result %s verdict=ok queries=%d platform=%s repeat=%d seconds=%.6f\n", name, n, Platform (),
			repeat, query_seconds);
	else
		fprintf (results, "result %s verdict=ok queries=%d platform=%s\n", name, n, Platform ());
}
