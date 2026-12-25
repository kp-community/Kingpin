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
// the headless test host's network on Unix: the engine's unix/net_udp.c, with the functions net_queue.c replaces
// renamed out of the way
#define NET_GetPacket	NET_UdpGetPacket
#define NET_SendPacket	NET_UdpSendPacket
#define NET_Sleep		NET_UdpSleep
#include "../../unix/net_udp.c"		// NOLINT(bugprone-suspicious-include)
