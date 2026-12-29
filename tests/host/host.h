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

#include "../../game/kp_ext.h"

#define OOB_TEXT	256		// the most of an out-of-band datagram's text the logs write

// the environment, in the logs' host lines
#if defined (__x86_64__) || defined (_M_X64)
#define HOST_ARCH	"x86_64"
#elif defined (__i386__) || defined (_M_IX86)
#define HOST_ARCH	"x86"
#elif defined (__aarch64__) || defined (_M_ARM64)
#define HOST_ARCH	"arm64"
#else
#define HOST_ARCH	"other"
#endif

#if defined (__clang__)
#define HOST_CC		"clang"
#elif defined (__GNUC__)
#define HOST_CC		"gcc"
#elif defined (_MSC_VER)
#define HOST_CC		"msvc"
#else
#define HOST_CC		"other"
#endif

// the extension kphost registers for the game library's probe (tests/game/gamelib.c, KP-RFC 0002): a table with a
// magic number
#define HOST_TEST_EXTENSION	"KPTEST_DRAFT_PROBE_1"
#define HOST_TEST_MAGIC		0x4b505445
typedef struct
{
	int		magic;
} host_test_extension_t;

struct refexport_s;
struct entity_s;
struct refimport_s;
struct game_import_s;
struct game_export_s;

// sys_host.c
extern int			host_time;		// the virtual clock (Sys_Milliseconds), in milliseconds
extern jmp_buf		host_quit;		// Sys_Quit returns here

// sys_unix.c, sys_win.c
extern const char	host_os[];		// the system's name, in the client-state log
void	Host_SetHome (const char *dir);	// the folder the engine writes its own files under
int		Host_CasePathThreads (const char *dir);	// threads look up names in a folder at once; 0: all answers right
int		Host_OpenSockets (void);				// how many sockets the process holds

// loaders/engine.c: the loader cases of side engine in the manifest, results to out_path; 0 when all ran
int		Loader_RunCases (const char *manifest_path, const char *out_path, const char *group, const char *only);

// loaders/assets.c: the host's asset sources, registered before the engine starts with the spec a scenario names
void	Assets_SetSpec (const char *spec);
void	Assets_Register (void);
void	Assets_AddCommands (void);	// host_assets, host_reassemble, host_look (a server scenario with sources has no renderer to add them)

// main.c
const char	*Host_Scene (void);	// the scene's text (kphost --scene), or the server scenario's (kphost --server), or NULL
char		*Host_ConsoleInput (void);	// the server scenario's next operator line that is due, or NULL
int			Host_Traced (void);			// server mode with the game-interface trace on
const char	*Host_GameLibrary (void);	// server mode: the game library played in place of the stub game (NULL: the stub)
void		*Host_Realloc (void *array, size_t count, size_t size);	// realloc for count elements; exits without memory

// client.c
void	Host_WriteConfigstrings (FILE *f);	// once the client is active: its configstrings, one cs line each
int		Host_ClientActive (void);
void	Host_FrameEventsInit (void);	// frameevents.c: the command host_frameevents
void	Host_ScreenLayersInit (void);	// screenlayers.c: the commands host_layer and host_menuline
void	Host_PoseTestInit (void);		// posetest.c: the test host's pose registrant and the command that registers it

// ref_null.c: the null renderer; the cvars null_digest and null_trace name the files it writes each frame's section
// hashes and its sections in full to
int			GetRefAPIEx (const struct refimport_s *ri, struct refexport_s *re);
float		Null_Scale2D (void);	// the scale the client last gave Set2DScale
// the entities of the last RenderFrame, as the renderer got them
const struct entity_s	*Null_SceneEntities (int *count);
const char	*Null_FrameDigest (void);	// " <section>=<hash>..." of the frame drawn since the last call, or NULL

// clrec.c: the client-state log
void	Clrec_Open (FILE *f);
void	Clrec_Close (void);
void	Clrec_Parsed (void);						// the client asks for its next datagram
void	Clrec_Received (const void *data, int len);	// the client is given a datagram
void	Clrec_Sent (const void *data, int len);		// the client sends one
void	Clrec_Print (const char *text);				// console text
void	Clrec_Tick (void);							// after each frame

// svrec.c (tests/server): the server log
void	Svrec_Open (FILE *f, const char *wake);
void	Svrec_Close (void);
void	Svrec_Wake (int time, int msec);					// a wake starts
void	Svrec_Received (int client, const void *data, int len);	// the server reads a scripted client's datagram
void	Svrec_Sent (int client, const void *data, int len);		// the server sends one to it
void	Svrec_Handshake (int client, int packets, const char *hash);	// a scripted client's handshake ended
void	Svrec_Kpnp (int client, const char *text);			// what a scripted KPNP client's library told it
void	Svrec_Print (const char *text);						// console text
void	Svrec_State (void);									// after each wake
void	Svrec_Trace (const char *text);						// a trace line (gitrace.c); also before the first wake
void	Svrec_Mark (void);									// a datagram to a scripted client is kept: its wake line first
void	Svrec_Text (const void *text, int len);				// lines of the log kept while a server frame was held

// net_queue.c: the server scenario's impairment schedule (tests/README.md, "The server scenarios")
int		Host_Impair (const char *line);	// a net line of the scenario; false: not one
int		Host_NextHeld (void);			// when the next held datagram is due (INT_MAX: none)
void	Host_Release (int now);			// delivers the held datagrams due by now
int		Host_QueueForClient (char *from, const void *data, int length);	// host_spoof; false: from is no address
void	Host_NetDrop (int msec);		// host_netdrop: every datagram to the client is dropped for msec of the virtual clock
// while a server frame runs (hold true), what the server sends its scripted clients and the server log's lines are kept;
// at hold false they are handed on in their order, so that the server's own timings leave out the log's and the
// scripted clients' work
void	Host_HoldFrame (int hold);
int		Host_FrameText (const void *text, int length);	// a line of the server log, kept while held; false: not held

// game.c (tests/game)
struct game_export_s	*Game_GetAPI (struct game_import_s *import);
void KP_EXT_CALL		Game_SetExtensions (kp_get_extension_t GetExtension);	// its SetGameExtensions

#endif
