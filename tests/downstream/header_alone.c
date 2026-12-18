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
 * header_alone.c: the public header of the downstream modules compiled alone, as the only header of a source file
 * (tests/downstream/README.md).
 */
#include "qcommon/kpmodule.h"

int KP_HeaderAloneSize (void)
{
	return (int)(sizeof (kpmodule_t) + sizeof (refmodule_t));
}
