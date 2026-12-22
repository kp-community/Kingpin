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
sv_kpnpsnap.c: what the server tells libkpnp of the level and the world for its KPNP clients (KP-RFC 0003): the level's
declarations, then a tick of the world each frame and each client's view of it. So far a level declares its tables and
classes only, and nothing else is sent. Compiled only in a build with libkpnp.
*/
#include "sv_kpnp.h"

kpnp_result SV_KpnpDeclare (kpnp_server *svk)
{
	const kpnp_table_desc	*tables;
	const kpnp_class_desc	*classes;
	size_t					num_tables, num_classes;
	kpnp_result				r;

	// the tables first: the classes' index fields name them (7.2)
	tables = MSG_KpnpTableDescs (&num_tables);
	classes = MSG_KpnpClasses (&num_classes);
	r = kpnp_server_tables (svk, tables, num_tables);
	if (r == KPNP_OK)
		r = kpnp_server_classes (svk, classes, num_classes);
	return r;
}

kpnp_result SV_KpnpSetConfigstring (kpnp_server *svk, int index)
{
	return KPNP_E_NOT_IMPLEMENTED;
}

kpnp_result SV_KpnpStoreTick (kpnp_server *svk)
{
	return KPNP_E_NOT_IMPLEMENTED;
}

kpnp_result SV_KpnpWriteSnapshot (kpnp_server *svk, client_t *cl)
{
	return KPNP_E_NOT_IMPLEMENTED;
}
