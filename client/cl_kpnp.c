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
cl_kpnp.c: the client's side of KPNP, the Kingpin Network Protocol (KP-RFC 0003), through libkpnp: the setting cl_kpnp
(0, the default: protocol 32 only). So far no connect word is sent, and every connection is a protocol 32 connection.
cl_kpnp_null.c stands in for this file in a build without libkpnp.
*/
#include "cl_kpnp.h"

void CL_KpnpInit (void)
{
	Cvar_Get ("cl_kpnp", "0", 0);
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
