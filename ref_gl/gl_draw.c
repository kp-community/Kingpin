/*
Copyright (C) 1997-2001 Id Software, Inc.
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

// gl_draw.c: the 2D drawing, queued on the quad queue (gl_quad.c) and drawn with the base programs (gl_env.c)

#include "gl_local.h"
#include "gl_core.h"

// fonts
image_t		*draw_chars;		// pics/conchars.tga: console text
image_t		*font_alt;		// pics/conchars2.tga: capitals only (Draw_AltChar)
image_t		*font_note;		// pics/conchars3.tga: notes (Draw_NoteChar)
image_t		*font_score;		// pics/conchars_high_11x11.tga: scoreboard (Draw_ScoreChar)

static const float	draw_white[4] = { 1, 1, 1, 1 };

// a 2D quad: its screen edges, how far its top edge is moved right (slant), and its texture corners
typedef struct
{
	float	left, top, right, bottom, slant;
	float	sl, tl, sh, th;
} drawquad_t;


/*
** Small drawing helpers
*/

// binds a font texture; sharp fonts are switched to nearest sampling
static void Draw_LoadFont (image_t *font, qboolean sharp)
{
	GL_Bind (font->texnum);
	if (sharp)
	{
		qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	}
}

// The queue state of a 2D draw: texnum drawn with the GLE_ flags in env (0: the colour alone), blended or not, no
// depth test. GLE_ATEST cuts alpha of 0.666 or less, as the original game did.
static glqstate_t Draw_State (unsigned texnum, int env, qboolean blend)
{
	glqstate_t	st;

	memset (&st, 0, sizeof (st));
	st.texnum = texnum;
	st.env = env;
	st.alpha_ref = 0.666f;
	st.blend_src = blend ? GL_SRC_ALPHA : GL_ONE;
	st.blend_dst = blend ? GL_ONE_MINUS_SRC_ALPHA : GL_ZERO;
	st.depth_write = 1;
	return st;
}

// Queues count quads of four vertices each, in pieces no larger than the queue holds. count comes from the host: below 1
// queues nothing.
static void Draw_QueueVerts (const glqstate_t *st, const r2dvert_t *verts, int count)
{
	glqvert_t	*out;
	int			piece, i;

	for ( ; count > 0; count -= piece, verts += (size_t)piece * 4)
	{
		piece = count < GLQ_MaxQuads () ? count : GLQ_MaxQuads ();
		out = GLQ_Quads (st, piece);
		if (!out)
			return;
		for (i = 0; i < piece * 4; i++)
		{
			out[i].xyz[0] = verts[i].x;
			out[i].xyz[1] = verts[i].y;
			out[i].xyz[2] = 0;
			out[i].st[0] = verts[i].s;
			out[i].st[1] = verts[i].t;
			memcpy (out[i].rgba, verts[i].rgba, sizeof (out[i].rgba));
		}
	}
}

// queues one quad in one colour
static void Draw_QueueQuad (const glqstate_t *st, const drawquad_t *q, const float *rgba)
{
	r2dvert_t	v[4] = {
		{ q->left + q->slant, q->top, q->sl, q->tl },
		{ q->right + q->slant, q->top, q->sh, q->tl },
		{ q->right, q->bottom, q->sh, q->th },
		{ q->left, q->bottom, q->sl, q->th },
	};
	int			k;

	for (k = 0; k < 4; k++)
		memcpy (v[k].rgba, rgba, sizeof (v[k].rgba));
	Draw_QueueVerts (st, v, 1);
}

// a width x height rectangle at (left, top); its texture corners are 0 for the caller to set
static drawquad_t Draw_Rect (float left, float top, float width, float height)
{
	drawquad_t	q = { left, top, left + width, top + height, 0, 0, 0, 0, 0 };

	return q;
}

