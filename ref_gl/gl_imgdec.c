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
gl_imgdec.c: PNG / JPEG decoding for the renderer, by the decoder the engine shares (qcommon/fmt_image.c).
*/

#include "gl_imgdec.h"
#include "../qcommon/fmt_image.h"

/*
RGBA8, top row first, malloc'ed (free with free, as GL_FindImage frees LoadTGA's buffer); NULL on failure.
On failure *reason (if not NULL) points at the decoder's short reason string.
*/
unsigned char *GL_DecodeImage (const unsigned char *buf, int len, int *width, int *height, const char **reason)
{
	return IMG_DecodePNGJPEG (buf, len, width, height, reason);
}
