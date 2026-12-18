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
// holds one query a line; each is run through the public interface of qcommon/cmodel.c (qcommon.h and the counters and
// surface table it declares) and answered with one line, "KIND key=value ...". Floats are written as the bits of the
// IEEE single (%08x, a word for each component), so the answer shows every bit; integers are decimal, contents and
// flags hex. The counters the queries move (c_traces and the others) are not part of an answer. A query that ends in
// ERR_DROP is answered "KIND drop msg=..." and the next query runs on what the drop left. The language (the first word
// of a line; # starts a comment):
//
//   load FILE [cl=0|1] [flush=0|1]   CM_LoadMap; FILE is . (the case's map), - (the empty name) or a name
//   trace S E MINS MAXS head=H mask=M      CM_BoxTrace         ttrace: the same with org=O ang=A (CM_TransformedBoxTrace)
//   point P head=H                         CM_PointContents    tpoint: with org=O ang=A (CM_TransformedPointContents)
//   leaf P                                 CM_PointLeafnum
//   leafs MINS MAXS n=N top=1|0            CM_BoxLeafnums with room for N leaves, the world's head node or NULL as topnode
//   box MINS MAXS                          CM_HeadnodeForBox (its answer is the head node H "box" names afterwards)
//   pvs C | phs C                          CM_ClusterPVS, CM_ClusterPHS
//   cluster L | area L                     CM_LeafCluster, CM_LeafArea
//   conn A B | portal N V | areabits A     CM_AreasConnected, CM_SetAreaPortalState, CM_WriteAreaBits
//   hvis NODE HEXBYTES                     CM_HeadnodeVisible on the bytes
//   inline NAME|-                          CM_InlineModel (- is NULL)
//   counts | surfaces                      the counts, the entity string; the surface table
//   wportal | rportal N:V,N:V,... | -      CM_WritePortalState (the nonzero words of the 1024), CM_ReadPortalState from a block
//                                          of zeros with those words set
//   rows KIND C KIND C                     two rows asked for in a row (pvs or phs): whether they are one row of memory
//   repeat N QUERY                         the query N times, answered once
//   cvar NAME VALUE                        Cvar_Set
//
// A vector is x,y,z; a number is decimal (a float must be exactly one) or #xxxxxxxx, the bits of a float. H is world,
// model:N (that inline model's head node), box (the last box answer) or a number.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../qcommon/qcommon.h"
#include "../../qcommon/sha256.h"
#include "cmquery.h"

extern jmp_buf	abortframe;
extern char		com_drop_msg[256];

#define MAX_WORDS	24

static FILE			*out;
static const char	*case_map;		// the name the case's map is loaded under
static cmodel_t		*world;
static int			box_head;
static char			*words[MAX_WORDS];
static char			empty_word[] = "";
static int			nwords;