// a whole picture stretched over a width x height rectangle at (left, top)
static drawquad_t Draw_PicRect (const image_t *image, int left, int top, int width, int height)
{
	drawquad_t	q = Draw_Rect (left, top, width, height);

	q.sl = image->sl;
	q.tl = image->tl;
	q.sh = image->sh;
	q.th = image->th;
	return q;
}

// glyph (0..255) of a 16x16-cell font as an 8x8 square at (left, top)
static drawquad_t Draw_FontCell (int left, int top, int glyph)
{
	drawquad_t	q = Draw_Rect (left, top, 8, 8);

	q.sl = (glyph & 15) * 0.0625f;
	q.tl = (glyph >> 4) * 0.0625f;
	q.sh = q.sl + 0.0625f;
	q.th = q.tl + 0.0625f;
	return q;
}

// queues character ch of st's font at (x, y); a space, or a character wholly above the screen, draws nothing
static void Draw_QueueChar (const glqstate_t *st, int x, int y, int ch, const float *rgba)
{
	drawquad_t	q;

	ch &= 255;
	if ( (ch&127) == 32 || y <= -8 )
		return;

	q = Draw_FontCell (x, y, ch);
	Draw_QueueQuad (st, &q, rgba);
}

// queues the quad of a picture, uploading the scrap first when a picture was added to it
static void Draw_QueuePic (const glqstate_t *st, const drawquad_t *q, const float *rgba)
{
	if (scrap_dirty)
		Scrap_Upload ();
	Draw_QueueQuad (st, q, rgba);
}

// queues a picture blended at the given opacity
static void Draw_FadedPic (image_t *image, int left, int top, int width, int height, float opacity)
{
	const float	rgba[4] = { 1, 1, 1, opacity };
	glqstate_t	st = Draw_State (image->texnum, GLE_TEXTURE, true);
	drawquad_t	q = Draw_PicRect (image, left, top, width, height);

	Draw_QueuePic (&st, &q, rgba);
}

// queues a picture without a fade: blended, or with r_picblend 0 its see-through edges cut by the alpha test, as the
// original game did
static void Draw_PlainPic (image_t *image, int left, int top, int width, int height)
{
	glqstate_t	st;
	drawquad_t	q;

	if (r_picblend->value)
	{
		Draw_FadedPic (image, left, top, width, height, 1.0f);
		return;
	}
	st = Draw_State (image->texnum, GLE_TEXTURE | GLE_REPLACE | GLE_ATEST, false);
	q = Draw_PicRect (image, left, top, width, height);
	Draw_QueuePic (&st, &q, draw_white);
}


/*
===============
Draw_InitLocal
===============
*/
void Draw_InitLocal (void)
{
	// console and HUD fonts; the small ones are not filtered so they stay sharp
	draw_chars = GL_FindImage ("pics/conchars.tga", it_pic);
	if (!draw_chars)
		draw_chars = r_notexture;
	Draw_LoadFont (draw_chars, true);

	font_alt = GL_FindImage ("pics/conchars2.tga", it_pic);
	if (!font_alt)
		font_alt = draw_chars;
	Draw_LoadFont (font_alt, true);

	font_note = GL_FindImage ("pics/conchars3.tga", it_pic);
	if (!font_note)
		font_note = draw_chars;
	Draw_LoadFont (font_note, true);

	// the large scoreboard font keeps the default (smoothed) filtering
	font_score = GL_FindImage ("pics/conchars_high_11x11.tga", it_pic);
	if (!font_score)
		font_score = draw_chars;
	Draw_LoadFont (font_score, false);
}



/*
================
Draw_Char

Queues one 8x8 console character, blended. A space, or a character wholly above the screen, draws nothing.
================
*/
void Draw_Char (int x, int y, int ch)
{
	glqstate_t	st = Draw_State (draw_chars->texnum, GLE_TEXTURE | GLE_REPLACE, true);

	Draw_QueueChar (&st, x, y, ch, draw_white);
}

