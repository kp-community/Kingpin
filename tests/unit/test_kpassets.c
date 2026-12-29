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
// unit tests of the asset sources (qcommon/kpassets.c): the registrations, the assembled list and its operations, the
// ranks, the lookups and what a source's answers are held to, the read of the sources after one, the guard, the change
// hook and the detach. Upstream's folders and packs are a table of fakes
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/kpassets_fs.h"

// ---- upstream's side: a table of entries, each with at most one file ----

typedef struct
{
	kpupstreamentry_t	u;
	const char			*file;
	int					length;
	int					file_origin;	// what Has says
	int					loose_origin;	// what Origin says of the file (0: file_origin)
	int					config;			// a config file of a downloaded pack: found only with the config flag
	int					dead;			// unmounted: nothing may ask it again
} fakeentry_t;

static fakeentry_t	fup[600];
static int			fup_n;
static int			fup_reads;
static fakeentry_t	fmount[16];			// what Mount opened
static int			fmount_n, fmount_live, fmount_unmounts;
static const char	*mount_file;		// the file of the next entry Mount opens (NULL: "mounted.cfg")
static int			mount_length;

static int Up_Count (void)
{
	return fup_n;
}

static void Up_Get (int index, kpupstreamentry_t *e)
{
	*e = fup[index].u;
	e->entry = &fup[index];
}

static int Up_Has (void *entry, const char *name, int config, int *length)
{
	const fakeentry_t	*f = entry;

	TEST_CHECK (!f->dead);
	if (!f->file || strcmp (f->file, name) || (f->config && !config))
		return 0;
	*length = f->length;
	return f->file_origin;
}

static int Up_Origin (void *entry, const char *name)
{
	const fakeentry_t	*f = entry;

	return f->loose_origin ? f->loose_origin : f->file_origin;
}

static int Up_Read (void *entry, const char *name, kpasset_t *asset)
{
	const fakeentry_t	*f = entry;
	void	*p = malloc ((size_t)f->length + 1);

	fup_reads++;
	memset (p, 'u', (size_t)f->length + 1);
	asset->data = p;
	asset->length = f->length;
	asset->origin = f->file_origin;
	return 1;
}

// the file system's own rule, as a fake: a game name of 1 to 63 characters
static int Up_NameOK (const char *name)
{
	size_t	n = strlen (name);

	return n && n <= 63 && !strstr (name, "..") && name[0] != '/' && !strchr (name, ':') && !strchr (name, '\\');
}

// a type the game downloads: not .dll, a .cfg only as a config file
static int Up_ServerSeen (const char *name, int config)
{
	size_t	n = strlen (name);

	if (n > 4 && !strcmp (name + n - 4, ".dll"))
		return 0;
	if (n > 4 && !strcmp (name + n - 4, ".cfg"))
		return config;
	return 1;
}

// opens a folder or pack: the path "bad" is refused; what opens holds one file, "mounted.cfg"
static int Up_Mount (int kind, const char *path, int server, kpupstreamentry_t *e)
{
	fakeentry_t	*m;

	if (!strcmp (path, "bad"))
		return 0;
	m = &fmount[fmount_n++];
	memset (m, 0, sizeof(*m));
	m->file = mount_file ? mount_file : "mounted.cfg";
	m->length = mount_file ? mount_length : 9;
	m->file_origin = KP_ORIGIN_LOCAL;
	e->kind = kind;
	e->origin = server ? KP_ORIGIN_SERVER : KP_ORIGIN_LOCAL;
	e->entry = m;
	// a folder's last component is what the file system puts in folder
	if (kind == KP_ASSETSOURCE_PACK)
		snprintf (e->name, sizeof(e->name), "%s", path);
	else
		snprintf (e->folder, sizeof(e->folder), "%s", path);
	fmount_live++;
	return 1;
}

static void Up_Unmount (void *entry)
{
	fakeentry_t	*m = entry;

	TEST_CHECK (!m->dead);
	m->dead = 1;
	fmount_live--;
	fmount_unmounts++;
}

static const fsupstream_t	fake_upstream = { Up_Count, Up_Get, Up_Has, Up_Origin, Up_Read, Up_NameOK, Up_ServerSeen, Up_Mount, Up_Unmount };

// upstream's list from a text: "p2 f2 p1": a pack or a folder, then its game folder's number
static void Up_Set (const char *spec)
{
	int		n = 0;

	memset (fup, 0, sizeof(fup));
	while (*spec)
	{
		kpupstreamentry_t	*u = &fup[n].u;

		if (*spec == ' ')
		{
			spec++;
			continue;
		}
		u->kind = *spec == 'p' ? KP_ASSETSOURCE_PACK : KP_ASSETSOURCE_FOLDER;
		u->group = spec[1] - '0';
		u->origin = KP_ORIGIN_LOCAL;
		snprintf (u->folder, sizeof(u->folder), "game%d", u->group);
		if (u->kind == KP_ASSETSOURCE_PACK)
			snprintf (u->name, sizeof(u->name), "pak%d.pak", n);
		n++;
		spec += 2;
	}
	fup_n = n;
}

static void Up_File (int index, const char *name, int length, int origin)
{
	fup[index].file = name;
	fup[index].length = length;
	fup[index].file_origin = origin;
}

// ---- the log of what ran ----

static char	ev[512];

static void Logf (const char *fmt, const char *arg)
{
	size_t	n = strlen (ev);

	snprintf (ev + n, sizeof(ev) - n, fmt, arg);
}

// ---- a module source whose answers the test sets ----

typedef struct
{
	const char	*tag;			// its label
	const char	*name;			// the one asset it has
	const char	*prefix;		// the names it is asked for (NULL: all)
	int			length, origin;	// what Has says
	int			load_ok;
	int			out_length, out_origin;	// what Load fills in
	const void	*out_data;
	int			has_calls, load_calls, release_calls;
	const char	*read_name;		// Has, asked for its own name, tests this through its read (KP_AssetHas)
	int			read_result, read_length, read_origin;	// what the read gave
	const kpassetread_t	*kept;	// the read of the last call
} msrc_t;

// kpassets.c is linked, not included, so its private macro is not here: the same end-of-member size, for the older-struct cases
#define MEMBER_END(type, m)	(offsetof (type, m) + sizeof (((type *)0)->m))

static const char	bytes[] = "0123456789";

static void M_Set (msrc_t *m, const char *tag, const char *name, int length, int origin)
{
	memset (m, 0, sizeof(*m));
	m->tag = tag;
	m->name = name;
	m->length = m->out_length = length;
	m->origin = m->out_origin = origin;
	m->load_ok = 1;
	m->out_data = bytes;
}

static int M_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	msrc_t	*m = user;

	Logf ("H%s ", m->tag);
	m->has_calls++;
	m->kept = read;
	if (strcmp (name, m->name))
		return 0;
	if (m->read_name)	// asked for its own asset, it makes it from another
		m->read_result = KP_AssetHas (read, m->read_name, &m->read_length);
	*length = m->length;
	return m->origin;
}

static int M_Load (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset)
{
	msrc_t	*m = user;

	Logf ("L%s ", m->tag);
	m->load_calls++;
	if (!m->load_ok)
		return 0;
	asset->data = m->out_data;
	asset->length = m->out_length;
	asset->origin = m->out_origin;
	return 1;
}

static void M_Release (void *user, kpasset_t *asset)
{
	((msrc_t *)user)->release_calls++;
}

static int Ins (int index, msrc_t *m)
{
	kpassetsource_t	s = { KPASSETSOURCE_INIT, .label = m->tag, .Has = M_Has, .Load = M_Load, .Release = M_Release, .prefix = m->prefix };

	return KP_AssetSourceInsert (index, &s, m);
}

// ---- the registrations: each runs the script of the test ----

static void	(*script) (void);
static int	handles[16];
static int	num_handles;

static void Asm_Run (void *user)
{
	Logf ("A%s ", user);
	if (script)
		script ();
}

static int Reg (const char *tag)
{
	kpassetsources_t	r = { KPASSETSOURCES_INIT, .AssetSourcesAssembling = Asm_Run };
	int		h = KP_AssetSourcesAdd (&r, (void *)tag);

	if (h)
		handles[num_handles++] = h;
	return h;
}

static void Assemble (void (*s) (void))
{
	script = s;
	ev[0] = 0;
	FS_AssembleSources ();
	script = NULL;
}

static int	hook_calls;

static void Hook (void)
{
	hook_calls++;
}

static void Setup (void)
{
	Fake_Reset ();
	ev[0] = 0;
	fup_reads = 0;
	memset (fmount, 0, sizeof(fmount));
	fmount_n = fmount_live = fmount_unmounts = 0;
	mount_file = NULL;
	FS_SourcesReset ();
	FS_SourcesSetUpstream (&fake_upstream);
	FS_SourcesSetChangeHook (NULL);
	Up_Set ("");
}

// removes what the test registered, and the list
static void Clean (void)
{
	int		i;

	for (i = 0; i < num_handles; i++)
		KP_AssetSourcesRemove (handles[i]);
	num_handles = 0;
	FS_SourcesDrop ();
	FS_SourcesSetChangeHook (NULL);
}

// what KP_AssetSourceInfo said of each entry, taken in a script
static kpassetsourceinfo_t	seen[600];
static int					seen_count;

static void Snap (void)
{
	int		i;

	seen_count = KP_AssetSourceCount ();
	for (i = 0; i < seen_count; i++)
	{
		memset (&seen[i], 0, sizeof(seen[i]));
		seen[i].size = (int)sizeof (seen[i]);
		KP_AssetSourceInfo (i, &seen[i]);
	}
}

// the ranks of the snapshot as a text of digits, front first
static const char *Ranks (void)
{
	static char	text[64];
	int		i;

	for (i = 0; i < seen_count && i < 60; i++)
		text[i] = (char)('0' + seen[i].rank);
	text[i] = 0;
	return text;
}

// a script that runs for the first registration only (the second one's call is the one that has "AB " in the log)
static int FirstOnly (void)
{
	return !strstr (ev, "AB ");
}

static msrc_t	ma, mb;
static msrc_t	many[40];

// ---- registration ----

static void test_registration (void)
{
	kpassetsources_t	r = { KPASSETSOURCES_INIT, .AssetSourcesAssembling = Asm_Run };
	kpassetsources_t	none = { KPASSETSOURCES_INIT };
	kpassetsources_t	copy;
	int		h, i, last;

	Setup ();
	TEST_CHECK (KP_AssetSourcesAdd (NULL, NULL) == 0);
	TEST_CHECK (KP_AssetSourcesAdd (&none, NULL) == 0);		// no AssetSourcesAssembling
	copy = r;
	copy.size = 3;
	TEST_CHECK (KP_AssetSourcesAdd (&copy, NULL) == 0);
	copy.size = (int)sizeof (r) + 4;
	TEST_CHECK (KP_AssetSourcesAdd (&copy, NULL) == 0);
	TEST_CHECK (strstr (fake_log, "refused"));
	for (i = 0; i < 8; i++)
	{
		h = KP_AssetSourcesAdd (&r, NULL);
		TEST_CHECK (h > 0);
		handles[num_handles++] = h;
	}
	TEST_CHECK (KP_AssetSourcesAdd (&r, NULL) == 0);			// the table is full
	last = handles[7];
	KP_AssetSourcesRemove (9999);							// unknown
	KP_AssetSourcesRemove (0);
	KP_AssetSourcesRemove (handles[3]);
	h = KP_AssetSourcesAdd (&r, NULL);
	TEST_CHECK (h > last);									// handles are never reused
	handles[3] = h;
	Clean ();
}

