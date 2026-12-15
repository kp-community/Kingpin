/*
SPDX-License-Identifier: MIT

Copyright (c) 2026 the Community Kingpin contributors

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
// kp_file.h: the file service extension of a Kingpin server (KP_DRAFT_FILE_1), for a game module that asks for it through
// the extension interface (kp_ext.h).
//
//     const kp_file_draft1_t *file = engine->GetExtension (KP_FILE_EXTENSION);
//
// Load reads a file by name from the server's search path, pak files included, into memory the server allocates, with
// one zero byte after it. Free gives that memory back. Source says which game directory and pak file supply a file,
// in a name that holds no path of the operating system. Call them from the server's main thread only, between the
// module's Init and Shutdown. The server releases a buffer the module did not free once Shutdown has returned.

#ifndef KP_FILE_H
#define KP_FILE_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

// the name to pass to GetExtension (a draft: the contract can still change)
#define KP_FILE_EXTENSION "KP_DRAFT_FILE_1"

// the status of Load and Source: anything but KP_FILE_OK is a failure, including a value a later draft adds
#define KP_FILE_OK			0
#define KP_FILE_NOT_FOUND	1	// no such file on the search path (a folder is no file)
#define KP_FILE_REFUSED		2	// the path breaks a rule, or an argument is NULL: the server did not look
#define KP_FILE_TOO_LARGE	3	// the file is larger than KP_FILE_MAX_SIZE: the server did not read it
#define KP_FILE_NO_MEMORY	4	// the server could not allocate the buffer
#define KP_FILE_IO_ERROR	5	// the file is there and could not be read
#define KP_FILE_NO_FIT		6	// Source only: the source name does not fit in size bytes, or has none

// the largest file Load returns, and the longest path and source name (not counting the zero byte)
#define KP_FILE_MAX_SIZE	67108864u
#define KP_FILE_PATH_MAX	63
#define KP_FILE_SOURCE_MAX	63

typedef struct kp_file_draft1_s {
	// reads the whole file: *data is the buffer (the file's bytes and a zero byte not counted in *size), *size its
	// length; on a failure NULL and 0
	int32_t	(KP_EXT_CALL *Load) (const char *path, void **data, uint32_t *size);
	// releases a buffer Load returned; NULL does nothing
	void	(KP_EXT_CALL *Free) (void *data);
	// writes "install:main/pak0.pak", "home:mymod/-", "link:-/-" and the like to name (size bytes); the longest name
	// is KP_FILE_SOURCE_MAX bytes, so 64 bytes always hold one
	int32_t	(KP_EXT_CALL *Source) (const char *path, char *name, uint32_t size);
} kp_file_draft1_t;

#ifdef __cplusplus
}
#endif

#endif