/*
================
Draw_CharColor

Refexport slot 36: Draw_Char tinted by rgb (0..1), the way Draw_ScoreChar colours its font.
The console draws its warnings and errors with it.
================
*/
void Draw_CharColor (int x, int y, int ch, const float *tint)
{
	const float	rgba[4] = { tint[0], tint[1], tint[2], 1 };
	glqstate_t	st = Draw_State (draw_chars->texnum, GLE_TEXTURE, true);

	Draw_QueueChar (&st, x, y, ch, rgba);
}

/*
================
Draw_CharStyle

Refexport slot 41: Draw_CharColor with an opacity (rgba[3]) and a style: R2D_CHAR_ITALIC slants the character, its top
edge moved right by a quarter of its height. rgba NULL or a style bit not defined draws nothing.
================
*/
void Draw_CharStyle (int x, int y, int ch, const float *rgba, unsigned style)
{
	glqstate_t	st = Draw_State (draw_chars->texnum, GLE_TEXTURE, true);
	drawquad_t	q;

	if (!rgba || (style & ~R2D_CHAR_ITALIC))
		return;
	if ( (ch&127) == 32 || y <= -8 )
		return;

	q = Draw_FontCell (x, y, ch & 255);
	q.slant = (style & R2D_CHAR_ITALIC) ? 2 : 0;
	Draw_QueueQuad (&st, &q, rgba);
}

/*
=============
Draw_FindPic
=============
*/
image_t	*Draw_FindPic (char *name)
{
	image_t *gl;
	char	fullname[MAX_QPATH];

	if (name[0] != '/' && name[0] != '\\')
	{
		Com_sprintf (fullname, sizeof(fullname), "pics/%s.pcx", name);
		gl = GL_FindImage (fullname, it_pic);
	}
	else
		gl = GL_FindImage (name+1, it_pic);

	return gl;
}

/*
=============
Draw_GetPicSize
=============
*/
void Draw_GetPicSize (int *w, int *h, char *pic)
{
	image_t *gl;

	gl = Draw_FindPic (pic);
	if (!gl)
	{
		*w = *h = -1;
		return;
	}
	*w = gl->width;
	*h = gl->height;
}

void Draw_StretchPicFaded (int x, int y, int width, int height, char *name, float opacity)
{
	image_t *image;

	image = Draw_FindPic (name);
	if (!image)
	{
		ri.Con_Printf (PRINT_ALL, "Can't find pic: %s\n", name);
		return;
	}

	Draw_FadedPic (image, x, y, width, height, opacity);
}

void Draw_AltChar (int x, int y, int ch)
{
	glqstate_t	st = Draw_State (font_alt->texnum, GLE_TEXTURE, true);

	// this font only has capitals
	if ( (ch >= 'a' && ch <= 'z') || (ch >= 0xe1 && ch <= 0xfa) )
		ch -= 32;

	Draw_QueueChar (&st, x, y, ch, draw_white);
}

void Draw_NoteChar (int x, int y, int ch)
{
	glqstate_t	st = Draw_State (font_note->texnum, GLE_TEXTURE | GLE_REPLACE, true);

	Draw_QueueChar (&st, x, y, ch, draw_white);
}

void Draw_ScoreChar (int x, int y, int ch, const float *color, float scale, float opacity)
{
	const float	rgba[4] = { color[0], color[1], color[2], opacity };
	glqstate_t	st = Draw_State (font_score->texnum, GLE_TEXTURE, true);
	drawquad_t	q;
	int			cell, cellRow, cellColumn;
	float		texTop, texLeft, texSize, quadSize;

	// the font starts at the space character, 11 cells per row
	cell = (ch & 127) - 32;
	if (cell <= 0)
		return;

	if (y <= -11)
		return;

	cellRow = cell / 11;
	cellColumn = cell % 11;
	texTop = cellRow * 0.08984375;		// 23/256 cell pitch
	texLeft = cellColumn * 0.08984375;
	texSize = 0.08695652;				// 2/23 of a cell's texture extent

	quadSize = scale * 22;

	q = Draw_Rect (x, y, quadSize, quadSize);
	q.sl = texLeft;
	q.tl = texTop;
	q.sh = texLeft + texSize;
	q.th = texTop + texSize;
	Draw_QueueQuad (&st, &q, rgba);
}