static void test_no_registration (void)
{
	fssourcesstats_t	stats;

	Setup ();
	FS_SourcesSetChangeHook (Hook);
	Assemble (NULL);
	TEST_CHECK (!FS_SourcesActive () && hook_calls == 0 && ev[0] == 0);
	TEST_CHECK (KP_AssetSourceCount () == 0);
	FS_SourcesStats (&stats);
	TEST_CHECK (!stats.ran);		// nothing was assembled: nothing to tell
	Clean ();
}

// ---- the counts of an assembly (the fs.sources event) ----

static void Script_Stats (void)
{
	if (!FirstOnly ())
		return;
	TEST_CHECK (KP_AssetSourceInsertPack (0, "m", KP_ORIGIN_LOCAL));
	TEST_CHECK (KP_AssetSourceInsertFolder (1, "m", KP_ORIGIN_LOCAL));
	TEST_CHECK (Ins (0, &ma));
	TEST_CHECK (!KP_AssetSourceInsertPack (99, "m", KP_ORIGIN_LOCAL));	// outside the list: refused, and counted
	TEST_CHECK (!KP_AssetSourceMove (-1, 0));
}

static void test_stats (void)
{
	fssourcesstats_t	stats;

	Setup ();
	Up_Set ("p1 f1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0 && Reg ("B") > 0);
	Assemble (Script_Stats);
	FS_SourcesStats (&stats);
	TEST_CHECK (stats.ran && stats.entries == 5 && stats.modules == 1 && stats.folders == 1 && stats.packs == 1);
	TEST_CHECK (stats.registrations == 2 && stats.refused == 2);
	Assemble (NULL);		// the next assembly counts afresh
	FS_SourcesStats (&stats);
	TEST_CHECK (stats.ran && stats.entries == 2 && stats.modules == 0 && stats.refused == 0);
	Clean ();
}

// ---- the list ----

static void Script_Order (void)
{
	if (FirstOnly ())
	{
		TEST_CHECK (KP_AssetSourceCount () == 3);
		TEST_CHECK (!Ins (4, &ma));						// past the count
		TEST_CHECK (!Ins (-1, &ma));
		TEST_CHECK (Ins (0, &ma));
		TEST_CHECK (Ins (4, &mb));						// the count is last
	}
	else
	{
		TEST_CHECK (KP_AssetSourceCount () == 5);		// the first registration's inserts
		Snap ();
	}
}

static void test_order (void)
{
	Setup ();
	Up_Set ("p2 f2 p1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	M_Set (&mb, "b_two", "y", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0 && Reg ("B") > 0);
	Assemble (Script_Order);
	TEST_CHECK (!strcmp (ev, "AA AB "));
	TEST_CHECK (FS_SourcesActive ());
	TEST_CHECK (seen_count == 5);
	TEST_CHECK (seen[0].kind == KP_ASSETSOURCE_MODULE && !strcmp (seen[0].name, "a_one") && seen[0].owner == handles[0]);
	TEST_CHECK (seen[1].kind == KP_ASSETSOURCE_PACK && !strcmp (seen[1].name, "pak0.pak") && !strcmp (seen[1].folder, "game2"));
	TEST_CHECK (seen[2].kind == KP_ASSETSOURCE_FOLDER && seen[2].owner == 0 && seen[2].name[0] == 0);
	TEST_CHECK (seen[4].kind == KP_ASSETSOURCE_MODULE && !strcmp (seen[4].name, "b_two") && seen[4].owner == handles[0]);
	TEST_CHECK (seen[1].origin == KP_ORIGIN_LOCAL && seen[0].origin == 0);
	// a module source has the rank of the group after it, of the group before it when last
	TEST_CHECK (!strcmp (Ranks (), "22211"));
	// the list is built again: the second assembly starts from upstream's list
	Assemble (Script_Order);
	TEST_CHECK (seen_count == 5 && !strcmp (ev, "AA AB "));
	Clean ();
}

static void Script_Info (void)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };

	TEST_CHECK (KP_AssetSourceCount () == 3);
	TEST_CHECK (!KP_AssetSourceInfo (3, &info) && !KP_AssetSourceInfo (-1, &info));
	TEST_CHECK (KP_AssetSourceInfo (0, &info) && info.kind == KP_ASSETSOURCE_PACK);
	info.size = 4;													// below the end of kind: nothing is filled
	info.kind = 77;
	TEST_CHECK (!KP_AssetSourceInfo (0, &info) && info.kind == 77);
	info.size = (int)(offsetof (kpassetsourceinfo_t, rank) + sizeof (info.rank));
	info.kind = info.rank = info.origin = 77;
	TEST_CHECK (KP_AssetSourceInfo (1, &info));
	TEST_CHECK (info.kind == KP_ASSETSOURCE_FOLDER && info.rank > 0 && info.origin == 77);	// past its size: left
}

// the text members are the entry's text, then zero to their end: a module's label is shorter than the name member
static void Script_InfoText (void)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };
	int		i, zero;

	if (!FirstOnly ())
		return;
	TEST_CHECK (Ins (0, &ma));
	memset (info.name, 0xAA, sizeof(info.name));
	memset (info.folder, 0xAA, sizeof(info.folder));
	TEST_CHECK (KP_AssetSourceInfo (0, &info) && !strcmp (info.name, "a_one") && !info.folder[0]);
	for (i = 6, zero = 1; i < (int)sizeof(info.name); i++)
		zero &= info.name[i] == 0;
	for (i = 1; i < (int)sizeof(info.folder); i++)
		zero &= info.folder[i] == 0;
	TEST_CHECK (zero);
	memset (info.name, 0xAA, sizeof(info.name));
	memset (info.folder, 0xAA, sizeof(info.folder));
	TEST_CHECK (KP_AssetSourceInfo (1, &info) && !strcmp (info.name, "pak0.pak") && !strcmp (info.folder, "game1"));
	for (i = 9, zero = 1; i < (int)sizeof(info.name); i++)
		zero &= info.name[i] == 0;
	for (i = 6; i < (int)sizeof(info.folder); i++)
		zero &= info.folder[i] == 0;
	TEST_CHECK (zero);
}

static void test_info_text (void)
{
	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_InfoText);
	Clean ();
}

static void test_info_and_outside (void)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };

	Setup ();
	Up_Set ("p1 f1 f0");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	// outside AssetSourcesAssembling every operation does nothing and answers 0
	TEST_CHECK (KP_AssetSourceCount () == 0);
	TEST_CHECK (!Ins (0, &ma) && !KP_AssetSourceMove (0, 1) && !KP_AssetSourceInfo (0, &info));
	TEST_CHECK (!KP_AssetSourceInsertFolder (0, "x", KP_ORIGIN_LOCAL) && !KP_AssetSourceInsertPack (0, "x", KP_ORIGIN_LOCAL));
	TEST_CHECK (Reg ("A") > 0);
	TEST_CHECK (!Ins (0, &ma) && KP_AssetSourceCount () == 0);			// registered, not assembling
	Assemble (Script_Info);
	TEST_CHECK (KP_AssetSourceCount () == 0 && !Ins (0, &ma));		// after the call
	Clean ();
}

static void Script_Source (void)
{
	kpassetsource_t	s = { KPASSETSOURCE_INIT, .label = "a_one", .Has = M_Has, .Load = M_Load };
	kpassetsource_t	t;

	TEST_CHECK (KP_AssetSourceInsert (0, &s, NULL));					// no Release is fine
	TEST_CHECK (!KP_AssetSourceInsert (0, NULL, NULL));
	t = s;
	t.size = 8;															// below the end of Load
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	t.size = (int)sizeof (t) + 4;
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	t = s;
	t.Has = NULL;
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	t = s;
	t.Load = NULL;
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	t = s;
	t.label = NULL;
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	t.label = "";
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	t.label = "has space";
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	t.label = "tab\there";
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	t.label = "0123456789012345678901234567890";		// 31
	TEST_CHECK (KP_AssetSourceInsert (0, &t, NULL));
	t.label = "01234567890123456789012345678901";	// 32
	TEST_CHECK (!KP_AssetSourceInsert (0, &t, NULL));
	TEST_CHECK (KP_AssetSourceCount () == 3);
}

static void test_source_refused (void)
{
	Setup ();
	Up_Set ("p1");
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Source);
	Clean ();
}

// ---- the caps ----

static void Script_ModuleCap (void)
{
	int		i, ok = 0;

	for (i = 0; i < 40; i++)
		ok += Ins (KP_AssetSourceCount (), &many[i]);
	TEST_CHECK (ok == 32);
	TEST_CHECK (KP_AssetSourceCount () == 32 + 2);
}

static void test_module_cap (void)
{
	int		i;

	Setup ();
	Up_Set ("p1 p1");
	for (i = 0; i < 40; i++)
		M_Set (&many[i], "m_x", "x", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_ModuleCap);
	Clean ();
}

static void Script_ListCap (void)
{
	int		i, ok = 0;

	for (i = 0; i < 20; i++)
		ok += KP_AssetSourceInsertPack (KP_AssetSourceCount (), "p", KP_ORIGIN_LOCAL);
	TEST_CHECK (ok == 12 && KP_AssetSourceCount () == 512);
	TEST_CHECK (!Ins (0, &many[0]));
	TEST_CHECK (KP_AssetSourceCount () == 512);
}

static void test_list_cap (void)
{
	Setup ();
	for (fup_n = 0; fup_n < 500; fup_n++)
	{
		fup[fup_n].u.kind = KP_ASSETSOURCE_PACK;
		fup[fup_n].u.group = fup_n / 10;
		fup[fup_n].u.origin = KP_ORIGIN_LOCAL;
	}
	M_Set (&many[0], "m_x", "x", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_ListCap);
	// upstream with more entries than the list holds: no list is made
	fup_n = 513;
	Assemble (NULL);
	TEST_CHECK (!FS_SourcesActive () && strstr (fake_log, "no list is made"));
	fup_n = 0;
	Clean ();
}

// ---- move ----

static void Script_Move (void)
{
	if (!FirstOnly ())
		return;
	TEST_CHECK (Ins (0, &ma) && Ins (1, &mb));			// a b p p p
	TEST_CHECK (KP_AssetSourceMove (0, 4));				// b p p p a
	Snap ();
	TEST_CHECK (!strcmp (seen[0].name, "b_two") && !strcmp (seen[4].name, "a_one") && seen[4].kind == KP_ASSETSOURCE_MODULE);
	TEST_CHECK (KP_AssetSourceMove (4, 1));				// b a p p p
	Snap ();
	TEST_CHECK (!strcmp (seen[0].name, "b_two") && !strcmp (seen[1].name, "a_one") && seen[2].kind == KP_ASSETSOURCE_PACK);
	TEST_CHECK (KP_AssetSourceMove (3, 3));
	TEST_CHECK (!KP_AssetSourceMove (5, 0) && !KP_AssetSourceMove (0, 5) && !KP_AssetSourceMove (-1, 0));
	TEST_CHECK (KP_AssetSourceMove (2, 0));				// upstream's entry in front: its own are moved too
	Snap ();
	TEST_CHECK (seen[0].kind == KP_ASSETSOURCE_PACK && seen_count == 5);
}

static void test_move (void)
{
	Setup ();
	Up_Set ("p1 p1 p1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	M_Set (&mb, "b_two", "y", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0 && Reg ("B") > 0);
	Assemble (Script_Move);
	Clean ();
}

// ---- ranks ----

static void Script_Snap (void)
{
	Snap ();
}

static void test_ranks_today (void)
{
	Setup ();
	// two game folders and the base: each with its packs and its loose folder, the later first
	Up_Set ("p2 p2 f2 p1 p1 f1 f0");
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Snap);
	TEST_CHECK (!strcmp (Ranks (), "3332221"));
	Clean ();
}

