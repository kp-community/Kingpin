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
// the engine services the unit tests' units call, as the tests control them (fakes.c)
#ifndef KP_UNIT_FAKES_H
#define KP_UNIT_FAKES_H

#include <setjmp.h>

#include "../../qcommon/qcommon.h"

// a datagram the unit handed to NET_SendPacket
typedef struct
{
	netsrc_t	sock;
	netadr_t	to;
	int			length;
	byte		data[MAX_MSGLEN];
} fake_packet_t;

#define FAKE_MAX_PACKETS	64

extern fake_packet_t	fake_sent[FAKE_MAX_PACKETS];	// since Fake_Reset or Fake_TakeSent, in the order sent
extern int				fake_sent_count;
extern int				fake_ms;						// what Sys_Milliseconds returns
extern char				fake_log[8192];					// what Com_Printf was given, in one text
extern int				fake_error_code;				// the code and the text of the last Com_Error
extern char				fake_error_text[256];
extern jmp_buf			fake_error_jump;				// Com_Error jumps here when fake_error_armed
extern int				fake_error_armed;
extern int				fake_module_calling;			// what KP_ModuleCalling returns (-1: no module's call)
extern void				(*fake_detach) (int module);	// the last removal given to KP_ModulesAddDetach
extern int				fake_detach_count;				// the calls of KP_ModulesAddDetach (Fake_Reset keeps both)
extern int				fake_frame;						// what KPLog_FrameCount returns
extern kp_get_game_extension_base_t	fake_game_extension_base;	// what Sys_GetGameExtensionBase answers

void Fake_Reset (void);								// every fake to its start state
netadr_t Fake_Address (int last_byte, int port);	// 10.0.0.<last_byte>:<port>

#endif
