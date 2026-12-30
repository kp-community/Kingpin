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
 * sv_move.h: the wide calls of the movement extension KP_DRAFT_MOVE_1 (game/kp_move.h, whose comments are their
 * rules). sv_movewide.c serves them and sv_move.c puts them in the extension's table.
 */
#ifndef SV_MOVE_H
#define SV_MOVE_H

#include "../game/kp_move.h"

int32_t KP_EXT_CALL SV_MoveWideDeclareLevel (const kp_move_wide_level_t *level);
int32_t KP_EXT_CALL SV_MoveWideSetPos (int32_t client, const kp_move_wide_pos_t *pos);
int32_t KP_EXT_CALL SV_MoveWidePmove (int32_t client, kp_move_wide_pmove_t *pm,
	const kp_move_wide_world_t *move_world);

#endif
