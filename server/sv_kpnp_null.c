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
sv_kpnp_null.c: the calls of sv_kpnp.c and sv_kpnphud.c in a build without libkpnp (KP_KPNP_DIR empty): no KPNP, every
client is a protocol 32 client, the local one included, and there is no sv_kpnp setting.
*/
#include "server.h"

void SV_KpnpInit (void)
{
}

void SV_KpnpStart (qboolean local)
{
}

void SV_KpnpShutdown (qboolean reconnect)
{
}

void SV_KpnpLevel (const char *game, const char *map, const char *title, int frame_msec)
{
}

void SV_KpnpInfo (char *info)
{
}

const char *SV_KpnpConnect (client_t *cl, const client_kpnp_t *old)
{
	return "";
}

sv_door_t SV_KpnpClosedDoor (const char *text)
{
	return SV_DOOR_P32;
}

qboolean SV_KpnpOn (void)
{
	return false;
}

qboolean SV_KpnpServesWide (void)
{
	return false;
}

void SV_KpnpWideLevel (void)
{
}

int64_t SV_KpnpLevelBytes (int light, int length)
{
	return 0;
}

int SV_KpnpPing (const client_t *cl)
{
	return 0;
}

void SV_KpnpCancel (client_t *cl)
{
}

qboolean SV_KpnpDatagram (void)
{
	return false;
}

void SV_KpnpFrame (void)
{
}

qboolean SV_KpnpDrop (client_t *cl)
{
	return false;
}

void SV_KpnpKicked (client_t *cl)
{
}

int SV_KpnpSleep (int msec)
{
	return msec;
}

void SV_KpnpTick (void)
{
}

void SV_KpnpSend (client_t *cl)
{
}

void SV_KpnpMaxRate (float max)
{
}

void SV_KpnpUnit (client_t *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound)
{
}

void SV_KpnpConfigstring (int index)
{
}

void SV_KpnpTableEntry (restable_t t, int index)
{
}

void SV_KpnpHudBinding (int binding)
{
}

int SV_KpnpHudTableDeclared (void)
{
	return 0;
}

hudset_t *SV_ClientHudSet (int client, int *status)
{
	*status = KP_HUD_BAD_CLIENT;
	if (client < 0 || client >= maxclients->value || svs.clients[client].state < cs_connected)
		return NULL;
	*status = KP_HUD_NOT_SHOWN;
	return NULL;
}
