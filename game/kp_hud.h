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
// kp_hud.h: elements a game puts on one player's screen, the extension "KP_DRAFT_HUD_1" (KP-RFC 0002), provided by the
// server.
//
// The classic status bar, layout, inventory and centre print stay as they are. Beside them each player has a set of
// elements of their own, each of one kind: lines of text, a table, a layout program, a picture, a bar or a number
// (see "Kinds"). The client draws the set in a layer above the status bar, the layout and the inventory, and keeps
// it until the game changes it, so a panel such as a race's standings stays up while the scoreboard or the help
// screen shows. The game shows an element to some players by giving it only to them. A client need not draw every
// kind: this engine's client draws TEXT, TABLE and LAYOUT and reads the value source NUMBER, and the calls answer
// NOT_SHOWN for the rest, so ask Shown before building a panel.
//
// The file is written to be copied into a game library's sources unchanged, with kp_ext.h beside it. Its comments are
// the extension's rules. Maturity: draft.
//
// Obtaining it: table = GetExtension (KP_HUD_DRAFT1), asked in SetGameExtensions or Init. The server sends elements
// on a level only when the library has asked before the server declares that level's classes: at any time since the
// library was loaded, the level's own SpawnEntities included. A library that first asks later gets NOT_SHOWN until
// the next level. NULL (a Kingpin 1.21 server, another server without the extension, a game host that does not carry
// it): show the panel another way, with the layout as before. The table pointer is valid until the server begins to
// call the library's Shutdown.
//
// How the table grows (KP-RFC 0002, Section 4.2). The table begins with size, the number of bytes of it the server
// fills. New calls are added at the end, under the same name; a call is never removed, moved or given other arguments,
// statuses or meaning. A record a call reads follows the same section's rule for records: it begins with its size and
// may grow at its end only, so no member of it ever moves (Set says how a server reads one). So:
//  - Shown, Set, Text, Value, Remove and Clear are in every table.
//  - a call added later is there when KP_HUD_HAS (table, Call) is true (false for a NULL table), and then its pointer
//    is not NULL. Test once, after GetExtension, for each call the library uses; never read a call that is not there,
//    and never compare size with a fixed number;
//  - a server older than a call gives a shorter table: the library does without that call (each call says how);
//  - a server newer than the library gives a longer table: the library does not see the calls it was not built with;
//  - a call the server does not serve (never did, or no longer) is still in the table and answers UNAVAILABLE: do as
//    without the call.
// A call added later changes nothing for a client that does not know it: for such a client the call answers
// NOT_SHOWN ("The wire" says how a client announces what it knows). Only a change that is not an addition takes a
// new name (KP_DRAFT_HUD_2). Until a release carries this name, the table and the wire form may still change in any
// way.
//
// Every call is made on the main thread, from within a call the server made into the library (between Init and
// Shutdown), never from SetGameExtensions. None long-jumps, calls the error routine or ends the process: every failure
// is a status, and a failed call changes nothing and sends nothing. Treat a status a call does not list as such a
// failure. Each call's statuses are tested in the order listed. A pointer given to a call is used during the call only.
// The extension has no callbacks: the server calls nothing in the library for it.
//
// Terms. Client number: the player's number from 0 (the player's entity number minus 1). Virtual units: the client
// draws the layer at the status bar's scale, which the player chooses, in a virtual screen of the real screen's size
// divided by that scale. It is at least 640 units wide and 480 high, and larger on a larger screen, so a panel
// placed for 640 x 480 from an anchor fits every screen and is drawn at the size of the status bar beside it. An
// element's id: a number from 0 to 2147483647 the library chooses; ids are per player.
//
// An element (kp_hud_element_t) is placed by an anchor, one of nine points of the virtual screen (its corners, the
// middles of its edges, its centre), and an offset (x, y) from it. The element's box (width x height) is placed by its
// own matching point: with the top right anchor, the box's top right corner lies at the screen's top right corner plus
// (x, y). For an anchor in column c (0 left, 1 centre, 2 right) and row r (0 top, 1 middle, 2 bottom) of a screen
// W x H, the box's left edge is W * c / 2 + x - width * c / 2 and its top edge H * r / 2 + y - height * r / 2, each
// edge worked out exactly, then rounded toward zero. What an element draws outside its box is not cut. Elements are
// drawn lowest depth first; of equal depths, lower id first.
//
// Kinds, and what each draws in its box. Content lives in numbered slots of the element (0 to KP_HUD_SLOTS - 1), set by
// Text and Value. Text is drawn in the scoreboard font with the centre print's spacing: at text_scale 16 a character
// every KP_HUD_CHAR_WIDTH units and a line every KP_HUD_LINE_HEIGHT units, both scaled by text_scale / 16. Which slots
// of each kind take text and numbers is listed after the calls.
//   TEXT     one line a slot, slot n at the box's top plus n lines; each line placed by align within the box's width;
//            a tab or a newline in it is drawn as a space. A slot's number (Value, source NUMBER) is its line's colour,
//            its alpha multiplied by the element's; a number of 0 leaves the element's colour.
//   TABLE    one row a slot, as TEXT; a row's text holds cells separated by tab characters (byte 9). Cell k (k below
//            KP_HUD_COLUMNS) is placed at column_x[k] units from the box's left edge: starting there, centred on it or
//            ending there, as column_align[k] says. Cells past the last column are not drawn; a newline in a row is
//            drawn as a space. A row's number is its colour, as TEXT.
//   LAYOUT   one layout program a slot, in the language of the status bar and the layout, each run on its own in slot
//            order every frame the layer is drawn, in the layer's virtual screen, starting from a clear state (no
//            position, the default line step and picture alpha). The program places itself: the element's anchor,
//            position, box and colour (its alpha too) are not used. A command the program cannot run (an index out of
//            range) is skipped.
//   PICTURE  the level image that picture names (an index the library got from gi.imageindex), stretched to the box,
//            or at its own size in virtual units where width or height is 0, in its own colours (the colour's alpha
//            alone applies).
//   BAR      a meter: the box filled from its empty end by (v - lo) / (hi - lo), limited to 0 to 1, where v, lo and hi
//            are the numbers of slots 0, 1 and 2 (hi equal to lo draws it empty). The fill is the picture stretched,
//            or with no picture the colour. KP_HUD_FLAG_BAR_VERTICAL fills from the bottom up, else from the left;
//            KP_HUD_FLAG_BAR_REVERSE from the other end.
//   NUMBER   slot 0's number, in the scoreboard font, or in the status bar's large digits with KP_HUD_FLAG_BIG_DIGITS;
//            with KP_HUD_FLAG_CLOCK as minutes, seconds and tenths (m:ss.t) of a number of milliseconds, its sign
//            dropped. Placed by align within the box.
// Every element obeys the flags: KP_HUD_FLAG_HIDDEN keeps it and its content but does not draw it;
// KP_HUD_FLAG_HIDE_LAYOUT hides it while the layout shows (the scoreboard, the help screen), KP_HUD_FLAG_HIDE_INVENTORY
// while the inventory shows. A kind ignores the flags of other kinds (a TEXT element's KP_HUD_FLAG_CLOCK, say).
//
// Value sources (Value's source): how the client reads a slot's number.
//   NUMBER   the number given.
//   STAT     the player's stat of that number (0 to KP_HUD_STATS - 1), read by the client in every frame it draws, so
//            a meter that follows a stat costs no messages. Where the level's movement module predicts the stat, the
//            client reads the predicted one, as the status bar does.
//   CLOCK    the milliseconds from a server frame to the moment the client draws, below 0 before that frame, so a
//            NUMBER with KP_HUD_FLAG_CLOCK counts down to the frame and then up from it with no messages. number
//            names the frame, counted from the frame of the call: 0 for this frame, 10 for ten frames later,
//            negative for earlier. A library that counts level.framenum passes its target frame minus
//            level.framenum. The server keeps the frame named, so passing the same target every frame changes
//            nothing and sends nothing.
//
// ---- The calls ----
//
// The calls, each with its statuses in the order they are tested (a call the server does not serve answers
// UNAVAILABLE and tests nothing: see "How the table grows").
//
// Shown (client, kind): whether the client draws elements of that kind.
//   BAD_CLIENT   client outside 0 to the server's maxclients - 1, or a client number with no connection the server
//                has accepted (from the return of the library's ClientConnect with true until its ClientDisconnect)
//   BAD_VALUE    kind not a KP_HUD_KIND_* value
//   NOT_SHOWN    the client draws no elements of that kind: a protocol 32 client (Kingpin 1.21, the community patch,
//                a Community Kingpin client on protocol 32, the listen server's own client unless it plays over KPNP),
//                a KPNP client whose HELLO did not offer the extension or that does not draw the kind; or the client's
//                level began before the library first asked
//   OK           it does. The answer does not change from the library's ClientBegin for that client until the level
//                ends or its ClientDisconnect; a game decides there how to show its panel to that player.
// Set (client, id, element): the element id becomes *element, created if new. A change of kind empties its slots;
// a set of the same kind keeps them.
//   BAD_CLIENT   as Shown
//   BAD_VALUE    id below 0; element NULL, or element->size below KP_HUD_ELEMENT_SIZE_MIN; kind not a KP_HUD_KIND_*
//                value; anchor not a KP_HUD_ANCHOR_* value; x or y outside -KP_HUD_REACH to KP_HUD_REACH; width or
//                height outside 0 to KP_HUD_REACH; depth outside 0 to KP_HUD_DEPTH_MAX; align not a KP_HUD_ALIGN_*
//                value; text_scale outside KP_HUD_TEXT_SCALE_MIN to KP_HUD_TEXT_SCALE_MAX; picture not 0 for TEXT,
//                TABLE, LAYOUT and NUMBER, not an index from 1 below the size of the level's image table (kp.images)
//                for PICTURE, and neither 0 nor such an index for BAR; a column_x outside -KP_HUD_REACH to
//                KP_HUD_REACH; a column_align not a KP_HUD_ALIGN_* value
//   NOT_SHOWN    as Shown, for the element's kind
//   NO_ROOM      the client's room would be used up (see "Room")
//   OK           done
// The record begins with its size and may grow at its end (KP-RFC 0002, Section 4.2): members are added there only,
// each "none" at zero. The library sets size to sizeof (kp_hud_element_t) as it was built. The server reads the
// members that lie wholly within both size and the record it was built with, takes the rest of its own record as zero,
// and ignores what lies past it. So a server older than a member sets the element without it. A size below
// KP_HUD_ELEMENT_SIZE_MIN, the record's first size, is refused, a negative one too. flags gains flags under the same
// name, each on a bit not used before and "none" when clear. Set ignores a flag bit not defined here, as a client does,
// so a server older than a flag sets the element without it.
// Text (client, id, slot, text): the slot's text becomes text; "" empties it. The server drops bytes below 32 other
// than the tab (9) and the newline (10), and byte 127, before it keeps or sends the text.
//   BAD_CLIENT   as Shown
//   BAD_VALUE    id below 0; slot outside 0 to KP_HUD_SLOTS - 1; text NULL, or with no zero within KP_HUD_TEXT_MAX + 1
//                bytes
//   NOT_SHOWN    the client draws no elements of any kind (Shown answers NOT_SHOWN for every kind)
//   NO_ELEMENT   no element id is set for that client
//   BAD_VALUE    the element's kind takes no text in that slot (see "Kinds")
//   NO_ROOM, OK  as Set
// Value (client, id, slot, source, number): the slot's number becomes number, read through source.
//   BAD_CLIENT   as Shown
//   BAD_VALUE    id below 0; slot outside 0 to KP_HUD_SLOTS - 1; source not a KP_HUD_SOURCE_* value; for STAT, number
//                outside 0 to KP_HUD_STATS - 1; for CLOCK, a frame that would lie outside 0 to 2147483647
//   NOT_SHOWN    the client draws no elements, or does not read that source
//   NO_ELEMENT   as Text
//   BAD_VALUE    the element's kind takes no number in that slot, or reads only NUMBER there (TEXT, TABLE)
//   NO_ROOM, OK  as Set
// Remove (client, id): the element and its slots go.
//   BAD_CLIENT, BAD_VALUE (id below 0), NOT_SHOWN (as Text), NO_ELEMENT, OK.
// Clear (client): every element of the client goes.
//   BAD_CLIENT, NOT_SHOWN (as Text), OK.
// Which slots take what: TEXT and TABLE take text and a NUMBER in slots 0 to KP_HUD_SLOTS - 1; LAYOUT text alone in
// the same slots; PICTURE nothing; BAR a number of any source in slots 0 to 2; NUMBER a number of any source in slot 0.
//
// ---- Room, lifetime and what clients see ----
//
// Room. Each client states in its HELLO how many elements, slots and text bytes it holds at once. An element uses
// slots 0 to the highest slot set since it was created or changed kind; a slot's text uses its bytes. Until the
// server has sent the client a change, each element, slot and text counts at the larger of what the client still
// holds and what the library set, so a library near a limit can get NO_ROOM until the next server frame.
//
// Lifetime: a client's set is empty when the client is sent a level (each level, a loaded game's too): build it in
// ClientBegin, as the rest of the player. The server keeps each client's set and sends only what changed (see "What
// clients see"), so a library may set an element every frame at no cost while it does not change. Nothing is saved.
//
// The player: the client draws the layer when the player's HUD shows (scr_hud not 0) and the status bar is not hidden
// (STAT_HIDE_HUD), at the status bar's size (Community Kingpin: the cvar hudsize). The server and the library are not
// told of either. Show nothing in this layer that a player must see.
//
// What clients see: a client's elements go to that client alone, over KPNP (KP-RFC 0003), reliably. Once a server
// frame the server sends the newest state of each element and slot that changed since it last sent them, as events
// of the classes below: removals first, then elements, then slots, within a share of the connection's rate (what
// does not fit goes in the next frames). An element set and removed again before it is sent is never sent; any other
// change may be sent even if it ends where it began. On a KPNP demo they are recorded as they arrive (a recording
// begun during a level holds what the library sets after it began). Protocol 32 clients never see them.
//
// Trust. On a client the elements come from a server or a demo. The client checks each record against these rules
// before it keeps it, and runs a LAYOUT slot as it runs the server's layout.
//
// ---- The wire ----
//
// The wire, for another implementer, client or server (KP-RFC 0003). KP_DRAFT_HUD_1 is also the name of a KPNP
// extension (4.7); it reserves no numbers. The calls and statuses above belong to the game interface, between a
// server and its game library; the HELLO offer and the classes belong to the connection. The rules of an element and
// a slot bind both ends: the server refuses a call that breaks them, and a client refuses a record that does. A
// server closes no connection because a client lacks the extension.
// - A client that draws elements lists the name in its HELLO, the bytes after the name being five varints (6.1): the
//   kinds it draws (bit k for kind k), the value sources it reads (bit s for source s), and the elements, slots and
//   text bytes it holds at once. Bytes after the fifth varint are ignored. A call added later announces what it
//   needs from a client there (a new kind or source bit, or a varint after the fifth) and sends under class or field
//   names of its own. A server reads an offer whose varints end early or pass 32 bits, that names no kind of this
//   header, or that does not read source NUMBER, as one that draws nothing. A server lists the name with no bytes
//   when it is active; a client ignores bytes after the name in the server's.
// - On a level where the library looked the name up, the server declares two event classes (kind 3), whatever their
//   numbers: "KP_hud_element", fields KP_hud.id, KP_hud.kind, KP_hud.anchor, KP_hud.x, KP_hud.y, KP_hud.width,
//   KP_hud.height, KP_hud.depth, KP_hud.colour, KP_hud.align, KP_hud.text_scale, KP_hud.flags, KP_hud.picture (encoding
//   4 on the registered table "kp.images"), KP_hud.column.0 to KP_hud.column.7, KP_hud.column_align.0 to
//   KP_hud.column_align.7, every other field an integer of form 0 with no divisor (KP_hud.x, KP_hud.y, KP_hud.column.N
//   signed); and "KP_hud_content", fields KP_hud.id, KP_hud.slot, KP_hud.source, KP_hud.number (signed) and KP_hud.text
//   (form 2, encoding 0, at most KP_HUD_TEXT_MAX bytes). An element record is Set's element (KP_hud.kind 0: the element
//   is removed); a content record is Text's and Value's slot (its text and its number, both, as the server holds them).
//   For source CLOCK, KP_hud.number is the level's tick (the tick an EVENT carries) the clock counts from.
//   The server sends them only on a connection where the extension is active, in stream 0, removals first, then
//   elements, then slots, within the room the client offered. Every record fits a message of 4096 bytes, the least
//   max_message 4.5 allows.
// - A client keeps a record only when the extension is active and the record obeys the rules above, for the kinds and
//   sources it offered and within the room it offered; it closes the connection on any other (reason 7, "cannot
//   hold", 5.6). It ignores flag bits it does not know. It empties the set at each LEVEL.
// The class and field names identify this wire form: a change to them or to their meaning takes new names.
//
// ---- Other rules ----
//
// A game host can carry the extension: Set's element is the size it states (KP_HUD_ELEMENT_SIZE_MIN bytes or more) and
// Text's text at most KP_HUD_TEXT_MAX + 1, which the host copies and forwards with the call; the other calls take
// integers. The game host of 2.0 does not carry it yet: a hosted library gets NULL.
//
// Depends on: KP-RFC 0002's entry point (kp_ext.h); KPNP for the elements to reach a client.
//
// Conformance: the engine's unit tests unit.hudset (the rules of a record and the room), unit.svhud (the table's size
// and each call's presence; an element shorter than the first, of the server's size and longer than it; every status of
// every call, in the order given), unit.svkpnp (the room a HELLO offers, the level's classes, the sending of changes)
// and unit.msg_kpnp (the HELLO offer, the classes and their records); the probe verbs of tests/game/game.c (hudtable,
// hudshown, hudset, hudtext, hudvalue, hudremove, hudclear, hudfill) in the client scenes kpnp_hud_text,
// kpnp_hud_table, kpnp_hud_layout, kpnp_hud_level, kpnp_hud_room, kpnp_hud_scale and hud_p32, and the server scenario
// kpnp_hud_flow.

