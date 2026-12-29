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
 * (the scene kpnp_table_bound); without it, the engine's own tables. It is linked with --wrap=CM_NumAreas too: with
 * the setting host_areas N the loaded map is said to have N areas, so the client sizes its area bits for fewer areas
 * than the server writes, as a client whose map has fewer areas than the server's would (the scene kpnp_vis_long).
 * With --wrap=MSG_KpnpPlayerRow, the setting host_kpnp_far N adds N eighths to the x of the player's position the
 * server writes, beyond the 16 bits of a classic level (the scene kpnp_wide_classic_range); with
 * --wrap=kpnp_server_level_begin, the setting host_kpnp_movement NAME gives the server's levels that movement with no
 * identity, one the client does not know (the scene kpnp_wide_none). With --wrap=MSG_KpnpClasses, the setting
 * host_kpnp_nostate (non-zero) makes the server declare none of the player's movement state words, which its movement
 * module still keeps and sends nothing of (the scene kpnp_vehicle_withheld).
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

int __real_CM_NumAreas (void);
int __wrap_CM_NumAreas (void);

// the server sizes its frames' area bits from the count when it spawns a level, so the setting must not be on across a
// level's start: only a count below the map's, set after the start, is safe (the server's check of the sizes passes,
// and it still writes the map's own length)
int __wrap_CM_NumAreas (void)
{
	int		areas = (int)Cvar_VariableValue ("host_areas");

	return areas > 0 ? areas : __real_CM_NumAreas ();
}

void __real_MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw);
void __wrap_MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw);

void __wrap_MSG_KpnpPlayerRow (msgk_player_t *row, const player_state_t *ps, const pmwide_t *pmw)
{
	pmwide_t	far = *pmw;

	far.origin[0] += (int)Cvar_VariableValue ("host_kpnp_far");
	__real_MSG_KpnpPlayerRow (row, ps, &far);
}

const struct kpnp_class_desc *__real_MSG_KpnpClasses (int numvalues, int numstate, size_t *count);
const struct kpnp_class_desc *__wrap_MSG_KpnpClasses (int numvalues, int numstate, size_t *count);

const struct kpnp_class_desc *__wrap_MSG_KpnpClasses (int numvalues, int numstate, size_t *count)
{
	return __real_MSG_KpnpClasses (numvalues, Cvar_VariableValue ("host_kpnp_nostate") ? 0 : numstate, count);
}

kpnp_result __real_kpnp_server_level_begin (kpnp_server *s, const kpnp_level_desc *d);
kpnp_result __wrap_kpnp_server_level_begin (kpnp_server *s, const kpnp_level_desc *d);

kpnp_result __wrap_kpnp_server_level_begin (kpnp_server *s, const kpnp_level_desc *d)
{
	const char		*movement = Cvar_VariableString ("host_kpnp_movement");
	kpnp_level_desc	other = *d;

	if (!movement[0])
		return __real_kpnp_server_level_begin (s, d);
	other.movement = movement;
	other.move_id = kpnp_span_of (NULL, 0);
	return __real_kpnp_server_level_begin (s, &other);
}
