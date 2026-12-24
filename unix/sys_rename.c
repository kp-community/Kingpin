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
 * sys_rename.c: the Linux side of win32/q_shwin.c's Sys_Rename. It is a file of its own because renameat2 needs
 * _GNU_SOURCE before the first system header, and q_shunix.c is also included by other files after theirs.
 */
#define _GNU_SOURCE		// renameat2
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include "../qcommon/qcommon.h"

/*
================
Sys_Rename

A file already at to is never replaced, as on Windows. The kernel's rename that refuses to replace is asked first; where
the system or the file system does not have it, a second name is made and the first removed; where the file system has
no second names either (FAT, exFAT, some network mounts), to is looked for and, when it is not there, the file renamed.
================
*/
int Sys_Rename (const char *from, const char *to)
{
	struct stat	st;

	if (renameat2 (AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) == 0)
		return 0;
	if (errno != ENOSYS && errno != EINVAL)
		return -1;
	if (link (from, to) == 0)
	{
		unlink (from);
		return 0;
	}
	if (errno != EPERM && errno != EOPNOTSUPP)
		return -1;
	if (lstat (to, &st) == 0 || errno != ENOENT)
		return -1;
	return rename (from, to);
}
