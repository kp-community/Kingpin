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
// GL_RSURF.C: surface-related refresh code
#define R_LOG_AREA	LA_MAP		// this file's prints are in this log area (R_Printf, gl_local.h)
#include <assert.h>

#include "gl_local.h"
#include "gl_core.h"
#include "gl_prof.h"

static vec3_t	modelorg;		// relative to viewpoint

// the view origin in the space of what is drawn (world: the view origin; a brush entity: in its own axes): the world shader's eye
const float *R_ModelOrg (void)
{
	return modelorg;
}

msurface_t	*r_alpha_surfaces;

// the world as an entity at the view origin (R_DrawWorld): its frame, twice the time in seconds, cycles the map's animated textures
entity_t	r_world_entity;

/*
The translucent faces of the frame are one chain (r_alpha_surfaces, sorted and drawn after the opaque ones). A face goes on it once a
frame, for whoever has it first (the world, a map overlay, a brush entity): a second visit, from a second entity with the same inline
model or from a map whose world and inline model hold one face, would chain the face to itself, and the walk of the chain would
never end. ent: the brush entity the face is drawn for, NULL for the world.
*/
static void R_ChainAlphaSurface (msurface_t *surf, struct entity_s *ent)
{
	if (surf->alpha_frame == r_framecount)
		return;
	surf->alpha_frame = r_framecount;
	surf->alpha_entity = ent;
	surf->texturechain = r_alpha_surfaces;
	r_alpha_surfaces = surf;
}

#define LIGHTMAP_BYTES 4

// the smallest lightmap page; a map's pages are this size unless one of its lightmaps needs more (GL_BeginBuildingLightmaps)
#define	BLOCK_WIDTH		128
#define	BLOCK_HEIGHT	128

int		c_visible_textures;

typedef struct
{
	int internal_format;
	int	monolightmap;		// gl_monolightmap's first letter, upper-cased, read when the map loads: the pages' format and the texels follow it
	GLint		swizzle[4];			// how the pages' texels are read (GL_TEXTURE_SWIZZLE_RGBA)
	qboolean	page_has_alpha;		// the pages' format has an alpha channel (LM_PageHasAlpha)
	int	current_lightmap_texture;

	int			*textures;			// each page's texture name, 0 while the page has no texture
	int			texture_room;		// pages textures has room for

	int			width, height;		// the size of every page of the map, in luxels
	int			*allocated;			// width ints: the rows taken in each column of the page being filled

	// the lightmap texture data needs to be kept in
	// main memory so texsubimage can update properly
	byte		*lightmap_buffer;	// 4 * width * height bytes
} gllightmapstate_t;

static gllightmapstate_t gl_lms;


static void		LM_InitBlock( void );
static void		LM_UploadBlock (void);
static qboolean	LM_AllocBlock (int w, int h, int *x, int *y);

// a lightmap page's texture name, 0 when the page has no texture
int LM_Texture (int page)
{
	return page >= 0 && page < gl_lms.texture_room ? gl_lms.textures[page] : 0;
}

// the letter the map's lightmap pages were made for; texels are written to match it
int LM_MonoLightmap (void)
{
	return gl_lms.monolightmap;
}

// the lightmap pages' format has an alpha channel
qboolean LM_PageHasAlpha (void)
{
	return gl_lms.page_has_alpha;
}

// binds a page's texture for an upload, making its name first if it has none
static void LM_BindPage (int page)
{
	int		room = gl_lms.texture_room;

	if (page >= room)
	{
		room = page + 1 > room * 2 ? page + 1 : room * 2;
		gl_lms.textures = (int *)R_Realloc (gl_lms.textures, (size_t)room * sizeof (int), "LM_BindPage");
		memset (gl_lms.textures + gl_lms.texture_room, 0, (size_t)(room - gl_lms.texture_room) * sizeof (int));
		gl_lms.texture_room = room;
	}
	if (!gl_lms.textures[page])
		gl_lms.textures[page] = GL_NewTexture ();
	GL_Bind (gl_lms.textures[page]);
}

// the pages' format for each gl_monolightmap letter (the first, upper-cased); any other value takes the last row. A
// one-channel page holds the value in red, and its swizzle reads it as luminance or intensity
typedef struct
{
	char		letter;
	GLint		internal_format;
	GLint		swizzle[4];
	qboolean	has_alpha;
	const char	*channels;		// for the developer line
} lmformat_t;

static const lmformat_t lm_formats[] = {
	{ 'A', GL_RGBA8, { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA }, true, "four channels" },
	{ 'C', GL_RGBA8, { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA }, true, "four channels" },
	{ 'I', GLC_R8, { GL_RED, GL_RED, GL_RED, GL_RED }, true, "one channel read as intensity" },
	{ 'L', GLC_R8, { GL_RED, GL_RED, GL_RED, GL_ONE }, false, "one channel read as luminance" },
	{ 0, GL_RGB8, { GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA }, false, "three channels" },
};

// the pages' format, swizzle and alpha for the map about to be built, from gl_monolightmap, named on the developer
// console
static void LM_SetPageFormat (void)
{
	const lmformat_t	*f = lm_formats;

	gl_lms.monolightmap = toupper ((unsigned char)gl_monolightmap->string[0]);
	while (f->letter && f->letter != gl_lms.monolightmap)
		f++;
	gl_lms.internal_format = f->internal_format;
	memcpy (gl_lms.swizzle, f->swizzle, sizeof (gl_lms.swizzle));
	gl_lms.page_has_alpha = f->has_alpha;
	R_Printf (PRINT_DEVELOPER, "lightmap pages: gl_monolightmap %s, %s\n", gl_monolightmap->string, f->channels);
}

// a page's texture made from w by h luxels in the pages' format, linearly filtered (bgra NULL: its texels undefined)
static void LM_PageImage (int page, int w, int h, const byte *bgra)
{
	LM_BindPage (page);
	qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	qglTexImage2D (GL_TEXTURE_2D, 0, gl_lms.internal_format, w, h, 0, GL_LIGHTMAP_FORMAT, GL_LIGHTMAP_TYPE, bgra);
	GL_TexSwizzle (gl_lms.swizzle);
}

// the page buffer and its column table are freed
static void LM_FreePageBuffer (void)
{
	free (gl_lms.allocated);
	free (gl_lms.lightmap_buffer);
	gl_lms.allocated = NULL;
	gl_lms.lightmap_buffer = NULL;
	gl_lms.width = gl_lms.height = 0;
}

// frees the lightmap state; the page textures go with the GL context
void LM_Shutdown (void)
{
	LM_FreePageBuffer ();
	R_FreeLightBlock ();
	free (gl_lms.textures);
	gl_lms.textures = NULL;
	gl_lms.texture_room = 0;
}

/*
=============================================================

	BRUSH MODELS

=============================================================
*/

static void GL_RenderLightmappedPoly( msurface_t *surf );
static void R_DrawAlphaPassLit (msurface_t *surf, image_t *image, const rwface_t *face);

// the picture of the texture's animation for the frame of the entity it is drawn on
image_t *R_TextureAnimation (const mtexinfo_t *tex, const entity_t *ent)
{
	int		c;

	if (!tex->next)
		return tex->image;

	c = ent->frame % tex->numframes;
	if (c < 0)
		c += tex->numframes;		// a frame number from the server can be negative
	while (c)
	{
		tex = tex->next;
		c--;
	}

	return tex->image;
}

#if 0
/*
=================
WaterWarpPolyVerts

Mangles the x and y coordinates in a copy of the poly
so that any drawing routine can be water warped
=================
*/
glpoly_t *WaterWarpPolyVerts (glpoly_t *p)
{
	int		i;
	float	*v, *nv;
	static byte	buffer[1024];
	glpoly_t *out;

	out = (glpoly_t *)buffer;

	out->numverts = p->numverts;
	v = p->verts[0];
	nv = out->verts[0];
	for (i=0 ; i<p->numverts ; i++, v+= VERTEXSIZE, nv+=VERTEXSIZE)
	{
		nv[0] = v[0] + 4*sin(v[1]*0.05+r_newrefdef.time)*sin(v[2]*0.05+r_newrefdef.time);
		nv[1] = v[1] + 4*sin(v[0]*0.05+r_newrefdef.time)*sin(v[2]*0.05+r_newrefdef.time);

		nv[2] = v[2];
		nv[3] = v[3];
		nv[4] = v[4];
		nv[5] = v[5];
		nv[6] = v[6];
	}

	return out;
}