#ifndef KP_HUD_H
#define KP_HUD_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_HUD_DRAFT1		"KP_DRAFT_HUD_1"	// the name for GetExtension, and of the KPNP HELLO extension

#define KP_HUD_SLOTS		256		// an element's slots
#define KP_HUD_TEXT_MAX		1023	// a slot's text, in bytes, without the zero that ends it
#define KP_HUD_COLUMNS		8		// a table's columns
#define KP_HUD_REACH		4096	// the furthest an offset, a size or a column stop goes, in virtual units
#define KP_HUD_DEPTH_MAX	255		// the greatest depth; lower depths are drawn first
#define KP_HUD_STATS		32		// the player's stats a STAT value can read
#define KP_HUD_CHAR_WIDTH	10		// from one character to the next at text_scale 16, in virtual units
#define KP_HUD_LINE_HEIGHT	18		// from one line to the next at text_scale 16, in virtual units
#define KP_HUD_TEXT_SCALE_MIN	4	// text_scale in sixteenths: a quarter of the font's size
#define KP_HUD_TEXT_SCALE_MAX	64	// four times
#define KP_HUD_ELEMENT_SIZE_MIN	76	// kp_hud_element_t's first size: Set refuses a smaller one

// the statuses the calls answer (each call lists its own)
#define KP_HUD_OK			0
#define KP_HUD_NOT_SHOWN	1	// the client does not draw it
#define KP_HUD_BAD_CLIENT	2	// not a client number with a connection the server has accepted
#define KP_HUD_BAD_VALUE	3	// a NULL pointer, or a value outside its rule
#define KP_HUD_NO_ELEMENT	4	// no element of that id for the client
#define KP_HUD_NO_ROOM		5	// the client's room would be used up
#define KP_HUD_UNAVAILABLE	6	// the server does not serve the call

