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
// A module that wants extensions exports SetGameExtensions next to GetGameAPI and looks extensions up by name through
// the GetExtension it is given. Nothing here changes the game interface of Kingpin 1.21 (game.h): a module that does
// not export SetGameExtensions is called exactly as before.
//
// The file is written to be copied into a module's sources unchanged. It needs no other header.

#ifndef KP_EXT_H
#define KP_EXT_H

// the calling convention of GetGameAPI on the same platform
#ifdef _WIN32
#define KP_EXT_CALL __cdecl
#else
#define KP_EXT_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

// the name of the entry point a module exports; its type is kp_set_game_extensions_t
#define KP_SET_GAME_EXTENSIONS_NAME "SetGameExtensions"

// an extension name is at most 63 bytes and a terminating NUL: the server reads no more than KP_EXT_NAME_BYTES of one
#define KP_EXT_NAME_BYTES 64

// the server's lookup: the table registered under the name, or NULL; the same pointer for the same name from the call
// of SetGameExtensions until the server begins to call the module's Shutdown, after which the module must not call it
typedef const void *(KP_EXT_CALL *kp_get_extension_t) (const char *name);

// the entry point: called once for each load, after GetGameAPI and before Init; it must not call any import of the game
// interface (game.h), the error import included (KP-RFC 0002, Section 6)
typedef void (KP_EXT_CALL *kp_set_game_extensions_t) (kp_get_extension_t GetExtension);

#ifdef __cplusplus
}
#endif

#endif