static void Script_Mount (void)
{
	if (!FirstOnly ())
		return;
	// between a game folder's packs and its loose folder: it joins that group (no split)
	TEST_CHECK (KP_AssetSourceInsertPack (2, "m", KP_ORIGIN_LOCAL));
	// in front of everything, and behind everything: a group of their own
	TEST_CHECK (KP_AssetSourceInsertPack (0, "m", KP_ORIGIN_LOCAL));
	TEST_CHECK (KP_AssetSourceInsertPack (KP_AssetSourceCount (), "m", KP_ORIGIN_SERVER));
	Snap ();
}

static void test_ranks_mounted (void)
{
	Setup ();
	Up_Set ("p2 p2 f2 p1 f1");
	TEST_CHECK (Reg ("A") > 0 && Reg ("B") > 0);
	Assemble (Script_Mount);
	// m p2 p2 m f2 p1 f1 m: the front one is a group, game 2 holds the one between its entries, game 1, the back one
	TEST_CHECK (seen_count == 8);
	TEST_CHECK (!strcmp (Ranks (), "43333221"));
	TEST_CHECK (seen[7].origin == KP_ORIGIN_SERVER && seen[0].origin == KP_ORIGIN_LOCAL);
	Clean ();
}

static void Script_Moved (void)
{
	if (!FirstOnly ())
		return;
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "22111"));
	TEST_CHECK (KP_AssetSourceMove (0, 2));							// f2 p1 p2 p1 f1: game 2's pack stands among game 1's
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "43211"));
	TEST_CHECK (KP_AssetSourceMove (2, 1));							// f2 p2 p1 p1 f1: next to its group's entry again
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "22111"));
}

static void test_ranks_moved (void)
{
	Setup ();
	Up_Set ("p2 f2 p1 p1 f1");
	TEST_CHECK (Reg ("A") > 0 && Reg ("B") > 0);
	Assemble (Script_Moved);
	Clean ();
}

// KP_AssetSourceJoin: a folder or pack a module inserted takes the group of another entry, while it is a run
static void Script_Joined (void)
{
	if (!FirstOnly ())
		return;
	TEST_CHECK (KP_AssetSourceInsertPack (0, "m", KP_ORIGIN_LOCAL) && KP_AssetSourceInsertFolder (1, "m", KP_ORIGIN_LOCAL));
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "4321"));						// x y p2 p1: two packdirs differ
	TEST_CHECK (KP_AssetSourceJoin (0, 1));
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "3321"));						// a pack and a folder share a rank
	TEST_CHECK (KP_AssetSourceJoin (1, 2));							// y joins upstream's p2: x is left of its own
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "3221"));
	TEST_CHECK (KP_AssetSourceJoin (0, 2));
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "2221"));
	TEST_CHECK (Ins (4, &ma));
	TEST_CHECK (!KP_AssetSourceJoin (-1, 0) && !KP_AssetSourceJoin (0, 0) && !KP_AssetSourceJoin (0, 99));
	TEST_CHECK (!KP_AssetSourceJoin (2, 0));						// upstream's entry at index
	TEST_CHECK (!KP_AssetSourceJoin (0, 4) && !KP_AssetSourceJoin (4, 0));	// a module source at either
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "22211"));						// nothing changed
	TEST_CHECK (KP_AssetSourceMove (3, 1));							// x p1 y p2 m: p1 lies between x and y
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "32111"));
	TEST_CHECK (KP_AssetSourceMove (1, 3));							// restored
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "22211"));
	TEST_CHECK (KP_AssetSourceInsertFolder (1, "m", KP_ORIGIN_LOCAL));	// between two of one group: joins them
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "222211"));
}

static void test_ranks_joined (void)
{
	fssourcesstats_t	stats;

	Setup ();
	Up_Set ("p2 p1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	TEST_CHECK (!KP_AssetSourceJoin (0, 1));						// outside AssetSourcesAssembling
	Assemble (Script_Joined);
	FS_SourcesStats (&stats);
	TEST_CHECK (stats.refused == 6);
	Clean ();
}

// a module source: the rank of the group after it, the group before it when last
static void Script_ModRanks (void)
{
	if (!FirstOnly ())
		return;
	TEST_CHECK (Ins (0, &ma) && Ins (3, &mb) && Ins (5, &many[0]));		// a p2 p2 b p1 c
	Snap ();
	TEST_CHECK (!strcmp (Ranks (), "222111"));
}

static void test_ranks_modules (void)
{
	Setup ();
	Up_Set ("p2 p2 p1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	M_Set (&mb, "b_two", "x", 1, KP_ORIGIN_LOCAL);
	M_Set (&many[0], "c_three", "x", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0 && Reg ("B") > 0);
	Assemble (Script_ModRanks);
	Clean ();
}

// ---- lookups ----

static void Script_Two (void)
{
	if (FirstOnly ())
		TEST_CHECK (Ins (0, &ma) && Ins (1, &mb));
}

static void test_lookup_order (void)
{
	fssourcehit_t	hit;
	kpasset_t		asset = { NULL, 0, 0 };

	Setup ();
	Up_Set ("p2 p1");
	Up_File (0, "late.cfg", 5, KP_ORIGIN_LOCAL);
	Up_File (1, "old.cfg", 7, KP_ORIGIN_LOCAL);
	M_Set (&ma, "a_one", "same.cfg", 3, KP_ORIGIN_LOCAL);
	M_Set (&mb, "b_two", "same.cfg", 4, KP_ORIGIN_SERVER);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Two);
	ev[0] = 0;
	TEST_CHECK (FS_SourcesLookup ("same.cfg", 0, &hit) && hit.index == 0 && hit.length == 3 && hit.origin == KP_ORIGIN_LOCAL);
	TEST_CHECK (hit.kind == KP_ASSETSOURCE_MODULE && !strcmp (ev, "Ha_one "));	// the first source with the name wins
	TEST_CHECK (ma.load_calls == 0);												// a length-only lookup does not Load
	ev[0] = 0;
	TEST_CHECK (FS_SourcesLookup ("old.cfg", 0, &hit) && hit.index == 3 && hit.kind == KP_ASSETSOURCE_PACK && hit.length == 7);
	TEST_CHECK (!strcmp (ev, "Ha_one Hb_two "));									// Has 0 goes on
	TEST_CHECK (!FS_SourcesLookup ("nothing.cfg", 0, &hit));
	TEST_CHECK (FS_SourcesLookup ("same.cfg", 0, &hit) && FS_SourcesLoad (&hit, "same.cfg", &asset));
	TEST_CHECK (asset.length == 3 && !memcmp (asset.data, bytes, 3) && asset.origin == KP_ORIGIN_LOCAL);
	TEST_CHECK (ma.release_calls == 1 && asset.data != bytes);					// copied, then released
	KP_AssetFree (&asset);
	TEST_CHECK (asset.data == NULL);
	// an upstream hit is read through upstream's own read
	TEST_CHECK (FS_SourcesLookup ("old.cfg", 0, &hit) && FS_SourcesLoad (&hit, "old.cfg", &asset) && asset.length == 7);
	TEST_CHECK (fup_reads == 1);
	KP_AssetFree (&asset);
	// names a module source is not asked
	ev[0] = 0;
	TEST_CHECK (!FS_SourcesLookup ("../x.cfg", 0, &hit) && !FS_SourcesLookup ("/x.cfg", 0, &hit) && !FS_SourcesLookup ("c:x.cfg", 0, &hit)
		&& !FS_SourcesLookup ("a\\x.cfg", 0, &hit) && !FS_SourcesLookup ("", 0, &hit));
	TEST_CHECK (ev[0] == 0);
	Clean ();
}

static void test_lookup_name_length (void)
{
	fssourcehit_t	hit;
	char			name[80], longer[80];

	Setup ();
	Up_Set ("p1");
	memset (name, 'a', sizeof(name));
	name[63] = 0;
	memset (longer, 'a', sizeof(longer));
	longer[64] = 0;
	M_Set (&ma, "a_one", name, 1, KP_ORIGIN_LOCAL);
	M_Set (&mb, "b_two", longer, 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Two);
	TEST_CHECK (FS_SourcesLookup (name, 0, &hit) && hit.kind == KP_ASSETSOURCE_MODULE);	// 63 characters
	TEST_CHECK (!FS_SourcesLookup (longer, 0, &hit));										// 64
	Clean ();
}

// ---- the sound loader thread's lookup ----

// 1 when the thread's walk for name meets a module source before a hit
static int ThreadStop (const char *name)
{
	fssourcehit_t	th;

	return FS_SourcesLookup (name, FS_SRC_THREAD, &th) == FS_SRC_ONMAIN;
}

static void Script_ThreadFront (void)
{
	if (FirstOnly ())
		TEST_CHECK (Ins (0, &ma));
}

static void Script_ThreadBack (void)
{
	if (FirstOnly ())
		TEST_CHECK (Ins (KP_AssetSourceCount (), &ma));
}

static void test_thread_stop (void)
{
	Setup ();
	Up_Set ("p2 p1");
	Up_File (0, "late.ogg", 5, KP_ORIGIN_LOCAL);
	M_Set (&ma, "a_one", "mod.wav", 3, KP_ORIGIN_LOCAL);
	TEST_CHECK (!ThreadStop ("late.ogg"));		// no assembled list: nothing stops the thread
	TEST_CHECK (Reg ("A") > 0);
	TEST_CHECK (!ThreadStop ("late.ogg"));		// a registration alone is not a list
	Assemble (Script_ThreadFront);
	fake_log[0] = 0;
	ev[0] = 0;
	TEST_CHECK (ThreadStop ("late.ogg"));			// a module source at the front, before upstream's hit
	TEST_CHECK (ThreadStop ("mod.wav"));
	TEST_CHECK (ThreadStop ("nothing.wav"));		// the source is reached before the end of the list
	TEST_CHECK (!ThreadStop ("../x.wav") && !ThreadStop ("a\\x.wav") && !ThreadStop (""));	// names it is not asked
	TEST_CHECK (ma.has_calls == 0 && ma.load_calls == 0);	// no module code
	TEST_CHECK (fake_log[0] == 0 && ev[0] == 0);			// nothing printed
	Assemble (Script_ThreadBack);
	TEST_CHECK (!ThreadStop ("late.ogg"));		// an upstream entry has the name before the source
	TEST_CHECK (ThreadStop ("mod.wav"));			// none does, and the source comes next
	TEST_CHECK (ThreadStop ("nothing.wav"));
	TEST_CHECK (ma.has_calls == 0 && fake_log[0] == 0);
	Clean ();
	TEST_CHECK (!ThreadStop ("mod.wav"));			// the list is gone
	// no module source in the list: folders and packs only are read on the thread
	Setup ();
	Up_Set ("p2 p1");
	TEST_CHECK (Reg ("A") > 0);
	Assemble (NULL);
	TEST_CHECK (!ThreadStop ("late.ogg") && !ThreadStop ("nothing.wav"));
	Clean ();
}

// ---- the name prefix of a module source ----

// refused with one line each, the whole source: nothing is inserted
static int PrefixRefused (const char *prefix)
{
	kpassetsource_t	s = { KPASSETSOURCE_INIT, .label = "a_one", .Has = M_Has, .Load = M_Load, .prefix = prefix };
	int		count = KP_AssetSourceCount ();
	int		ok;

	fake_log[0] = 0;
	ok = !KP_AssetSourceInsert (0, &s, NULL) && KP_AssetSourceCount () == count;
	return ok && strstr (fake_log, "prefix") && strchr (fake_log, '\n') == fake_log + strlen (fake_log) - 1;
}

static void Script_PrefixRules (void)
{
	kpassetsource_t	s = { KPASSETSOURCE_INIT, .label = "a_one", .Has = M_Has, .Load = M_Load };
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };
	char	longest[80];

	TEST_CHECK (KP_AssetSourceInsert (0, &s, NULL) && KP_AssetSourceInfo (0, &info) && !info.prefix[0]);	// NULL: all names
	s.prefix = "";
	TEST_CHECK (KP_AssetSourceInsert (0, &s, NULL) && KP_AssetSourceInfo (0, &info) && !info.prefix[0]);
	s.prefix = "pics/";
	TEST_CHECK (KP_AssetSourceInsert (0, &s, NULL) && KP_AssetSourceInfo (0, &info) && !strcmp (info.prefix, "pics/"));
	s.prefix = "x_a.b-c";								// a trailing '/' is not required, a dot is fine
	TEST_CHECK (KP_AssetSourceInsert (0, &s, NULL));
	memset (longest, 'a', 63);
	longest[63] = 0;
	s.prefix = longest;									// 63
	TEST_CHECK (KP_AssetSourceInsert (0, &s, NULL) && KP_AssetSourceInfo (0, &info) && !strcmp (info.prefix, longest));
	TEST_CHECK (KP_AssetSourceCount () == 6);
	longest[63] = 'a';
	longest[64] = 0;									// 64
	TEST_CHECK (PrefixRefused (longest));
	TEST_CHECK (PrefixRefused ("a\\b/"));				// backslash
	TEST_CHECK (PrefixRefused ("c:/"));					// ':'
	TEST_CHECK (PrefixRefused ("a/../b/"));				// ".."
	TEST_CHECK (PrefixRefused (".."));
	TEST_CHECK (PrefixRefused ("/pics/"));				// leading '/'
	TEST_CHECK (PrefixRefused ("pi\tcs/"));				// not printable
	TEST_CHECK (PrefixRefused ("pi\x7f""cs/"));
	TEST_CHECK (PrefixRefused ("pi\xc3\xa9/"));
	TEST_CHECK (KP_AssetSourceCount () == 6);
}