// kinds; 0 is not a kind (on the wire it removes an element)
#define KP_HUD_KIND_TEXT	1
#define KP_HUD_KIND_TABLE	2
#define KP_HUD_KIND_LAYOUT	3
#define KP_HUD_KIND_PICTURE	4
#define KP_HUD_KIND_BAR		5
#define KP_HUD_KIND_NUMBER	6

// anchors: column + 3 * row, left to right and top to bottom
#define KP_HUD_ANCHOR_TOP_LEFT		0
#define KP_HUD_ANCHOR_TOP			1
#define KP_HUD_ANCHOR_TOP_RIGHT		2
#define KP_HUD_ANCHOR_LEFT			3
#define KP_HUD_ANCHOR_CENTRE		4
#define KP_HUD_ANCHOR_RIGHT			5
#define KP_HUD_ANCHOR_BOTTOM_LEFT	6
#define KP_HUD_ANCHOR_BOTTOM		7
#define KP_HUD_ANCHOR_BOTTOM_RIGHT	8

#define KP_HUD_ALIGN_LEFT	0
#define KP_HUD_ALIGN_CENTRE	1
#define KP_HUD_ALIGN_RIGHT	2

#define KP_HUD_FLAG_HIDDEN			0x01u	// kept with its content, not drawn
#define KP_HUD_FLAG_HIDE_LAYOUT		0x02u	// not drawn while the layout shows (the scoreboard, the help screen)
#define KP_HUD_FLAG_HIDE_INVENTORY	0x04u	// not drawn while the inventory shows
#define KP_HUD_FLAG_BAR_VERTICAL	0x08u	// a BAR fills from the bottom up
#define KP_HUD_FLAG_BAR_REVERSE		0x10u	// a BAR fills from its other end
#define KP_HUD_FLAG_CLOCK			0x20u	// a NUMBER shows milliseconds as m:ss.t
#define KP_HUD_FLAG_BIG_DIGITS		0x40u	// a NUMBER in the status bar's large digits
#define KP_HUD_FLAGS_ALL			0x7fu	// every flag defined here

