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
// unit tests of the platform layer both binaries compile outside Windows (unix/q_shunix.c): the clock, folders, files,
// the case of a path and the home folder; and of the engine's rename (unix/sys_rename.c). The program has no fakes of
// the engine: the two services the files call besides the shared code are Com_Printf and Sys_Error, below. Of the
// system's calls, renameat2 and link are this program's own: they pass to the kernel unless a case makes them fail as a
// file system without them does. The renderer's own hunk (ref_gl/q_shunix.c) is compiled in too; only its sizes that
// are refused are tested here. The expected values are written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   Sys_Milliseconds  never decreases                1000 calls in a row                     ms_never_decreases
//                     counts milliseconds            a 100 ms sleep: 50 to 9999 more         ms_counts_milliseconds
//                     curtime is the last result     the global and the return value         ms_curtime
//                     the first call keeps 16 bits   the clock's low 16 bits, below 65536    ms_first_value
//   Sys_Mkdir         a new folder; one that exists  no error either time                    mkdir_new_and_existing
//   Sys_FileExists    a file; a folder; missing      true; true; false                       file_exists
//   Sys_FileIsRegular a file; a folder, opened       true; false                             file_is_regular
//   Sys_Rename        to a free name                 renamed, from gone                      rename_never_replaces
//                     to a file that exists          fails, both files as they were          rename_never_replaces
//                     no renameat2 flag (EINVAL)     the same, by a second name              rename_without_noreplace
//                     no renameat2 (ENOSYS), no      the same, by a look and rename          rename_without_links
//                     second names (EPERM, EOPNOTSUPP)
//   Sys_CasePath      the names on disk              "maps/some_map.bsp": "Maps/Some_Map.bsp" case_path_finds_names
//                     a missing file; missing folder false, the existing parts corrected     case_path_missing
//                     the first keep characters      kept as given                           case_path_keep
//                     a backslash; keep -1           '/'; the path as it is, only its existence
//                                                                                            case_path_backslash_and_minus_one
//   Sys_HomeDir       HOME set                       "$HOME/.kingpin"                        home_dir_from_home
//                     HOME not set                   ""                                      home_dir_no_home
//   Hunk_Alloc        sizes -1, -31, INT_MAX,        refused, hunk unchanged: "Hunk_Alloc overflow", or NULL
//                     INT_MAX - 30                   after Hunk_TryBegin                     hunk_bad_sizes
#define _GNU_SOURCE		// renameat2, syscall
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "acutest.h"
#include "../../qcommon/qcommon.h"

void Com_Printf (char *fmt, ...)
{
	(void)fmt;
}

static jmp_buf	error_jump;
static int		error_armed;
static char		error_text[256];