void Draw_PicFaded (int x, int y, char *name, float opacity)
{
	image_t *image;

	image = Draw_FindPic (name);
	if (!image)
		return;

	Draw_FadedPic (image, x, y, image->width, image->height, opacity);
}

/*
================
Draw_PicColor

Refexport slot 38: the picture recoloured by brightness. Each texel draws as its largest
channel times rgba[0..2] (0..1); its alpha is multiplied by rgba[3].
================
*/
void Draw_PicColor (int x, int y, char *name, const float *rgba)
{
	image_t		*image, *tinted;
	glqstate_t	st;
	drawquad_t	q;

	image = Draw_FindPic (name);
	if (!image)
		return;

	if (scrap_dirty)
		Scrap_Upload ();

	tinted = GL_TintBase (image);
	if (!tinted)
		tinted = image;
	st = Draw_State (tinted->texnum, GLE_TEXTURE, true);
	q = Draw_PicRect (tinted, x, y, image->width, image->height);
	Draw_QueueQuad (&st, &q, rgba);
}

/*
================
Draw_2DQuads

Refexport slot 40: count quads of four vertices, each drawn as the triangles 0 1 2 and 0 2 3, blended (added with
R2D_ADDITIVE). s and t run 0..1 across the picture, clamped at its edges or repeated with R2D_REPEAT. NULL name draws
the colours alone. A missing picture, NULL verts, count below 1 or an unknown flag draws nothing.
================
*/
void Draw_2DQuads (char *name, const r2dvert_t *verts, int count, unsigned flags)
{
	image_t		*image;
	glqstate_t	st = Draw_State (0, 0, true);
	GLint		wrap_s = 0, wrap_t = 0, wrap = (flags & R2D_REPEAT) ? GL_REPEAT : 0x812F /* GL_CLAMP_TO_EDGE */;

	if (!verts || count < 1 || (flags & ~(R2D_ADDITIVE | R2D_REPEAT)))
		return;
	if (flags & R2D_ADDITIVE)
		st.blend_dst = GL_ONE;

	if (!name)
	{
		Draw_QueueVerts (&st, verts, count);
		return;
	}

	image = Draw_FindPic (name);
	if (!image)
		return;
	st.texnum = image->texnum;
	st.env = GLE_TEXTURE;

	// quads already queued are drawn with the texture's own wrap mode; these with the one asked for, which is put back
	// after them
	GLQ_Flush ();
	GL_Bind (image->texnum);
	qglGetTexParameteriv (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &wrap_s);
	qglGetTexParameteriv (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &wrap_t);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);

	Draw_QueueVerts (&st, verts, count);
	GLQ_Flush ();

	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_s);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_t);
}

void Draw_StretchPic (int x, int y, int width, int height, char *name)
{
	image_t *image;

	image = Draw_FindPic (name);
	if (!image)
	{
		ri.Con_Printf (PRINT_ALL, "Can't find pic: %s\n", name);
		return;
	}

	Draw_PlainPic (image, x, y, width, height);
}


/*
=============
Draw_Pic
=============
*/
void Draw_Pic (int x, int y, char *name)
{
	image_t *image;

	image = Draw_FindPic (name);
	if (!image)
	{
		ri.Con_Printf (PRINT_ALL, "Can't find pic: %s\n", name);
		return;
	}

	Draw_PlainPic (image, x, y, image->width, image->height);
}

