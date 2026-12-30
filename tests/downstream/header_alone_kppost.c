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
 * header_alone_kppost.c: ref_gl/kppost.h, a public header of the downstream guide, compiled alone as the only header
 * of a source file (KP-RFC 0001, section 12).
 */
#include "ref_gl/kppost.h"

#ifndef KP_HAVE_POST_PASSES
#error "kppost.h must define KP_HAVE_POST_PASSES"
#endif

int KP_HeaderAlone_kppost (void)
{
	kppostpass_t	pass = { KPPOSTPASS_INIT, .stage = KP_POST_VIEW };

	return pass.size + pass.stage + KP_POST_PARAMS + KP_POST_IMAGES + KP_POST_NAME;
}
