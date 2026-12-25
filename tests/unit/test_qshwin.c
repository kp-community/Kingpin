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
// unit tests of the Windows platform layer both binaries compile (win32/q_shwin.c: the clock, folders, the case of a
// path, the home folder) and of the renderer's own hunk (ref_gl/q_shwin.c). The program has no fakes: the two services
// the files call are the ones below. The expected values are written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   Sys_Milliseconds  never decreases                1000 calls in a row                     ms_never_decreases
//                     counts milliseconds            a 100 ms sleep: 50 to 9999 more         ms_counts_milliseconds
//                     curtime is the last result     the global and the return value         ms_curtime
//                     the first call keeps 16 bits   the clock's low 16 bits, below 65536    ms_first_value
//   Sys_Mkdir         a new folder; one that exists  no error either time                    mkdir_new_and_existing
//   Sys_FileExists    a file; missing                true; false                             rename_never_replaces
//   Sys_FileIsRegular a file; the device NUL, opened true; false                             file_is_regular
//   Sys_Rename        to a free name                 renamed, from gone                      rename_never_replaces
//                     to a file that exists          fails, both files as they were          rename_never_replaces
//   Sys_CasePath      Windows matches case itself    true, the path as it was                case_path_unchanged
//   Sys_HomeDir       no home folder                 ""                                      home_dir_empty
//   Hunk_Alloc        a first block of size 0        the base, no error                      hunk_empty_first_block
//                     sizes 1, 31, 32, 33            rounded up to 32, contiguous            hunk_rounding
//                     memory                         zero and writable                       hunk_zeroed_writable
//                     the whole reservation (4000)   accepted; 1 more: "Hunk_Alloc overflow" hunk_total_and_overflow
//                     sizes -1, -31, INT_MAX,        refused, hunk unchanged: the error, or NULL after
//                     INT_MAX - 30                   Hunk_TryBegin                           hunk_bad_sizes
//   Hunk_End          the bytes used                 the sum of the rounded sizes            hunk_end_used
//   Hunk_Free         NULL; a hunk that was used     nothing; its address space given back   hunk_free_and_again
//   Hunk_Begin        again after that               the first block at the new base         hunk_free_and_again
//                     VirtualAlloc reserve or commit fails: not run, it needs a failing allocator
#include <limits.h>
#include <setjmp.h>
#include <stdarg.h>
#include <direct.h>
#include <io.h>
#include <windows.h>

#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../qcommon/qcommon.h"

static jmp_buf	error_jump;
static int		error_armed;
static char		error_text[256];

void Sys_Error (char *fmt, ...)
{
	va_list		ap;

	va_start (ap, fmt);
	vsnprintf (error_text, sizeof(error_text), fmt, ap);
	va_end (ap);
	if (error_armed)
		longjmp (error_jump, 1);
	abort ();
}

void Com_Printf (char *fmt, ...)
{
	(void)fmt;
}

// run one allocation that must end in Sys_Error: the text, or "" when it did not
static const char *alloc_error (int size)
{
	error_text[0] = 0;
	error_armed = 1;
	if (!setjmp (error_jump))
		Hunk_Alloc (size);
	error_armed = 0;
	return error_text;
}

static void test_ms_never_decreases (void)
{
	int		i, last = Sys_Milliseconds ();

	for (i = 0; i < 1000; i++)
	{
		int now = Sys_Milliseconds ();

		TEST_CHECK (now >= last);
		last = now;
	}
}

// a sleep of 100 ms moves the clock by about as much: not seconds, not microseconds, not a clock that stands still
static void test_ms_counts_milliseconds (void)
{
	int		before = Sys_Milliseconds ();

	Sleep (100);
	TEST_CHECK (Sys_Milliseconds () - before >= 50);
	TEST_CHECK (Sys_Milliseconds () - before < 10000);
}

static void test_ms_curtime (void)
{
	int		ms = Sys_Milliseconds ();

	TEST_CHECK (curtime == ms);
}