/*
================
DrawGLWaterPoly

Warp the vertex coordinates
================
*/
void DrawGLWaterPoly (glpoly_t *p)
{
	int		i;
	float	*v;

	p = WaterWarpPolyVerts (p);
	qglBegin (GL_TRIANGLE_FAN);
	v = p->verts[0];
	for (i=0 ; i<p->numverts ; i++, v+= VERTEXSIZE)
	{
		qglTexCoord2f (v[3], v[4]);
		qglVertex3fv (v);
	}
	qglEnd ();
}
void DrawGLWaterPolyLightmap (glpoly_t *p)
{
	int		i;
	float	*v;

	p = WaterWarpPolyVerts (p);
	qglBegin (GL_TRIANGLE_FAN);
	v = p->verts[0];
	for (i=0 ; i<p->numverts ; i++, v+= VERTEXSIZE)
	{
		qglTexCoord2f (v[5], v[6]);
		qglVertex3fv (v);
	}
	qglEnd ();
}
#endif

/*
================
DrawGLPoly
================
*/
void DrawGLPoly (glpoly_t *p)
{
	int		i;
	float	*v;

	qglBegin (GL_POLYGON);
	v = p->verts[0];
	for (i=0 ; i<p->numverts ; i++, v+= VERTEXSIZE)
	{
		qglTexCoord2f (v[3], v[4]);
		qglVertex3fv (v);
	}
	qglEnd ();
}

// the first style slot whose value changed since the lightmap was built, or the end of the styles
static int R_ChangedStyleSlot (const msurface_t *surf)
{
	int		slot;

	for (slot = 0; slot < MAXLIGHTMAPS && surf->styles[slot] != 255; slot++)
		if (r_newrefdef.lightstyles[surf->styles[slot]].white != surf->cached_light[slot])
			break;
	return slot;
}

// the style at a slot; past the last slot counts as the end of the styles
static int R_StyleAt (const msurface_t *surf, int slot)
{
	return slot < MAXLIGHTMAPS ? surf->styles[slot] : 255;
}

// a face with a lightmap of its own: not sky or warped, and not a translucent face left unlit (Mod_LoadFaces)
qboolean R_SurfaceHasLightmap (const msurface_t *surf)
{
	return !(surf->texinfo->flags & SURF_NOLIGHTMAP) && !(surf->flags & SURF_UNLIT);
}

/*
================
R_RenderBrushPoly

A warped face, its texture tinted by its material's lighting colour when it has one
================
*/
void R_RenderBrushPoly (msurface_t *surf)
{
	const rm_wmat_t	*mat = surf->texinfo->wmat;
	float			inv_intensity = gl_state.inverse_intensity;

	c_brush_polys++;

	GL_Bind (R_TextureAnimation (surf->texinfo, currententity)->texnum);
	GL_TexEnv (GL_MODULATE);
	if (mat->differs & RMW_D_RGB)
		qglColor4f (inv_intensity * mat->rgb[0], inv_intensity * mat->rgb[1], inv_intensity * mat->rgb[2], 1.0F);
	else
		qglColor4f (inv_intensity, inv_intensity, inv_intensity, 1.0F);
	EmitWaterPolys (surf);
	GL_TexEnv (GL_REPLACE);
}


/*
================
R_RotateForBrushEntity

Puts brush entity ent's placement on the model matrix: R_RotateForEntity's turns, with pitch and roll the other
way round.
================
*/
void R_RotateForBrushEntity (entity_t *ent)
{
	GLM_Translate (GLM_MODEL, ent->origin[0], ent->origin[1], ent->origin[2]);
	GLM_Rotate (GLM_MODEL, ent->angles[1], 0, 0, 1);
	GLM_Rotate (GLM_MODEL, ent->angles[0], 0, 1, 0);
	GLM_Rotate (GLM_MODEL, ent->angles[2], 1, 0, 0);
}

// the axes of a brush entity's own space (AngleVectors of its angles), kept for the frame
static struct
{
	const entity_t	*ent;
	int				framecount;
	qboolean		rotated;
	vec3_t			fwd, right, up;
} brush_basis;

static void R_BrushBasis (const entity_t *ent)
{
	if (brush_basis.ent == ent && brush_basis.framecount == r_framecount)
		return;
	brush_basis.ent = ent;
	brush_basis.framecount = r_framecount;
	brush_basis.rotated = ent->angles[0] || ent->angles[1] || ent->angles[2];
	if (brush_basis.rotated)
	{
		vec3_t	angles;

		VectorCopy (ent->angles, angles);
		AngleVectors (angles, brush_basis.fwd, brush_basis.right, brush_basis.up);
	}
}

/*
================
R_BrushEntitySpace

A world point in the space of brush entity ent: the inverse of the transform R_RotateForBrushEntity draws it
with (relative to its origin and turned back by its angles, so (d.fwd, -d.right, d.up) for the offset d). The
view origin for its BSP walk, its translucent faces and the dynamic lights all use this one transform.
================
*/
void R_BrushEntitySpace (const entity_t *ent, const vec3_t point, vec3_t out)
{
	vec3_t	offset;

	R_BrushBasis (ent);
	VectorSubtract (point, ent->origin, offset);
	if (!brush_basis.rotated)
	{
		VectorCopy (offset, out);
		return;
	}
	out[0] = DotProduct (offset, brush_basis.fwd);
	out[1] = -DotProduct (offset, brush_basis.right);
	out[2] = DotProduct (offset, brush_basis.up);
}

// the world point of a point in the space of brush entity ent (the inverse of R_BrushEntitySpace)
static void R_BrushEntityToWorld (const entity_t *ent, const vec3_t point, vec3_t out)
{
	vec3_t	local, origin;

	R_BrushBasis (ent);
	VectorCopy (point, local);
	VectorCopy (ent->origin, origin);
	if (!brush_basis.rotated)
	{
		VectorAdd (local, origin, out);
		return;
	}
	VectorMA (origin, local[0], brush_basis.fwd, out);
	VectorMA (out, -local[1], brush_basis.right, out);
	VectorMA (out, local[2], brush_basis.up, out);
}

/*
================
R_DrawAlphaSurfaces

The translucent faces back to front (the world walk, front to back, puts each at the head of the chain), with the
translucent entities between them. The faces of brush entities are sorted in first (R_SortAlphaSurfaces) and drawn
with their entity's matrix. An entity of the translucent list (R_DrawEntitiesOnList, far to near) is drawn before the
first face that hides it from the eye; the entities no face hides come last. Only the map overlay's group and the
fixed-function pieces are drawn in legacy brackets.
================
*/
static void R_DrawAlphaSurface (msurface_t *surf, float intensity);

// the alpha function of a masked surface: GL_GEQUAL when a texture's .props gives the cutoff, else GL_GREATER (the
// cutoff itself is the material's alpha_value: the .props value, or 0.6, or 0.03 with a transparent border)
static GLenum R_AlphaTestFunc (const rm_wmat_t *mat)
{
	return (mat->differs & RMW_D_ALPHA) ? GL_GEQUAL : GL_GREATER;
}

// fixed function's alpha test of a face the alpha pass draws warped
static void R_AlphaTestOn (const rwface_t *face)
{
	qglEnable (GL_ALPHA_TEST);
	qglAlphaFunc (face->alpha_func, face->alpha_ref);
}

// the alpha test off, with the engine's default test (GL_GREATER 0.666) set again
static void R_AlphaTestOff (void)
{
	qglDisable (GL_ALPHA_TEST);
	qglAlphaFunc (GL_GREATER, 0.666f);
}

static entity_t	*alpha_space;		// the brush entity whose matrix is loaded (NULL = the world's)
static int		alpha_ents_left;	// entities of the translucent list not drawn yet