static void test_prefix_rules (void)
{
	Setup ();
	Up_Set ("p1");
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_PrefixRules);
	Clean ();
}

static void Script_PrefixLookup (void)
{
	if (FirstOnly ())
		TEST_CHECK (Ins (0, &ma) && Ins (1, &mb));
}

// the source asked only for the names its prefix begins, case aside; a read from the sources before it skips the same way
static void test_prefix_lookup (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "pics/a.tga", 3, KP_ORIGIN_LOCAL);
	ma.prefix = "pics/";
	M_Set (&mb, "b_two", "sound/b.wav", 4, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_PrefixLookup);
	ev[0] = 0;
	TEST_CHECK (FS_SourcesLookup ("pics/a.tga", 0, &hit) && hit.index == 0 && !strcmp (ev, "Ha_one "));
	ev[0] = 0;
	FS_SourcesLookup ("PICS/A.tga", 0, &hit);									// asked (case aside), though its own table is exact
	TEST_CHECK (ma.has_calls == 2);
	ev[0] = 0;
	TEST_CHECK (FS_SourcesLookup ("sound/b.wav", 0, &hit) && hit.index == 1 && !strcmp (ev, "Hb_two "));	// a_one not asked
	TEST_CHECK (!FS_SourcesLookup ("pic", 0, &hit) && !FS_SourcesLookup ("models/x", 0, &hit) && ma.has_calls == 2);
	// a source before one with a prefix: its read skips the prefixed source for a name the prefix does not begin
	Clean ();
	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "z", 3, KP_ORIGIN_LOCAL);
	ma.read_name = "pics/c.tga";
	M_Set (&mb, "b_two", "pics/c.tga", 4, KP_ORIGIN_LOCAL);
	mb.prefix = "models/";									// not a prefix of the name: skipped by the read
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_PrefixLookup);
	TEST_CHECK (FS_SourcesLookup ("z", 0, &hit) && ma.read_result == 0 && mb.has_calls == 0);
	mb.prefix = "pics/";
	Assemble (Script_PrefixLookup);
	TEST_CHECK (FS_SourcesLookup ("z", 0, &hit) && ma.read_result == KP_ORIGIN_LOCAL && ma.read_length == 4 && mb.has_calls == 1);
	Clean ();
}

// the thread's walk passes a source whose prefix the name does not match, and stops at one that matches
static void test_prefix_thread (void)
{
	Setup ();
	Up_Set ("p2 p1");
	Up_File (0, "sound/a.wav", 5, KP_ORIGIN_LOCAL);
	M_Set (&ma, "a_one", "pics/a.tga", 3, KP_ORIGIN_LOCAL);
	ma.prefix = "pics/";
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_ThreadFront);
	ev[0] = 0;
	TEST_CHECK (!ThreadStop ("sound/a.wav") && !ThreadStop ("nothing.wav"));	// passed: no stop
	TEST_CHECK (ThreadStop ("pics/a.tga") && ThreadStop ("PICS/zzz"));			// matching: the thread stops
	TEST_CHECK (ma.has_calls == 0 && ev[0] == 0);
	Clean ();
}

// an older source struct (no prefix member) reads as NULL: asked for every name
static void Script_PrefixOlder (void)
{
	kpassetsource_t	s = { KPASSETSOURCE_INIT, .label = "a_one", .Has = M_Has, .Load = M_Load, .Release = M_Release,
		.prefix = "pics/" };
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };

	if (!FirstOnly ())
		return;
	s.size = (int)MEMBER_END (kpassetsource_t, Release);				// built with the header before the member
	TEST_CHECK (KP_AssetSourceInsert (0, &s, &ma) && KP_AssetSourceInfo (0, &info) && !info.prefix[0]);
}

static void test_prefix_older (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "sound/a.wav", 3, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_PrefixOlder);
	TEST_CHECK (FS_SourcesLookup ("sound/a.wav", 0, &hit) && hit.index == 0);	// no filter
	Clean ();
}

// Info: the prefix by size, the text then zero to the end, "" for upstream's entries
static void Script_PrefixInfo (void)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };
	int		i, zero;

	if (!FirstOnly ())
		return;
	TEST_CHECK (Ins (0, &ma));
	memset (info.prefix, 0xAA, sizeof(info.prefix));
	TEST_CHECK (KP_AssetSourceInfo (0, &info) && !strcmp (info.prefix, "pics/"));
	for (i = 6, zero = 1; i < (int)sizeof(info.prefix); i++)
		zero &= info.prefix[i] == 0;
	TEST_CHECK (zero);
	memset (info.prefix, 0xAA, sizeof(info.prefix));
	TEST_CHECK (KP_AssetSourceInfo (1, &info) && !info.prefix[0]);		// a pack
	for (i = 0, zero = 1; i < (int)sizeof(info.prefix); i++)
		zero &= info.prefix[i] == 0;
	TEST_CHECK (zero);
	info.size = (int)MEMBER_END (kpassetsourceinfo_t, name);			// an older struct: the member is not written
	memset (info.prefix, 0xAA, sizeof(info.prefix));
	TEST_CHECK (KP_AssetSourceInfo (0, &info) && (unsigned char)info.prefix[0] == 0xAA);
}

static void test_prefix_info (void)
{
	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	ma.prefix = "pics/";
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_PrefixInfo);
	Clean ();
}

// ---- what a source's answers are held to ----

static void Script_One (void)
{
	Ins (0, &ma);
}

static int Load_Of (msrc_t *m, kpasset_t *asset)
{
	fssourcehit_t	hit;

	if (!FS_SourcesLookup (m->name, 0, &hit))
		return -1;
	return FS_SourcesLoad (&hit, m->name, asset);
}

static void test_agreement (void)
{
	kpasset_t	asset = { NULL, 0, 0 };

	Setup ();
	Up_Set ("p1");
	Up_File (0, "x", 9, KP_ORIGIN_LOCAL);			// the later source must not be asked when a Load disagrees
	M_Set (&ma, "a_one", "x", 4, KP_ORIGIN_SERVER);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_One);
	TEST_CHECK (Load_Of (&ma, &asset) == 1 && asset.origin == KP_ORIGIN_SERVER && asset.length == 4);
	KP_AssetFree (&asset);
	ma.load_ok = 0;										// Load cannot after all
	fake_log[0] = 0;
	TEST_CHECK (Load_Of (&ma, &asset) == 0 && strstr (fake_log, "cannot load") && asset.data == NULL);
	ma.load_ok = 1;
	ma.out_length = 5;									// another length
	fake_log[0] = 0;
	TEST_CHECK (Load_Of (&ma, &asset) == 0 && strstr (fake_log, "refused") && ma.release_calls == 2 && fup_reads == 0);
	ma.out_length = 4;
	ma.out_origin = KP_ORIGIN_LOCAL;					// another origin
	TEST_CHECK (Load_Of (&ma, &asset) == 0);
	ma.out_origin = 0;									// no origin
	TEST_CHECK (Load_Of (&ma, &asset) == 0);
	ma.out_origin = 3;									// an unknown one
	TEST_CHECK (Load_Of (&ma, &asset) == 0);
	ma.out_origin = KP_ORIGIN_SERVER;
	ma.out_data = NULL;									// no data with a length
	TEST_CHECK (Load_Of (&ma, &asset) == 0);
	ma.out_data = bytes;
	TEST_CHECK (Load_Of (&ma, &asset) == 1);
	KP_AssetFree (&asset);
	Clean ();
}

static void test_has_refused (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1");
	Up_File (0, "x", 9, KP_ORIGIN_LOCAL);
	M_Set (&ma, "a_one", "x", 4, 3);					// origin 3: refused, and the later source is not asked
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_One);
	fake_log[0] = 0;
	TEST_CHECK (!FS_SourcesLookup ("x", 0, &hit) && strstr (fake_log, "refused"));
	ma.origin = KP_ORIGIN_LOCAL;
	ma.length = -1;
	TEST_CHECK (!FS_SourcesLookup ("x", 0, &hit));
	ma.length = KP_ASSET_MAX_LENGTH + 1;
	TEST_CHECK (!FS_SourcesLookup ("x", 0, &hit));
	ma.length = KP_ASSET_MAX_LENGTH;
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) && hit.length == KP_ASSET_MAX_LENGTH);
	ma.length = 0;
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) && hit.length == 0);
	ma.origin = KP_ORIGIN_SERVER;
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) && hit.origin == KP_ORIGIN_SERVER);
	Clean ();
}

// a mounted entry inserted as a server's: every asset of it is, whatever upstream says of the file
static void Script_MountServer (void)
{
	mount_file = "y";											// the folder has the file "y", as the second pack does
	mount_length = 2;
	TEST_CHECK (KP_AssetSourceInsertFolder (0, "m", KP_ORIGIN_SERVER));
	TEST_CHECK (!KP_AssetSourceInsertFolder (0, "m", 0));		// 0 is no origin
	TEST_CHECK (!KP_AssetSourceInsertFolder (0, "m", 3));
	TEST_CHECK (KP_AssetSourceCount () == 3 && fmount_n == 1);
	Snap ();
}

static void test_mounted_origin (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1 p1");
	Up_File (0, "x", 9, KP_ORIGIN_LOCAL);
	Up_File (1, "y", 2, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_MountServer);
	TEST_CHECK (seen[0].origin == KP_ORIGIN_SERVER);
	TEST_CHECK (FS_SourcesLookup ("y", 0, &hit) && hit.origin == KP_ORIGIN_SERVER && hit.index == 0);
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) && hit.origin == KP_ORIGIN_LOCAL && hit.index == 1);
	Clean ();
}