#define KP_HUD_SOURCE_NUMBER	0
#define KP_HUD_SOURCE_STAT		1
#define KP_HUD_SOURCE_CLOCK		2

// an element, as Set takes it; colour's alpha is the opacity of everything the element draws
typedef struct kp_hud_element_s
{
	int32_t		size;			// sizeof (kp_hud_element_t) as the library was built
	int32_t		kind;			// KP_HUD_KIND_*
	int32_t		anchor;			// KP_HUD_ANCHOR_*
	int32_t		x, y;			// the box's anchor point from the screen's, virtual units
	int32_t		width, height;	// the box, virtual units (a PICTURE with 0 takes the image's size)
	int32_t		depth;			// 0 to KP_HUD_DEPTH_MAX; lower is drawn first
	uint32_t	colour;			// 0xRRGGBBAA
	int32_t		align;			// KP_HUD_ALIGN_*: text within the box
	int32_t		text_scale;		// sixteenths of the scoreboard font's size
	uint32_t	flags;			// KP_HUD_FLAG_*
	int32_t		picture;		// the level's image index, 0 none
	int16_t		column_x[KP_HUD_COLUMNS];		// a table's column stops, from the box's left edge
	uint8_t		column_align[KP_HUD_COLUMNS];	// KP_HUD_ALIGN_* of each column
} kp_hud_element_t;