// whether the point is inside the edges of the (convex) polygon, on its plane; a warped face's polygons are tested by
// their rim (without the centre vertex and the repeated first rim vertex)
static qboolean R_PointInPoly (const glpoly_t *poly, qboolean warped, const vec3_t normal, const vec3_t point)
{
	const float	*first, *v0, *v1;
	vec3_t		edge, rel, cross;
	float		d;
	int			i, numverts, side = 0;

	first = warped ? poly->verts[1] : poly->verts[0];
	numverts = warped ? poly->numverts - 2 : poly->numverts;
	for (i = 0, v0 = first; i < numverts; i++, v0 = v1)
	{
		v1 = i + 1 < numverts ? v0 + VERTEXSIZE : first;
		VectorSubtract (v1, v0, edge);
		VectorSubtract (point, v0, rel);
		CrossProduct (edge, rel, cross);
		d = DotProduct (cross, normal);
		if (d == 0)
			continue;
		if (!side)
			side = d > 0 ? 1 : -1;
		else if ((d > 0 ? 1 : -1) != side)
			return false;
	}
	return true;
}

// whether the straight line from one world point to another passes through the surface (its polygons; the faces of
// brush entities in their entity's space)
static qboolean R_SurfaceBlocks (const msurface_t *surf, const vec3_t from, const vec3_t to)
{
	vec3_t			a, b, hit;
	float			da, db;
	const glpoly_t	*poly;

	if (surf->alpha_entity)
	{
		R_BrushEntitySpace (surf->alpha_entity, from, a);
		R_BrushEntitySpace (surf->alpha_entity, to, b);
	}
	else
	{
		VectorCopy (from, a);
		VectorCopy (to, b);
	}

	da = DotProduct (a, surf->plane->normal) - surf->plane->dist;
	db = DotProduct (b, surf->plane->normal) - surf->plane->dist;
	if (da * db > 0 || da == db)
		return false;

	VectorSubtract (b, a, hit);
	VectorMA (a, da / (da - db), hit, hit);
	for (poly = surf->polys; poly; poly = poly->next)
		if (R_PointInPoly (poly, (surf->flags & SURF_DRAWTURB) != 0, surf->plane->normal, hit))
			return true;
	return false;
}

// the middle of the surface's first polygon (a warped polygon's centre vertex), in world space
static void R_AlphaSurfaceCenter (const msurface_t *surf, vec3_t center)
{
	const glpoly_t	*poly = surf->polys;
	const float		*v;
	int				i;

	if (surf->flags & SURF_DRAWTURB)
		VectorCopy (poly->verts[0], center);
	else
	{
		VectorClear (center);
		for (i = 0, v = poly->verts[0]; i < poly->numverts; i++, v += VERTEXSIZE)
			VectorAdd (center, v, center);
		if (poly->numverts > 0)
			VectorScale (center, 1.0f / poly->numverts, center);
	}
	if (surf->alpha_entity)
		R_BrushEntityToWorld (surf->alpha_entity, center, center);
}

/*
================
R_SortAlphaSurfaces

The faces of brush entities were chained in front of the world's (the entities are drawn after the world). Each goes in
front of the first face of the chain that is between it and the eye, so a door's glass behind a window is drawn before the window.
================
*/
static void R_SortAlphaSurfaces (void)
{
	msurface_t	*s, *next, *world = NULL, **wtail = &world, *brush = NULL, **btail = &brush, **link;
	vec3_t		center;

	for (s = r_alpha_surfaces; s; s = s->texturechain)
		if (s->alpha_entity)
			break;
	if (!s)
		return;

	for (s = r_alpha_surfaces; s; s = next)
	{
		next = s->texturechain;
		s->texturechain = NULL;
		if (s->alpha_entity)
		{
			*btail = s;
			btail = &s->texturechain;
		}
		else
		{
			*wtail = s;
			wtail = &s->texturechain;
		}
	}

	r_alpha_surfaces = world;
	for (s = brush; s; s = next)
	{
		next = s->texturechain;
		R_AlphaSurfaceCenter (s, center);
		for (link = &r_alpha_surfaces; *link; link = &(*link)->texturechain)
			if (R_SurfaceBlocks (*link, r_origin, center))
				break;
		s->texturechain = *link;
		*link = s;
	}
}

// a translucent face with a lightmap is drawn lit, its lightmap in the same pass; with r_fullbright it is drawn unlit
static qboolean R_AlphaSurfaceIsLit (const msurface_t *surf)
{
	return !r_fullbright->value && !(surf->flags & SURF_OVERLAY) && R_SurfaceHasLightmap (surf);
}

// the alpha pass's blend, set again after anything that may change it
static void R_AlphaState (void)
{
	qglDisable (GL_BLEND);
	qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	qglEnable (GL_BLEND);
}

// the model matrix of the world (the identity), or of a brush entity for its faces
static void R_AlphaSpace (entity_t *ent)
{
	if (ent == alpha_space)
		return;
	GLM_Identity (GLM_MODEL);
	if (ent)
		R_RotateForBrushEntity (ent);
	alpha_space = ent;
}

static void R_DrawAlphaSurfaceInSpace (msurface_t *surf, float intensity)
{
	R_AlphaSpace (surf->alpha_entity);
	r_dlight_ent = surf->alpha_entity;		// a lit face's dynamic lights in the same space
	R_DrawAlphaSurface (surf, intensity);
	r_dlight_ent = NULL;
}

// an entity of the translucent list (without depth writes), and the translucent faces it chains (a brush model) with it
static void R_DrawAlphaEntity (r_transent_t *te, int depthmask, float intensity)
{
	msurface_t	*chained = r_alpha_surfaces, *s;

	R_AlphaSpace (NULL);
	GL_SelectTexture (GL_TEXTURE0_SGIS);		// a lit face leaves unit 1 active, and a model binds its skin on the active unit
	qglDepthMask (0);
	R_DrawTranslucentEntity (te->ent);
	te->ent = NULL;
	alpha_ents_left--;
	qglDepthMask (depthmask);
	R_AlphaState ();

	for (s = r_alpha_surfaces; s != chained; s = s->texturechain)
		R_DrawAlphaSurfaceInSpace (s, intensity);
	r_alpha_surfaces = chained;
}

// the entities of the translucent list that the surface hides from the eye
static void R_DrawEntitiesBehind (const msurface_t *surf, int depthmask, float intensity)
{
	int		i;

	for (i = 0; alpha_ents_left && i < r_num_transents; i++)
		if (r_transents[i].ent && R_SurfaceBlocks (surf, r_origin, r_transents[i].center))
			R_DrawAlphaEntity (&r_transents[i], depthmask, intensity);
}

void R_DrawAlphaSurfaces (void)
{
	msurface_t	*s, **group;
	float		intens;
	int			i, n;

	// the world's matrix: the view alone
	GLM_Identity (GLM_MODEL);
	alpha_space = NULL;
	alpha_ents_left = r_num_transents;

	R_AlphaState ();
	R_SortAlphaSurfaces ();

	// the textures are prescaled up for a better lighting range,
	// so scale it back down
	intens = gl_state.inverse_intensity;

	// the map overlay's translucent group first (before the map's translucent faces), back to front
	// (gl_rovl.c OVL_AlphaSorted), WITHOUT depth writes, so stacked layers (a static scum layer over flowing water) composite instead of the nearer
	// one hiding the rest; then the group's depth alone (colour masked), so what is drawn after it (the map's translucent faces, sprites, particles)
	// is hidden below the water as in 1999 (the 1999 trans33 / trans66 / warp faces write depth: Quake II's R_DrawAlphaSurfaces never turns it off)
	group = OVL_AlphaSorted (&n);
	if (n)
	{
		glpoly_t	*p;

		GLV_LegacyBegin ("R_DrawAlphaSurfaces");
		qglDepthMask (0);
		for (i = 0; i < n; i++)
		{
			R_DrawEntitiesBehind (group[i], 0, intens);
			R_DrawAlphaSurfaceInSpace (group[i], intens);
		}
		R_AlphaSpace (NULL);
		qglDepthMask (1);
		qglColorMask (0, 0, 0, 0);
		for (i = 0; i < n; i++)
			for (p = group[i]->polys; p; p = p->chain)
				DrawGLPoly (p);
		qglColorMask (1, 1, 1, 1);
		GLV_LegacyEnd ();
	}

	for (s=r_alpha_surfaces ; s ; s=s->texturechain)
	{
		R_DrawEntitiesBehind (s, 1, intens);
		R_DrawAlphaSurfaceInSpace (s, intens);
	}

	// the entities no face hides from the eye
	for (i = 0; alpha_ents_left && i < r_num_transents; i++)
		if (r_transents[i].ent)
			R_DrawAlphaEntity (&r_transents[i], 1, intens);
	R_AlphaSpace (NULL);
	r_num_transents = 0;

	qglDisable (GL_BLEND);

	r_alpha_surfaces = NULL;
}