// ---- the read of the sources after one ----

static void Script_Three (void)
{
	if (FirstOnly ())
		TEST_CHECK (Ins (0, &ma) && Ins (1, &mb) && Ins (2, &many[0]));
}

// a makes "top" from "mid", b makes "mid" from "deep", c has "deep": a read asks the sources after the asker, never it
static void test_read_chain (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "top", 1, KP_ORIGIN_LOCAL);
	M_Set (&mb, "b_two", "mid", 1, KP_ORIGIN_LOCAL);
	M_Set (&many[0], "c_three", "deep", 6, KP_ORIGIN_SERVER);
	ma.read_name = "mid";
	mb.read_name = "deep";
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Three);
	ev[0] = 0;
	TEST_CHECK (FS_SourcesLookup ("top", 0, &hit) && hit.index == 0 && hit.origin == KP_ORIGIN_LOCAL);
	TEST_CHECK (!strcmp (ev, "Ha_one Hb_two Hc_three "));
	TEST_CHECK (ma.has_calls == 1 && mb.has_calls == 1 && many[0].has_calls == 1);
	TEST_CHECK (ma.read_result == KP_ORIGIN_LOCAL && mb.read_result == KP_ORIGIN_SERVER && mb.read_length == 6);
	// a read of its own name finds nothing before or at the asker: a asks for "top" through its read
	ma.read_name = "top";
	ma.read_result = 77;
	TEST_CHECK (FS_SourcesLookup ("top", 0, &hit));
	TEST_CHECK (ma.read_result == 0);
	Clean ();
}

// the longest chain there can be: every module source reads the one after it, the last reads upstream's entry
static char	chain_names[32][8];

static void Script_Max (void)
{
	int		i;

	if (!FirstOnly ())
		return;
	for (i = 0; i < 32; i++)
		TEST_CHECK (Ins (i, &many[i]));
}

static void test_read_chain_max (void)
{
	fssourcehit_t	hit;
	int		i;

	Setup ();
	Up_Set ("p1");
	Up_File (0, "end", 3, KP_ORIGIN_LOCAL);
	for (i = 0; i < 32; i++)
	{
		snprintf (chain_names[i], sizeof(chain_names[i]), "s%d", i);
		M_Set (&many[i], "m_x", chain_names[i], 1, KP_ORIGIN_LOCAL);
		many[i].read_name = i < 31 ? chain_names[i + 1] : "end";
	}
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Max);
	TEST_CHECK (FS_SourcesLookup ("s0", 0, &hit) && hit.index == 0);
	for (i = 0; i < 32; i++)
		TEST_CHECK (many[i].has_calls == 1 && many[i].read_result == KP_ORIGIN_LOCAL);
	TEST_CHECK (many[31].read_length == 3);
	Clean ();
}

// a read kept from one call is refused in a later one; an outer call's read is refused in an inner call
static const kpassetread_t	*kept_read;
static const kpassetread_t	*outer_read;
static int	stale_result, own_result, outer_result, inner_own_result;

static int Keep_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	int		l;

	if (!kept_read)
		kept_read = read;
	else
	{
		stale_result = KP_AssetHas (kept_read, "end", &l);
		own_result = KP_AssetHas (read, "end", &l);
	}
	return 0;
}

static int Keep_Load (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset)
{
	return 0;
}

static int Outer_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	int		l;

	if (strcmp (name, "go"))
		return 0;
	outer_read = read;
	KP_AssetHas (read, "go2", &l);		// asks the inner source, which gets a read of its own
	return 0;
}

static int Inner_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	int		l;

	if (!strcmp (name, "go2"))
	{
		outer_result = KP_AssetHas (outer_read, "end", &l);
		inner_own_result = KP_AssetHas (read, "end", &l);
	}
	return 0;
}

static void Script_Keep (void)
{
	kpassetsource_t	k = { KPASSETSOURCE_INIT, .label = "k_keep", .Has = Keep_Has, .Load = Keep_Load };
	kpassetsource_t	o = { KPASSETSOURCE_INIT, .label = "o_outer", .Has = Outer_Has, .Load = Keep_Load };
	kpassetsource_t	i = { KPASSETSOURCE_INIT, .label = "i_inner", .Has = Inner_Has, .Load = Keep_Load };

	TEST_CHECK (KP_AssetSourceInsert (0, &k, NULL));
	TEST_CHECK (KP_AssetSourceInsert (1, &o, NULL));
	TEST_CHECK (KP_AssetSourceInsert (2, &i, NULL));
}

static void test_read_stale (void)
{
	fssourcehit_t	hit;
	int		l;

	Setup ();
	Up_Set ("p1");
	Up_File (0, "end", 3, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Keep);
	kept_read = NULL;
	FS_SourcesLookup ("zz", 0, &hit);					// the first call keeps its read
	TEST_CHECK (kept_read != NULL);
	TEST_CHECK (KP_AssetHas (kept_read, "end", &l) == 0);			// outside every call
	fake_log[0] = 0;
	FS_SourcesLookup ("zz", 0, &hit);					// a later call: the kept read is refused, its own is not
	TEST_CHECK (stale_result == 0 && own_result == KP_ORIGIN_LOCAL && strstr (fake_log, "not the one given"));
	FS_SourcesLookup ("go", 0, &hit);
	TEST_CHECK (outer_result == 0 && inner_own_result == KP_ORIGIN_LOCAL);
	Clean ();
}

// KP_AssetRead and KP_AssetHas with no read, and the real read
static int	forge_result[6];

static int Forge_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	kpasset_t	a = { NULL, 0, 0 };
	int		l;

	forge_result[0] = KP_AssetHas (NULL, "end", &l);
	forge_result[1] = KP_AssetRead (NULL, "end", &a);
	forge_result[2] = KP_AssetRead (read, "end", &a);
	if (forge_result[2])
		KP_AssetFree (&a);
	forge_result[3] = a.length;
	forge_result[4] = KP_AssetHas (read, NULL, &l);			// no name
	forge_result[5] = KP_AssetRead (read, NULL, &a);
	return 0;
}

static void Script_Forge (void)
{
	kpassetsource_t	f = { KPASSETSOURCE_INIT, .label = "f_forge", .Has = Forge_Has, .Load = Keep_Load };

	TEST_CHECK (KP_AssetSourceInsert (0, &f, NULL));
}

static void test_read_none (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1");
	Up_File (0, "end", 3, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Forge);
	FS_SourcesLookup ("zz", 0, &hit);
	TEST_CHECK (forge_result[0] == 0 && forge_result[1] == 0);
	TEST_CHECK (forge_result[2] == 1 && fup_reads == 1);		// the real read gives the bytes of upstream's entry
	TEST_CHECK (forge_result[3] == 0);						// and KP_AssetFree cleared the asset
	TEST_CHECK (forge_result[4] == 0 && forge_result[5] == 0);	// a NULL name finds nothing
	Clean ();
}

// KP_AssetRank through the read of a source: upstream's and a module source's, a missing name, a stale read, no call
static const kpassetread_t	*rank_kept;
static int	rank_up, rank_up2, rank_mod, rank_none, rank_null, rank_stale;

static int Rank_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	if (!strcmp (name, "ask"))
	{
		rank_up = KP_AssetRank (read, "a");
		rank_up2 = KP_AssetRank (read, "b");
		rank_mod = KP_AssetRank (read, "m");
		rank_none = KP_AssetRank (read, "nothing");
		rank_null = KP_AssetRank (read, NULL);
		rank_stale = KP_AssetRank (rank_kept, "a");
	}
	if (!strcmp (name, "keep"))
		rank_kept = read;
	return 0;
}

static void Script_Rank (void)
{
	kpassetsource_t	r = { KPASSETSOURCE_INIT, .label = "r_rank", .Has = Rank_Has, .Load = Keep_Load };

	TEST_CHECK (KP_AssetSourceInsert (0, &r, NULL));
	TEST_CHECK (Ins (2, &ma));										// r p2 m p1
}

static void test_read_rank (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p2 p1");
	Up_File (0, "a", 3, KP_ORIGIN_LOCAL);
	Up_File (1, "b", 3, KP_ORIGIN_LOCAL);
	M_Set (&ma, "m_src", "m", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Rank);
	rank_kept = NULL;
	FS_SourcesLookup ("keep", 0, &hit);
	FS_SourcesLookup ("ask", 0, &hit);
	TEST_CHECK (rank_up == 2 && rank_up2 == 1);						// upstream's: the group's rank
	TEST_CHECK (rank_mod == 1);										// a module source: the group after it
	TEST_CHECK (rank_none == 0 && rank_null == 0);
	TEST_CHECK (rank_stale == 0);									// a read of an earlier call
	TEST_CHECK (KP_AssetRank (rank_kept, "a") == 0);				// no call is running
	Clean ();
}

// a Load that passes on a read's bytes and frees them in its Release
static kpasset_t	pass_read;
static int			pass_freed;

static int Pass_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	if (strcmp (name, "end"))
		return 0;
	return KP_AssetHas (read, "end", length);
}

static int Pass_Load (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset)
{
	if (!KP_AssetRead (read, "end", &pass_read))
		return 0;
	*asset = pass_read;
	return 1;
}

static void Pass_Release (void *user, kpasset_t *asset)
{
	KP_AssetFree (&pass_read);
	pass_freed++;
}

static void Script_Pass (void)
{
	kpassetsource_t	p = { KPASSETSOURCE_INIT, .label = "p_pass", .Has = Pass_Has, .Load = Pass_Load, .Release = Pass_Release };

	TEST_CHECK (KP_AssetSourceInsert (0, &p, NULL));
}

static void test_read_passed_on (void)
{
	fssourcehit_t	hit;
	kpasset_t		asset = { NULL, 0, 0 };

	Setup ();
	Up_Set ("p1");
	Up_File (0, "end", 3, KP_ORIGIN_SERVER);
	pass_freed = 0;
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Pass);
	TEST_CHECK (FS_SourcesLookup ("end", 0, &hit) && hit.kind == KP_ASSETSOURCE_MODULE && hit.origin == KP_ORIGIN_SERVER);
	TEST_CHECK (FS_SourcesLoad (&hit, "end", &asset) && asset.length == 3 && asset.origin == KP_ORIGIN_SERVER);
	TEST_CHECK (pass_freed == 1 && pass_read.data == NULL);
	KP_AssetFree (&asset);
	Clean ();
}

// a Release that asks for a name: the line a refused lookup prints names the source whose Release runs
static void Label_Release (void *user, kpasset_t *asset)
{
	FS_SourcesRefuse ("zz");
	KP_AssetFree (&pass_read);
}

static void Script_Label (void)
{
	kpassetsource_t	p = { KPASSETSOURCE_INIT, .label = "l_label", .Has = Pass_Has, .Load = Pass_Load, .Release = Label_Release };

	TEST_CHECK (KP_AssetSourceInsert (0, &p, NULL));
}

static void test_release_label (void)
{
	fssourcehit_t	hit;
	kpasset_t		asset = { NULL, 0, 0 };

	Setup ();
	Up_Set ("p1");
	Up_File (0, "end", 3, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Label);
	TEST_CHECK (FS_SourcesLookup ("end", 0, &hit));
	fake_log[0] = 0;
	TEST_CHECK (FS_SourcesLoad (&hit, "end", &asset));
	TEST_CHECK (strstr (fake_log, "lookup of zz during a call of l_label"));
	TEST_CHECK (!FS_SourcesRefuse ("zz"));
	KP_AssetFree (&asset);
	Clean ();
}