/*
=============
Draw_TileClear

This repeats a 64*64 tile graphic to fill the screen around a sized down
refresh window.
=============
*/
void Draw_TileClear (int x, int y, int w, int h, char *pic)
{
	image_t		*image;
	glqstate_t	st;
	drawquad_t	q;

	image = Draw_FindPic (pic);
	if (!image)
	{
		ri.Con_Printf (PRINT_ALL, "Can't find pic: %s\n", pic);
		return;
	}

	st = Draw_State (image->texnum, GLE_TEXTURE | GLE_REPLACE, false);
	q = Draw_Rect (x, y, w, h);
	q.sl = x/64.0;
	q.tl = y/64.0;
	q.sh = (x+w)/64.0;
	q.th = (y+h)/64.0;
	Draw_QueueQuad (&st, &q, draw_white);
}


/*
=============
Draw_Fill

Fills a box of pixels with a single color
=============
*/
void Draw_Fill (int x, int y, int width, int height, int paletteIndex)
{
	const byte	*color;
	float		rgba[4] = { 0, 0, 0, 1 };
	glqstate_t	st = Draw_State (0, 0, false);
	drawquad_t	q = Draw_Rect (x, y, width, height);
	int			i;

	if ( (unsigned)paletteIndex > 255)
	{
		ri.Sys_Error (ERR_FATAL, "Draw_Fill: bad color");
		return;
	}

	color = (const byte *)&d_8to24table[paletteIndex];
	for (i = 0; i < 3; i++)
		rgba[i] = color[i]/255.0f;
	Draw_QueueQuad (&st, &q, rgba);
}

//=============================================================================

void Draw_FillColor (int x, int y, int width, int height, float red, float green, float blue, float opacity)
{
	const float	rgba[4] = { red, green, blue, opacity };
	glqstate_t	st = Draw_State (0, 0, true);
	drawquad_t	q = Draw_Rect (x, y, width, height);

	Draw_QueueQuad (&st, &q, rgba);
}



void Draw_FadeScreen (void)
{
	static const float	rgba[4] = { 0, 0, 0, 0.8f };
	glqstate_t			st = Draw_State (0, 0, true);
	drawquad_t			q = Draw_Rect (0, 0, vid.width, vid.height);

	Draw_QueueQuad (&st, &q, rgba);
}


//====================================================================


/*
=============
Draw_StretchRaw
=============
*/
void Draw_StretchRaw (int x, int y, int width, int height, int cols, int rows, byte *data)
{
	static unsigned			rgbaFrame[256*256];
	int			texRow, texColumn, texRows, sourceRow;
	int			sourceColumn, columnStep;
	float		rowScale, texBottom;
	byte		*sourceLine;
	glqstate_t	st = Draw_State (0, GLE_TEXTURE | GLE_REPLACE, false);
	drawquad_t	q;

	// the frame is uploaded into texture 0, so a frame still queued is drawn first
	GLQ_Flush ();
	GL_Bind (0);

	// taller frames are squashed into 256 texture rows; columns always map to 256
	if (rows <= 256)
	{
		rowScale = 1;
		texRows = rows;
	}
	else
	{
		rowScale = rows / 256.0f;
		texRows = 256;
	}
	texBottom = rows * rowScale / 256;
	columnStep = cols * 0x10000 / 256;		// 16.16 fixed point

	for (texRow = 0; texRow < texRows; texRow++)
	{
		unsigned	*texLine = &rgbaFrame[texRow*256];

		sourceRow = (int)(texRow * rowScale);
		if (sourceRow > rows)
			break;
		sourceLine = data + cols * sourceRow;
		sourceColumn = columnStep >> 1;
		for (texColumn = 0; texColumn < 256; texColumn++, sourceColumn += columnStep)
			texLine[texColumn] = r_rawpalette[sourceLine[sourceColumn >> 16]];
	}
	qglTexImage2D (GL_TEXTURE_2D, 0, 3, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgbaFrame);

	// unfiltered, so video frames stay crisp
	qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

	q = Draw_Rect (x, y, width, height);
	q.sh = 1;
	q.th = texBottom;
	Draw_QueueQuad (&st, &q, draw_white);
}


// multitexture unit enums (qgl.h), set when multitexture is initialised
int		gl_texture0;
int		gl_texture1;
