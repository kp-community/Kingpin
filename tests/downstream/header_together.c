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
 * header_together.c: the public headers of the downstream guide included together, each twice and in either order,
 * as a module's engine part includes them; every one has an include guard.
 */
#include "qcommon/qcommon.h"
#include "client/kppose.h"
#include "qcommon/kpassets.h"
#include "client/client.h"
#include "qcommon/kpmodule.h"
#include "game/q_shared.h"
#include "client/client.h"
#include "qcommon/kpassets.h"
#include "client/kppose.h"
#include "qcommon/qcommon.h"

int KP_HeaderTogether (void)
{
	return Key_StringToKeynum ("ENTER") + K_ESCAPE + KP_DOWNSTREAM_API_VERSION + KP_HAVE_ENTITY_POSE_DATA;
}
