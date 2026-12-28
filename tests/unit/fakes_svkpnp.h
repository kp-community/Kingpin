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
// the fake libkpnp of fakes_svkpnp.c, as test_svkpnp.c controls it
#ifndef KP_UNIT_FAKES_SVKPNP_H
#define KP_UNIT_FAKES_SVKPNP_H

#include "../../server/sv_kpnp.h"

// a unit of game bytes the library was given
typedef struct
{
	uint32_t	kind;
	qboolean	reliable;
	int			size;
	byte		data[MAX_MSGLEN];
} fake_unit_t;

// an event the library was given
typedef struct
{
	uint32_t		cls;
	qboolean		reliable;
	msgk_sound_t	sound;		// its row, for a sound
} fake_event_t;

#define FAKE_MAX_UNITS	16
#define FAKE_MAX_EVENTS	8
#define FAKE_MAX_ITEMS	16

// the last call of SV_AntilagAck
typedef struct
{
	int			calls;		// since the test cleared it
	edict_t		*player;
	int			acked, interval;
} fake_ack_t;

// the sentence SV_ClosedLevelText writes, as the engine's does on a KPNP server whose game runs a movement module
#define FAKE_CLOSED	"This level needs movement-module support: use a Community Kingpin client over KPNP with " \
						"cl_movecode 1."

extern fake_unit_t	fake_units[FAKE_MAX_UNITS];	// in the order given
extern int			fake_unit_count;
extern kpnp_result	fake_level_result;			// what kpnp_server_level answers
extern qboolean		fake_level_wide;			// what SV_LevelWide answers (and SV_LevelBeyondP32)
extern qboolean		fake_level_closed;			// a level closed by its map: SV_LevelOpen false, though not wide
extern int			fake_gamedata_size;			// the bytes MSG_KpnpGameData writes for a usable log
extern msgitem_t	fake_items[FAKE_MAX_ITEMS];	// the GAMEDATA items MSG_KpnpGameDataItem reads, one for each byte
extern int			fake_item_count;
extern fake_event_t	fake_out[FAKE_MAX_EVENTS];	// the events given, in order
extern int			fake_out_count;
extern kpnp_result	fake_event_result;			// what kpnp_server_send_event answers
extern int			fake_drops;					// the calls of SV_DropClient
extern int			fake_requests;				// the connect requests and datagrams the library was given
extern qboolean		fake_module;				// what SV_MovementModule answers: the game runs a movement module
extern qboolean		fake_declares;				// what Movelevel_ServerDeclares answers
extern const char	*fake_imports;				// the imports Movelevel_ServerImports finds, space-separated, or NULL
extern qboolean		fake_presents;				// what Movelevel_ServerPresents answers
extern const char	*const *fake_hello_ext;		// the extensions every HELLO lists, NULL-terminated, or NULL for none
extern int			fake_close_count;			// the calls of kpnp_server_close
extern uint64_t		fake_close_reason;			// the reason of the last
extern char			fake_close_text[MAX_STRING_CHARS];	// its text
extern fake_ack_t	fake_ack;

// the closed level, the module, the HELLO's extensions, the close, the queued events, the GAMEDATA items, the events
// given and the last SV_AntilagAck: none; the library takes every event
void	FakeSv_Reset (void);
void	Fake_Connected (uint32_t id);			// queues the library's CONNECTED event of connection id, taken at the next drain
// queues a zeroed event of kind for connection id, taken at the next drain, and returns it for the test to fill
kpnp_server_event	*Fake_Event (uint32_t kind, uint32_t id);

#endif
