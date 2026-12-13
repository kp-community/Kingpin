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
#include "host.h"

#define HOST_WIDTH	640
#define HOST_HEIGHT	480

refexport_t	re;
viddef_t	viddef;
cvar_t		*vid_gamma, *vid_ref, *vid_fullscreen;
cvar_t		*win_allowalttab;
unsigned	sys_frame_time;

void VID_Init (void)
{
	vid_ref = Cvar_Get ("vid_ref", "gl", CVAR_ARCHIVE);
	vid_fullscreen = Cvar_Get ("vid_fullscreen", "0", CVAR_ARCHIVE);
	vid_gamma = Cvar_Get ("vid_gamma", "0.5", CVAR_ARCHIVE);
	win_allowalttab = Cvar_Get ("win_allowalttab", "1", CVAR_ARCHIVE);

	viddef.width = HOST_WIDTH;
	viddef.height = HOST_HEIGHT;
	memset (&re, 0, sizeof(re));
	re.size = sizeof(re);
	Null_GetRefAPI (&re);
	re.Init (NULL, NULL);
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
	const unsigned char	*s;
	int					i;

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		if (!cl.configstrings[i][0])
			continue;
		fprintf (f, "cs %d \"", i);
		for (s = (const unsigned char *)cl.configstrings[i]; *s; s++)
		{
			if (*s == '"' || *s == '\\')
				fprintf (f, "\\%c", *s);
			else if (*s < 0x20 || *s > 0x7e)
				fprintf (f, "\\x%02x", *s);
			else
				fputc (*s, f);
		}
		fprintf (f, "\"\n");
	}
}
