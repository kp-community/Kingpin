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
// the file service extension of the server (server/sv_file.c) over a search path made up here: the checks of its
// conformance probe that do not need the real file system, which tests/server/fileprobe.py runs through a
// game library. sv_file.c and sv_ext.c are linked as the engine builds them; the engine's file functions are stubs
// that answer from the table below.
#include "../../server/server.h"
#include "../../game/kp_file.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "../../game/kp_ext.h"

static int		failures;

typedef struct
{
	const char	*name;
	const char	*text;		// the contents (NULL: a file of size bytes of 'x')
	long		size;		// the length the search reports; with text, the contents are shorter when text says so
	int			status;		// FS_MODULE_OK, ...
	const char	*source;
} entry_t;

#define	MAX	67108864L

static const entry_t	entries[] = {
	{"kp_probe/in_pak.txt", "from the pak file", 17, FS_MODULE_OK, "install:main/pak0.pak"},
	{"kp_probe/loose.txt", "loose", 5, FS_MODULE_OK, "install:main/-"},
	{"kp_probe/empty.txt", "", 0, FS_MODULE_OK, "install:main/-"},
	{"kp_probe/max.bin", NULL, MAX, FS_MODULE_OK, "install:main/-"},
	{"kp_probe/big.bin", "never read", MAX + 1, FS_MODULE_OK, "install:main/-"},
	{"kp_probe/huge.bin", "never read", -1, FS_MODULE_TOO_LARGE, "install:main/-"},
	{"kp_probe/short.txt", "abc", 10, FS_MODULE_OK, "install:main/-"},
	{"kp_probe/broken.pak", "", 0, FS_MODULE_IO_ERROR, "install:main/pak1.pak"},
	{"kp_probe/home.txt", "home", 4, FS_MODULE_OK, "home:mymod/-"},
	{"kp_probe/homepak.txt", "homepak", 7, FS_MODULE_OK, "home:mymod/pak1.pak"},
	{"kp_probe/cd.txt", "cd", 2, FS_MODULE_OK, "cd:main/pak0.pak"},
	{"link/file.txt", "linked", 6, FS_MODULE_OK, "link:-/-"},
	{"kp_probe/long46.txt", "x", 1, FS_MODULE_OK, "install:0123456789012345678901234567890123456789012345/pak0.pak"},
	{"kp_probe/long47.txt", "x", 1, FS_MODULE_OK, "install:01234567890123456789012345678901234567890123456/pak0.pak"},
	{"kp_probe/odd.txt", "x", 1, FS_MODULE_OK, "install:caf\xe9/-"},
};

static const entry_t *Find (const char *path)
{
	size_t	i;

	for (i = 0; i < sizeof(entries) / sizeof(entries[0]); i++)
		if (!strcasecmp (entries[i].name, path))
			return &entries[i];
	return NULL;
}

static int	reads;		// the files FS_ModuleOpen gave out

int FS_ModuleOpen (const char *path, FILE **file, int *len)
{
	const entry_t	*e = Find (path);
	FILE			*f;

	*file = NULL;
	*len = 0;
	if (!e)
		return FS_MODULE_NOT_FOUND;
	if (e->status != FS_MODULE_OK)
		return e->status;
	f = tmpfile ();
	if (e->text)
		fwrite (e->text, 1, strlen (e->text), f);
	else
	{
		fseek (f, e->size - 1, SEEK_SET);
		fputc ('x', f);
	}
	rewind (f);
	reads++;
	*file = f;
	*len = (int)e->size;
	return FS_MODULE_OK;
}

qboolean FS_ModuleSource (const char *path, char *source)
{
	const entry_t	*e = Find (path);

	if (!e)
		return false;
	snprintf (source, FS_MODULE_SOURCE_BYTES, "%s", e->source);
	return true;
}

// the Windows device names, and CONIN$ and CONOUT$ as the engine's check has them
qboolean FS_ReservedDeviceName (const char *name)
{
	static const char *const devices[] = {"con", "prn", "aux", "nul", "com1", "com9", "lpt1", "lpt9", "conin$", "conout$"};
	size_t	len = strcspn (name, "."), i;

	while (len && name[len - 1] == ' ')
		len--;
	for (i = 0; i < sizeof(devices) / sizeof(devices[0]); i++)
		if (len == strlen (devices[i]) && !strncasecmp (name, devices[i], len))
			return true;
	return false;
}

void Com_Printf (char *fmt, ...) { (void) fmt; }
void Com_DPrintf (char *fmt, ...) { (void) fmt; }
void Com_Error (int code, char *fmt, ...) { (void) code; fprintf (stderr, "Com_Error: %s\n", fmt); exit (2); }
void Com_sprintf (char *dest, int size, char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (dest, size, fmt, ap);
	va_end (ap);
}

// a module that only takes the server's table (KP-RFC 0001)
static const kp_engine_base_t	*engine;
static const kp_game_base_t		module_base = { sizeof(kp_game_base_t), KP_EXT_SPEC_VERSION };

static const kp_game_base_t *KP_EXT_CALL GetGameExtensions (const kp_engine_base_t *e)
{
	engine = e;
	return &module_base;
}