// the first call keeps the low 16 bits of timeGetTime: the value is that clock's, read between before and after, less
// its upper bits
static void test_ms_first_value (void)
{
	DWORD	before = timeGetTime ();
	int		first = Sys_Milliseconds ();
	DWORD	after = timeGetTime ();

	TEST_CHECK ((((DWORD)first - before) & 0xffff) <= ((after - before) & 0xffff));
	TEST_CHECK ((DWORD)first < 65536 + (after - before));
}

static void test_mkdir_new_and_existing (void)
{
	char	path[260];

	snprintf (path, sizeof(path), "%s/kp_unit_qshwin_%d", getenv ("TEMP") ? getenv ("TEMP") : ".",
		(int)GetCurrentProcessId ());
	Sys_Mkdir (path);
	TEST_CHECK (_access (path, 0) == 0);
	Sys_Mkdir (path);
	TEST_CHECK (_access (path, 0) == 0);
	_rmdir (path);
}

// path's first byte, or -1 when it cannot be read
static int first_byte (const char *path)
{
	FILE	*f = fopen (path, "rb");
	int		c;

	if (!f)
		return -1;
	c = fgetc (f);
	fclose (f);
	return c;
}

static void write_byte (const char *path, int c)
{
	FILE	*f = fopen (path, "wb");

	TEST_CHECK (f != NULL);
	if (!f)
		return;
	fputc (c, f);
	fclose (f);
}

static void test_rename_never_replaces (void)
{
	char	dir[260], from[300], to[300], free_name[300];

	snprintf (dir, sizeof(dir), "%s/kp_unit_qshwin_rn_%d", getenv ("TEMP") ? getenv ("TEMP") : ".",
		(int)GetCurrentProcessId ());
	Sys_Mkdir (dir);
	snprintf (from, sizeof(from), "%s/new.tmp", dir);
	snprintf (to, sizeof(to), "%s/map.bsp", dir);
	snprintf (free_name, sizeof(free_name), "%s/other.bsp", dir);
	write_byte (from, 'n');
	write_byte (to, 'o');
	TEST_CHECK (Sys_Rename (from, to) != 0);
	TEST_CHECK (first_byte (to) == 'o' && first_byte (from) == 'n');
	TEST_CHECK (Sys_Rename (from, free_name) == 0);
	TEST_CHECK (first_byte (free_name) == 'n' && !Sys_FileExists (from));
	remove (to);
	remove (free_name);
	_rmdir (dir);
}

static void test_file_is_regular (void)
{
	char	path[300];
	FILE	*f;

	snprintf (path, sizeof(path), "%s/kp_unit_qshwin_reg_%d.tmp", getenv ("TEMP") ? getenv ("TEMP") : ".",
		(int)GetCurrentProcessId ());
	write_byte (path, 'r');
	f = fopen (path, "rb");
	TEST_CHECK (f != NULL);
	if (f)
	{
		TEST_CHECK (Sys_FileIsRegular (f));
		fclose (f);
	}
	remove (path);
	f = fopen ("NUL", "rb");		// a device opens as a file does
	TEST_CHECK (f != NULL);
	if (f)
	{
		TEST_CHECK (!Sys_FileIsRegular (f));
		fclose (f);
	}
}

static void test_case_path_unchanged (void)
{
	char	path[] = "Maps/Some_Map.BSP";

	TEST_CHECK (Sys_CasePath (path, 0));
	TEST_CHECK (strcmp (path, "Maps/Some_Map.BSP") == 0);
}

static void test_home_dir_empty (void)
{
	TEST_CHECK (strcmp (Sys_HomeDir (), "") == 0);
}

static void test_hunk_empty_first_block (void)
{
	byte	*base = Hunk_Begin (1 << 20);

	TEST_CHECK (Hunk_Alloc (0) == base);
	TEST_CHECK (Hunk_End () == 0);
	Hunk_Free (base);
}

static void test_hunk_rounding (void)
{
	byte	*base = Hunk_Begin (1 << 20);
	int		sizes[] = { 1, 31, 32, 33 }, want[] = { 32, 32, 32, 64 };
	int		i, at = 0;

	for (i = 0; i < 4; i++)
	{
		TEST_CHECK (Hunk_Alloc (sizes[i]) == base + at);
		at += want[i];
	}
	TEST_CHECK (Hunk_End () == at);
	Hunk_Free (base);
}

