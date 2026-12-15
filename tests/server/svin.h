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
// svin.c: a scripted client's input file (tests/README.md, "The server scenarios"). Include it after qcommon.h.
#ifndef SVIN_H
#define SVIN_H

typedef enum
{
	SVIN_MOVE,		// a move command, sent in a datagram of its own; the next item waits its msec
	SVIN_CMD,		// a string command, sent with the next datagram
	SVIN_INFO,		// a new userinfo, sent with the next datagram
	SVIN_WAIT,		// nothing is sent for a time
	SVIN_OOB		// a connectionless datagram, sent at once; a query client's only kind besides wait
} svin_kind_t;

typedef struct
{
	svin_kind_t	kind;
	usercmd_t	cmd;
	int			wait;
	char		*text;
} svin_item_t;

typedef struct
{
	char		info[MAX_INFO_STRING];	// the userinfo the client connects with
	svin_item_t	*items;
	int			count;
	qboolean	query;					// a query client: oob and wait lines only, it never connects
} svin_t;

qboolean	SVIN_Read (const char *path, svin_t *in, char *error, int size);	// false: error says why
void		SVIN_Free (svin_t *in);

#endif
