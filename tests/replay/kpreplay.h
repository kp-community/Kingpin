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
 * kpreplay.h: what the replay host's files share. The host loads a renderer library, plays a recording (refrec.h)
 * into it as the engine would, and hashes the frames it is asked for.
 *
 *   recording.c  the recording: files and lines, the import lines of the next call, the log
 *   imports.c    the renderer's import table: cvars, files, commands, errors, the recorded clock
 *   replay.c     the entry point, the frame data and the calls, the loop over the recording
 *   readback.c   a shot: the frame read back from GL, its hash lines and its picture
 *   sys_win.c    what differs by platform (Windows)
 *   main.c       the options, the session and the output
 */
#ifndef KPREPLAY_H
#define KPREPLAY_H

#include <setjmp.h>
#include "refrec.h"

// exit codes
enum
{
	REPLAY_PASS,
	REPLAY_MISMATCH,		// a return value or a file differs from the recording's
	REPLAY_USAGE,
	REPLAY_FATAL,			// Sys_Error (ERR_FATAL)
	REPLAY_DROP,			// an ERR_DROP the recording does not have
	REPLAY_INIT_FAILED,		// the renderer's Init failed
	REPLAY_FAULT,			// a fault in the renderer or the host
	REPLAY_SKIPPED			// the game folder is not the data the recording was made on
};

#define MAX_SHOTS		512
#define MAX_PATH_TEXT	2048

typedef struct
{
	const char	*renderer, *recording, *game, *out, *gl_driver;
	int			frames[MAX_SHOTS], num_frames;
	qboolean	count_all;		// shots are counted over every EndFrame, not over world frames
	qboolean	pictures;		// each shot is also written as <out>/kpshot_<n>.tga
	qboolean	show_window;	// the renderer's window is shown (hidden by default)
	qboolean	guard;			// refdef_t and the entities end at a no-access page
	qboolean	data_any;		// played whatever game data the folder holds
} options_t;

typedef struct
{
	int		calls, mismatches, missing_files, new_cvars, unknown_fields, unused_imports, drops;
	int		other_data;		// files read that are not the recording's data
} counts_t;

extern options_t	opt;
extern counts_t		counts;

// recording.c
extern char		**rec_lines;
extern int		rec_num_lines, rec_line;

char		*Rec_ReadFile (const char *path, int *size);
qboolean	Rec_Load (const char *path);
const char	*Rec_After (const char *line, const char *key);
int			Rec_Flag (const char *line, const char *key);
qboolean	Rec_Modified (const char *line);
const char	*Rec_CvarGetValue (const char *line, rr_line_t *t, qboolean *modified);
const char	*Rec_FirstCvar (const char *name, qboolean *modified);
qboolean	Rec_HasData (void);
const char	*Rec_DataHash (const char *name);
void		Rec_QueueImport (int line);
const char	*Rec_Expect (const char *name, const char *arg);
void		Rec_EndCall (void);
void		Rec_OpenLog (const char *path);
void		Rec_CloseLog (void);
void		Rec_LogV (const char *fmt, va_list ap);
void		Rec_Log (const char *fmt, ...) KP_PRINTF (1, 2);
void		Rec_Mismatch (const char *fmt, ...) KP_PRINTF (1, 2);

// imports.c
extern jmp_buf	drop_jump;
extern qboolean	in_call;
extern int		vid_width, vid_height;

void		Imp_OpenPaks (void);
qboolean	Imp_CheckPaks (void);
void		Imp_Init (refimport_t *ri, const char *scratch);
void		Imp_AddSet (const char *name, const char *value);
void		Imp_WriteSets (rr_buf_t *b);
const char	*Imp_Override (const char *name);
void		Imp_CvarEvent (const char *line);
void		Imp_ClockAdvance (const char *line);
unsigned	Imp_ClockTime (void);
long long	Imp_ClockCounter (void);
long long	Imp_ClockFrequency (void);

// replay.c
qboolean	Play_Connect (const char *scratch);
void		Play_Recording (void);
void		Play_Fault (const char *what);

// readback.c
extern rr_buf_t	shot_hashes;

void		Shot_Take (int number);

// sys_win.c
extern const char	host_os[];

void		Host_Mkdir (const char *path);
void		*Host_LoadLibrary (const char *path);
void		Host_FreeLibrary (void *library);
void		*Host_GetProcAddress (void *library, const char *name);
void		Host_CatchFaults (void);
void		Host_WindowArgs (void **hinstance, void **wndproc);
void		Host_PumpMessages (void);
void		*Host_GuardAlloc (size_t size, void **block);
void		Host_GuardFree (void *block);
void		Host_HookImports (void *library);
void		Host_KeepFloatState (void);
void		Host_SetFloatState (unsigned short cw, unsigned mxcsr);
void		Host_RestoreFloatState (void);
void		Host_UseGL (const char *library);
unsigned char	*Host_ReadBack (int width, int height);
void		Host_GLStrings (const char **renderer, const char **version);

#endif