// a fence: a SURF_ALPHA texture whose alpha decides which of its texels are drawn
static qboolean R_IsFence (const mtexinfo_t *ti)
{
	return (ti->flags & SURF_ALPHA) && ti->wmat->alpha == RMW_ALPHA_MASK;
}

// the picture for a face on the translucent chain. A fence animates with the frame of its brush entity, or of the
// world when it has none, as in the opaque pass. Faces flagged trans33 or trans66, and blended faces, keep their
// first picture, as in Quake II.
static image_t *R_AlphaSurfaceImage (const msurface_t *surf)
{
	const mtexinfo_t	*ti = surf->texinfo;

	if ((ti->flags & (SURF_TRANS33 | SURF_TRANS66)) || !R_IsFence (ti))
		return ti->image;
	return R_TextureAnimation (ti, surf->alpha_entity ? surf->alpha_entity : &r_world_entity);
}

// the map overlay's own draw of its water, lit, in a bracket; false when the overlay leaves the face to the alpha pass
static qboolean R_DrawAlphaOverlay (msurface_t *surf)
{
	int		drawn;

	GLV_LegacyBegin ("R_DrawAlphaOverlay");
	drawn = OVL_DrawAlpha (surf);
	GLV_LegacyEnd ();
	if (!drawn)
		return false;
	c_brush_polys++;
	PROF_COUNT (PROFC_ALPHA_SURFS, 1);
	return true;
}

// a brush entity's sky face: flat white at the alpha given, untextured and unlit
static void R_DrawFlatSky (const msurface_t *surf, float alpha)
{
	rwface_t	face = { RW_FACE_FLAT, { 1, 1, 1, alpha }, 0, 0 };

	RW_DrawFace (surf, &face);
	c_brush_polys++;
}

// the colour and alpha test of a face the alpha pass draws with its texture: the material's colour, scaled back by
// intensity when unlit (a lit face's lightmap holds that scale). A fence is alpha-tested at full opacity; any other face
// takes the material's alpha
static void R_AlphaFace (const rm_wmat_t *mat, qboolean lit, float intensity, rwface_t *face)
{
	float	scale = lit ? 1.0f : intensity;
	int		i;

	face->kind = lit ? RW_FACE_LIT : RW_FACE_UNLIT;
	for (i = 0; i < 3; i++)
		face->colour[i] = (mat->differs & RMW_D_RGB) ? scale * mat->rgb[i] : scale;
	face->colour[3] = mat->alpha_value;
	face->alpha_func = 0;
	face->alpha_ref = 0;
	if (mat->alpha == RMW_ALPHA_MASK)
	{
		face->colour[3] = 1;
		face->alpha_func = R_AlphaTestFunc (mat);
		face->alpha_ref = mat->alpha_value;
	}
}

// a warped face with fixed function, in a bracket of its own. Unit 1 goes off and unit 0 is made active first: inside the
// overlay group's bracket nothing else does that
static void R_DrawAlphaWarped (msurface_t *surf, const image_t *image, const rwface_t *face)
{
	GLV_LegacyBegin ("R_DrawAlphaWarped");
	GL_EnableMultitexture (false);
	GL_Bind (image->texnum);
	GL_TexEnv (GL_MODULATE);
	qglColor4fv (face->colour);
	if (face->alpha_func)
		R_AlphaTestOn (face);
	EmitWaterPolys (surf);
	if (face->alpha_func)
		R_AlphaTestOff ();
	GLV_LegacyEnd ();
}

// one face of the translucent chain: the map overlay's water, a brush entity's sky face, a warped face, or a lit or
// unlit face from the world's buffers
static void R_DrawAlphaSurface (msurface_t *surf, float intensity)
{
	const rm_wmat_t	*mat = surf->texinfo->wmat;
	image_t			*image;
	rwface_t		face;
	qboolean		lit;

	if ((surf->flags & SURF_OVERLAY) && R_DrawAlphaOverlay (surf))
		return;
	PROF_COUNT (PROFC_ALPHA_SURFS, 1);

	// only a brush entity's sky face reaches the alpha pass; it is drawn as R_DrawInlineBModel draws an opaque one
	if (surf->texinfo->flags & SURF_SKY)
	{
		R_DrawFlatSky (surf, mat->alpha == RMW_ALPHA_MASK ? 1 : mat->alpha_value);
		return;
	}

	image = R_AlphaSurfaceImage (surf);
	lit = R_AlphaSurfaceIsLit (surf);
	R_AlphaFace (mat, lit, intensity, &face);
	if (face.alpha_func)
		R_AlphaState ();
	if (!lit)
		c_brush_polys++;		// a lit face is counted with its lightmap (R_LightmapKind)

	if (surf->flags & SURF_DRAWTURB)
		R_DrawAlphaWarped (surf, image, &face);
	else if (lit)
		R_DrawAlphaPassLit (surf, image, &face);
	else
	{
		GL_MBind (GL_TEXTURE0_SGIS, image->texnum);
		RW_DrawFace (surf, &face);
	}
}

/*
================
DrawTextureChains

The warped faces of the world, on their textures' chains
================
*/
void DrawTextureChains (void)
{
	int			texnum;
	msurface_t	*surf;
	image_t		*image;

	c_visible_textures = 0;
	for (texnum = 0, image = gltextures; texnum < numgltextures; texnum++, image++)
	{
		if (!image->registration_sequence || !image->texturechain)
			continue;
		c_visible_textures++;

		for (surf = image->texturechain; surf; surf = surf->texturechain)
			R_RenderBrushPoly (surf);

		image->texturechain = NULL;
	}
}

// goes on the translucent chain rather than being drawn now: translucent and blended faces, and fences whose image has a
// transparent border (they do not tile: drawn in order with the rest)
qboolean R_SurfaceIsTranslucent (const msurface_t *surf)
{
	const mtexinfo_t	*ti = surf->texinfo;

	if (ti->flags & (SURF_TRANS33 | SURF_TRANS66))
		return true;
	if (R_IsFence (ti) && ti->image->alpha_border)
		return true;
	return ti->wmat->alpha == RMW_ALPHA_BLEND;
}

// a fence drawn in the opaque pass: the picture it is drawn with has transparent texels
static qboolean R_IsOpaqueFence (const msurface_t *surf, const image_t *image)
{
	return R_IsFence (surf->texinfo) && image->has_alpha;
}

// the alpha a world or brush-entity draw gives a texture without alpha: 0.25 for a translucent entity, unless drawn unlit
static float R_SurfaceColourAlpha (void)
{
	if ((currententity->flags & RF_TRANSLUCENT) && !(currententity->renderfx2 & RF2_SURF_ALPHA))
		return 0.25f;
	return 1;
}