// the table GetExtension (KP_HUD_DRAFT1) returns. New calls are added at the end only
typedef struct kp_hud_draft1_s
{
	int32_t		size;				// the bytes of this table the server fills: test a later call with KP_HUD_HAS

	int32_t		(KP_EXT_CALL *Shown) (int32_t client, int32_t kind);
	int32_t		(KP_EXT_CALL *Set) (int32_t client, int32_t id, const kp_hud_element_t *element);
	int32_t		(KP_EXT_CALL *Text) (int32_t client, int32_t id, int32_t slot, const char *text);
	int32_t		(KP_EXT_CALL *Value) (int32_t client, int32_t id, int32_t slot, int32_t source, int32_t number);
	int32_t		(KP_EXT_CALL *Remove) (int32_t client, int32_t id);
	int32_t		(KP_EXT_CALL *Clear) (int32_t client);
} kp_hud_draft1_t;

// whether the server's table has the call (a member's name): its pointer lies within the table's size. Evaluates
// table twice; false for a NULL table
#define KP_HUD_HAS(table, call) \
	((table) != NULL && (table)->size >= (int32_t)(offsetof (kp_hud_draft1_t, call) + sizeof ((table)->call)))

// compile-time checks of the layout, which 32-bit and 64-bit platforms share but for the size of a pointer: in the
// table, size takes the room of one pointer, and each call one more
#define KP_HUD_CHECK(name, cond)	typedef char kp_hud_check_##name[(cond) ? 1 : -1]

