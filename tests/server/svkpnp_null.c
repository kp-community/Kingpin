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
 * svkpnp_null.c: svkpnp.c's calls without libkpnp: the option kpnp is refused, so none of the others is reached.
 */
#include <limits.h>
#include "../../qcommon/qcommon.h"
#include "svclient.h"

qboolean Svkpnp_Available (void)
{
	return false;
}

qboolean Svkpnp_Option (int number, const char *option)
{
	return false;
}

void Svkpnp_Word (int number, size_t request_len, char *word, size_t size)
{
	word[0] = 0;
}

svkpnp_answer_t Svkpnp_Answer (int number, const char *line, qboolean print, int now)
{
	return SVKPNP_P32;
}

void Svkpnp_Receive (int number, const byte *data, int len, int now)
{
}

svkpnp_state_t Svkpnp_Frame (int number, int now)
{
	return SVKPNP_ENDED;
}

int Svkpnp_NextDue (int number)
{
	return INT_MAX;
}

qboolean Svkpnp_Entered (int number)
{
	return false;
}

qboolean Svkpnp_Command (int number, const usercmd_t *cmd, int now)
{
	return false;
}

qboolean Svkpnp_Console (int number, const char *text)
{
	return false;
}

qboolean Svkpnp_Userinfo (int number, const char *text)
{
	return false;
}

void Svkpnp_Close (int number)
{
}

void Svkpnp_Shutdown (void)
{
}
