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
 * header_alone_kpassets.c: qcommon/kpassets.h, a public header of the downstream guide, compiled alone as the
 * only header of a source file (KP-RFC 0001, section 12).
 */
#include "qcommon/kpassets.h"

#ifndef KP_HAVE_ASSET_SOURCES
#error "kpassets.h must define KP_HAVE_ASSET_SOURCES"
#endif

int KP_HeaderAlone_kpassets (void)
{
	kpassetsource_t		source = { KPASSETSOURCE_INIT };
	kpassetsources_t	registration = { KPASSETSOURCES_INIT };
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };

	return source.size + registration.size + info.size + KP_ORIGIN_SERVER + KP_ORIGIN_LOCAL + KP_ASSETSOURCE_MODULE;
}
