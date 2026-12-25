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
// unit tests of the file service of game libraries (server/sv_gamefile.c, game/kp_file.h): the status each answer of the
// file system's reads gives, the arguments it refuses, the buffers a library holds and their release, and the source
// names that do not fit. The file system's reads are fakes that answer what the case sets; the extension registry is a
// fake that keeps the table. The real search is the server scenario file_service's.
//
// Partitions (function, partition, representative input, case):
//
//   Load      each answer of FS_TryLoadFile       OK; not found, bad name, 2 GB, no memory,   load_statuses
//                                                 I/O error: their codes, data NULL, size 0
//             a NULL path, data or size           KP_FILE_INVALID, the others cleared         load_null
//             a file of 0 bytes                   OK, size 0, the zero byte                    load_empty
//   Free      a buffer; NULL; a pointer not held; freed, no read of it after; nothing;          free_and_release
//             the same buffer twice               nothing
//   release   buffers still held                  all freed; a Free after it does nothing       free_and_release
//   Source    a name that fits; one byte short;   OK; NO_FIT, name[0] 0, nothing past size      source_fit
//             size 1; size 0                      NO_FIT, nothing written
//             a name of 64 characters             NO_FIT whatever the size                      source_fit
//             not found; bad name; NULL path or   their codes, name[0] 0                        source_failures
//             name
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_file.h"

static const kp_file_draft1_t	*table;		// what SV_GameFileRegister registered

void SV_RegisterExtension (const char *name, const void *t)
{
	if (!strcmp (name, KP_FILE_DRAFT1))
		table = t;
}

// ---- the file system's reads, as each case sets them ----

static int			load_status;	// FS_TryLoadFile's answer
static const char	*load_text;		// the bytes it gives with FS_TRY_OK
static int			loads;			// the calls of it since Start
static int			source_status;	// FS_FileSource's answer
static const char	*source_name;

int FS_TryLoadFile (const char *path, void **data, int *length)
{
	size_t	len = strlen (load_text);
	char	*p;

	(void)path;
	loads++;
	*data = NULL;
	*length = 0;
	if (load_status != FS_TRY_OK)
		return load_status;
	p = malloc (len + 1);
	TEST_ASSERT (p != NULL);
	memcpy (p, load_text, len + 1);
	*data = p;
	*length = (int)len;
	return FS_TRY_OK;
}

int FS_FileSource (const char *path, char *source)
{
	(void)path;
	source[0] = 0;
	if (source_status == FS_TRY_OK)
		snprintf (source, FS_SOURCE_BYTES, "%s", source_name);
	return source_status;
}

static void Start (void)
{
	Fake_Reset ();
	SV_GameFileRelease ();
	table = NULL;
	SV_GameFileRegister ();
	loads = 0;
	TEST_ASSERT (table != NULL && table->Load && table->Free && table->Source);
	load_status = FS_TRY_OK;
	load_text = "text";
	source_status = FS_TRY_OK;
	source_name = "install:main/pak0.pak";
}

// ---- Load ----

static void test_load_statuses (void)
{
	static const int	fs[] = {FS_TRY_NOT_FOUND, FS_TRY_BAD_NAME, FS_TRY_TOO_LARGE, FS_TRY_NO_MEMORY, FS_TRY_IO_ERROR};
	static const int	ext[] = {KP_FILE_NOT_FOUND, KP_FILE_INVALID, KP_FILE_TOO_LARGE, KP_FILE_NO_MEMORY, KP_FILE_IO_ERROR};
	void		*data;
	uint32_t	size;
	size_t		i;

	Start ();
	TEST_CHECK (table->Load ("defs/a.txt", &data, &size) == KP_FILE_OK);
	TEST_CHECK (data != NULL && size == 4 && !memcmp (data, "text", 5));
	table->Free (data);
	for (i = 0; i < sizeof(fs) / sizeof(fs[0]); i++)
	{
		load_status = fs[i];
		data = &size;
		size = 7;
		TEST_CHECK (table->Load ("defs/a.txt", &data, &size) == ext[i]);
		TEST_CHECK (data == NULL && size == 0);
		TEST_MSG ("FS_TRY %d", fs[i]);
	}
}

static void test_load_null (void)
{
	void		*data = &data;
	uint32_t	size = 7;

	Start ();
	TEST_CHECK (table->Load (NULL, &data, &size) == KP_FILE_INVALID && data == NULL && size == 0);
	size = 7;
	TEST_CHECK (table->Load ("defs/a.txt", NULL, &size) == KP_FILE_INVALID && size == 0);
	data = &data;
	TEST_CHECK (table->Load ("defs/a.txt", &data, NULL) == KP_FILE_INVALID && data == NULL);
	TEST_CHECK (loads == 0);		// nothing was looked for
}