// ---- the guard ----

static int	guard_lookup, guard_nest, guard_busy, guard_refuse;

static int Guard_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	fssourcehit_t	hit;

	guard_busy = FS_SourcesBusy ();
	guard_lookup = FS_SourcesLookup ("x", 0, &hit);			// a lookup of the engine's during a source's call
	guard_refuse = FS_SourcesRefuse ("x");
	FS_AssembleSources ();									// an assembly does not nest
	KP_AssetSourcesRemove (handles[0]);						// a removal is refused
	return 0;
}

static void Script_Guard (void)
{
	kpassetsource_t	g = { KPASSETSOURCE_INIT, .label = "g_guard", .Has = Guard_Has, .Load = Keep_Load };
	fssourcehit_t	hit;

	TEST_CHECK (KP_AssetSourceInsert (0, &g, NULL));
	TEST_CHECK (FS_SourcesBusy ());
	TEST_CHECK (!FS_SourcesLookup ("x", 0, &hit));				// during an assembly too
	guard_nest = FS_SourcesRefuse ("y");
}

static void test_guard (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1");
	Up_File (0, "x", 3, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	TEST_CHECK (!FS_SourcesBusy ());
	Assemble (Script_Guard);
	TEST_CHECK (guard_nest == 1 && strstr (fake_log, "during a call of an assembly"));
	TEST_CHECK (!FS_SourcesBusy () && !FS_SourcesRefuse ("x"));
	fake_log[0] = 0;
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit));				// the module's Has runs with the guard on
	TEST_CHECK (guard_busy == 1 && guard_lookup == 0 && guard_refuse == 1);
	TEST_CHECK (strstr (fake_log, "during a call of g_guard"));
	TEST_CHECK (strstr (fake_log, "is not started during") && strstr (fake_log, "is not removed during"));
	TEST_CHECK (FS_SourcesActive ());						// the registration stands
	Clean ();
}

// a source whose Has leaves by Com_Error: the reset after the jump clears the guard and the stack
static int Error_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	Com_Error (ERR_DROP, "from a source");
}

static void Script_Error (void)
{
	kpassetsource_t	e = { KPASSETSOURCE_INIT, .label = "e_err", .Has = Error_Has, .Load = Keep_Load };

	TEST_CHECK (KP_AssetSourceInsert (0, &e, NULL));
}

static void test_reset_after_jump (void)
{
	fssourcehit_t	hit;
	int		l;

	Setup ();
	Up_Set ("p1");
	Up_File (0, "x", 3, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Error);
	fake_error_armed = 1;
	if (setjmp (fake_error_jump) == 0)
		FS_SourcesLookup ("x", 0, &hit);
	TEST_CHECK (FS_SourcesBusy ());
	FS_SourcesReset ();
	TEST_CHECK (!FS_SourcesBusy () && !FS_SourcesRefuse ("x"));
	TEST_CHECK (KP_AssetHas (NULL, "x", &l) == 0);
	Clean ();
}

// an error inside an assembly: the reset clears the assembling state, and an assembly runs again
static void Script_ErrorInAssembly (void)
{
	Com_Error (ERR_DROP, "from an assembly");
}

static void test_reset_after_assembly_jump (void)
{
	Setup ();
	Up_Set ("p1");
	TEST_CHECK (Reg ("A") > 0);
	fake_error_armed = 1;
	script = Script_ErrorInAssembly;
	if (setjmp (fake_error_jump) == 0)
		FS_AssembleSources ();
	script = NULL;
	FS_SourcesReset ();
	TEST_CHECK (!FS_SourcesBusy () && KP_AssetSourceCount () == 0);
	Assemble (Script_Snap);
	TEST_CHECK (seen_count == 1);
	Clean ();
}

// ---- removal, detach, the change hook ----

static void Script_Own (void)
{
	if (!strcmp (ev, "AA "))
		TEST_CHECK (Ins (0, &ma) && Ins (1, &mb));
	else if (!strcmp (ev, "AA AB "))
		TEST_CHECK (Ins (0, &many[0]));
}

// two packs, and three module sources that have "x", "y" and "z", for Script_Own
static void SetupOwn (void)
{
	Setup ();
	Up_Set ("p2 p1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	M_Set (&mb, "b_two", "y", 1, KP_ORIGIN_LOCAL);
	M_Set (&many[0], "c_three", "z", 1, KP_ORIGIN_LOCAL);
}

static void test_remove (void)
{
	fssourcehit_t	hit;

	SetupOwn ();
	FS_SourcesSetChangeHook (Hook);
	TEST_CHECK (Reg ("A") > 0 && Reg ("B") > 0);
	Assemble (Script_Own);
	TEST_CHECK (hook_calls == 1 + 3);						// before the assembly, and before each of the three inserts
	hook_calls = 0;
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) && FS_SourcesLookup ("z", 0, &hit));
	// the entries of the first registration go at once; the second's stay; the list stands
	KP_AssetSourcesRemove (handles[0]);
	TEST_CHECK (hook_calls == 1);
	TEST_CHECK (!FS_SourcesLookup ("x", 0, &hit) && !FS_SourcesLookup ("y", 0, &hit));
	TEST_CHECK (FS_SourcesLookup ("z", 0, &hit) && hit.index == 0);
	TEST_CHECK (FS_SourcesActive ());
	// the last registration going: the list stands, with upstream's entries, until the next assembly
	KP_AssetSourcesRemove (handles[1]);
	TEST_CHECK (hook_calls == 2 && FS_SourcesActive () && !FS_SourcesLookup ("z", 0, &hit));
	num_handles = 0;
	Assemble (NULL);										// none registered: no list
	TEST_CHECK (hook_calls == 3 && !FS_SourcesActive () && ev[0] == 0);
	Assemble (NULL);
	TEST_CHECK (hook_calls == 3);							// nothing to change
	Clean ();
}

static void test_hook_null (void)
{
	Setup ();
	Up_Set ("p1");
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Snap);									// a NULL hook: no call, nothing breaks
	KP_AssetSourcesRemove (handles[0]);
	FS_SourcesDrop ();
	num_handles = 0;
	TEST_CHECK (hook_calls == 0 && !FS_SourcesActive ());
	Clean ();
}

// every change of the list waits for the thread first: an insert (a source, a folder, a pack) and a move, each once
static int	hook_steps[5];

static void Script_HookSteps (void)
{
	if (!FirstOnly ())
		return;
	hook_steps[0] = hook_calls;
	TEST_CHECK (Ins (0, &ma));
	hook_steps[1] = hook_calls;
	TEST_CHECK (KP_AssetSourceInsertFolder (0, "f", KP_ORIGIN_LOCAL));
	hook_steps[2] = hook_calls;
	TEST_CHECK (KP_AssetSourceInsertPack (0, "p", KP_ORIGIN_LOCAL));
	hook_steps[3] = hook_calls;
	TEST_CHECK (KP_AssetSourceMove (0, 2));
	hook_steps[4] = hook_calls;
	TEST_CHECK (!Ins (99, &ma) && !KP_AssetSourceInsertFolder (99, "f", KP_ORIGIN_LOCAL) && !KP_AssetSourceMove (0, 99));
	TEST_CHECK (hook_calls == hook_steps[4]);			// refused: nothing changed
}

static void test_hook_changes (void)
{
	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	FS_SourcesSetChangeHook (Hook);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_HookSteps);
	TEST_CHECK (hook_steps[0] == 1);					// the assembly's own
	TEST_CHECK (hook_steps[1] == 2 && hook_steps[2] == 3 && hook_steps[3] == 4 && hook_steps[4] == 5);
	Clean ();
}

static void test_hook_drop (void)
{
	Setup ();
	Up_Set ("p1");
	FS_SourcesSetChangeHook (Hook);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Snap);
	FS_SourcesDrop ();										// the list stops existing: the thread is waited for
	TEST_CHECK (hook_calls == 2 && !FS_SourcesActive ());
	FS_SourcesDrop ();
	TEST_CHECK (hook_calls == 2);
	Clean ();
}

static void test_detach (void)
{
	fssourcehit_t	hit;
	int		h1, h2, h3;

	SetupOwn ();
	fake_module_calling = 0;
	h1 = Reg ("A");
	fake_module_calling = 1;
	h2 = Reg ("B");
	fake_module_calling = -1;
	h3 = Reg ("C");											// upstream's own: belongs to no module
	TEST_CHECK (h1 > 0 && h2 > 0 && h3 > 0);
	TEST_CHECK (fake_detach != NULL);
	FS_SourcesSetChangeHook (Hook);
	Assemble (Script_Own);									// A inserts a and b, B inserts c
	hook_calls = 0;
	fake_log[0] = 0;
	fake_detach (0);										// module 0's Shutdown has ended
	TEST_CHECK (hook_calls == 1 && strstr (fake_log, "1 registrations of module 0 removed"));
	TEST_CHECK (!FS_SourcesLookup ("x", 0, &hit) && FS_SourcesLookup ("z", 0, &hit) && FS_SourcesActive ());
	fake_log[0] = 0;
	fake_detach (7);										// a module with none: no line, no change
	TEST_CHECK (!fake_log[0]);
	fake_detach (1);
	TEST_CHECK (hook_calls == 2 && !FS_SourcesLookup ("z", 0, &hit));
	TEST_CHECK (FS_SourcesActive ());						// the list stands until the next assembly
	Assemble (Script_Snap);
	TEST_CHECK (!strcmp (ev, "AC "));						// only the registration of no module is called
	KP_AssetSourcesRemove (h3);								// it is removed by its own handle only
	Assemble (NULL);
	TEST_CHECK (!FS_SourcesActive ());
	Clean ();
}

// ---- the inserts of a folder and a pack ----

static void Script_Inserts (void)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };

	if (!FirstOnly ())
		return;
	TEST_CHECK (KP_AssetSourceInsertFolder (0, "fold", KP_ORIGIN_LOCAL));		// in front
	TEST_CHECK (KP_AssetSourceInsertPack (KP_AssetSourceCount (), "pk", KP_ORIGIN_SERVER));	// at the end
	TEST_CHECK (fmount_n == 2 && fmount_live == 2);
	// refused before anything is opened: an index outside the list, an origin that is none or unknown
	TEST_CHECK (!KP_AssetSourceInsertFolder (9, "fold", KP_ORIGIN_LOCAL));
	TEST_CHECK (!KP_AssetSourceInsertPack (0, "pk", 0) && !KP_AssetSourceInsertPack (0, "pk", 3));
	TEST_CHECK (!KP_AssetSourceInsertFolder (-1, "fold", KP_ORIGIN_LOCAL));
	TEST_CHECK (!KP_AssetSourceInsertFolder (0, NULL, KP_ORIGIN_LOCAL));
	TEST_CHECK (fmount_n == 2);
	// the path the file system refuses
	TEST_CHECK (!KP_AssetSourceInsertPack (0, "bad", KP_ORIGIN_LOCAL) && fmount_n == 2 && fmount_live == 2);
	TEST_CHECK (KP_AssetSourceCount () == 4);
	TEST_CHECK (KP_AssetSourceInfo (0, &info) && info.kind == KP_ASSETSOURCE_FOLDER && info.origin == KP_ORIGIN_LOCAL
		&& info.owner > 0 && !strcmp (info.name, "fold") && !info.folder[0]);		// the folder's own name, no game folder
	TEST_CHECK (KP_AssetSourceInfo (3, &info) && info.kind == KP_ASSETSOURCE_PACK && info.origin == KP_ORIGIN_SERVER
		&& !strcmp (info.name, "pk"));
}