/*
=================
R_DrawInlineBModel
=================
*/
void R_DrawInlineBModel (void)
{
	int			surfnum, lightnum;
	cplane_t	*plane;
	float		dist;
	msurface_t	*surf;
	dlight_t	*light;
	qboolean	unlit = (currententity->renderfx2 & RF2_SURF_ALPHA) != 0;

	// dynamic lights on the model, in the model's own space
	r_dlight_ent = currententity;
	if (!gl_flashblend->value && currentmodel->firstnode >= 0)		// (a negative one is a model without nodes)
	{
		for (lightnum = 0, light = r_newrefdef.dlights; lightnum < r_newrefdef.num_dlights; lightnum++, light++)
		{
			vec3_t	lightOrigin;

			R_DlightOrigin (light, lightOrigin);
			R_MarkLights (light, lightOrigin, 1u << lightnum, currentmodel->nodes + currentmodel->firstnode);
		}
	}

	surf = &currentmodel->surfaces[currentmodel->firstmodelsurface];

	if (currententity->flags & RF_TRANSLUCENT)
		qglEnable (GL_BLEND);

	if (unlit)
	{
		qglDisable (GL_BLEND);
		qglBlendFunc (GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		qglEnable (GL_BLEND);
	}

	RW_BeginEntity ();

	for (surfnum = 0; surfnum < currentmodel->nummodelsurfaces; surfnum++, surf++)
	{
		if (surf->flags & SURF_HIDDEN)
			continue;

		// only the faces turned towards the viewer
		plane = surf->plane;
		dist = DotProduct (modelorg, plane->normal) - plane->dist;

		if (((surf->flags & SURF_PLANEBACK) && (dist < -BACKFACE_EPSILON)) ||
			(!(surf->flags & SURF_PLANEBACK) && (dist > BACKFACE_EPSILON)))
		{
			if (R_SurfaceIsTranslucent (surf))
			{
				R_ChainAlphaSurface (surf, currententity);
			}
			else if (surf->flags & SURF_DRAWTURB)
			{
				// a warped face: fixed function, with unit 1 off and unit 0 active (in the alpha pass's overlay group
				// this bracket is nested, and a lit face before it leaves unit 1 active)
				GLV_LegacyBegin ("R_DrawInlineBModel");
				GL_EnableMultitexture (false);
				R_RenderBrushPoly (surf);
				GLV_LegacyEnd ();
			}
			else if (surf->texinfo->flags & SURF_SKY)
			{
				R_DrawFlatSky (surf, R_SurfaceColourAlpha ());
			}
			else
			{
				GL_RenderLightmappedPoly (surf);
			}
		}
	}

	RW_Flush ();

	if (unlit || (currententity->flags & RF_TRANSLUCENT))
		qglDisable (GL_BLEND);

	r_dlight_ent = NULL;
}


// a visible map overlay surface (gl_rovl.c OVL_Draw) takes the branch R_RecursiveWorldNode gives an opaque or blended BSP face
void R_DrawOverlaySurface (msurface_t *surf)
{
	if ( surf->texinfo->wmat->alpha == RMW_ALPHA_BLEND )
	{
		// the overlay's translucent group (sorted, no depth writes); the map's chain only if the group cannot take it
		if ( !OVL_QueueAlpha( surf ) )
			R_ChainAlphaSurface (surf, NULL);
	}
	else
		GL_RenderLightmappedPoly( surf );
}

// how many dynamic lights touch the surface, for the profiler (only when it is on)
static void GL_CountDlights (const msurface_t *surf)
{
	unsigned	lightbits = surf->dlightbits;
	int			count = 0;

	if (!prof_enabled)
		return;
	// clear the lowest set bit until none is left
	while (lightbits)
	{
		lightbits &= lightbits - 1;
		count++;
	}
	PROF_COUNT (PROFC_SURF_DLIT, 1);
	if (count <= 4)
		PROF_COUNT (PROFC_DLIT_1 + (count ? count - 1 : 0), 1);
	else if (count <= 8)
		PROF_COUNT (PROFC_DLIT_5_8, 1);
	else
		PROF_COUNT (PROFC_DLIT_9UP, 1);
}

// true when surf was marked for a rebuild from the current styles; the mark is cleared and its cached style values are
// forgotten
static qboolean R_TakeRecache (msurface_t *surf)
{
	int		slot;

	if (!(surf->flags & SURF_RECACHE))
		return false;
	surf->flags &= ~SURF_RECACHE;
	for (slot = 0; slot < MAXLIGHTMAPS && surf->styles[slot] != 255; slot++)
		surf->cached_light[slot] = -99999.0;
	return true;
}

/*
================
R_LightmapKind

What a lit surface needs this frame, in *kind; false when a bucket takes it, or when it cannot be drawn: an overlay
surface without a CPU lightmap that is lit or has a changed style. A surface marked SURF_RECACHE loses the mark and
its cached style values.
================
*/
static qboolean R_LightmapKind (msurface_t *surf, image_t *image, rwdefer_t *kind)
{
	// lit by a dynamic light only when the face takes them; a face that takes none stays in its bucket
	qboolean	marked = surf->dlightframe == r_framecount;
	qboolean	dlit = marked && RW_TakesDlights (surf->texinfo);
	int			style;

	if (WL_Queue (surf, image))
		return false;
	if ((surf->flags & SURF_OVL_GPU) && (dlit || !RW_Plain (surf)))
		return false;
	if (dlit)
		GL_CountDlights (surf);
	else if (marked)
		PROF_COUNT (PROFC_SPEC_SURFS, 1);
	c_brush_polys++;

	if (R_TakeRecache (surf))
	{
		*kind = dlit ? RW_DEFER_STYLE_DYNAMIC : RW_DEFER_STYLE;
		return true;
	}
	style = R_StyleAt (surf, R_ChangedStyleSlot (surf));
	if ((style == 255 && !dlit) || !gl_dynamic->value || !R_SurfaceHasLightmap (surf))
	{
		*kind = RW_DEFER_PAGE;
		return !RW_Add (surf, image, surf->lightmaptexturenum);
	}
	*kind = (style >= 32 || style == 0) && !dlit ? RW_DEFER_STYLE : RW_DEFER_DYNAMIC;
	return true;
}

// the page surf's lightmap is built in with its dynamic lights: the dynamic page for a BSP face, and for a map
// overlay face OVL_DynamicPage's page, of the size of the face's own page
static int R_DynamicPage (const msurface_t *surf)
{
	return (surf->flags & SURF_OVERLAY) ? OVL_DynamicPage (surf) : LM_DYNAMIC_PAGE;
}

// surf's lightmap built and uploaded at its place: in its own page from its styles alone, with its dynamic lights left
// out and its style values cached, or in its dynamic page with its dynamic lights; returns the page
int R_RebuildLightmap (msurface_t *surf, qboolean own_page)
{
	int		lm_width = (surf->extents[0] >> 4) + 1, lm_height = (surf->extents[1] >> 4) + 1;
	int		page = own_page ? surf->lightmaptexturenum : R_DynamicPage (surf);
	int		dlight_frame = surf->dlightframe;
	byte	*block = R_LightmapScratch (lm_width * lm_height);

	PROF_BEGIN (PROF_LMBUILD);
	if (own_page)
		surf->dlightframe = 0;
	R_BuildLightMap (surf, block, lm_width * 4);
	surf->dlightframe = dlight_frame;
	if (own_page)
		R_SetCacheState (surf);
	RW_UploadLightmap (surf, page, block);
	PROF_END (PROF_LMBUILD);
	if (own_page)
		PROF_COUNT (PROFC_SURF_STYLE, 1);
	return page;
}

// the page surf is drawn from, after the rebuilds its kind needs
static int R_RebuildForKind (msurface_t *surf, rwdefer_t kind)
{
	if (kind & RW_DEFER_STYLE)
		R_RebuildLightmap (surf, true);
	if (!(kind & RW_DEFER_DYNAMIC))
		return surf->lightmaptexturenum;
	return R_RebuildLightmap (surf, false);
}

// image on unit 0 (clamped in t for SURF_CLAMP_T) and lightmap page on unit 1, for a draw of surf one at a time; the
// page is counted for r_speeds
void R_BindLitSurface (const msurface_t *surf, const image_t *image, int page)
{
	PROF_COUNT (PROFC_WORLD_IMMEDIATE, 1);
	GL_MBind (GL_TEXTURE0_SGIS, image->texnum);
	if (surf->flags & SURF_CLAMP_T)
		qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GLC_CLAMP_TO_EDGE);
	GL_MBind (GL_TEXTURE1_SGIS, LM_Texture (page));
	RW_CountPage (page);
}

// the texture's wrap in t back to repeat after a SURF_CLAMP_T surface's draw
void R_UnclampLitSurface (const msurface_t *surf)
{
	if (!(surf->flags & SURF_CLAMP_T))
		return;
	GL_SelectTexture (GL_TEXTURE0_SGIS);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
}

// surf deferred to the traversal's end (RW_Defer), unless its dynamic lights go into a page of its own size (a map
// overlay face's, R_DynamicPage): the deferred draws rebuild into the dynamic page only
static qboolean R_Defer (msurface_t *surf, image_t *image, rwdefer_t kind)
{
	if ((kind & RW_DEFER_DYNAMIC) && R_DynamicPage (surf) != LM_DYNAMIC_PAGE)
		return false;
	return RW_Defer (surf, image, kind);
}

