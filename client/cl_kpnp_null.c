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
cl_kpnp_null.c: the client's KPNP calls in a build without the KPNP client: no connect word is sent, every connection is
a protocol 32 connection, there is no cl_kpnp setting, and no level has part layouts or light numbers.
*/
#include "client.h"

void CL_KpnpInit (void)
{
}

void CL_KpnpWord (int request_len, char *word, int size)
{
	if (size > 0)
		word[0] = 0;
}

clk_answer_t CL_KpnpAnswer (const char *line, qboolean print)
{
	return CLK_P32;
}

qboolean CL_KpnpDatagram (void)
{
	return false;
}

void CL_KpnpFrame (void)
{
}

qboolean CL_KpnpActive (void)
{
	return false;
}

int CL_KpnpJuniorsDeclared (void)
{
	return 0;
}

qboolean CL_KpnpEntered (void)
{
	return false;
}

qboolean CL_KpnpWakeDue (void)
{
	return false;
}

uint32_t CL_KpnpConn (void)
{
	return 0;
}

void CL_KpnpCommand (const usercmd_t *cmd)
{
}

void CL_KpnpConsole (const char *text)
{
}

void CL_KpnpUserinfo (const char *info)
{
}

void CL_KpnpDisconnect (void)
{
}

const partgroup_t *CL_PartLayout (int layout, int *count)
{
	*count = 0;
	return NULL;
}

const kplight_t *CL_LightNumber (int number, int *count)
{
	*count = 0;
	return NULL;
}

qboolean CL_KpnpRecord (const char *path)
{
	Com_Printf ("KPNP demos need a build with the KPNP library\n");
	return false;
}

void CL_KpnpStopRecord (void)
{
}

qboolean CL_KpnpRecording (void)
{
	return false;
}

qboolean CL_KpnpPlay (const char *path)
{
	Com_Printf ("KPNP demos need a build with the KPNP library\n");
	return false;
}

void CL_KpnpPlayState (cl_kpnpplay_t *out)
{
	memset (out, 0, sizeof(*out));
	out->speed = 1;
	out->time_scale = 1;
}

void CL_KpnpPlaySetSpeed (float speed)
{
}

void CL_KpnpPlayStep (void)
{
}

void CL_KpnpPlayBack (void)
{
}
