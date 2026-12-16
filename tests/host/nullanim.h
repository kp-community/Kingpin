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
// the null renderer's animation declarations (nullanim.c); refimport_t and ranim_def_t come from the includer's ref.h
#ifndef NULLANIM_H
#define NULLANIM_H

void				NullAnim_Init (const refimport_t *imports);
const ranim_def_t	*NullAnim_Read (const char *model);	// NULL: no X.frames, a rejected one, or one that declares poses

#endif
