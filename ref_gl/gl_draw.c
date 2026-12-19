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

// draw.c

#include "gl_local.h"

// fonts
image_t		*draw_chars;		// pics/conchars.tga: console text
image_t		*font_alt;		// pics/conchars2.tga: capitals only (Draw_AltChar)
image_t		*font_note;		// pics/conchars3.tga: notes (Draw_NoteChar)
image_t		*font_score;		// pics/conchars_high_11x11.tga: scoreboard (Draw_ScoreChar)

// blended drawing state, defined below
static void Draw_BeginFade (float opacity);
static void Draw_EndFade (void);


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

// 2D drawing is blended, never alpha-tested: edges of scaled pictures and text stay smooth
static void Draw_BeginBlend (void)
{
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

// draws glyph (0..255) of a 16x16-cell font as an 8x8 square at (left, top), its top edge moved right by slant
static void Draw_FontCell (image_t *font, int left, int top, int glyph, int slant)
{
	const float	cellSize = 0.0625f;
	float		cellTop, cellLeft;

	cellTop = (glyph >> 4) * 0.0625f;
	cellLeft = (glyph & 15) * 0.0625f;

	GL_Bind (font->texnum);

	qglBegin (GL_QUADS);
	qglTexCoord2f (cellLeft, cellTop);
	qglVertex2f (left+slant, top);
	qglTexCoord2f (cellLeft + cellSize, cellTop);
	qglVertex2f (left+slant+8, top);
	qglTexCoord2f (cellLeft + cellSize, cellTop + cellSize);
	qglVertex2f (left+8, top+8);
	qglTexCoord2f (cellLeft, cellTop + cellSize);
	qglVertex2f (left, top+8);
	qglEnd ();
}

// draws a whole picture stretched over a width x height rectangle at (left, top)
static void Draw_PicQuad (image_t *image, int left, int top, int width, int height)
{
	GL_Bind (image->texnum);
	qglBegin (GL_QUADS);
	qglTexCoord2f (image->sl, image->tl);
	qglVertex2f (left, top);
	qglTexCoord2f (image->sh, image->tl);
	qglVertex2f (left+width, top);
	qglTexCoord2f (image->sh, image->th);
	qglVertex2f (left+width, top+height);
	qglTexCoord2f (image->sl, image->th);
	qglVertex2f (left, top+height);
	qglEnd ();
}

// draws an untextured rectangle in the current colour
static void Draw_SolidQuad (int left, int top, int width, int height)
{
	qglBegin (GL_QUADS);
	qglVertex2f (left, top);
	qglVertex2f (left+width, top);
	qglVertex2f (left+width, top+height);
	qglVertex2f (left, top+height);
	qglEnd ();
}

// draws a picture blended at the given opacity
static void Draw_FadedPic (image_t *image, int left, int top, int width, int height, float opacity)
{
	if (scrap_dirty)
		Scrap_Upload ();

	Draw_BeginFade (opacity);
	Draw_PicQuad (image, left, top, width, height);
	Draw_EndFade ();
}

// draws a picture without a fade: blended, or with r_picblend 0 its see-through edges cut by the alpha test, as the
// original game did
static void Draw_PlainPic (image_t *image, int left, int top, int width, int height)
{
	if (r_picblend->value)
	{
		Draw_FadedPic (image, left, top, width, height, 1.0f);
		return;
	}

	if (scrap_dirty)
		Scrap_Upload ();

	qglEnable (GL_ALPHA_TEST);
	Draw_PicQuad (image, left, top, width, height);
	qglDisable (GL_ALPHA_TEST);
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

Draws one 8*8 graphics character with 0 being transparent.
It can be clipped to the top of the screen to allow the console to be
smoothly scrolled off.
================
*/
void Draw_Char (int x, int y, int ch)
{
	ch &= 255;

	if ( (ch&127) == 32 )
		return;		// space

	if (y <= -8)
		return;			// totally off screen

	Draw_BeginBlend ();
	Draw_FontCell (draw_chars, x, y, ch, 0);
	qglDisable (GL_BLEND);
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
	if ( (ch&127) == 32 || y <= -8 )
		return;

	GL_TexEnv (GL_MODULATE);
	qglColor3f (tint[0], tint[1], tint[2]);
	Draw_Char (x, y, ch);
	GL_TexEnv (GL_REPLACE);
	qglColor3f (1, 1, 1);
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
	if (!rgba || (style & ~R2D_CHAR_ITALIC))
		return;

	ch &= 255;
	if ( (ch&127) == 32 || y <= -8 )
		return;

	Draw_BeginFade (rgba[3]);
	qglColor4f (rgba[0], rgba[1], rgba[2], rgba[3]);
	Draw_FontCell (draw_chars, x, y, ch, (style & R2D_CHAR_ITALIC) ? 2 : 0);
	GL_TexEnv (GL_REPLACE);
	Draw_EndFade ();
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

// switches to blended, colour-modulated drawing at the given opacity
static void Draw_BeginFade (float opacity)
{
	Draw_BeginBlend ();
	GL_TexEnv (GL_MODULATE);
	qglColor4f (1, 1, 1, opacity);
}

// back to unblended drawing with a full-intensity colour
static void Draw_EndFade (void)
{
	qglDisable (GL_BLEND);
	qglColor4f (1, 1, 1, 1);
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
	// this font only has capitals
	if ( (ch >= 'a' && ch <= 'z') || (ch >= 0xe1 && ch <= 0xfa) )
		ch -= 32;

	ch &= 255;

	if ( (ch&127) == 32 )
		return;

	if (y <= -8)
		return;

	Draw_BeginFade (1);
	Draw_FontCell (font_alt, x, y, ch, 0);
	Draw_EndFade ();
}

void Draw_NoteChar (int x, int y, int ch)
{
	ch &= 255;

	if ( (ch&127) == 32 )
		return;

	if (y <= -8)
		return;

	Draw_BeginBlend ();
	Draw_FontCell (font_note, x, y, ch, 0);
	qglDisable (GL_BLEND);
}

void Draw_ScoreChar (int x, int y, int ch, const float *color, float scale, float opacity)
{
	int		cell, cellRow, cellColumn;
	float	texTop, texLeft, texSize, quadSize;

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

	Draw_BeginFade (opacity);
	qglColor4f (color[0], color[1], color[2], opacity);

	GL_Bind (font_score->texnum);

	qglBegin (GL_QUADS);
	qglTexCoord2f (texLeft, texTop);
	qglVertex2f (x, y);
	qglTexCoord2f (texLeft + texSize, texTop);
	qglVertex2f (x+quadSize, y);
	qglTexCoord2f (texLeft + texSize, texTop + texSize);
	qglVertex2f (x+quadSize, y+quadSize);
	qglTexCoord2f (texLeft, texTop + texSize);
	qglVertex2f (x, y+quadSize);
	qglEnd ();

	GL_TexEnv (GL_REPLACE);
	Draw_EndFade ();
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
	image_t *image, *tinted;

	image = Draw_FindPic (name);
	if (!image)
		return;

	if (scrap_dirty)
		Scrap_Upload ();

	tinted = GL_TintBase (image);
	if (!tinted)
		tinted = image;

	Draw_BeginFade (rgba[3]);
	qglColor4f (rgba[0], rgba[1], rgba[2], rgba[3]);
	Draw_PicQuad (tinted, x, y, image->width, image->height);
	Draw_EndFade ();
}

/*
================
Draw_2DQuads

Refexport slot 40: count quads of four vertices, blended (added with R2D_ADDITIVE), in one batch. Each is drawn as the
triangles of its vertices 0 1 2 and 0 2 3, the colours interpolated over each. A picture is sampled clamped to its
edges, and its texture's own wrap mode is put back afterwards (a .props file or a glTF sampler may have set one;
Draw_TileClear counts on repeat). s and t run 0..1 across the picture; a picture in the scrap is sampled inside its
own rectangle, inset half a texel, with s and t clamped to 0..1 at each vertex. NULL name draws the colours alone.
A missing picture, verts NULL, count below 1 or a flag bit not defined draws nothing.
================
*/
void Draw_2DQuads (char *name, const r2dvert_t *verts, int count, unsigned flags)
{
	static const int	corners[6] = { 0, 1, 2, 0, 2, 3 };	// each quad's two triangles
	image_t				*image = NULL;
	const r2dvert_t		*quad, *end, *v;
	GLint				wrap_s = 0, wrap_t = 0;
	float				s0 = 0, s1 = 1, t0 = 0, t1 = 1, s, t;
	int					k;

	if (!verts || count < 1 || (flags & ~R2D_ADDITIVE))
		return;

	if (name)
	{
		image = Draw_FindPic (name);
		if (!image)
			return;
		if (image->scrap)
		{
			if (scrap_dirty)
				Scrap_Upload ();
			Scrap_TexelRange (image, &s0, &s1, &t0, &t1);
		}
		GL_Bind (image->texnum);
		qglGetTexParameteriv (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &wrap_s);
		qglGetTexParameteriv (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &wrap_t);
		qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F /* GL_CLAMP_TO_EDGE */);
		qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
	}
	else
		qglDisable (GL_TEXTURE_2D);

	qglEnable (GL_BLEND);
	qglBlendFunc (GL_SRC_ALPHA, (flags & R2D_ADDITIVE) ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
	GL_TexEnv (GL_MODULATE);
	qglShadeModel (GL_SMOOTH);

	qglBegin (GL_TRIANGLES);
	for (quad = verts, end = verts + (size_t)count * 4; quad < end; quad += 4)
		for (k = 0; k < 6; k++)
		{
			v = &quad[corners[k]];
			qglColor4fv (v->rgba);
			s = v->s;
			t = v->t;
			if (image && image->scrap)
			{
				s = s0 + (s < 0 ? 0 : s > 1 ? 1 : s) * (s1 - s0);
				t = t0 + (t < 0 ? 0 : t > 1 ? 1 : t) * (t1 - t0);
			}
			qglTexCoord2f (s, t);
			qglVertex2f (v->x, v->y);
		}
	qglEnd ();

	qglShadeModel (GL_FLAT);
	qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	GL_TexEnv (GL_REPLACE);
	Draw_EndFade ();
	if (image)
	{
		qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_s);
		qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_t);
	}
	else
		qglEnable (GL_TEXTURE_2D);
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
	image_t	*image;

	image = Draw_FindPic (pic);
	if (!image)
	{
		ri.Con_Printf (PRINT_ALL, "Can't find pic: %s\n", pic);
		return;
	}

	GL_Bind (image->texnum);
	qglBegin (GL_QUADS);
	qglTexCoord2f (x/64.0, y/64.0);
	qglVertex2f (x, y);
	qglTexCoord2f ( (x+w)/64.0, y/64.0);
	qglVertex2f (x+w, y);
	qglTexCoord2f ( (x+w)/64.0, (y+h)/64.0);
	qglVertex2f (x+w, y+h);
	qglTexCoord2f ( x/64.0, (y+h)/64.0 );
	qglVertex2f (x, y+h);
	qglEnd ();
}


/*
=============
Draw_Fill

Fills a box of pixels with a single color
=============
*/
void Draw_Fill (int x, int y, int width, int height, int paletteIndex)
{
	byte	*color;

	if ( (unsigned)paletteIndex > 255)
	{
		ri.Sys_Error (ERR_FATAL, "Draw_Fill: bad color");
		return;
	}

	qglDisable (GL_TEXTURE_2D);

	color = (byte *)&d_8to24table[paletteIndex];
	qglColor3f (color[0]/255.0f, color[1]/255.0f, color[2]/255.0f);
	Draw_SolidQuad (x, y, width, height);
	qglColor3f (1, 1, 1);

	qglEnable (GL_TEXTURE_2D);
}

//=============================================================================

void Draw_FillColor (int x, int y, int width, int height, float red, float green, float blue, float opacity)
{
	qglDisable (GL_TEXTURE_2D);
	Draw_BeginBlend ();
	GL_TexEnv (GL_MODULATE);
	qglColor4f (red, green, blue, opacity);

	Draw_SolidQuad (x, y, width, height);

	Draw_EndFade ();
	qglEnable (GL_TEXTURE_2D);
}



void Draw_FadeScreen (void)
{
	qglEnable (GL_BLEND);
	qglDisable (GL_TEXTURE_2D);
	qglColor4f (0, 0, 0, 0.8f);
	Draw_SolidQuad (0, 0, vid.width, vid.height);
	qglColor4f (1, 1, 1, 1);
	qglEnable (GL_TEXTURE_2D);
	qglDisable (GL_BLEND);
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

	qglBegin (GL_QUADS);
	qglTexCoord2f (0, 0);
	qglVertex2f (x, y);
	qglTexCoord2f (1, 0);
	qglVertex2f (x+width, y);
	qglTexCoord2f (1, texBottom);
	qglVertex2f (x+width, y+height);
	qglTexCoord2f (0, texBottom);
	qglVertex2f (x, y+height);
	qglEnd ();
}


// multitexture unit enums (qgl.h), set when multitexture is initialised
int		gl_texture0;
int		gl_texture1;
