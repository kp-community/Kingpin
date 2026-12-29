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
// kp_object_bounds.h: the frame count of the object bounds, the extension "KP_DRAFT_OBJECT_BOUNDS_1" (KP-RFC 0002),
// provided by the server.
//
// gi.GetObjectBounds (game.h) loads an MDX file's boxes for a model's parts: for each of the file's first eight
// sub-objects it puts one block of boxes (dmdxbbox_t, one per frame of the model) in the game's bounds array, at the
// index *GetNumObjectBounds, and sets the part's object_bounds[i] to that index plus one (0 for no block). The import
// does not say how many boxes a block holds. This extension does.
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Maturity: draft (the contract can still change; a change takes a new draft number).
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_OBJECT_BOUNDS_DRAFT1). NULL (a Kingpin 1.21
// server, a server without the extension, a game host that does not carry it): the library reads the frame count from
// the MDX file's header itself, or does not test a frame against it. The table pointer is valid until the server begins
// to call the library's Shutdown.
//
// FrameCount (slot): the number of boxes in the block gi.GetObjectBounds put at the game's bounds array index slot - 1
// during the current map, where slot is a value the import set in a part's object_bounds. 0 for slot 0 (no block), for
// a slot outside 1 to 2048, and for a slot the import has not filled since the map began. A block of a file with no
// frames gives 0 as well: it holds no box. Every sub-object of one MDX file has the same count, so the blocks of one
// part give the same answer. When the import fills a slot again (after gi.ClearObjectBoundsCached and a reset of the
// game's index), the answer is the new block's. A slot value kept from an earlier map, or from a saved game, is not
// covered: after a load, call gi.GetObjectBounds again (with the part's objectbounds_filename) and ask for the slots it
// gives. Call it on the main thread, from within a call the server made into the library between its Init and its
// Shutdown, never from SetGameExtensions. It does not fail in any other way: it never long-jumps, calls the error
// routine or ends the process.
//
// The extension has no callbacks and depends on nothing beyond KP-RFC 0002. It changes nothing a client or another
// module can observe. Its conformance test is the headless host's server scenario object_bounds (tests/server).
//
// A game host can carry the extension: the call takes and returns an integer and hands the module no pointer. The host
// answers it from the process that ran gi.GetObjectBounds for the module (by forwarding the call to the server, or from
// its own record if it fills the blocks itself); a host that does neither gives NULL for the name.

#ifndef KP_OBJECT_BOUNDS_H
#define KP_OBJECT_BOUNDS_H

#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_OBJECT_BOUNDS_DRAFT1	"KP_DRAFT_OBJECT_BOUNDS_1"	// the name for GetExtension

// the table GetExtension (KP_OBJECT_BOUNDS_DRAFT1) returns
typedef struct kp_object_bounds_draft1_s
{
	int32_t		(KP_EXT_CALL *FrameCount) (int32_t slot);
} kp_object_bounds_draft1_t;

// the layout: one function pointer, 4 bytes on 32-bit platforms and 8 on 64-bit ones (checked by C11 and C++11)
#if defined (__cplusplus) || (defined (__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#include <assert.h>
#include <stddef.h>
static_assert (sizeof (kp_object_bounds_draft1_t) == sizeof (void *), "kp_object_bounds_draft1_t size");
static_assert (offsetof (kp_object_bounds_draft1_t, FrameCount) == 0, "kp_object_bounds_draft1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