KP_HUD_CHECK (element_size, sizeof (kp_hud_element_t) == 76);
KP_HUD_CHECK (element_kind, offsetof (kp_hud_element_t, kind) == 4);
KP_HUD_CHECK (element_anchor, offsetof (kp_hud_element_t, anchor) == 8);
KP_HUD_CHECK (element_x, offsetof (kp_hud_element_t, x) == 12);
KP_HUD_CHECK (element_y, offsetof (kp_hud_element_t, y) == 16);
KP_HUD_CHECK (element_width, offsetof (kp_hud_element_t, width) == 20);
KP_HUD_CHECK (element_height, offsetof (kp_hud_element_t, height) == 24);
KP_HUD_CHECK (element_depth, offsetof (kp_hud_element_t, depth) == 28);
KP_HUD_CHECK (element_colour, offsetof (kp_hud_element_t, colour) == 32);
KP_HUD_CHECK (element_align, offsetof (kp_hud_element_t, align) == 36);
KP_HUD_CHECK (element_text_scale, offsetof (kp_hud_element_t, text_scale) == 40);
KP_HUD_CHECK (element_flags, offsetof (kp_hud_element_t, flags) == 44);
KP_HUD_CHECK (element_picture, offsetof (kp_hud_element_t, picture) == 48);
KP_HUD_CHECK (element_column_x, offsetof (kp_hud_element_t, column_x) == 52);
KP_HUD_CHECK (element_column_align, offsetof (kp_hud_element_t, column_align) == 68);
KP_HUD_CHECK (table_shown, offsetof (kp_hud_draft1_t, Shown) == sizeof (void *));
KP_HUD_CHECK (table_set, offsetof (kp_hud_draft1_t, Set) == 2 * sizeof (void *));
KP_HUD_CHECK (table_text, offsetof (kp_hud_draft1_t, Text) == 3 * sizeof (void *));
KP_HUD_CHECK (table_value, offsetof (kp_hud_draft1_t, Value) == 4 * sizeof (void *));
KP_HUD_CHECK (table_remove, offsetof (kp_hud_draft1_t, Remove) == 5 * sizeof (void *));
KP_HUD_CHECK (table_clear, offsetof (kp_hud_draft1_t, Clear) == 6 * sizeof (void *));

#ifdef __cplusplus
}
#endif

#endif