void *Sys_GetGameProc (const char *name)
{
	return !strcmp (name, KP_GET_GAME_EXTENSIONS_NAME) ? (void *)GetGameExtensions : NULL;
}

static void Check (int ok, const char *what)
{
	if (!ok)
	{
		printf ("FAIL: %s\n", what);
		failures++;
	}
}

static const kp_file_draft1_t *file;

static int Buffers (void)
{
	return SV_FileServiceOutstanding ();
}

// Load of a path that must fail with status: data NULL and size 0 afterwards (probe checks 5 and 6)
static void LoadFails (const char *path, int32_t status, const char *what)
{
	void		*data = (void *)1;
	uint32_t	size = 99;

	Check (file->Load (path, &data, &size) == status, what);
	Check (data == NULL && size == 0, what);
}

static void TestLoad (void)
{
	void		*data;
	uint32_t	size;
	const char	*refused[] = {"../maps/x.bsp", "/etc/passwd", "c:/x", "a\\b", "defs//x.txt", "defs/x.txt/", "nul.txt", "",
		"a/../b", "a..b", "x.", "dir/x ", "COM1", "dir/lpt9.txt", "con", "Aux.dat", "nul .txt", "a\tb", "caf\xe9", "conin$", "CONOUT$.txt",
		"123456789012345678901234567890123456789012345678901234567890123x"};
	size_t		i;
	int			before = Buffers ();

	// the bytes, then a zero byte; the same file by other letter case
	Check (file->Load ("kp_probe/in_pak.txt", &data, &size) == KP_FILE_OK, "a file of a pak file");
	Check (size == 17 && !memcmp (data, "from the pak file", 17) && ((char *)data)[17] == 0, "the bytes and the zero byte");
	file->Free (data);
	Check (file->Load ("KP_PROBE/Loose.TXT", &data, &size) == KP_FILE_OK && size == 5 && ((char *)data)[5] == 0, "another letter case");
	file->Free (data);
	Check (file->Load ("kp_probe/empty.txt", &data, &size) == KP_FILE_OK && size == 0 && data && ((char *)data)[0] == 0,
		"an empty file gives a buffer with the zero byte");
	file->Free (data);
	Check (file->Load ("link/file.txt", &data, &size) == KP_FILE_OK && size == 6, "a file read through a link");
	file->Free (data);

	// 64 MiB exactly is read, a byte more is refused before any read
	Check (file->Load ("kp_probe/max.bin", &data, &size) == KP_FILE_OK && size == MAX && ((char *)data)[MAX - 1] == 'x'
		&& ((char *)data)[MAX] == 0, "a file of exactly 64 MiB");
	file->Free (data);
	reads = 0;
	LoadFails ("kp_probe/big.bin", KP_FILE_TOO_LARGE, "a file of 64 MiB and a byte");
	LoadFails ("kp_probe/huge.bin", KP_FILE_TOO_LARGE, "a file whose length does not fit an int");
	Check (reads == 1, "the file of 64 MiB and a byte was opened (the search refuses the other)");

	LoadFails ("kp_probe/nothing.txt", KP_FILE_NOT_FOUND, "a file that is not there");
	LoadFails ("kp_probe", KP_FILE_NOT_FOUND, "a folder");
	LoadFails ("kp_probe/broken.pak", KP_FILE_IO_ERROR, "a pak file that will not open");
	LoadFails ("kp_probe/short.txt", KP_FILE_IO_ERROR, "a file shorter than its length");
	Check (Buffers () == before, "a failed read leaves no buffer");

	for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
	{
		char	what[96];

		snprintf (what, sizeof(what), "refused: \"%.40s\"", refused[i]);
		LoadFails (refused[i], KP_FILE_REFUSED, what);
	}
	LoadFails (NULL, KP_FILE_REFUSED, "a NULL path");
	Check (file->Load ("kp_probe/loose.txt", NULL, &size) == KP_FILE_REFUSED, "a NULL data");
	Check (file->Load ("kp_probe/loose.txt", &data, NULL) == KP_FILE_REFUSED, "a NULL size");
	// the longest path is 63 bytes
	{
		char	path[80];

		memset (path, 'a', 63);
		path[63] = 0;
		Check (file->Load (path, &data, &size) == KP_FILE_NOT_FOUND, "a path of 63 bytes is acceptable");
		path[0] = 'a'; memset (path, 'a', 64); path[64] = 0;
		LoadFails (path, KP_FILE_REFUSED, "a path of 64 bytes");
	}
	file->Free (NULL);
}

