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
// what the headless test host's files share; no engine types, so any of them can include it
#ifndef HOST_H
#define HOST_H

#include <setjmp.h>
#include <stdio.h>

struct refexport_s;
struct refimport_s;
struct game_import_s;
struct game_export_s;

// sys_unix.c
extern const char	host_os[];		// the system's name, in the client-state log
extern int			host_time;		// the virtual clock (Sys_Milliseconds), in milliseconds
extern jmp_buf		host_quit;		// Sys_Quit returns here
void	Host_SetHome (const char *dir);	// the folder the engine writes its own files under
int		Host_CasePathThreads (const char *dir);	// threads look up names in a folder at once; 0: all answers right

// main.c
const char	*Host_Scene (void);	// the scene's text (kphost --scene), or NULL

// client.c
void	Host_WriteConfigstrings (FILE *f);	// once the client is active: its configstrings, one cs line each
int		Host_ClientActive (void);

// ref_null.c: the null renderer; the cvars null_digest and null_trace name the files it writes each frame's section
// hashes and its sections in full to
int			GetRefAPIEx (const struct refimport_s *ri, struct refexport_s *re);
const char	*Null_FrameDigest (void);	// " <section>=<hash>..." of the frame drawn since the last call, or NULL

// clrec.c: the client-state log
void	Clrec_Open (FILE *f);
void	Clrec_Close (void);
void	Clrec_Parsed (void);						// the client asks for its next datagram
void	Clrec_Received (const void *data, int len);	// the client is given a datagram
void	Clrec_Sent (const void *data, int len);		// the client sends one
void	Clrec_Print (const char *text);				// console text
void	Clrec_Tick (void);							// after each frame

// game.c (tests/game)
struct game_export_s	*Game_GetAPI (struct game_import_s *import);

#endif
