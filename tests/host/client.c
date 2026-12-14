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
// the headless test host's client side: no window and no input devices, the null renderer in place of ref_gl, and
// what the host reads of the client's state
#include "../../client/client.h"
#include "../replay/rrtext.h"
#include "host.h"

refexport_t	re;
viddef_t	viddef;
cvar_t		*vid_gamma, *vid_ref, *vid_fullscreen;
cvar_t		*win_allowalttab;
unsigned	sys_frame_time;

static void VID_NewWindow (int width, int height)
{
	viddef.width = width;
	viddef.height = height;
}

// host_key C: the key C (one character) goes down and up, as the keyboard would send it
static void Host_Key_f (void)
{
	int		key = (unsigned char)Cmd_Argv (1)[0];

	if (!key)
		return;
	Key_Event (key, true, (unsigned)host_time);
	Key_Event (key, false, (unsigned)host_time);
}

// the null renderer, loaded through its GetRefAPIEx as the engine loads a renderer library (win32/vid_dll.c), with
// the imports it uses
void VID_Init (void)
{
	refimport_t	ri;

	vid_ref = Cvar_Get ("vid_ref", "gl", CVAR_ARCHIVE);
	vid_fullscreen = Cvar_Get ("vid_fullscreen", "0", CVAR_ARCHIVE);
	vid_gamma = Cvar_Get ("vid_gamma", "0.5", CVAR_ARCHIVE);
	win_allowalttab = Cvar_Get ("win_allowalttab", "1", CVAR_ARCHIVE);
	Cmd_AddCommand ("host_key", Host_Key_f);

	memset (&ri, 0, sizeof(ri));
	ri.size = sizeof(ri);
	ri.abi = REFEX_ABI;
	ri.caps = REFEX_HOST_ENTITY_ANIM | REFEX_HOST_TRAIL_FX;
	ri.refdef_size = sizeof(refdef_t);
	ri.Sys_Error = Com_Error;
	ri.FS_LoadFile = FS_LoadFile;
	ri.FS_FreeFile = FS_FreeFile;
	ri.FS_Gamedir = FS_Gamedir;
	ri.Cvar_Get = Cvar_Get;
	ri.Vid_NewWindow = VID_NewWindow;
	memset (&re, 0, sizeof(re));
	re.size = sizeof(re);
	if (GetRefAPIEx (&ri, &re) != REFEX_ABI || !re.Init (NULL, NULL))
		Com_Error (ERR_FATAL, "the null renderer did not start");
}

void VID_Shutdown (void)
{
	if (re.Shutdown)
		re.Shutdown ();
	memset (&re, 0, sizeof(re));
}

void VID_CheckChanges (void)
{
}

int VID_BuildModeList (void)
{
	return 0;
}

const vidlistmode_t *VID_ListMode (int i)
{
	return NULL;
}

qboolean VID_ParseSize (const char *s, int *width, int *height)
{
	return false;
}

void Sys_SendKeyEvents (void)
{
	sys_frame_time = (unsigned)host_time;
}

void Sys_AppActivate (void)
{
}

char *Sys_GetClipboardData (void)
{
	return NULL;
}

int Sys_NumLockOn (void)
{
	return 1;
}

void IN_GrabMouse (qboolean grab)
{
}

qboolean IN_ReadMouse (int *mx, int *my)
{
	return false;
}

void IN_Stats_f (void)
{
}

int Host_ClientActive (void)
{
	return cls.state == ca_active;
}

void Host_WriteConfigstrings (FILE *f)
{
	rr_buf_t	b = { 0 };
	int			i;

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		if (!cl.configstrings[i][0])
			continue;
		RR_Printf (&b, "cs %d ", i);
		RR_PutString (&b, cl.configstrings[i]);
		RR_Printf (&b, "\n");
	}
	if (b.p)
		fwrite (b.p, 1, b.len, f);
	free (b.p);
}