static void test_inserts (void)
{
	fssourcehit_t	hit;
	kpasset_t		asset = { NULL, 0, 0 };

	Setup ();
	Up_Set ("p1 f1");
	TEST_CHECK (Reg ("A") > 0 && Reg ("B") > 0);
	Assemble (Script_Inserts);
	// the entries are asked as upstream's own: the folder in front has the name first, its origin is local
	TEST_CHECK (FS_SourcesLookup ("mounted.cfg", 0, &hit) && hit.index == 0 && hit.kind == KP_ASSETSOURCE_FOLDER
		&& hit.origin == KP_ORIGIN_LOCAL && hit.length == 9);
	TEST_CHECK (FS_SourcesLoad (&hit, "mounted.cfg", &asset) && asset.length == 9 && asset.origin == KP_ORIGIN_LOCAL);
	KP_AssetFree (&asset);
	// the one inserted as a server's: all of it is
	Up_File (0, "other.cfg", 4, KP_ORIGIN_LOCAL);
	TEST_CHECK (FS_SourcesLookup ("other.cfg", 0, &hit) && hit.index == 1 && hit.origin == KP_ORIGIN_LOCAL);
	fmount[1].file = "srv.cfg";
	TEST_CHECK (FS_SourcesLookup ("srv.cfg", 0, &hit) && hit.index == 3 && hit.origin == KP_ORIGIN_SERVER);
	// each is its own group: the ranks stand apart from upstream's
	Assemble (Script_Snap);
	TEST_CHECK (fmount_live == 0 && fmount_unmounts == 2);					// the next assembly dropped them
	Clean ();
}

static void Script_InsertsBoth (void)
{
	if (FirstOnly ())
		TEST_CHECK (KP_AssetSourceInsertFolder (0, "a", KP_ORIGIN_LOCAL));
	else
		TEST_CHECK (KP_AssetSourceInsertPack (0, "b", KP_ORIGIN_LOCAL) && KP_AssetSourceInsertFolder (0, "c", KP_ORIGIN_SERVER));
}

// who frees what is mounted: the next assembly, the drop of the list, the removal of the registration that inserted it
static void test_inserts_lifetime (void)
{
	fssourcehit_t	hit;
	int		h1, h2;

	Setup ();
	Up_Set ("p1");
	h1 = Reg ("A");
	h2 = Reg ("B");
	TEST_CHECK (h1 > 0 && h2 > 0);
	Assemble (Script_InsertsBoth);
	TEST_CHECK (fmount_n == 3 && fmount_live == 3 && !fmount_unmounts);
	KP_AssetSourcesRemove (h2);					// B's two go, A's stays
	TEST_CHECK (fmount_live == 1 && fmount_unmounts == 2 && fmount[0].dead == 0 && fmount[1].dead && fmount[2].dead);
	TEST_CHECK (FS_SourcesLookup ("mounted.cfg", 0, &hit) && hit.index == 0);
	Assemble (Script_InsertsBoth);				// an assembly: A's first one is dropped, and A inserts one again
	TEST_CHECK (fmount_n == 4 && fmount_live == 1 && fmount_unmounts == 3);
	FS_SourcesDrop ();							// the drop of the list (a change of game folder, the end of the game)
	TEST_CHECK (fmount_live == 0 && fmount_unmounts == 4 && !FS_SourcesActive ());
	TEST_CHECK (!FS_SourcesLookup ("mounted.cfg", 0, &hit));
	Assemble (Script_InsertsBoth);
	TEST_CHECK (fmount_live == 1);
	KP_AssetSourcesRemove (h1);
	TEST_CHECK (fmount_live == 0 && fmount_unmounts == fmount_n);	// every one opened was handed back, once
	Clean ();
}

static void Script_Full (void)
{
	int		i, ok = 0;

	for (i = 0; i < 20; i++)
		ok += KP_AssetSourceInsertFolder (KP_AssetSourceCount (), "f", KP_ORIGIN_LOCAL);
	TEST_CHECK (ok == 12 && KP_AssetSourceCount () == 512);
}

// a full list: nothing more is opened
static void test_inserts_full (void)
{
	Setup ();
	for (fup_n = 0; fup_n < 500; fup_n++)
	{
		fup[fup_n].u.kind = KP_ASSETSOURCE_PACK;
		fup[fup_n].u.group = fup_n / 10;
	}
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Full);
	TEST_CHECK (fmount_n == 12 && fmount_live == 12);
	fup_n = 0;
	Clean ();
	TEST_CHECK (fmount_live == 0);
}

// ---- the server-origin filter, the config files, the streamed opens ----

static void Script_Filter (void)
{
	if (FirstOnly ())
		TEST_CHECK (Ins (0, &ma) && Ins (1, &mb));
}

static void test_server_filter (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "x.cfg", 3, KP_ORIGIN_SERVER);
	M_Set (&mb, "b_two", "x.dll", 3, KP_ORIGIN_SERVER);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Filter);
	// a server's asset of a type the game does not download is found only by exec's second search, and a program never
	TEST_CHECK (!FS_SourcesLookup ("x.cfg", 0, &hit));
	TEST_CHECK (FS_SourcesLookup ("x.cfg", FS_SRC_CONFIG, &hit) && hit.kind == KP_ASSETSOURCE_MODULE && hit.origin == KP_ORIGIN_SERVER);
	TEST_CHECK (!FS_SourcesLookup ("x.dll", 0, &hit) && !FS_SourcesLookup ("x.dll", FS_SRC_CONFIG, &hit));
	// a local one is not filtered
	ma.origin = ma.out_origin = KP_ORIGIN_LOCAL;
	TEST_CHECK (FS_SourcesLookup ("x.cfg", 0, &hit) && hit.origin == KP_ORIGIN_LOCAL);
	// a server's of a download type is found by every lookup
	ma.origin = ma.out_origin = KP_ORIGIN_SERVER;
	ma.name = "x.wav";
	TEST_CHECK (FS_SourcesLookup ("x.wav", 0, &hit));
	Clean ();
}

// a folder inserted as a server's has only the names a download writes (a pack of the kind is filtered to them), whatever it holds
static void Script_ServerFolders (void)
{
	if (!FirstOnly ())
		return;
	mount_file = "ok.png";
	mount_length = 4;
	TEST_CHECK (KP_AssetSourceInsertFolder (0, "a", KP_ORIGIN_SERVER));
	mount_file = "x.cfg";
	TEST_CHECK (KP_AssetSourceInsertFolder (0, "b", KP_ORIGIN_SERVER));
	mount_file = "x.dll";
	TEST_CHECK (KP_AssetSourceInsertFolder (0, "c", KP_ORIGIN_SERVER));
	TEST_CHECK (KP_AssetSourceInsertFolder (KP_AssetSourceCount (), "d", KP_ORIGIN_LOCAL));	// the same file, as a local folder's: not filtered
}

static void test_server_folder (void)
{
	fssourcehit_t	hit;

	Setup ();
	Up_Set ("p1");
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_ServerFolders);							// c b a p1 d: "x.dll" is in c and d, "x.cfg" in b, "ok.png" in a
	TEST_CHECK (FS_SourcesLookup ("ok.png", 0, &hit) && hit.index == 2 && hit.origin == KP_ORIGIN_SERVER);
	TEST_CHECK (!FS_SourcesLookup ("x.cfg", 0, &hit));
	TEST_CHECK (FS_SourcesLookup ("x.cfg", FS_SRC_CONFIG, &hit) && hit.index == 1 && hit.origin == KP_ORIGIN_SERVER);
	TEST_CHECK (FS_SourcesLookup ("x.dll", 0, &hit) && hit.index == 4 && hit.origin == KP_ORIGIN_LOCAL);	// c has it, and is skipped
	Clean ();
}

// an empty asset: no bytes to copy, a block that holds a zero byte past its length; the copy goes into the block the caller's allocator gives
static int		alloc_length;
static char		alloc_block[16];

static void *Alloc_Block (int length)
{
	alloc_length = length;
	memset (alloc_block, 'z', sizeof(alloc_block));
	return alloc_block;
}

static void test_load_empty (void)
{
	fssourcehit_t	hit;
	kpasset_t		asset = { NULL, 0, 0 };

	Setup ();
	Up_Set ("p1");
	M_Set (&ma, "a_one", "x", 0, KP_ORIGIN_LOCAL);
	ma.out_data = NULL;
	M_Set (&mb, "b_two", "y", 5, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Filter);
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) && hit.kind == KP_ASSETSOURCE_MODULE && hit.length == 0);
	TEST_CHECK (FS_SourcesLoad (&hit, "x", &asset) && asset.length == 0 && asset.data && !((const char *)asset.data)[0]);
	KP_AssetFree (&asset);
	TEST_CHECK (ma.release_calls == 1);
	TEST_CHECK (FS_SourcesLoadModule (&hit, "x", Alloc_Block, &asset) && asset.data == alloc_block && alloc_length == 0);
	TEST_CHECK (ma.release_calls == 2 && alloc_block[0] == 'z');		// released once each; nothing written past the length
	TEST_CHECK (FS_SourcesLookup ("y", 0, &hit) && FS_SourcesLoadModule (&hit, "y", Alloc_Block, &asset));
	TEST_CHECK (asset.length == 5 && alloc_length == 5 && !memcmp (alloc_block, "01234", 5) && alloc_block[5] == 'z');
	Clean ();
}

static void Script_NoModule (void)
{
	if (FirstOnly ())
		TEST_CHECK (Ins (0, &ma));
}

// FS_SourcesLoadModule of a hit that is no module's: an index outside the list, an upstream entry. Nothing is called, and no read is
// left on the stack (a later read of a source still works)
static void test_load_module_refused (void)
{
	fssourcehit_t	hit, bad;
	kpasset_t		asset = { NULL, 0, 0 };

	Setup ();
	Up_Set ("p1");
	Up_File (0, "end", 3, KP_ORIGIN_LOCAL);
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	ma.read_name = "end";
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_NoModule);
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) && hit.kind == KP_ASSETSOURCE_MODULE);
	bad = hit;
	bad.index = -1;
	TEST_CHECK (!FS_SourcesLoadModule (&bad, "x", Alloc_Block, &asset));
	bad.index = 9;
	TEST_CHECK (!FS_SourcesLoadModule (&bad, "x", Alloc_Block, &asset));
	TEST_CHECK (FS_SourcesLookup ("end", 0, &bad) && bad.kind == KP_ASSETSOURCE_PACK);
	TEST_CHECK (!FS_SourcesLoadModule (&bad, "end", Alloc_Block, &asset) && asset.data == NULL);
	TEST_CHECK (ma.load_calls == 0);
	ma.read_result = -1;
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) && ma.read_result == KP_ORIGIN_LOCAL);		// its read of "end" still works
	TEST_CHECK (FS_SourcesLoad (&hit, "x", &asset) && asset.length == 1);
	KP_AssetFree (&asset);
	Clean ();
}

