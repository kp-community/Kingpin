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
fs_store.c: the store of the files a client fetches over KPNP, and the tie of a level's listed paths to its content (see
qcommon.h). The store holds nothing yet, and no path is tied.
*/
#include "qcommon.h"

qboolean FS_FileHash (const char *name, int *length, fs_hash_t *hash)
{
	return false;
}

qboolean FS_StoreHas (const fs_hash_t *hash, int length)
{
	return false;
}

FILE *FS_StorePartOpen (const fs_hash_t *hash, int *held)
{
	*held = 0;
	return NULL;
}

qboolean FS_StorePartRead (const fs_hash_t *hash, int offset, byte *buf, int len)
{
	return false;
}

void FS_StorePartDrop (const fs_hash_t *hash)
{
}

qboolean FS_StoreCommit (const fs_hash_t *hash, int length)
{
	return false;
}

void FS_StoreRemove (const fs_hash_t *hash)
{
}

void FS_TieLevel (const fs_tie_t *ties, int count)
{
}

void FS_UntieLevel (void)
{
}

qboolean FS_FileTied (const char *name)
{
	return false;
}

qboolean FS_TieFind (const char *name, char *path, int size)
{
	return false;
}
