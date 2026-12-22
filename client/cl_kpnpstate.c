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
cl_kpnpstate.c: what a KPNP connection (KP-RFC 0003) gives the client's state: the level, its tables, the snapshots, the
events and a LEGACY unit's stuffed text. So far each takes nothing. Compiled only in a build with libkpnp.
*/
#include "cl_kpnp.h"

qboolean CL_KpnpLevel (const kpnp_client_event *ev, clk_close_t *why)
{
	return true;
}

qboolean CL_KpnpTable (const kpnp_client_event *ev, clk_close_t *why)
{
	return true;
}

qboolean CL_KpnpTableSet (const kpnp_client_event *ev, clk_close_t *why)
{
	return true;
}

qboolean CL_KpnpSnapshot (const kpnp_client *client, const kpnp_client_event *ev, clk_close_t *why)
{
	return true;
}

qboolean CL_KpnpEvent (const kpnp_client_event *ev, clk_close_t *why)
{
	return true;
}

qboolean CL_KpnpStuffText (const char *text, void (*forward) (const char *command))
{
	return true;
}