_Noreturn void Sys_Error (char *fmt, ...)
{
	va_list		ap;

	va_start (ap, fmt);
	vsnprintf (error_text, sizeof(error_text), fmt, ap);
	va_end (ap);
	if (error_armed)
		longjmp (error_jump, 1);
	abort ();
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

static char	tmp[PATH_MAX];

// the errors renameat2 and link fail with (0: they pass to the kernel), and how often each was called
static int	renameat2_error, link_error;
static int	renameat2_calls, link_calls;

int renameat2 (int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned int flags)
{
	renameat2_calls++;
	if (renameat2_error)
	{
		errno = renameat2_error;
		return -1;
	}
	return (int)syscall (SYS_renameat2, olddirfd, oldpath, newdirfd, newpath, flags);
}

int link (const char *oldpath, const char *newpath)
{
	link_calls++;
	if (link_error)
	{
		errno = link_error;
		return -1;
	}
	return linkat (AT_FDCWD, oldpath, AT_FDCWD, newpath, 0);
}

static void fail_renames (int renameat2_with, int link_with)
{
	renameat2_error = renameat2_with;
	link_error = link_with;
	renameat2_calls = link_calls = 0;
}

// a folder of the test's own with Maps/Some_Map.bsp in it; tmp is its name
static void make_tree (void)
{
	char	path[PATH_MAX + 32];
	FILE	*f;

	snprintf (tmp, sizeof(tmp), "/tmp/kp_unit_qshunix_XXXXXX");
	TEST_ASSERT (mkdtemp (tmp) != NULL);
	snprintf (path, sizeof(path), "%s/Maps", tmp);
	TEST_ASSERT (mkdir (path, 0700) == 0);
	snprintf (path, sizeof(path), "%s/Maps/Some_Map.bsp", tmp);
	f = fopen (path, "wb");
	TEST_ASSERT (f != NULL);
	fclose (f);
}

static void remove_tree (void)
{
	char	path[PATH_MAX + 32];

	snprintf (path, sizeof(path), "%s/Maps/Some_Map.bsp", tmp);
	unlink (path);
	snprintf (path, sizeof(path), "%s/Maps", tmp);
	rmdir (path);
	rmdir (tmp);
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
	struct timespec	nap = { 0, 100 * 1000000 };
	int				before = Sys_Milliseconds ();

	nanosleep (&nap, NULL);
	TEST_CHECK (Sys_Milliseconds () - before >= 50);
	TEST_CHECK (Sys_Milliseconds () - before < 10000);
}

static void test_ms_curtime (void)
{
	int		ms = Sys_Milliseconds ();

	TEST_CHECK (curtime == ms);
}

// the monotonic clock in milliseconds, kept to 32 bits
static unsigned monotonic_ms (void)
{
	struct timespec	ts;

	clock_gettime (CLOCK_MONOTONIC, &ts);
	return (unsigned)((unsigned long long)ts.tv_sec * 1000 + (unsigned long long)ts.tv_nsec / 1000000);
}

// the first call keeps the low 16 bits of the monotonic clock: the value is that clock's, read between before and
// after, less its upper bits
static void test_ms_first_value (void)
{
	unsigned	before = monotonic_ms ();
	int			first = Sys_Milliseconds ();
	unsigned	after = monotonic_ms ();

	TEST_CHECK ((((unsigned)first - before) & 0xffff) <= ((after - before) & 0xffff));
	TEST_CHECK ((unsigned)first < 65536 + (after - before));
}

static void test_mkdir_new_and_existing (void)
{
	char		path[PATH_MAX + 32];
	struct stat	st;

	make_tree ();
	snprintf (path, sizeof(path), "%s/new", tmp);
	Sys_Mkdir (path);
	TEST_CHECK (stat (path, &st) == 0 && S_ISDIR (st.st_mode));
	Sys_Mkdir (path);
	TEST_CHECK (stat (path, &st) == 0 && S_ISDIR (st.st_mode));
	rmdir (path);
	remove_tree ();
}

static void test_file_exists (void)
{
	char	path[PATH_MAX + 32];

	make_tree ();
	snprintf (path, sizeof(path), "%s/Maps/Some_Map.bsp", tmp);
	TEST_CHECK (Sys_FileExists (path));
	snprintf (path, sizeof(path), "%s/Maps", tmp);
	TEST_CHECK (Sys_FileExists (path));
	snprintf (path, sizeof(path), "%s/Maps/none.bsp", tmp);
	TEST_CHECK (!Sys_FileExists (path));
	remove_tree ();
}

static void test_file_is_regular (void)
{
	char	path[PATH_MAX + 32];
	FILE	*f;

	make_tree ();
	snprintf (path, sizeof(path), "%s/Maps/Some_Map.bsp", tmp);
	f = fopen (path, "rb");
	TEST_CHECK (f != NULL);
	if (f)
	{
		TEST_CHECK (Sys_FileIsRegular (f));
		fclose (f);
	}
	snprintf (path, sizeof(path), "%s/Maps", tmp);
	f = fopen (path, "rb");		// a folder opens for reading here
	TEST_CHECK (f != NULL);
	if (f)
	{
		TEST_CHECK (!Sys_FileIsRegular (f));
		fclose (f);
	}
	remove_tree ();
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

// Sys_Rename onto a file that exists fails and leaves both files; onto a free name it renames
static void check_rename (void)
{
	char	from[PATH_MAX + 32], to[PATH_MAX + 32], free_name[PATH_MAX + 32];

	make_tree ();
	snprintf (from, sizeof(from), "%s/Maps/new.tmp", tmp);
	snprintf (to, sizeof(to), "%s/Maps/Some_Map.bsp", tmp);
	snprintf (free_name, sizeof(free_name), "%s/Maps/other.bsp", tmp);
	write_byte (from, 'n');
	write_byte (to, 'o');
	TEST_CHECK (Sys_Rename (from, to) != 0);
	TEST_CHECK (first_byte (to) == 'o' && first_byte (from) == 'n');
	TEST_CHECK (Sys_Rename (from, free_name) == 0);
	TEST_CHECK (first_byte (free_name) == 'n' && !Sys_FileExists (from));
	unlink (free_name);
	remove_tree ();
}

static void test_rename_never_replaces (void)
{
	fail_renames (0, 0);
	check_rename ();
	TEST_CHECK (renameat2_calls == 2 && link_calls == 0);
}

static void test_rename_without_noreplace (void)
{
	fail_renames (EINVAL, 0);
	check_rename ();
	TEST_CHECK (renameat2_calls == 2 && link_calls == 2);
}

static void test_rename_without_links (void)
{
	fail_renames (ENOSYS, EPERM);
	check_rename ();
	TEST_CHECK (renameat2_calls == 2 && link_calls == 2);
	fail_renames (ENOSYS, EOPNOTSUPP);
	check_rename ();
	TEST_CHECK (renameat2_calls == 2 && link_calls == 2);
}

static void test_case_path_finds_names (void)
{
	char	path[PATH_MAX + 32], want[PATH_MAX + 32];

	make_tree ();
	snprintf (path, sizeof(path), "%s/maps/some_map.bsp", tmp);
	snprintf (want, sizeof(want), "%s/Maps/Some_Map.bsp", tmp);
	TEST_CHECK (Sys_CasePath (path, (int)strlen (tmp)));
	TEST_CHECK (strcmp (path, want) == 0);
	remove_tree ();
}

static void test_case_path_missing (void)
{
	char	path[PATH_MAX + 32], want[PATH_MAX + 32];

	make_tree ();
	snprintf (path, sizeof(path), "%s/maps/missing.bsp", tmp);
	snprintf (want, sizeof(want), "%s/Maps/missing.bsp", tmp);
	TEST_CHECK (!Sys_CasePath (path, (int)strlen (tmp)));
	TEST_CHECK (strcmp (path, want) == 0);
	snprintf (path, sizeof(path), "%s/nothing/x.bsp", tmp);
	TEST_CHECK (!Sys_CasePath (path, (int)strlen (tmp)));
	remove_tree ();
}

// the first keep characters are kept as given: with the folder inside them, in the wrong case, nothing is found there
static void test_case_path_keep (void)
{
	char	path[PATH_MAX + 32], want[PATH_MAX + 32];
	int		keep;

	make_tree ();
	snprintf (path, sizeof(path), "%s/maps/some_map.bsp", tmp);
	snprintf (want, sizeof(want), "%s", path);
	keep = (int)strlen (tmp) + (int)strlen ("/maps");
	TEST_CHECK (!Sys_CasePath (path, keep));
	TEST_CHECK (strcmp (path, want) == 0);
	remove_tree ();
}

static void test_case_path_backslash_and_minus_one (void)
{
	char	path[PATH_MAX + 32], want[PATH_MAX + 32];

	make_tree ();
	snprintf (path, sizeof(path), "%s\134Maps\134Some_Map.bsp", tmp);
	snprintf (want, sizeof(want), "%s/Maps/Some_Map.bsp", tmp);
	TEST_CHECK (Sys_CasePath (path, -1));
	TEST_CHECK (strcmp (path, want) == 0);
	snprintf (path, sizeof(path), "%s/maps/some_map.bsp", tmp);
	TEST_CHECK (!Sys_CasePath (path, -1));
	remove_tree ();
}

static void test_home_dir_from_home (void)
{
	setenv ("HOME", "/tmp/kp_home", 1);
	TEST_CHECK (strcmp (Sys_HomeDir (), "/tmp/kp_home/.kingpin") == 0);
}

static void test_home_dir_no_home (void)
{
	unsetenv ("HOME");
	TEST_CHECK (strcmp (Sys_HomeDir (), "") == 0);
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

TEST_LIST = {
	{ "ms_never_decreases", test_ms_never_decreases },
	{ "ms_counts_milliseconds", test_ms_counts_milliseconds },
	{ "ms_curtime", test_ms_curtime },
	{ "ms_first_value", test_ms_first_value },
	{ "mkdir_new_and_existing", test_mkdir_new_and_existing },
	{ "file_exists", test_file_exists },
	{ "file_is_regular", test_file_is_regular },
	{ "rename_never_replaces", test_rename_never_replaces },
	{ "rename_without_noreplace", test_rename_without_noreplace },
	{ "rename_without_links", test_rename_without_links },
	{ "case_path_finds_names", test_case_path_finds_names },
	{ "case_path_missing", test_case_path_missing },
	{ "case_path_keep", test_case_path_keep },
	{ "case_path_backslash_and_minus_one", test_case_path_backslash_and_minus_one },
	{ "home_dir_from_home", test_home_dir_from_home },
	{ "home_dir_no_home", test_home_dir_no_home },
	{ "hunk_bad_sizes", test_hunk_bad_sizes },
	{ NULL, NULL }
};