static void Fail (const char *what, const char *line)
{
	Sys_Error ("cmquery: %s in: %s", what, line);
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

static int Head (const char *line)
{
	const char	*v = Key ("head");

	if (!v)
		Fail ("no head=", line);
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

static void Trace (const char *line, qboolean transformed)
{
	vec3_t	start, end, mins, maxs, origin = {0, 0, 0}, angles = {0, 0, 0};
	int		head = Head (line), mask = KeyInt ("mask", 0);
	trace_t	tr;
	const cplane_t	*p;

	if (nwords < 5)
		Fail ("a trace needs S E MINS MAXS", line);
	ParseVec (words[1], start);
	ParseVec (words[2], end);
	ParseVec (words[3], mins);
	ParseVec (words[4], maxs);
	if (transformed)
	{
		ParseVec (Key ("org") ? Key ("org") : "0,0,0", origin);
		ParseVec (Key ("ang") ? Key ("ang") : "0,0,0", angles);
		tr = CM_TransformedBoxTrace (start, end, mins, maxs, head, mask, origin, angles);
	}
	else
		tr = CM_BoxTrace (start, end, mins, maxs, head, mask);
	p = &tr.plane;
	fprintf (out, "%s ss=%d as=%d fr=", transformed ? "ttrace" : "trace", tr.startsolid, tr.allsolid);
	Bits (tr.fraction);
	fprintf (out, " end=");
	BitsVec (tr.endpos);
	fprintf (out, " pn=");
	BitsVec (p->normal);
	fprintf (out, " pd=");
	Bits (p->dist);
	fprintf (out, " pt=%d ps=%d pr=%02x%02x:%x:%x:%02x%02x", p->type, p->signbits, p->pad[0], p->pad[1],
		(unsigned)p->spec_updateframe, (unsigned)p->spec_updateframe_backface, p->spec_render, p->spec_render_back);
	fprintf (out, " sn=\"%s\" sf=%x sv=%d ct=%x ent=%d\n", tr.surface ? Quote (tr.surface->name) : "(null)",
		tr.surface ? (unsigned)tr.surface->flags : 0, tr.surface ? tr.surface->value : 0, (unsigned)tr.contents,
		tr.ent != NULL);
}

static void Point (const char *line, qboolean transformed)
{
	vec3_t	p, origin = {0, 0, 0}, angles = {0, 0, 0};
	int		head = Head (line), c;

	ParseVec (words[1], p);
	if (transformed)
	{
		ParseVec (Key ("org") ? Key ("org") : "0,0,0", origin);
		ParseVec (Key ("ang") ? Key ("ang") : "0,0,0", angles);
		c = CM_TransformedPointContents (p, head, origin, angles);
	}
	else
		c = CM_PointContents (p, head);
	fprintf (out, "%s ct=%x\n", transformed ? "tpoint" : "point", (unsigned)c);
}

static void Leafs (void)
{
	vec3_t	mins, maxs;
	int		list[1100], n = KeyInt ("n", 0), top = -99, count, i, shown;

	if (n > (int)(sizeof (list) / sizeof (list[0])))
		Sys_Error ("cmquery: leafs n=%d is too many", n);
	ParseVec (words[1], mins);
	ParseVec (words[2], maxs);
	count = CM_BoxLeafnums (mins, maxs, list, n, KeyInt ("top", 1) ? &top : NULL);
	shown = count < n ? count : n;
	fprintf (out, "leafs n=%d top=%d list=", count, KeyInt ("top", 1) ? top : 0);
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

static void AreaBits (void)
{
	byte	buffer[40];
	int		n, i, untouched = 1;

	memset (buffer, 0xaa, sizeof (buffer));
	n = CM_WriteAreaBits (buffer, atoi (words[1]));
	for (i = n; i < (int)sizeof (buffer); i++)
		if (buffer[i] != 0xaa)
			untouched = 0;
	fprintf (out, "areabits n=%d bits=", n);
	Row (buffer, n);
	fprintf (out, " guard=%s\n", untouched ? "ok" : "written");
}

static void HeadnodeVisible (void)
{
	byte	bits[4096];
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
	cmodel_t	*m = CM_InlineModel (strcmp (words[1], "-") ? words[1] : NULL);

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

// the 1,024 words of the portal state, as the nonzero ones (index:value) and the digest of all of them
static void WritePortals (void)
{
	FILE	*f = tmpfile ();
	byte	block[4096];
	char	hex[SHA256_HEX];
	int		i, first = 1;

	if (!f)
		Sys_Error ("cmquery: no temporary file");
	memset (block, 0xaa, sizeof (block));
	CM_WritePortalState (f);
	if (fseek (f, 0, SEEK_SET) || fread (block, 1, sizeof (block), f) != sizeof (block))
		Sys_Error ("cmquery: the portal state is not 4096 bytes");
	fclose (f);
	SHA256_Of (block, sizeof (block), hex);
	fprintf (out, "wportal sha=%.16s nz=", hex);
	for (i = 0; i < 1024; i++)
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
	fputc ('\n', out);
}

static void ReadPortals (void)
{
	FILE		*f = tmpfile ();
	int			block[1024];
	const char	*s = words[1];

	if (!f)
		Sys_Error ("cmquery: no temporary file");
	memset (block, 0, sizeof (block));
	while (strcmp (s, "-") && *s)
	{
		const char	*colon = strchr (s, ':');
		int			index = atoi (s), value;

		if (!colon)
			Sys_Error ("cmquery: the portal word %s is not N:V", s);
		value = atoi (colon + 1);

		if (index < 0 || index >= 1024)
			Sys_Error ("cmquery: portal %d is not in the block", index);
		block[index] = value;
		s = strchr (s, ',') ? strchr (s, ',') + 1 : "";
	}
	if (fwrite (block, 1, sizeof (block), f) != sizeof (block) || fseek (f, 0, SEEK_SET))
		Sys_Error ("cmquery: cannot write the portal state");
	CM_ReadPortalState (f);
	fclose (f);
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
	world = CM_LoadMap ((char *)name, KeyInt ("cl", 0) != 0, &checksum);
	fprintf (out, "load ok checksum=%u\n", checksum);
}

static void Leaf (const char *line)
{
	vec3_t	p;

	(void)line;
	ParseVec (words[1], p);
	fprintf (out, "leaf n=%d\n", CM_PointLeafnum (p));
}

static void BoxHull (const char *line)
{
	vec3_t	mins, maxs;

	(void)line;
	ParseVec (words[1], mins);
	ParseVec (words[2], maxs);
	box_head = CM_HeadnodeForBox (mins, maxs);
	fprintf (out, "box head=%d\n", box_head);
}

static void LeafCluster (const char *line)
{
	(void)line;
	fprintf (out, "cluster n=%d\n", CM_LeafCluster (atoi (words[1])));
}

static void LeafArea (const char *line)
{
	(void)line;
	fprintf (out, "area n=%d\n", CM_LeafArea (atoi (words[1])));
}

static void Connected (const char *line)
{
	(void)line;
	fprintf (out, "conn c=%d\n", CM_AreasConnected (atoi (words[1]), atoi (words[2])));
}

static void SetPortal (const char *line)
{
	(void)line;
	CM_SetAreaPortalState (atoi (words[1]), atoi (words[2]));
	fprintf (out, "portal ok\n");
}

static void SetCvar (const char *line)
{
	(void)line;
	Cvar_Set (words[1], words[2]);
	fprintf (out, "cvar ok\n");
}

// the adapters of the queries that are not written with the line as their argument
static void LoadQuery (const char *line) { (void)line; Load (); }
static void TraceQuery (const char *line) { Trace (line, false); }
static void TransformedTrace (const char *line) { Trace (line, true); }
static void PointQuery (const char *line) { Point (line, false); }
static void TransformedPoint (const char *line) { Point (line, true); }
static void LeafsQuery (const char *line) { (void)line; Leafs (); }
static void PvsQuery (const char *line) { (void)line; Visibility ("pvs"); }
static void PhsQuery (const char *line) { (void)line; Visibility ("phs"); }
static void RowsQuery (const char *line) { (void)line; Rows (); }
static void AreaBitsQuery (const char *line) { (void)line; AreaBits (); }
static void HeadnodeVisibleQuery (const char *line) { (void)line; HeadnodeVisible (); }
static void InlineQuery (const char *line) { (void)line; Inline (); }
static void CountsQuery (const char *line) { (void)line; Counts (); }
static void SurfacesQuery (const char *line) { (void)line; Surfaces (); }
static void WritePortalsQuery (const char *line) { (void)line; WritePortals (); }
static void ReadPortalsQuery (const char *line) { (void)line; ReadPortals (); }

static const struct
{
	const char	*name;
	void		(*run) (const char *line);
} queries[] =
{
	{"load", LoadQuery}, {"trace", TraceQuery}, {"ttrace", TransformedTrace}, {"point", PointQuery},
	{"tpoint", TransformedPoint}, {"leaf", Leaf}, {"leafs", LeafsQuery}, {"box", BoxHull}, {"pvs", PvsQuery},
	{"phs", PhsQuery}, {"rows", RowsQuery}, {"cluster", LeafCluster}, {"area", LeafArea}, {"conn", Connected},
	{"portal", SetPortal}, {"areabits", AreaBitsQuery}, {"hvis", HeadnodeVisibleQuery}, {"inline", InlineQuery},
	{"counts", CountsQuery}, {"surfaces", SurfacesQuery}, {"wportal", WritePortalsQuery},
	{"rportal", ReadPortalsQuery}, {"cvar", SetCvar},
};

// one query; an ERR_DROP leaves it through the abortframe of the caller
static void Query (const char *line)
{
	size_t	i;

	for (i = 0; i < sizeof (queries) / sizeof (queries[0]); i++)
		if (!strcmp (words[0], queries[i].name))
		{
			queries[i].run (line);
			return;
		}
	Fail ("unknown query", line);
}

// one query with its drop caught; false when it ended in ERR_DROP (the answer is written)
static qboolean Guarded (const char *line)
{
	int	i;

	for (i = nwords; i < MAX_WORDS; i++)		// a word the line lacks is empty (a bad argument), not one of an earlier line
		words[i] = empty_word;
	if (setjmp (abortframe))
	{
		fprintf (out, "%s drop=1 msg=\"%s\"\n", words[0], Quote (com_drop_msg));
		return false;
	}
	Query (line);
	return true;
}

int CmQuery_Run (FILE *results, const char *name, const char *map, const char *queries_path)
{
	char	line[512], copy[512];
	FILE	*f = fopen (queries_path, "r");
	int		ran = 0;

	if (!f)
		return -1;
	out = results;
	case_map = map;
	world = NULL;
	box_head = 0;
	Cvar_Set ("map_noareas", "0");		// a case that sets it does not leave it set for the next one
	while (fgets (line, sizeof (line), f))
	{
		char	*p;

		line[strcspn (line, "\r\n")] = 0;
		if (line[0] == '#' || !line[0])
			continue;
		snprintf (copy, sizeof (copy), "%s", line);
		nwords = 0;
		for (p = copy; *p && nwords < MAX_WORDS; )
		{
			words[nwords++] = p;
			p += strcspn (p, " ");
			if (*p)
				*p++ = 0;
		}
		if (nwords > 2 && !strcmp (words[0], "repeat"))
		{
			// "repeat N query ...": the query N times, and the last answer (the others go nowhere)
			FILE	*sink = tmpfile (), *real = out;
			int		count = atoi (words[1]), k;

			if (!sink)
				Sys_Error ("cmquery: no temporary file");
			memmove (words, words + 2, (size_t)(nwords - 2) * sizeof (words[0]));
			nwords -= 2;
			out = sink;
			for (k = 1; k < count; k++)
				Guarded (line);
			out = real;
			fclose (sink);
		}
		fprintf (out, "answer %s %d ", name, ran);
		Guarded (line);
		ran++;
	}
	fclose (f);
	return ran;
}

// the compiler and architecture this program was built for: the answers pinned for one platform are the ones of the
// build the engine ships where a platform's arithmetic differs from the others' in a bit (tests/README.md)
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

// the case's queries file (its map's name with the extension queries, in the game folder main) on its map: the answer
// lines and the case's result line
void CmQuery_RunCase (FILE *results, const char *name, const char *file)
{
	char	queries[512];
	int		n;

	snprintf (queries, sizeof (queries), "main/%s", file);		// the program runs in the game folder
	strcpy (strrchr (queries, '.') + 1, "queries");
	n = CmQuery_Run (results, name, file, queries);
	if (n < 0)
		fprintf (results, "result %s verdict=harness msg=\"no queries file\"\n", name);
	else
		fprintf (results, "result %s verdict=ok queries=%d platform=%s\n", name, n, Platform ());
}
