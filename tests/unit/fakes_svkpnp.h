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

#define FAKE_MAX_UNITS	16
#define FAKE_MAX_EVENTS	8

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
extern qboolean		fake_level_wide;			// what SV_LevelWide answers
extern int			fake_gamedata_size;			// the bytes MSG_KpnpGameData writes for a usable log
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

void	FakeSv_Reset (void);					// the module, the HELLO's extensions, the close and the queued events: none
void	Fake_Connected (uint32_t id);			// queues the library's CONNECTED event of connection id, taken at the next drain
extern kpnp_server_event	fake_events[FAKE_MAX_EVENTS];	// what kpnp_server_next_event hands out, in order
extern int			fake_event_count;			// set to 0 once they are all handed out
extern fake_ack_t	fake_ack;

#endif
