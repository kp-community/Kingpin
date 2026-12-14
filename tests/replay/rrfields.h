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
/*
 * rrfields.h: the field tables of the structures the network carries, in rrtext.h's form, shared by the headless test
 * host's logs (the client-state log, tests/host/clrec.c; the server log, tests/server/svrec.c) and the scripted
 * clients' input files (tests/server/svin.c). Include it after rrtext.h.
 */
#ifndef RRFIELDS_H
#define RRFIELDS_H

extern const rr_field_t	rr_entstate_fields[];		// entity_state_t
extern const rr_field_t	rr_player_fields[];		// player_state_t
extern const rr_field_t	rr_usercmd_fields[];	// usercmd_t

#endif
