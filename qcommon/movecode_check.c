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
// movecode_check.c: the check of a movement module's bytes and the path its file is stored under (movecode.h); no runtime
#include "qcommon.h"
#include "movecode.h"

qboolean Movecode_Check (const byte *data, int length, char *why, int whysize)
{
	snprintf (why, whysize, "movement modules are not built");
	return false;
}

void Movecode_StorePath (const byte hash[SHA256_BYTES], char *path, int size)
{
	char	hex[MOVECODE_STORE_ID * 2 + 1];
	int		i;

	for (i = 0 ; i < MOVECODE_STORE_ID ; i++)
		snprintf (hex + i * 2, sizeof(hex) - i * 2, "%02x", hash[i]);
	snprintf (path, size, "kpmove/%s.wasm", hex);
}