// a lit surface of the world, an overlay or a brush entity: into a bucket or deferred to the traversal's end, or else
// drawn at once by the world's draw (the page alone with gl_lightmap)
static void GL_RenderLightmappedPoly_ (msurface_t *surf, image_t *image)
{
	rwdefer_t	kind;

	if (!R_LightmapKind (surf, image, &kind) || R_Defer (surf, image, kind))
		return;
	R_BindLitSurface (surf, image, R_RebuildForKind (surf, kind));
	RW_DrawSurface (surf, image, gl_lightmap->value != 0, R_SurfaceColourAlpha ());
	R_UnclampLitSurface (surf);
}

static void GL_RenderLightmappedPoly( msurface_t *surf )
{
	image_t		*image = R_TextureAnimation (surf->texinfo, currententity);
	qboolean	fence = R_IsOpaqueFence (surf, image);

	PROF_BEGIN (PROF_LMPOLY);
	if (fence)
		RW_AlphaTest (R_AlphaTestFunc (surf->texinfo->wmat), surf->texinfo->wmat->alpha_value);
	GL_RenderLightmappedPoly_ (surf, image);
	if (fence)
		RW_AlphaTest (0, 0);
	PROF_END (PROF_LMPOLY);
}

// the alpha pass's lit face with image: its lightmap rebuilt and uploaded as the world's, then drawn at once as face says
static void R_DrawAlphaPassLit (msurface_t *surf, image_t *image, const rwface_t *face)
{
	rwdefer_t	kind;

	if (!R_LightmapKind (surf, image, &kind))
		return;
	R_BindLitSurface (surf, image, R_RebuildForKind (surf, kind));
	RW_DrawFace (surf, face);
	R_UnclampLitSurface (surf);
}

/*
=================
R_DrawBrushModel
=================
*/
static void R_DrawBrushModel_ (entity_t *ent);
void R_DrawBrushModel (entity_t *e)
{
	PROF_COUNT (PROFC_BRUSH_MODELS, 1);
	PROF_BEGIN (PROF_BRUSHMODEL);
	R_DrawBrushModel_ (e);
	PROF_END (PROF_BRUSHMODEL);
}

static void R_DrawBrushModel_ (entity_t *ent)
{
	vec3_t		mins, maxs;
	int			axis;
	qboolean	rotated;

	if (currentmodel->nummodelsurfaces == 0)
		return;

	currententity = ent;

	// a rotated model is bounded by its radius around the origin
	rotated = (ent->angles[0] || ent->angles[1] || ent->angles[2]);
	if (rotated)
	{
		for (axis = 0; axis < 3; axis++)
		{
			mins[axis] = ent->origin[axis] - currentmodel->radius;
			maxs[axis] = ent->origin[axis] + currentmodel->radius;
		}
	}
	else
	{
		VectorAdd (ent->origin, currentmodel->mins, mins);
		VectorAdd (ent->origin, currentmodel->maxs, maxs);
	}

	if (R_CullBox (mins, maxs))
		return;

	R_BrushEntitySpace (ent, r_newrefdef.vieworg, modelorg);

	GLM_Push (GLM_MODEL);
	R_RotateForBrushEntity (ent);
	R_DrawInlineBModel ();
	GLM_Pop (GLM_MODEL);
}

/*
=============================================================

	WORLD MODEL

=============================================================
*/

/*
================
R_AreaVisible

Whether an area is drawn: its bit in the view's area bits; every area without area bits, and every area past their
length (r_newrefdef.areabytes, set by R_CopyRefdef)
================
*/
qboolean R_AreaVisible (int area)
{
	const byte	*bits = r_newrefdef.areabits;

	return !bits || (area >> 3) >= r_newrefdef.areabytes || (bits[area >> 3] & (1 << (area & 7)));
}

/*
================
R_WorldNodeSurfaces

The surfaces of a node the world's walk has passed, on the side of its plane the eye is on (side_flag: 0 or
SURF_PLANEBACK): each one visible this frame goes on its chain or is drawn
================
*/
static void R_WorldNodeSurfaces (mnode_t *node, int side_flag)
{
	int			count;
	msurface_t	*surf;
	image_t		*image;

	for (count = node->numsurfaces, surf = r_worldmodel->surfaces + node->firstsurface; count; count--, surf++)
	{
		// faces the map overlay replaces: it may draw its own geometry in their place
		if (surf->flags & SURF_HIDDEN)
		{
			if ((surf->flags & SURF_HIDDEN_OVL) && surf->visframe == r_framecount && (surf->flags & SURF_PLANEBACK) == side_flag)
				OVL_DrawHosted (surf);
			continue;
		}

		// every reflective surface of a walked node, visible or not
		if (surf->texinfo->wmat->refl_strength > 0 && refl_count < MAX_REFL_LIST)
			refl_list[refl_count++] = surf;

		if (surf->visframe != r_framecount)
			continue;
		if ((surf->flags & SURF_PLANEBACK) != side_flag)
			continue;

		if (surf->texinfo->flags & SURF_SKY)
		{
			// only widens the sky box bounds
			R_AddSkySurface (surf);
		}
		else if (R_SurfaceIsTranslucent (surf))
		{
			R_ChainAlphaSurface (surf, NULL);
		}
		else if (!(surf->flags & SURF_DRAWTURB))
		{
			GL_RenderLightmappedPoly (surf);
		}
		else
		{
			// a warped face: on its (animated) texture's chain
			image = R_TextureAnimation (surf->texinfo, &r_world_entity);
			surf->texturechain = image->texturechain;
			image->texturechain = surf;
		}
	}
}

/*
================
R_RecursiveWorldNode

The world's walk from node down, on the map's walk stack: a node's near side first, then its own surfaces, then its
far side; a node or leaf is skipped when it is solid, outside the visible set or outside the view
================
*/
void R_RecursiveWorldNode (mnode_t *node)
{
	mwalk_t		*walk = r_worldmodel->walk;
	const int	room = r_worldmodel->nodedepth;
	int			top = 0, count, side;
	qboolean	in_view;
	cplane_t	*plane;
	msurface_t	**mark;
	mleaf_t		*leaf;
	float		dist;

	for (;;)
	{
		in_view = node->contents != CONTENTS_SOLID && node->visframe == r_visframecount && !R_CullBox (node->minmaxs, node->minmaxs + 3);
		if (in_view && node->contents == -1)
		{
			// a node: the side of its plane the eye is on first, while the node waits on the stack for the rest
			plane = node->plane;
			dist = plane->type <= PLANE_Z ? modelorg[plane->type] - plane->dist : DotProduct (modelorg, plane->normal) - plane->dist;
			side = dist >= 0 ? 0 : 1;
			if (top > room)
			{
				ri.Sys_Error (ERR_DROP, "R_RecursiveWorldNode: the walk is deeper than the node tree of %s", r_worldmodel->name);
				return;
			}
			walk[top].node = node;
			walk[top].side = side;
			top++;
			node = node->children[side];
			continue;
		}

		if (in_view)
		{
			// a leaf: its surfaces are visible, unless a closed door hides its area
			leaf = (mleaf_t *)node;
			count = R_AreaVisible (leaf->area) ? leaf->nummarksurfaces : 0;
			for (mark = leaf->firstmarksurface; count > 0; count--, mark++)
				(*mark)->visframe = r_framecount;
		}

		// back to the last node whose near side is done: its surfaces, then its far side
		if (!top)
			return;
		top--;
		node = walk[top].node;
		side = walk[top].side;
		R_WorldNodeSurfaces (node, side ? SURF_PLANEBACK : 0);
		node = node->children[!side];
	}
}


