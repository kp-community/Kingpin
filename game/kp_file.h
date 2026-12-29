/*
SPDX-License-Identifier: MIT

Copyright (C) 2026 The Community Kingpin contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/
// kp_file.h: a game library reads files the way the server does, the extension "KP_DRAFT_FILE_1" (KP-RFC 0002),
// provided by the server.
//
// The game interface of Kingpin 1.21 gives a library no read through the server's search path: a library that opens its
// data files itself finds the loose files in the folders it knows of, not the pak files, the home folder or the order the
// server reads in. Load reads a file as the server's own reads find it; Source says where that file is.
//
// The file is written to be copied into a game library's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Maturity: draft (the contract can still change; a change takes a new draft number).
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_FILE_DRAFT1). NULL (a Kingpin 1.21 server, a
// server without the extension, a game host that does not carry it): the library opens its loose files itself or uses
// built-in data. The table pointer is valid until the server begins to call the library's Shutdown.
//
// Names: a path below the game folders with '/' between folders ("defs/weapons.txt"), 1 to KP_FILE_PATH_MAX bytes, with
// no "..", ':' or backslash and no leading '/', compared without regard to case (but for the part a link maps, as the
// server's own reads compare it). Any other name, or a NULL argument, gives KP_FILE_INVALID, and nothing is looked for.
// The path, and Source's name buffer, are the library's: the server reads or writes them during the call only.
//
// Load (path, &data, &size): the whole file the server's own read finds for path at the call (its links first, then its
// game folders and pak files in the order it searches them, the asset sources of the engine's downstream modules
// included (KP-RFC 0001, Section 11); a folder is not a file, and the config files of a downloaded pak, or of an asset a
// server sent, are not found), in memory the server allocates, followed by one zero byte not
// counted in *size, so that text can be read as a C string. The buffer is the library's to read and write until it
// passes it to Free. It returns KP_FILE_OK, or KP_FILE_NOT_FOUND, KP_FILE_INVALID, KP_FILE_TOO_LARGE (2 GiB or more,
// or a length the system cannot tell, which the server's reads do not take), KP_FILE_NO_MEMORY or KP_FILE_IO_ERROR (the file is there and could not be read
// whole: a pak file that cannot be opened again, a short read, an asset source that cannot give it); on any status but
// KP_FILE_OK, *data is NULL and *size 0. It reads the file before it returns: call it at Init or when a map starts, not
// every frame.
//
// Free (data): gives back a buffer Load returned. NULL, and a pointer that is not a buffer the library still holds, do
// nothing.
//
// Source (path, name, size): writes to name, a buffer of size bytes, where the file Load would read for path is, as a
// short name "ROOT:FOLDER/CONTAINER": ROOT is install (the game's installation), home (the user's home folder, on Linux),
// cd (the cddir folder) or mount (a folder or pak file a downstream module of the engine added to the search); FOLDER
// is the game folder's name ("main", or the game setting's), for a mounted folder the last part of its path and for a
// mounted pak file the folder it is in; CONTAINER is the pak file's name, or "-" for a loose file. A file read through a
// link is "link:-/-", one a downstream module's asset source gives "module:-/-". Every file of one pak file has the same name. It returns KP_FILE_OK (the name and its zero byte
// written, nothing past size bytes), KP_FILE_NOT_FOUND, KP_FILE_INVALID, or KP_FILE_NO_FIT (the name with its zero byte
// needs more than size bytes, or is longer than KP_FILE_SOURCE_MAX: it is never cut); on any status but KP_FILE_OK,
// name[0] is 0 when size is not 0. It reads none of the file and gives the library no memory to free.
//
// A status the library does not know (a later draft may add one) is a failure. A buffer is valid until the server
// begins to call the library's Shutdown (KP-RFC 0002, Section 5); the library may give it back with Free before then,
// and does not read a buffer or call Load, Free or Source from Shutdown. The server releases every buffer not given back
// once Shutdown has returned, whatever ended the game. Call
// the three on the main thread, from within a call the server made into the library between its Init and its Shutdown,
// never from SetGameExtensions. They do not fail in any other way: they never long-jump, call the error routine or end
// the process. They change nothing in the server's files or search.
//
// The extension has no callbacks and depends on nothing beyond KP-RFC 0002. It changes nothing a client or another
// game library can observe. Its conformance test is the headless host's server scenario file_service (tests/server).
//
// A game host can carry the extension by forwarding the calls to the server and copying a file's bytes into a buffer
// of its own process, which its Free gives back; a host that does not gives NULL for the name.

#ifndef KP_FILE_H
#define KP_FILE_H

#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_FILE_DRAFT1	"KP_DRAFT_FILE_1"	// the name for GetExtension

// what Load and Source return
#define KP_FILE_OK			0
#define KP_FILE_NOT_FOUND	1
#define KP_FILE_INVALID		2
#define KP_FILE_TOO_LARGE	3
#define KP_FILE_NO_MEMORY	4
#define KP_FILE_IO_ERROR	5
#define KP_FILE_NO_FIT		6	// Source only

#define KP_FILE_PATH_MAX	63	// the longest path, not counting its zero byte
#define KP_FILE_SOURCE_MAX	63	// the longest name Source writes, not counting its zero byte: 64 bytes hold any

// the table GetExtension (KP_FILE_DRAFT1) returns
typedef struct kp_file_draft1_s
{
	int32_t		(KP_EXT_CALL *Load) (const char *path, void **data, uint32_t *size);
	void		(KP_EXT_CALL *Free) (void *data);
	int32_t		(KP_EXT_CALL *Source) (const char *path, char *name, uint32_t size);
} kp_file_draft1_t;

// the layout: three function pointers (checked by C11 and C++11)
#if defined (__cplusplus) || (defined (__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#include <assert.h>
#include <stddef.h>
static_assert (sizeof (kp_file_draft1_t) == 3 * sizeof (void *), "kp_file_draft1_t size");
static_assert (offsetof (kp_file_draft1_t, Load) == 0, "kp_file_draft1_t layout");
static_assert (offsetof (kp_file_draft1_t, Free) == sizeof (void *), "kp_file_draft1_t layout");
static_assert (offsetof (kp_file_draft1_t, Source) == 2 * sizeof (void *), "kp_file_draft1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
