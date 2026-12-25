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
 * cl_files.h: the client's side of a level's files (cl_files.c), in the engine's own types. Over KPNP the server lists
 * a level's files; the client answers each entry (have it, fetch it, skip it) and writes what it fetches into the game
 * folder in play, where it stays, as protocol 32's downloads do. Both protocols share the rule for new model formats and
 * the console's download line.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef CL_FILES_H
#define CL_FILES_H

// an entry of a level's file list; a path that does not fit is skipped before one is filled
typedef struct
{
	unsigned	entry, serial;		// the entry's number in the level's list, and the level's
	char		path[MAX_QPATH];
	int			length;
	fs_hash_t	hash;
	qboolean	needed;				// the level cannot be played without it
	qboolean	in_band;			// the server sends it
	qboolean	code;				// the movement module of KP_DRAFT_MOVECODE_1 (net_kpnp.h): stored under the path its hash names
} cl_fileentry_t;

typedef enum
{
	CLF_HAVE,		// the installed file is the entry's
	CLF_FETCH,		// fetch it, from the bytes *from of a partial file
	CLF_SKIP		// use what the client would use without the list
} cl_answer_t;

cl_answer_t	CL_FileWant (const cl_fileentry_t *e, unsigned server, int *from);	// the answer to an entry; server: the IP address the total of fetched bytes counts against (a total per server IP address while the program runs, cl_files.c's CLF_TOTAL_MAX: several servers of one host share it)
qboolean	CL_FileData (unsigned entry, int offset, const byte *data, int len);	// bytes of a fetch; false: not written (not at the bytes held, or the write failed)
qboolean	CL_FileDone (unsigned entry);	// the fetch passed its checks: the file takes the entry's name in the game folder when its bytes on disk are the entry's and no file of that name is there; false only when it did not and the level needs it (the level cannot be loaded): any other fetch not kept prints its line
void		CL_FileFailed (unsigned entry, const char *why);	// the fetch failed: its partial file is dropped
int			CL_FileResumeBytes (unsigned *entry, int *offset, byte *buf, int size);	// the next bytes held of a resumed fetch, from 0: how many. 0: none waits, or the bytes held cannot be read (the partial file is dropped, and the fetch must start from 0)
qboolean	CL_FilesPending (void);	// a fetch is queued or running: the level waits
void		CL_FilesLevel (unsigned serial);	// a new level: the last level's answers end
void		CL_FilesLog (int answers_waited);	// the level's kpnp.files event, just before it loads (answers_waited: the times an answer waited for the library's room)
void		CL_FilesEnd (void);		// the connection ended
void		CL_FileDiffers (const char *path);	// a file the level needs (the map) is the player's with other content: redownload names it (cl_redl_map), and the line says so

qboolean	CL_NewModelWanted (const char *name, qboolean kpnp);	// a new model format or a file beside one (.glb .md3 .frames .eject) may be downloaded: only for a new model, with no original installed (over KPNP: nor in the level's list); never a replacement of a model the player has
qboolean	CL_DownloadLine (char *text, int size);	// the running download's line for the console ("file: Nk / Mk (P%)"); false: none runs

#endif