/*
=============
R_ApplyHideFaces

Diagnostic: r_hidefaces "id id ..." hides faces by index into the world model's surface
array (the face lump order; inline models share it). Re-applied when the cvar changes or a map loads. Sky faces are refused (they
only feed the sky bounds); an id out of range or not a number is reported and ignored.
=============
*/
static void R_ApplyHideFaces (void)
{
	static cvar_t	*r_hidefaces;
	static int		applied_seq = -1;
	static model_t	*applied_model;
	const char		*p;
	char			*end;
	long			id;
	int				i, n = 0;

	if (!r_hidefaces)
		r_hidefaces = ri.Cvar_Get ("r_hidefaces", "", 0);
	if (!r_worldmodel || (!r_hidefaces->modified && applied_seq == registration_sequence && applied_model == r_worldmodel))
		return;
	r_hidefaces->modified = false;
	applied_seq = registration_sequence;
	applied_model = r_worldmodel;

	for (i = 0; i < r_worldmodel->numsurfaces; i++)
		r_worldmodel->surfaces[i].flags &= ~SURF_HIDDEN_DIAG;

	for (p = r_hidefaces->string; *p; )
	{
		while (*p == ' ' || *p == ',')
			p++;
		if (!*p)
			break;
		id = strtol (p, &end, 10);
		if (end == p)
		{
			R_Printf (PRINT_ALL, "r_hidefaces: \"%s\" is not a face number (rest ignored)\n", p);
			break;
		}
		p = end;
		if (id < 0 || id >= r_worldmodel->numsurfaces)
		{
			R_Printf (PRINT_ALL, "r_hidefaces: face %ld out of range (0..%d)\n", id, r_worldmodel->numsurfaces - 1);
			continue;
		}
		if (r_worldmodel->surfaces[id].texinfo->flags & SURF_SKY)
		{
			R_Printf (PRINT_ALL, "r_hidefaces: face %ld is sky (not hidden)\n", id);
			continue;
		}
		r_worldmodel->surfaces[id].flags |= SURF_HIDDEN_DIAG;
		n++;
	}
	if (n)
		R_Printf (PRINT_ALL, "r_hidefaces: %d faces hidden\n", n);
}

/*
=============
R_DrawWorld
=============
*/
void R_DrawWorld (void)
{
	R_ApplyHideFaces ();
	OVL_Frame ();

	if (r_newrefdef.rdflags & (RDF_NOWORLDMODEL | RDF_NOWORLDMODELALPHA))
		return;

	// currententity is the world while the world is drawn, and stays on it afterwards
	memset (&r_world_entity, 0, sizeof (r_world_entity));
	r_world_entity.frame = (int)(r_newrefdef.time * 2);
	VectorCopy (r_newrefdef.vieworg, r_world_entity.origin);
	currententity = &r_world_entity;

	if (!r_drawworld->value)
		return;

	currentmodel = r_worldmodel;

	VectorCopy (r_newrefdef.vieworg, modelorg);
	refl_count = 0;

	R_ClearSkyBox ();

	RW_Begin ();
	R_RecursiveWorldNode (r_worldmodel->nodes);
	OVL_Draw ();
	RW_Flush ();

	// the rest is fixed function, from a white colour and unit 0 GL_REPLACE
	GLV_LegacyBegin ("R_DrawWorld");
	qglColor3f (1, 1, 1);
	GL_TexEnv (GL_REPLACE);

	OVL_DrawRelief ();
	DrawTextureChains ();

	// the sky box is never fogged
	qglDisable (GL_FOG);
	R_DrawSkyBox ();
	if (R_FogOn ())
		qglEnable (GL_FOG);
	GLV_LegacyEnd ();
}


/*
===============
R_MarkLeaves

Mark the leaves and nodes that are in the PVS for the current
cluster
===============
*/
void R_MarkLeaves (void)
{
	byte	*pvs;
	mnode_t	*node;
	int		i, cluster;
	mleaf_t	*leaf;

	if (r_oldviewcluster == r_viewcluster && r_oldviewcluster2 == r_viewcluster2 && !r_novis->value && r_viewcluster != -1)
		return;

	// development aid: keep the current marking while moving around
	if (gl_lockpvs->value)
		return;

	r_visframecount++;
	r_oldviewcluster = r_viewcluster;
	r_oldviewcluster2 = r_viewcluster2;

	if (r_novis->value || r_viewcluster == -1 || !r_worldmodel->vis)
	{
		// everything is visible
		for (i = 0; i < r_worldmodel->numleafs; i++)
			r_worldmodel->leafs[i].visframe = r_visframecount;
		for (i = 0; i < r_worldmodel->numnodes; i++)
			r_worldmodel->nodes[i].visframe = r_visframecount;
		return;
	}

	pvs = Mod_ViewPVS (r_viewcluster, r_viewcluster2, r_worldmodel);

	for (i = 0, leaf = r_worldmodel->leafs; i < r_worldmodel->numleafs; i++, leaf++)
	{
		cluster = leaf->cluster;
		if (cluster == -1)
			continue;
		if (!(pvs[cluster >> 3] & (1 << (cluster & 7))))
			continue;

		// the leaf and its parents, up to the first already marked
		for (node = (mnode_t *)leaf; node && node->visframe != r_visframecount; node = node->parent)
			node->visframe = r_visframecount;
	}
}



/*
=============================================================================

  LIGHTMAP ALLOCATION

=============================================================================
*/

static void LM_InitBlock( void )
{
	memset( gl_lms.allocated, 0, gl_lms.width * sizeof( gl_lms.allocated[0] ) );
}

// pages 1 .. n-1 hold the static lightmaps of the loaded map
int LM_NumPages( void )
{
	return gl_lms.current_lightmap_texture;
}

// uploads the page being filled as a texture and moves on to the next page
static void LM_UploadBlock (void)
{
	LM_PageImage (gl_lms.current_lightmap_texture, gl_lms.width, gl_lms.height, gl_lms.lightmap_buffer);
	if (LM_OutOfVideoMemory ())
		LM_NoVideoMemory ();
	gl_lms.current_lightmap_texture++;
}

// the position of a block of w by h luxels on the page being filled; false when the page has no room for it, or a page
// could never hold it
static qboolean LM_AllocBlock (int w, int h, int *x, int *y)
{
	int		i, j;
	int		best, best2;

	best = gl_lms.height;

	for (i=0 ; i<gl_lms.width-w ; i++)
	{
		best2 = 0;

		for (j=0 ; j<w ; j++)
		{
			if (gl_lms.allocated[i+j] >= best)
				break;
			if (gl_lms.allocated[i+j] > best2)
				best2 = gl_lms.allocated[i+j];
		}
		if (j == w)
		{	// this is a valid spot
			*x = i;
			*y = best = best2;
		}
	}

	if (best + h > gl_lms.height)
		return false;

	for (i=0 ; i<w ; i++)
		gl_lms.allocated[*x + i] = best + h;

	return true;
}

/*
================
GL_BuildPolygonFromSurface
================
*/
void GL_BuildPolygonFromSurface(msurface_t *fa)
{
	int			i, lindex, lnumverts;
	medge_t		*pedges, *r_pedge;
	float		*vec;
	float		s, t;
	float		(*lmvecs)[4] = R_LightmapVecs (fa);
	glpoly_t	*poly;
	vec3_t		total;

// reconstruct the polygon
	pedges = currentmodel->edges;
	lnumverts = fa->numedges;

	VectorClear (total);
	//
	// draw texture
	//
	poly = Mod_Alloc (sizeof(glpoly_t) + (lnumverts-4) * VERTEXSIZE*sizeof(float));
	poly->next = fa->polys;
	poly->flags = fa->flags;
	fa->polys = poly;
	poly->numverts = lnumverts;

	for (i=0 ; i<lnumverts ; i++)
	{
		lindex = currentmodel->surfedges[fa->firstedge + i];

		if (lindex > 0)
		{
			r_pedge = &pedges[lindex];
			vec = currentmodel->vertexes[r_pedge->v[0]].position;
		}
		else
		{
			r_pedge = &pedges[-lindex];
			vec = currentmodel->vertexes[r_pedge->v[1]].position;
		}
		s = DotProduct (vec, fa->texinfo->vecs[0]) + fa->texinfo->vecs[0][3];
		s /= fa->texinfo->image->width;

		t = DotProduct (vec, fa->texinfo->vecs[1]) + fa->texinfo->vecs[1][3];
		t /= fa->texinfo->image->height;

		VectorAdd (total, vec, total);
		VectorCopy (vec, poly->verts[i]);
		poly->verts[i][3] = s;
		poly->verts[i][4] = t;

		//
		// lightmap texture coordinates
		//
		s = DotProduct (vec, lmvecs[0]) + lmvecs[0][3];
		s -= fa->texturemins[0];
		s += fa->light_s*16;
		s += 8;
		s /= gl_lms.width*16; //fa->texinfo->texture->width;

		t = DotProduct (vec, lmvecs[1]) + lmvecs[1][3];
		t -= fa->texturemins[1];
		t += fa->light_t*16;
		t += 8;
		t /= gl_lms.height*16; //fa->texinfo->texture->height;

		poly->verts[i][5] = s;
		poly->verts[i][6] = t;
	}

	poly->numverts = lnumverts;

}

