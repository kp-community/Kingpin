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
 * kpnptables.c: in a build with libkpnp, the server's tables as the host declares them. kphost is linked with
 * --wrap=MSG_KpnpTableDescs, so the server's call comes here: with the setting host_kpnp_widen "NAME ENTRIES" the
 * server declares the table NAME with ENTRIES entries from its next level on, more than the engine's client holds
 * (the scene kpnp_table_bound); without it, the engine's own tables.
 */
#include "../../qcommon/qcommon.h"
#include "kpnp/kpnp.h"
#include "../../qcommon/msg_kpnp.h"

const kpnp_table_desc *__real_MSG_KpnpTableDescs (size_t *count);
const kpnp_table_desc *__wrap_MSG_KpnpTableDescs (size_t *count);

const kpnp_table_desc *__wrap_MSG_KpnpTableDescs (size_t *count)
{
	static kpnp_table_desc	wide[32];
	const kpnp_table_desc	*descs = __real_MSG_KpnpTableDescs (count);
	char					name[64];
	unsigned long long		entries;
	size_t					i;

	if (sscanf (Cvar_VariableString ("host_kpnp_widen"), "%63s %llu", name, &entries) != 2
		|| *count > sizeof(wide) / sizeof(wide[0]))
		return descs;
	memcpy (wide, descs, *count * sizeof(*descs));
	for (i = 0; i < *count; i++)
		if (!strcmp (wide[i].name, name))
			wide[i].entries = entries;
	return wide;
}
