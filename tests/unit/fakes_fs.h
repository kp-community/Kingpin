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
// zone memory and the files of a unit test (fakes_fs.c): files the test adds, found by the search path and, if the test
// says so, loose in the game folder in play. Needs qcommon.h first.
#ifndef KP_UNIT_FAKES_FS_H
#define KP_UNIT_FAKES_FS_H

#define FAKE_MAX_FILES	8

extern int	fake_zone_blocks;		// Z_Malloc blocks not freed yet

void FakeFS_Reset (void);			// no files (the zone count is kept)
// a file of length bytes (copied) at path; gamefolder: also a loose file in the game folder in play
void FakeFS_Add (const char *path, const void *data, int length, qboolean gamefolder);

#endif