static void test_hunk_zeroed_writable (void)
{
	byte	*base = Hunk_Begin (1 << 20);
	byte	*block = Hunk_Alloc (5000);
	int		i, nonzero = 0;

	for (i = 0; i < 5000; i++)
		nonzero += block[i] != 0;
	TEST_CHECK (nonzero == 0);
	memset (block, 0xab, 5000);
	TEST_CHECK (block[4999] == 0xab);
	Hunk_End ();
	Hunk_Free (base);
}

static void test_hunk_total_and_overflow (void)
{
	byte	*base = Hunk_Begin (4000);		// less than its page, so the block that overflows is still committed

	TEST_CHECK (alloc_error (4000)[0] == 0);
	TEST_CHECK (strcmp (alloc_error (1), "Hunk_Alloc overflow") == 0);
	Hunk_Free (base);
}

// sizes that cannot be rounded to 32 or are negative: the error (NULL in a hunk begun by Hunk_TryBegin), and the hunk is as it was
static void test_hunk_bad_sizes (void)
{
	static const int	sizes[] = { -1, -31, INT_MAX, INT_MAX - 30 };
	byte				*base = Hunk_Begin (4000);
	int					i;

	TEST_CHECK (Hunk_Alloc (64) == base);
	for (i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])); i++)
	{
		TEST_CHECK (strcmp (alloc_error (sizes[i]), "Hunk_Alloc overflow") == 0);
		TEST_MSG ("size %i", sizes[i]);
		TEST_CHECK (Hunk_End () == 64);
	}
	TEST_CHECK (Hunk_Alloc (32) == base + 64);
	Hunk_Free (base);

	base = Hunk_TryBegin (4000);
	TEST_ASSERT (base != NULL);
	TEST_CHECK (Hunk_Alloc (64) == base);
	for (i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])); i++)
	{
		TEST_CHECK (Hunk_Alloc (sizes[i]) == NULL);
		TEST_MSG ("size %i", sizes[i]);
		TEST_CHECK (Hunk_End () == 64);
	}
	TEST_CHECK (Hunk_Alloc (32) == base + 64);
	Hunk_Free (base);
}

static void test_hunk_end_used (void)
{
	byte	*base = Hunk_Begin (1 << 20);

	Hunk_Alloc (100);
	Hunk_Alloc (1);
	TEST_CHECK (Hunk_End () == 128 + 32);
	Hunk_Free (base);
}

static void test_hunk_free_and_again (void)
{
	byte						*first = Hunk_Begin (1 << 16);
	byte						*second;
	MEMORY_BASIC_INFORMATION	info;

	Hunk_Alloc (64);
	Hunk_End ();
	Hunk_Free (NULL);
	Hunk_Free (first);
	TEST_CHECK (VirtualQuery (first, &info, sizeof(info)) == sizeof(info) && info.State == MEM_FREE);
	second = Hunk_Begin (1 << 16);
	TEST_CHECK (second != NULL && Hunk_Alloc (32) == second);
	Hunk_Free (second);
}

TEST_LIST = {
	{ "ms_never_decreases", test_ms_never_decreases },
	{ "ms_counts_milliseconds", test_ms_counts_milliseconds },
	{ "ms_curtime", test_ms_curtime },
	{ "ms_first_value", test_ms_first_value },
	{ "mkdir_new_and_existing", test_mkdir_new_and_existing },
	{ "rename_never_replaces", test_rename_never_replaces },
	{ "file_is_regular", test_file_is_regular },
	{ "case_path_unchanged", test_case_path_unchanged },
	{ "home_dir_empty", test_home_dir_empty },
	{ "hunk_empty_first_block", test_hunk_empty_first_block },
	{ "hunk_rounding", test_hunk_rounding },
	{ "hunk_zeroed_writable", test_hunk_zeroed_writable },
	{ "hunk_total_and_overflow", test_hunk_total_and_overflow },
	{ "hunk_bad_sizes", test_hunk_bad_sizes },
	{ "hunk_end_used", test_hunk_end_used },
	{ "hunk_free_and_again", test_hunk_free_and_again },
	{ NULL, NULL }
};