/*
========================
GL_MaxLightmapSide

The most luxels a lightmap page is wide or tall: the largest power of two the video driver's largest texture holds, and
at least BLOCK_WIDTH, the size the pages have always been made at whatever the driver reports
========================
*/
int GL_MaxLightmapSide (void)
{
	int		side = BLOCK_WIDTH;

	while (side <= glcaps.max_texture_size / 2)
		side *= 2;
	return side;
}

/*
========================
GL_LightmapFits

Whether a lightmap of w by h luxels is one a page the video driver can make holds: a page is wider than its widest
lightmap (LM_AllocBlock), and as tall as its tallest or taller
========================
*/
qboolean GL_LightmapFits (int w, int h)
{
	int		most = GL_MaxLightmapSide ();

	return w > 0 && w < most && h > 0 && h <= most;
}

// the size of a lightmap page of the map being built
void LM_PageSize (int *w, int *h)
{
	*w = gl_lms.width;
	*h = gl_lms.height;
}

/*
========================
GL_CreateSurfaceLightmap
========================
*/
void GL_CreateSurfaceLightmap (msurface_t *surf)
{
	int		smax, tmax;
	byte	*base;

	if (surf->flags & (SURF_DRAWSKY|SURF_DRAWTURB))
		return;

	smax = (surf->extents[0]>>4)+1;
	tmax = (surf->extents[1]>>4)+1;

	if ( !LM_AllocBlock( smax, tmax, &surf->light_s, &surf->light_t ) )
	{
		LM_UploadBlock ();
		LM_InitBlock();
		if ( !LM_AllocBlock( smax, tmax, &surf->light_s, &surf->light_t ) )
		{
			ri.Sys_Error( ERR_DROP, "Consecutive calls to LM_AllocBlock(%d,%d) failed\n", smax, tmax );
			return;
		}
	}

	surf->lightmaptexturenum = gl_lms.current_lightmap_texture;

	base = gl_lms.lightmap_buffer;
	base += (surf->light_t * gl_lms.width + surf->light_s) * LIGHTMAP_BYTES;

	R_SetCacheState( surf );
	R_BuildLightMap (surf, base, gl_lms.width*LIGHTMAP_BYTES);
}


// every light style at full
lightstyle_t *GL_NeutralStyles (void)
{
	static lightstyle_t		neutral_styles[MAX_LIGHTSTYLES];
	int						i;

	if (!neutral_styles[0].white)
		for (i = 0; i < MAX_LIGHTSTYLES; i++)
		{
			neutral_styles[i].rgb[0] = 1;
			neutral_styles[i].rgb[1] = 1;
			neutral_styles[i].rgb[2] = 1;
			neutral_styles[i].white = 3;
		}
	return neutral_styles;
}

/*
==================
LM_SizePages

All the pages of a map have one size, as large as its widest and tallest lightmaps need: a power of two from BLOCK_WIDTH
and BLOCK_HEIGHT up, wider than the widest lightmap (LM_AllocBlock) and at least as tall as the tallest. Each of those
lightmaps is one GL_LightmapFits takes, so the page is no larger than GL_MaxLightmapSide. The page buffer and its column
table are made again when the size changes.
==================
*/
static void LM_SizePages (int widest, int tallest)
{
	int		w = BLOCK_WIDTH, h = BLOCK_HEIGHT;

	while (w <= widest)
		w *= 2;
	while (h < tallest)
		h *= 2;
	if (!BSP_CountFits (w, LIGHTMAP_BYTES) || !BSP_CountFits (h, w * LIGHTMAP_BYTES))
		Mod_NoMemory ();
	if (w == gl_lms.width && h == gl_lms.height)
		return;

	LM_FreePageBuffer ();
	gl_lms.allocated = (int *)calloc ((size_t)w, sizeof (int));
	gl_lms.lightmap_buffer = (byte *)calloc ((size_t)w * h, LIGHTMAP_BYTES);
	if (!gl_lms.allocated || !gl_lms.lightmap_buffer)
		Mod_NoMemory ();
	gl_lms.width = w;
	gl_lms.height = h;
}

/*
==================
GL_BeginBuildingLightmaps

The lightmaps of the map are built next: widest by tallest luxels is the largest of the faces that get one (0 by 0: none).
==================
*/
void GL_BeginBuildingLightmaps (model_t *model, int widest, int tallest)
{
	byte	*blank_page;

	R_FreeLightBlock ();
	LM_SizePages (widest, tallest);
	LM_InitBlock ();

	r_framecount = 1;		// no cached dynamic lights

	// the previous map's environment images are set again by SetSky / SetEnvironmentMap
	refl_window_image = NULL;
	env_spec_image = NULL;
	env_refl_image = NULL;
	env_model_image = NULL;

	GL_EnableMultitexture (true);
	GL_SelectTexture (GL_TEXTURE1_SGIS);

	// neutral styles while the lightmaps are built, so they are not rebuilt when first seen
	r_newrefdef.lightstyles = GL_NeutralStyles ();

	gl_lms.current_lightmap_texture = 1;
	LM_SetPageFormat ();

	// the dynamic lightmap page
	blank_page = (byte *)calloc ((size_t)gl_lms.width * gl_lms.height, LIGHTMAP_BYTES);
	if (!blank_page)
		Mod_NoMemory ();
	LM_PageImage (0, gl_lms.width, gl_lms.height, blank_page);
	free (blank_page);
	if (LM_OutOfVideoMemory ())
		LM_NoVideoMemory ();
}

/*
=======================
GL_EndBuildingLightmaps
=======================
*/
// deletes the texture of every lightmap page but the first `pages`: the ones an earlier, larger map left, or all of
// them for 0
static void LM_FreeUnusedPages (int pages)
{
	int		page;

	for (page = pages; page < gl_lms.texture_room; page++)
		if (gl_lms.textures[page])
		{
			GL_DeleteTexture (gl_lms.textures[page]);
			gl_lms.textures[page] = 0;
		}
}

void GL_EndBuildingLightmaps (void)
{
	LM_UploadBlock ();
	OVL_BuildPages (currentmodel);		// the map overlay's lightmap pages follow the BSP's
	LM_FreeUnusedPages (LM_NumPages () + OVL_NumPages (currentmodel));
	GL_EnableMultitexture( false );
	RW_Build (currentmodel);
}

// a map overlay's lightmap page (its combined static page, or with bgra NULL its dynamic page), made as a BSP page is
void LM_UploadOverlayPage (int page, int w, int h, const byte *bgra)
{
	LM_PageImage (page, w, h, bgra);
}

// the error flags the driver holds are read (at most 32: a lost context can report one for ever): true when one of
// them is GL_OUT_OF_MEMORY
qboolean LM_OutOfVideoMemory (void)
{
	GLenum		err;
	qboolean	out = false;
	int			i;

	for (i = 0; i < 32 && (err = qglGetError ()) != GL_NO_ERROR; i++)
		if (err == GL_OUT_OF_MEMORY)
			out = true;
	return out;
}

// the map's lighting textures (its page textures and the world shader's style textures) and the world's buffers are
// deleted
void LM_FreeMap (void)
{
	RW_Free ();
	LM_FreeUnusedPages (0);
}

// the map's GL memory is given back now, the rest of the map when the refused model is freed (Mod_Free)
_Noreturn void LM_NoVideoMemory (void)
{
	LM_FreeMap ();
	GL_EnableMultitexture (false);
	ri.Sys_Error (ERR_DROP, "Mod_LoadBrushModel: not enough video memory for map %s", currentmodel->name);
	abort ();
}

