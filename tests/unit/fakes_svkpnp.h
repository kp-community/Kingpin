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

// an event the library was given: its class, tick and reliability, its row for a sound, and from a HUD row its id,
// kind, slot and text length
typedef struct
{
	uint32_t		cls;
	uint64_t		tick;
	qboolean		reliable;
	msgk_sound_t	sound;
	uint32_t		id, kind, slot, len;
} fake_event_t;

#define FAKE_MAX_UNITS	16
#define FAKE_MAX_EVENTS	8
#define FAKE_MAX_SENT_EVENTS	64
#define FAKE_MAX_ITEMS	16

// what the last call of SV_AntilagAck was given
typedef struct
{
	int			calls;		// the number of calls since the test cleared it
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
extern fake_event_t	fake_sent_events[FAKE_MAX_SENT_EVENTS];	// the events kpnp_server_send_event was given, in order
extern int			fake_sent_event_count;
extern kpnp_result	fake_event_result;			// what kpnp_server_send_event answers
extern int			fake_drops;					// the calls of SV_DropClient
extern int			fake_requests;				// the connect requests and datagrams the library was given
extern kpnp_server_event	fake_events[FAKE_MAX_EVENTS];	// what kpnp_server_next_event hands out, in order
extern int			fake_event_count;			// set to 0 once they are all handed out
extern fake_ack_t	fake_ack;
extern const char	*fake_software;				// the software text kpnp_server_create was given
extern qboolean		fake_module;				// what SV_MovementModule answers: the game runs a movement module
extern qboolean		fake_declares;				// what Movelevel_ServerDeclares answers
extern const char	*fake_imports;				// the imports Movelevel_ServerImports finds, space-separated, or NULL
extern const char	*const *fake_hello_ext;		// the extensions every HELLO lists, NULL-terminated, or NULL for none
extern hudroom_t	fake_hello_room;			// what Netkpnp_HudRoom reads from any HELLO
extern qboolean		fake_hello_room_read;		// whether it reads it whole
extern qboolean		fake_hello_hud;				// whether every HELLO names KP_HUD_DRAFT1 (Netkpnp_HasExtension)
extern qboolean		fake_declare_hud;			// whether the level SV_KpnpDeclare declares has the HUD classes
extern qboolean		fake_declare_bindings;		// whether it declares KP_hud_binding
extern int			fake_binding_calls;			// the calls of SV_KpnpSetHudBinding, and the binding of the last
extern int			fake_binding_last;
extern kpnp_result	fake_binding_result;		// what it answers
extern int			fake_close_count;			// the calls of kpnp_server_close
extern uint64_t		fake_close_reason;			// the reason of the last
extern char			fake_close_text[MAX_STRING_CHARS];	// its text
extern kpnp_result	fake_begin_result;			// what kpnp_server_level_begin and SV_KpnpDeclare answer
extern int			fake_manifest_calls;		// the calls of kpnp_server_manifest
extern int			fake_files_builds;			// the calls of SV_FilesBuild
extern int			fake_files_clears;			// the calls of SV_FilesClear

void	FakeSv_Reset (void);					// the module, the HELLO's extensions, the close and the queued events: none
void	Fake_Connected (uint32_t id);			// queues the library's CONNECTED event of connection id, taken at the next drain

#endif