static void test_flags_and_origin (void)
{
	fssourcehit_t	hit;
	kpasset_t		asset = { NULL, 0, 0 };

	Setup ();
	Up_Set ("p1 f1");
	Up_File (0, "pk.cfg", 5, KP_ORIGIN_LOCAL);
	fup[0].config = 1;											// a config file of a downloaded pak
	Up_File (1, "loose.png", 6, KP_ORIGIN_LOCAL);
	fup[1].loose_origin = KP_ORIGIN_SERVER;					// a loose file of a name a download writes
	M_Set (&ma, "a_one", "x", 3, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_NoModule);
	// the config file of a pak: only with the flag
	TEST_CHECK (!FS_SourcesLookup ("pk.cfg", 0, &hit) && FS_SourcesLookup ("pk.cfg", FS_SRC_CONFIG, &hit) && hit.index == 1);
	// streamed opens do not ask modules; the thread's walk stops at one; neither of them calls a module
	ma.has_calls = 0;
	TEST_CHECK (FS_SourcesLookup ("loose.png", FS_SRC_NOMODULE, &hit) && hit.index == 2 && ma.has_calls == 0);
	TEST_CHECK (FS_SourcesLookup ("loose.png", FS_SRC_THREAD, &hit) == FS_SRC_ONMAIN && ma.has_calls == 0);
	TEST_CHECK (FS_SourcesLookup ("x", FS_SRC_NOMODULE, &hit) == 0 && FS_SourcesLookup ("x", 0, &hit) == 1 && ma.has_calls == 1);
	// a loose file's origin is worked out only when asked: Has said local, the download rule says server
	TEST_CHECK (FS_SourcesLookup ("loose.png", FS_SRC_NOMODULE, &hit) && hit.origin == KP_ORIGIN_LOCAL);
	TEST_CHECK (FS_SourcesOrigin (&hit, "loose.png") == KP_ORIGIN_SERVER);
	TEST_CHECK (FS_SourcesLoad (&hit, "loose.png", &asset) && asset.origin == KP_ORIGIN_SERVER);
	KP_AssetFree (&asset);
	// the list's entries as the path command reads them
	{
		const char	*label, *prefix;
		int		i, modules = 0;

		for (i = 0; FS_SourcesAt (i, &hit, &label, &prefix); i++)
			modules += hit.kind == KP_ASSETSOURCE_MODULE && label && !strcmp (label, "a_one") && !hit.entry;
		TEST_CHECK (i == 3 && modules == 1 && !FS_SourcesAt (3, &hit, &label, &prefix) && !FS_SourcesAt (-1, &hit, &label, &prefix));
	}
	Clean ();
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit) == 0);			// no list: nothing found
}

// an inserted folder's name is its last component of the file system's, cut at 63 characters
static void Script_InsertName (void)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };
	char	longname[71];

	if (!FirstOnly ())
		return;
	memset (longname, 'n', 70);
	longname[70] = 0;
	TEST_CHECK (KP_AssetSourceInsertFolder (0, longname, KP_ORIGIN_LOCAL) && KP_AssetSourceInfo (0, &info));
	TEST_CHECK (strlen (info.name) == 63 && !strncmp (info.name, longname, 63) && !info.folder[0]);
}

static void test_insert_name (void)
{
	Setup ();
	Up_Set ("p1");
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_InsertName);
	Clean ();
}

// ---- the tests of a reassembly ----

static int			ra_answer[4];	// FS_SourcesReassembly from Assembling, Has, Load, Release
static const char	*ra_problem[4];

static void Ra_Ask (int which)
{
	const char	*p;

	ra_answer[which] = FS_SourcesReassembly (NULL, &p);
	ra_problem[which] = p;
}

static int Ra_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	Ra_Ask (1);
	*length = 1;
	return KP_ORIGIN_LOCAL;
}

static int Ra_Load (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset)
{
	Ra_Ask (2);
	asset->data = bytes;
	asset->length = 1;
	asset->origin = KP_ORIGIN_LOCAL;
	return 1;
}

static void Ra_Release (void *user, kpasset_t *asset)
{
	Ra_Ask (3);
}

static void Script_Ra (void)
{
	kpassetsource_t	s = { KPASSETSOURCE_INIT, .label = "r_ask", .Has = Ra_Has, .Load = Ra_Load, .Release = Ra_Release };

	Ra_Ask (0);
	TEST_CHECK (KP_AssetSourceInsert (0, &s, NULL));
}

// the answers of the tests, each in its place in the order. This case runs first: before FS_SourcesOpen (1) the state is
// "not yet open", and nothing in the unit tests puts it back
static void test_reassembly (void)
{
	const char	*p;
	fssourcehit_t	hit;
	kpasset_t	asset;
	int		i;

	Setup ();
	Up_Set ("p1");
	TEST_CHECK (Reg ("A") > 0);

	// not yet open: taken in by the start-up assembly, whatever else is the case, a line of the core's own is none
	fake_log[0] = 0;
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_LATER && p && strstr (p, "start-up assembly"));
	TEST_CHECK (FS_SourcesReassembly ("a frame is being drawn", &p) == FS_RA_LATER);
	TEST_CHECK (!fake_log[0]);

	FS_SourcesOpen (1);
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_GO && !p);

	// busy inside each call of a source
	Assemble (Script_Ra);
	TEST_CHECK (FS_SourcesLookup ("x", 0, &hit));
	TEST_CHECK (FS_SourcesLoad (&hit, "x", &asset));
	KP_AssetFree (&asset);
	for (i = 0; i < 4; i++)
		TEST_CHECK (ra_answer[i] == FS_RA_REFUSED && ra_problem[i] && strstr (ra_problem[i], "during an assembly or a source's call"));
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_GO);

	// the notifying counter counts, and a game-folder change (which asks FS_SourcesBusy) is refused while it is above none; the
	// reset clears it
	FS_SourcesNotifying (1);
	FS_SourcesNotifying (1);
	TEST_CHECK (FS_SourcesBusy ());
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_REFUSED && strstr (p, "told of a change"));
	FS_SourcesNotifying (0);
	TEST_CHECK (FS_SourcesBusy () && FS_SourcesReassembly (NULL, &p) == FS_RA_REFUSED);
	FS_SourcesNotifying (0);
	TEST_CHECK (!FS_SourcesBusy () && FS_SourcesReassembly (NULL, &p) == FS_RA_GO);
	FS_SourcesNotifying (0);		// an unmatched 0 does not go below none
	FS_SourcesNotifying (1);
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_REFUSED);
	FS_SourcesReset ();
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_GO);

	// the client's answer comes after notifying and before "nothing registered"
	TEST_CHECK (FS_SourcesReassembly ("while a frame is being drawn", &p) == FS_RA_REFUSED && !strcmp (p, "while a frame is being drawn"));
	FS_SourcesNotifying (1);
	TEST_CHECK (FS_SourcesReassembly ("while a frame is being drawn", &p) == FS_RA_REFUSED && strstr (p, "told of a change"));
	FS_SourcesNotifying (0);
	Clean ();
	TEST_CHECK (FS_SourcesReassembly ("while a frame is being drawn", &p) == FS_RA_REFUSED && !strcmp (p, "while a frame is being drawn"));

	// no registration and no list
	TEST_CHECK (!FS_SourcesActive ());
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_REFUSED && strstr (p, "no registration"));

	// no registration with the list the last one left: assemble, which drops it
	TEST_CHECK (Reg ("A") > 0);
	Assemble (NULL);
	TEST_CHECK (FS_SourcesActive ());
	KP_AssetSourcesRemove (handles[0]);
	num_handles = 0;
	TEST_CHECK (FS_SourcesActive () && FS_SourcesReassembly (NULL, &p) == FS_RA_GO && !p);
	Assemble (NULL);
	TEST_CHECK (!FS_SourcesActive ());
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_REFUSED);

	// the quit: refused, and busy comes before it
	TEST_CHECK (Reg ("A") > 0);
	FS_SourcesOpen (0);
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_REFUSED && strstr (p, "quit"));
	FS_SourcesNotifying (1);
	TEST_CHECK (FS_SourcesReassembly (NULL, &p) == FS_RA_REFUSED && strstr (p, "quit"));
	FS_SourcesNotifying (0);
	Assemble (Script_Ra);
	TEST_CHECK (ra_answer[0] == FS_RA_REFUSED && strstr (ra_problem[0], "during an assembly"));	// busy and quit at once: busy
	FS_SourcesOpen (1);
	Clean ();
}

// a second assembly: the entries of the last are unmounted once each, upstream's never, and the ranks are numbered again
static int	mount_pass;

static void Script_Remount (void)
{
	if (!mount_pass)
		TEST_CHECK (KP_AssetSourceInsertFolder (0, "mf", KP_ORIGIN_LOCAL) && KP_AssetSourceInsertPack (1, "mp", KP_ORIGIN_LOCAL));
	else
		TEST_CHECK (Ins (0, &ma));
}

static void test_reassembly_twice (void)
{
	kpupstreamentry_t	before;

	mount_pass = 0;
	Setup ();
	Up_Set ("p2 p1");
	before = fup[0].u;
	M_Set (&ma, "a_one", "x", 1, KP_ORIGIN_LOCAL);
	TEST_CHECK (Reg ("A") > 0);
	Assemble (Script_Remount);
	TEST_CHECK (fmount_n == 2 && fmount_live == 2);
	Assemble (Script_Remount);
	TEST_CHECK (fmount_n == 4 && fmount_unmounts == 2 && fmount_live == 2);
	TEST_CHECK (fup[0].dead == 0 && fup[1].dead == 0 && !memcmp (&before, &fup[0].u, sizeof(before)));
	mount_pass = 1;
	Assemble (Script_Remount);	// a module source in place of the mounts
	TEST_CHECK (fmount_unmounts == 4 && fmount_live == 0);
	Assemble (Script_Snap);
	TEST_CHECK (seen_count == 2 && !strcmp (Ranks (), "21"));
	Clean ();
}

TEST_LIST = {
	{ "reassembly", test_reassembly },
	{ "reassembly_twice", test_reassembly_twice },
	{ "registration", test_registration },
	{ "no_registration", test_no_registration },
	{ "stats", test_stats },
	{ "order", test_order },
	{ "info_text", test_info_text },
	{ "info_and_outside", test_info_and_outside },
	{ "source_refused", test_source_refused },
	{ "module_cap", test_module_cap },
	{ "list_cap", test_list_cap },
	{ "move", test_move },
	{ "ranks_today", test_ranks_today },
	{ "ranks_mounted", test_ranks_mounted },
	{ "ranks_moved", test_ranks_moved },
	{ "ranks_modules", test_ranks_modules },
	{ "ranks_joined", test_ranks_joined },
	{ "read_rank", test_read_rank },
	{ "lookup_order", test_lookup_order },
	{ "lookup_name_length", test_lookup_name_length },
	{ "thread_stop", test_thread_stop },
	{ "prefix_rules", test_prefix_rules },
	{ "prefix_lookup", test_prefix_lookup },
	{ "prefix_thread", test_prefix_thread },
	{ "prefix_older", test_prefix_older },
	{ "prefix_info", test_prefix_info },
	{ "inserts", test_inserts },
	{ "inserts_lifetime", test_inserts_lifetime },
	{ "insert_name", test_insert_name },
	{ "inserts_full", test_inserts_full },
	{ "server_filter", test_server_filter },
	{ "server_folder", test_server_folder },
	{ "load_empty", test_load_empty },
	{ "load_module_refused", test_load_module_refused },
	{ "flags_and_origin", test_flags_and_origin },
	{ "agreement", test_agreement },
	{ "has_refused", test_has_refused },
	{ "mounted_origin", test_mounted_origin },
	{ "read_chain", test_read_chain },
	{ "read_chain_max", test_read_chain_max },
	{ "read_stale", test_read_stale },
	{ "read_none", test_read_none },
	{ "read_passed_on", test_read_passed_on },
	{ "guard", test_guard },
	{ "release_label", test_release_label },
	{ "reset_after_jump", test_reset_after_jump },
	{ "reset_after_assembly_jump", test_reset_after_assembly_jump },
	{ "remove", test_remove },
	{ "hook_null", test_hook_null },
	{ "hook_changes", test_hook_changes },
	{ "hook_drop", test_hook_drop },
	{ "detach", test_detach },
	{ NULL, NULL }
};