static void TestSource (void)
{
	char		name[64];
	const char	*refused = "../maps/x.bsp";
	int			opened = reads;
	size_t		i;
	static const struct
	{
		const char	*path, *source;
	} named[] = {
		{"kp_probe/in_pak.txt", "install:main/pak0.pak"}, {"kp_probe/loose.txt", "install:main/-"},
		{"kp_probe/empty.txt", "install:main/-"}, {"kp_probe/big.bin", "install:main/-"},
		{"kp_probe/home.txt", "home:mymod/-"}, {"kp_probe/homepak.txt", "home:mymod/pak1.pak"},
		{"kp_probe/cd.txt", "cd:main/pak0.pak"}, {"link/file.txt", "link:-/-"},
		{"KP_Probe/IN_PAK.txt", "install:main/pak0.pak"}, {"kp_probe/long46.txt", "install:0123456789012345678901234567890123456789012345/pak0.pak"}
	};

	// the names; the size limit does not apply (big.bin)
	for (i = 0; i < sizeof(named) / sizeof(named[0]); i++)
	{
		char	what[96];

		memset (name, 0x55, sizeof(name));
		snprintf (what, sizeof(what), "the source of %s", named[i].path);
		Check (file->Source (named[i].path, name, sizeof(name)) == KP_FILE_OK && !strcmp (name, named[i].source), what);
		Check (strlen (named[i].source) <= KP_FILE_SOURCE_MAX, "a source name of at most 63 bytes");
	}
	Check (reads == opened, "Source opens no file");

	memset (name, 0x55, sizeof(name));
	Check (file->Source ("kp_probe/nothing.txt", name, sizeof(name)) == KP_FILE_NOT_FOUND && name[0] == 0 && name[1] == 0x55,
		"Source of a file that is not there: the first byte is 0, nothing else is written");
	Check (file->Source ("kp_probe", name, sizeof(name)) == KP_FILE_NOT_FOUND, "Source of a folder");
	memset (name, 0x55, sizeof(name));
	Check (file->Source (refused, name, sizeof(name)) == KP_FILE_REFUSED && name[0] == 0 && name[1] == 0x55, "Source of a refused path");
	Check (file->Source (NULL, name, sizeof(name)) == KP_FILE_REFUSED, "Source of a NULL path");
	Check (file->Source ("kp_probe/loose.txt", NULL, 64) == KP_FILE_REFUSED, "Source with a NULL name");
	Check (file->Source ("kp_probe/loose.txt", NULL, 0) == KP_FILE_REFUSED, "Source with a NULL name and no size");

	// a size of the name's length plus 1 fits, anything less is NO_FIT and nothing is cut; check 14
	{
		const char	*path = "kp_probe/in_pak.txt";
		size_t		len = strlen ("install:main/pak0.pak");
		uint32_t	sizes[] = {(uint32_t)len + 1, (uint32_t)len, 1, 0};

		for (i = 0; i < 4; i++)
		{
			int32_t	status;

			memset (name, 0x55, sizeof(name));
			status = file->Source (path, name, sizes[i]);
			Check (status == (i == 0 ? KP_FILE_OK : KP_FILE_NO_FIT), "the size against the name");
			if (i == 0)
				Check (!strcmp (name, "install:main/pak0.pak"), "the name at a size of its length plus 1");
			else if (sizes[i])
				Check (name[0] == 0, "a name that does not fit: the first byte is 0");
			else
				Check (name[0] == 0x55, "a size of 0 writes nothing");
			Check (name[sizes[i]] == (char)0x55, "the bytes beyond the size are unchanged");
		}
	}

	// a name of 64 bytes and a game directory with a byte outside the path characters have no source name
	memset (name, 0x55, sizeof(name));
	Check (file->Source ("kp_probe/long47.txt", name, sizeof(name)) == KP_FILE_NO_FIT && name[0] == 0, "a source name of 64 bytes");
	Check (file->Source ("kp_probe/odd.txt", name, sizeof(name)) == KP_FILE_NO_FIT, "a game directory with a byte above 0x7e");
	Check (file->Source ("kp_probe/broken.pak", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/pak1.pak"),
		"Source names a file in a pak file that will not open again: it is on the search path, as Load says");
}

static void TestLifetime (void)
{
	void		*data[3];
	uint32_t	size;
	int			i;

	// buffers still outstanding when the game ends are released by the server
	for (i = 0; i < 3; i++)
		Check (file->Load ("kp_probe/loose.txt", &data[i], &size) == KP_FILE_OK, "a buffer");
	Check (Buffers () == 3, "three buffers are outstanding");
	file->Free (data[1]);
	Check (Buffers () == 2, "Free takes one off");
	file->Free (data[1]);
	Check (Buffers () == 2, "a second Free of the same buffer does nothing");
	file->Free (NULL);
	Check (Buffers () == 2, "Free (NULL) does nothing");
	SV_FileServiceRelease ();
	Check (Buffers () == 0, "the server released the buffers when the game ended");
	SV_FileServiceRelease ();
	Check (Buffers () == 0, "releasing twice is harmless");
}

int main (void)
{
	SV_FileServiceInit ();
	SV_GameExtensionsInit ();
	file = engine ? (const kp_file_draft1_t *)engine->GetExtension (KP_FILE_EXTENSION) : NULL;
	Check (file && file->Load && file->Free && file->Source, "the table has three functions");
	if (!file)
		return 1;
	Check (engine->GetExtension (KP_FILE_EXTENSION) == file, "the same table for the same name");
	TestLoad ();
	TestSource ();
	TestLifetime ();
	if (failures)
	{
		printf ("%d checks failed\n", failures);
		return 1;
	}
	printf ("file service: ok\n");
	return 0;
}
