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
// kp_ext.h: the extension interface between a Kingpin server and a game module (KP-RFC 0002).
//
// A module that wants extensions exports GetGameExtensionBase next to GetGameAPI. The server calls it, after GetGameAPI
// and before the module's Init, with its base table; the module returns its own. The module looks extensions up by
// name through the server's GetExtension, for as long as the module is loaded. Nothing here changes the game
// interface of Kingpin 1.21 (game.h): a module that does not export GetGameExtensionBase is called exactly as before.
//
// The file is written to be copied into a module's sources unchanged. It needs only <stddef.h> and <stdint.h>.

#ifndef KP_EXT_H
#define KP_EXT_H

#include <stddef.h>
#include <stdint.h>

// the calling convention of GetGameAPI on the same platform
#ifdef _WIN32
#define KP_EXT_CALL __cdecl
#else
#define KP_EXT_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

// the name of the entry point a module exports; its type is kp_get_game_extension_base_t
#define KP_GET_GAME_EXTENSION_BASE_NAME "GetGameExtensionBase"

// spec_version of both base tables: always 1 (versions live in extension names)
#define KP_EXT_SPEC_VERSION 1

// an extension name is 4 to 63 bytes and a terminating NUL: the server reads no more than KP_EXT_NAME_BYTES of one
#define KP_EXT_NAME_BYTES 64

// the server's table: the module may use GetExtension from the time it receives the table until the server begins to
// call the module's Shutdown
typedef struct kp_engine_base_s {
	uint32_t	struct_size;	// of this table as the server built it; a larger table is valid
	uint32_t	spec_version;	// KP_EXT_SPEC_VERSION
	// the table registered under the name, or NULL; the same pointer for the same name while the module is loaded
	const void	*(KP_EXT_CALL *GetExtension) (const char *name);
} kp_engine_base_t;

// the module's table
typedef struct kp_game_base_s {
	uint32_t	struct_size;	// of this table as the module built it; a larger table is valid
	uint32_t	spec_version;	// KP_EXT_SPEC_VERSION
} kp_game_base_t;

// the entry point: returns the module's table, or NULL to decline (the module then gets no extensions)
typedef const kp_game_base_t *(KP_EXT_CALL *kp_get_game_extension_base_t) (const kp_engine_base_t *engine);

// the layout on each supported platform: 32-bit pointers on x86, 64-bit on x86-64
#ifdef __cplusplus
#define KP_EXT_ASSERT(cond, text) static_assert (cond, text)
#else
#define KP_EXT_ASSERT(cond, text) _Static_assert (cond, text)
#endif
KP_EXT_ASSERT (sizeof (kp_engine_base_t) == (sizeof (void *) == 4 ? 12 : 16), "kp_engine_base_t layout");
KP_EXT_ASSERT (offsetof (kp_engine_base_t, struct_size) == 0, "kp_engine_base_t layout");
KP_EXT_ASSERT (offsetof (kp_engine_base_t, spec_version) == 4, "kp_engine_base_t layout");
KP_EXT_ASSERT (offsetof (kp_engine_base_t, GetExtension) == 8, "kp_engine_base_t layout");
KP_EXT_ASSERT (sizeof (kp_game_base_t) == 8, "kp_game_base_t layout");
KP_EXT_ASSERT (offsetof (kp_game_base_t, struct_size) == 0, "kp_game_base_t layout");
KP_EXT_ASSERT (offsetof (kp_game_base_t, spec_version) == 4, "kp_game_base_t layout");

#ifdef __cplusplus
}
#endif

#endif