static void test_load_empty (void)
{
	void		*data;
	uint32_t	size = 7;

	Start ();
	load_text = "";
	TEST_CHECK (table->Load ("defs/empty.txt", &data, &size) == KP_FILE_OK);
	TEST_CHECK (data != NULL && size == 0 && ((char *)data)[0] == 0);
	table->Free (data);
}

// ---- Free and the release ----

static void test_free_and_release (void)
{
	void		*a, *b, *c;
	uint32_t	size;
	int			other;

	Start ();
	TEST_ASSERT (table->Load ("defs/a.txt", &a, &size) == KP_FILE_OK);
	TEST_ASSERT (table->Load ("defs/b.txt", &b, &size) == KP_FILE_OK);
	TEST_ASSERT (table->Load ("defs/c.txt", &c, &size) == KP_FILE_OK);
	table->Free (b);
	table->Free (b);		// no longer held: nothing
	table->Free (NULL);
	table->Free (&other);	// never held: nothing
	SV_GameFileRelease ();	// a and c, which the library did not give back
	table->Free (a);		// after the release: nothing
	SV_GameFileRelease ();	// nothing held
	// a second free of b, a free of &other or of a after the release would have ended the program, or failed the
	// sanitizers' run; the service still works
	TEST_CHECK (table->Load ("defs/a.txt", &a, &size) == KP_FILE_OK && size == 4);
	table->Free (a);
}

// ---- Source ----

static void test_source_fit (void)
{
	static const char	sixty_four[] = "install:01234567890123456789012345678901234567890123456/pak0.pak";
	char	name[80];
	size_t	len = strlen ("install:main/pak0.pak");

	Start ();
	memset (name, 'x', sizeof(name));
	TEST_CHECK (table->Source ("defs/a.txt", name, (uint32_t)len + 1) == KP_FILE_OK);
	TEST_CHECK (!strcmp (name, "install:main/pak0.pak") && name[len + 1] == 'x');
	memset (name, 'x', sizeof(name));
	TEST_CHECK (table->Source ("defs/a.txt", name, (uint32_t)len) == KP_FILE_NO_FIT);
	TEST_CHECK (name[0] == 0 && name[1] == 'x');
	memset (name, 'x', sizeof(name));
	TEST_CHECK (table->Source ("defs/a.txt", name, 1) == KP_FILE_NO_FIT && name[0] == 0 && name[1] == 'x');
	memset (name, 'x', sizeof(name));
	TEST_CHECK (table->Source ("defs/a.txt", name, 0) == KP_FILE_NO_FIT && name[0] == 'x');

	TEST_ASSERT (strlen (sixty_four) == KP_FILE_SOURCE_MAX + 1);
	source_name = sixty_four;
	TEST_CHECK (table->Source ("defs/a.txt", name, sizeof(name)) == KP_FILE_NO_FIT && name[0] == 0);
	source_name = sixty_four + 1;	// 63 characters
	TEST_CHECK (table->Source ("defs/a.txt", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, sixty_four + 1));
}

static void test_source_failures (void)
{
	char	name[64];

	Start ();
	source_status = FS_TRY_NOT_FOUND;
	memset (name, 'x', sizeof(name));
	TEST_CHECK (table->Source ("defs/none.txt", name, sizeof(name)) == KP_FILE_NOT_FOUND && name[0] == 0);
	source_status = FS_TRY_BAD_NAME;
	memset (name, 'x', sizeof(name));
	TEST_CHECK (table->Source ("../a.txt", name, sizeof(name)) == KP_FILE_INVALID && name[0] == 0);
	source_status = FS_TRY_OK;
	memset (name, 'x', sizeof(name));
	TEST_CHECK (table->Source (NULL, name, sizeof(name)) == KP_FILE_INVALID && name[0] == 0);
	TEST_CHECK (table->Source ("defs/a.txt", NULL, sizeof(name)) == KP_FILE_INVALID);
}

TEST_LIST = {
	{ "load_statuses", test_load_statuses },
	{ "load_null", test_load_null },
	{ "load_empty", test_load_empty },
	{ "free_and_release", test_free_and_release },
	{ "source_fit", test_source_fit },
	{ "source_failures", test_source_failures },
	{ NULL, NULL }
};
