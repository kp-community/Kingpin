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
// disable data conversion warnings

#if 0
#pragma warning(disable : 4244)     // MIPS
#pragma warning(disable : 4136)     // X86
#pragma warning(disable : 4051)     // ALPHA
#endif

#ifdef _WIN32
#  include <windows.h>
#endif

#include <stdio.h>

#include <GL/gl.h>
#ifdef _WIN32
#include <GL/glu.h>
#else
// what <windows.h> brings in on Windows and the renderer uses
#include <ctype.h>
#ifndef max
#define max(a, b)	(((a) > (b)) ? (a) : (b))
#endif
#ifndef min
#define min(a, b)	(((a) < (b)) ? (a) : (b))
#endif
#endif
#include <math.h>

#define KPLOG_REF		// the renderer logs through its own table (qcommon/kplog.h)
#include "ref.h"
#include "../qcommon/qfiles.h"
#include "../qcommon/q_shsys.h"

// defined in the renderer
_Noreturn void	Sys_Error (char *error, ...) KP_PRINTF (1, 2);
double	Sys_Seconds (void);		// the same clock in seconds, at the performance counter's resolution
float	frand (void);				// 0 to 1


#include "qgl.h"

#include "ref_version.h"
#include "kppost.h"		// post passes: a module's renderer part gets them through this header

// up / down
#define	PITCH	0

// left / right
#define	YAW		1

// fall over
#define	ROLL	2


typedef struct
{
	int			width, height;			// coordinates from main game
} viddef_t;

extern	viddef_t	vid;


/*

  skins will be outline flood filled and mip mapped
  pics and sprites with alpha will be outline flood filled
  pic won't be mip mapped

  model skin
  sprite frame
  wall texture
  pic

*/

typedef enum
{
	it_skin,		// 0: model skins, effect textures
	it_kp_1,		// 1: the particle texture
	it_wall,		// 2: world textures
	it_pic,			// 3: 2D pics, never mipmapped
	it_sky,			// 4: sky faces, never mipmapped
	it_kp_5,		// 5: reserved
	it_sprite		// 6: sprite frames, .mdx and registered skins
} imagetype_t;

// passed as plain numbers by the world and sky loaders
#define	IT_ALPHA_WALL	7		// world textures with SURF_ALPHA (one level, sized and light-scaled as the other world textures)

typedef struct image_s
{
	char	name[MAX_QPATH];			// game path, including extension
	imagetype_t	type;
	int		width, height;				// source image
	int		upload_width, upload_height;	// after power of two and picmip
	int		registration_sequence;		// 0 = free
	struct msurface_s	*texturechain;	// for sort-by-texture world drawing
	int		texnum;						// gl texture binding
	float	sl, tl, sh, th;				// 0,0 - 1,1 unless part of the scrap
	qboolean	scrap;
	qboolean	has_alpha;
	qboolean	alpha_border;				// a world texture with alpha whose edges are transparent all round (a picture that does not tile)
	qboolean	hires;						// the pixels came from the hires/ overlay (marked H by imagelist)

	int		filter_min, filter_mag;		// a glTF sampler's NEAREST filters, kept when gl_texturemode changes; 0 = the engine's mode
	qboolean	single_level;				// uploaded with its first level only (an alpha wall or an alpha texture): sampled without mipmaps
	void		*props;					// the image's own X.props (an rm_propset_t, gl_rmprops.c), NULL when it has none
	int			pbr;					// a pbr upload (PBR_IMG_*: 1 colour, 2 normal, 3 data, 4 environment, 5 water ripple normal)
	int			levels;					// mip levels uploaded (pbr uploads)
	float		lin_mean;				// environment images: the mean linear luminance (0 otherwise)
	struct image_s	*tint;				// pictures: the cached brightness copy used by Draw_PicColor (freed with this image), or NULL
	struct image_s	*tint_of;			// a brightness copy: the picture it was made from
	qboolean	pending;				// r_async: the file is being loaded on the loader thread; texnum is the missing-texture picture's, width and height are the file's
	qboolean	from_pixels;			// made by RegisterImageRGBA, not loaded from a file: the same name may be made again
} image_t;

#define		MAX_GLTEXTURES	1024

// the page a lightmap that holds for one draw is built into (dynamic lights, an animated style)
#define	LM_DYNAMIC_PAGE		0

//===================================================================

typedef enum
{
	rserr_ok,

	rserr_invalid_fullscreen,
	rserr_invalid_mode,

	rserr_unknown
} rserr_t;

#include "gl_model.h"

void GL_BeginRendering (int *x, int *y, int *width, int *height);
void GL_EndRendering (void);

void GL_SetDefaultState( void );
void GL_UpdateSwapInterval( void );

extern	float	gldepthmin, gldepthmax;

typedef struct
{
	float	x, y, z;
	float	s, t;
	float	r, g, b;
} glvert_t;


#define	MAX_LBM_HEIGHT		480

#define BACKFACE_EPSILON	0.01


//====================================================

extern	image_t		gltextures[MAX_GLTEXTURES];
extern	int			numgltextures;


extern	image_t		*r_notexture;
extern	image_t		*r_particletexture;
extern	image_t		*r_lasertexture;
extern	image_t		*draw_chars, *font_alt, *font_note, *font_score;	// the fonts (gl_draw.c)
extern	entity_t	*currententity;
extern	entity_t	r_world_entity;		// the world as an entity (gl_rsurf.c, R_DrawWorld)
extern	model_t		*currentmodel;
extern	int			r_visframecount;
extern	int			r_framecount;
extern	cplane_t	frustum[4];
extern	int			c_brush_polys, c_alias_polys;


extern	int			gl_filter_min, gl_filter_max;

//
// view origin
//
extern	vec3_t	vup;
extern	vec3_t	vpn;
extern	vec3_t	vright;
extern	vec3_t	r_origin;
extern	vec3_t	lightspot;

//
// screen size info
//
extern	refdef_t	r_newrefdef;
extern	int		r_viewcluster, r_viewcluster2, r_oldviewcluster, r_oldviewcluster2;

extern	cvar_t	*r_norefresh;
// view weapon hand, specular highlights, damage skins
extern	cvar_t	*r_lefthand;
extern	cvar_t	*r_painskins;
extern	cvar_t	*gl_specular;
extern	cvar_t	*r_drawentities;
extern	cvar_t	*r_drawworld;
extern	cvar_t	*r_speeds;
extern	cvar_t	*r_fullbright;
extern	cvar_t	*r_novis;
extern	cvar_t	*r_nocull;
extern	cvar_t	*r_lerpmodels;

extern	cvar_t	*r_lightlevel;	// FIXME: This is a HACK to get the client's light level

extern cvar_t	*gl_vertex_arrays;

extern cvar_t	*gl_ext_swapinterval;
extern cvar_t	*gl_ext_palettedtexture;
qboolean	RW_TakesDlights (const struct mtexinfo_s *ti);	// gl_rworld.c: dynamic lights light the surface
// model lighting, reflections and debugging
extern cvar_t	*r_directional_lighting;
extern cvar_t	*r_gunflashlight;
extern cvar_t	*r_lightkeephue;
extern cvar_t	*r_glowpulse;
extern cvar_t	*r_picblend;
extern cvar_t	*r_debug_lighting;
extern cvar_t	*r_showbbox;
extern cvar_t	*r_sfx_pause;
extern cvar_t	*gl_test_specular;

// textures
extern cvar_t	*gl_maxtexsize;
extern cvar_t	*r_detail_alpha;

extern float	framerate;		// frames per second, from the last R_RenderView

extern cvar_t	*gl_ext_pointparameters;
extern cvar_t	*gl_ext_compiled_vertex_array;

extern cvar_t	*gl_particle_min_size;
extern cvar_t	*gl_particle_max_size;
extern cvar_t	*gl_particle_size;
extern cvar_t	*gl_particle_att_a;
extern cvar_t	*gl_particle_att_b;
extern cvar_t	*gl_particle_att_c;

extern	cvar_t	*gl_nosubimage;
extern	cvar_t	*gl_bitdepth;
extern	cvar_t	*gl_mode;
extern	cvar_t	*gl_debug;		// 1: the driver's debug messages of severity high and medium go to the log, 2: all (gl_debug.c)
extern	cvar_t	*gl_lightmap;
extern	cvar_t	*gl_shadows;
extern	cvar_t	*gl_shadowstyle;		// 0 = Kingpin 1.21 shadows (opaque), 1 = the community patch's (blended, fading with height)
extern	cvar_t	*gl_dynamic;
extern  cvar_t  *gl_monolightmap;
extern  cvar_t  *r_worldshader;		// 1: world lighting per pixel (gl_rworld.c); a map overlay turns it on for its map
extern  cvar_t  *r_finelightmaps;	// 1: a map's fine lightmaps (DECOUPLED_LM) where it has them, when the map is loaded
extern	cvar_t	*gl_nobind;
extern	cvar_t	*gl_round_down;
extern	cvar_t	*gl_picmip;
extern	cvar_t	*gl_skymip;
extern	cvar_t	*gl_showtris;
extern	cvar_t	*gl_finish;
extern	cvar_t	*gl_ztrick;
extern	cvar_t	*gl_clear;
extern	cvar_t	*gl_cull;
extern	float	reftime;		// renderer clock, seconds
extern	double	refclock;		// the same clock at full precision: what the effects measure their frame time with
extern	int		refclock_game;	// refclock is the game time (r_sfx_gametime), a float

// seconds from an earlier refclock value to this frame's
#define R_ClockSince(then)	(refclock_game ? (float)refclock - (float)(then) : (float)(refclock - (then)))
extern	cvar_t	*gl_poly;
extern	cvar_t	*gl_texsort;
extern	cvar_t	*gl_polyblend;
extern	cvar_t	*gl_flashblend;
extern	cvar_t	*gl_lightmaptype;
extern	cvar_t	*gl_modulate;
extern	cvar_t	*gl_playermip;
extern	cvar_t	*gl_drawbuffer;
extern	cvar_t	*gl_3dlabs_broken;
extern  cvar_t  *gl_driver;
extern	cvar_t	*gl_swapinterval;
extern	cvar_t	*gl_allow_software;
extern	cvar_t	*gl_anisotropy;
extern	cvar_t	*gl_multisample;
void	GL_UpdateAnisotropy (void);
extern	cvar_t	*gl_texturemode;
extern	cvar_t	*gl_texturealphamode;
extern	cvar_t	*gl_texturesolidmode;
extern  cvar_t  *gl_saturatelighting;
extern  cvar_t  *gl_lockpvs;

extern	cvar_t	*vid_fullscreen;
extern	cvar_t	*vid_size;
extern	cvar_t	*vid_nativefs;
extern	cvar_t	*vid_gamma;

extern	cvar_t		*intensity;

extern	int		gl_lightmap_format;
extern	int		gl_solid_format;
extern	int		gl_alpha_format;
extern	int		gl_tex_solid_format;
extern	int		gl_tex_alpha_format;

extern	int		c_visible_lightmaps;
extern	int		c_visible_textures;

extern	float	r_world_matrix[16];

void R_TranslatePlayerSkin (int playernum);
void GL_Bind (int texnum);
void GL_BindExact (int texnum);	// binds texnum on the active unit without gl_nobind substitution
void GL_BindUnit (int unit, int texnum);	// binds texnum on unit (0 to GLP_TEXTURE_UNITS - 1) through the texture cache;
										// the active unit stays as it was
void GL_BindUnits (int first, const unsigned *names, int count);	// GL_BindUnit for units first .. first + count - 1; a
										// unit outside 0 .. GLP_TEXTURE_UNITS - 1 is left out
void GL_SelectUnit0 (void);		// texture unit 0 active, whatever GL_SelectTexture's cache believed
void GL_ForgetBindings (void);	// unit 0 active; what every unit holds is unknown
void GL_MBind( GLenum target, int texnum );
int GL_NewTexture (void);
void GL_DeleteTexture (int texnum);
void GL_TexEnv( GLenum value );
void GL_TexSwizzle (const GLint rgba[4]);	// sets the bound texture's GL_TEXTURE_SWIZZLE_RGBA
void GL_SetFilter (int min, int mag);	// sets the bound texture's filters and the anisotropy those filters allow
image_t *GL_LoadEmbedded (char *name, const byte *data, int len);
image_t *GL_LoadEmbeddedData (char *name, const byte *data, int len);
// an embedded glTF image with its material's options. data NULL: a 4 x 4 image of the colour mul (the factor-only base colour)
typedef struct
{
	int		scale;				// texture scale: 0 auto (a skin: gamma + intensity), 2 gamma only, 3 raw
	float	mul[4];				// multiplied into every texel (display space, 0..1): baseColorFactor; 1 1 1 1 = none
	int		wrap_s, wrap_t;		// glTF sampler wrap (33071 clamp to edge, 33648 mirrored repeat, else repeat)
	int		min_filter, mag_filter;	// glTF sampler filters (only the NEAREST family is applied, the LINEAR family keeps gl_texturemode)
} gl_embed_t;
image_t *GL_LoadEmbeddedEx (char *name, const byte *data, int len, const gl_embed_t *opt);
// the uploads of a pbr material. COLOUR: sRGB texels through the vid_gamma table only, GL_SRGB8_ALPHA8, mip levels built in linear light;
// NORMAL: raw, every mip texel renormalised; DATA: raw (metallic-roughness, occlusion); ENV: raw sRGB like COLOUR (no vid_gamma), its mean linear luminance kept.
// WATERN (overlay water ripples): raw, RGB the direction of the mean of the level-0 unit normals under the texel (renormalised), A the
// length of that mean (1 at level 0, shorter where the normals under it diverge: Toksvig's measure of the lost slope variance)
enum { PBR_IMG_COLOUR = 1, PBR_IMG_NORMAL, PBR_IMG_DATA, PBR_IMG_ENV, PBR_IMG_WATERN, PBR_IMG_RELIEF, PBR_IMG_DETAIL };	// RELIEF: overlay relief (linear mips); DETAIL: detail colour tile (the same mips)
image_t *GL_LoadPbr (char *name, const byte *rgba, int w, int h, int kind, const gl_embed_t *opt);
image_t *GL_FindPbr (const char *name, int kind);						// an existing pbr upload of a file of this kind (touched for this registration), or NULL
float GL_GammaCurve (float x);										// the vid_gamma curve of the upload tables, continuous (pbr colour factors)
byte *GL_DecodePath (const char *path, int *w, int *h, const char **reason);	// a PNG, JPEG or TGA file -> malloc'd RGBA (skin = PATH under pbr)
void GL_EnableMultitexture( qboolean enable );

// gl_image.c: the picture scrap, the loading cvars, and the images the overlay and the model loaders make from decoded pixels
extern qboolean	scrap_dirty;			// a picture was added to the scrap since Scrap_Upload
void Scrap_Upload (void);
extern cvar_t	*gl_pow2;				// 0: textures upload at their own size (GL 2.0)
extern cvar_t	*r_hires;				// the hires/ overlay of the community patch
image_t *GL_LoadDecodedWall (char *name, byte *pixels, int w, int h);
image_t *GL_LoadDecodedEmissive (char *name, byte *pixels, int w, int h);

// q_shwin.c, q_shunix.c: the loader thread of gl_imgasync.c
void	*GL_ThreadStart (void (*func) (void));	// runs func in a new thread; NULL if none started
void	GL_ThreadJoin (void *thread);			// waits for the thread to end and lets go of it

// allocation that cannot fail: out of memory stops the game (ERR_FATAL) naming the size and the caller's tag; a size of 0 gives a valid 1-byte block
void *R_Malloc (size_t size, const char *tag);
void *R_Calloc (size_t count, size_t size, const char *tag);			// zeroed
void *R_Realloc (void *p, size_t size, const char *tag);				// p stays valid until the call succeeds; NULL p allocates

// gl_rworld.c: the world vertex buffer and the batched draw of lightmapped surfaces
void RW_Build (model_t *m);
void RW_Free (void);
void RW_FreeModel (model_t *m);
void RW_Shutdown (void);
void RW_Begin (void);
qboolean RW_Add (msurface_t *surf, image_t *image, int lmtex);
void RW_Flush (void);
void RW_BeginEntity (void);		// an opaque brush entity's surfaces into buckets, drawn by its RW_Flush
qboolean WL_Queue (msurface_t *surf, image_t *image);
void WL_SurfaceChanged (msurface_t *s);
qboolean RW_OverlayPathOn (void);
qboolean RW_WorldShaderReady (void);
qboolean RW_Plain (const msurface_t *surf);
void RW_InitPrograms (void);		// R_Init, after GLE_Init: builds every world program variant; one that fails refuses to
									// start the renderer, as GLE_Init does
void RW_DrawSurface (const msurface_t *surf, const image_t *image, qboolean page_only, float colour_alpha);
		// draws surf from the world's buffers with the page program (page_only: the lightmap page alone).
		// colour_alpha: the alpha of a texture without an alpha channel. The caller binds units 0 and 1 and sets the
		// alpha test (RW_AlphaTest)
// how RW_DrawFace draws a face
typedef enum {
	RW_FACE_LIT,		// its texture times the colour, then its lightmap page as the world applies it (gl_lightmap,
						// gl_saturatelighting)
	RW_FACE_UNLIT,		// its texture times the colour
	RW_FACE_FLAT		// the colour alone, untextured
} rwfacekind_t;
typedef struct
{
	rwfacekind_t	kind;
	float			colour[4];		// each part clamped to 0..1 when drawn; not a number gives 0
	GLenum			alpha_func;		// GL_GREATER or GL_GEQUAL; 0: no alpha test
	float			alpha_ref;		// what alpha_func compares the face's alpha with
} rwface_t;
void RW_DrawFace (const msurface_t *surf, const rwface_t *face);
		// draws surf from the world's buffers as face says. The caller binds its texture on unit 0 and, for
		// RW_FACE_LIT, its lightmap page on unit 1. Draws nothing for a surface the buffers do not hold
void RW_AlphaTest (GLenum func, float ref);	// the alpha test of the faces drawn or deferred next (a fence's); func 0: none
// a vertex of the world's frame stream: a warped face's or the sky box's
typedef struct
{
	vec3_t	xyz;
	float	st[2];				// the texture's coordinates
} rwframevertex_t;
rwframevertex_t *RW_FrameVertices (int count, int *offset);
		// room for count vertices in the frame stream, or NULL when it cannot hold them (logged once a map). Fill them
		// all before the first draw from the room; *offset is its byte offset, which the draws take
int RW_WarpedVertices (const msurface_t *surf);		// how many vertices all of a warped surface's pieces have
void RW_DrawWarped (const msurface_t *surf, int offset, const rwface_t *face);
		// a warped surface's pieces, offset bytes into the frame stream, one fan each, with face's colour and
		// alpha test
void RW_DrawSkyFace (int offset);	// one face of the sky box: four vertices offset bytes into the frame stream, the
									// texture on unit 0 alone, unfogged
void RW_DrawReflection (const msurface_t *surf, const float *st, float strength);
		// the sky's window reflection over surf, st two coordinates a vertex as REFL_SurfaceCoords gives them, in the
		// position form of the draw under it. The texture and blending are the caller's
qboolean RW_DrawnByStyles (const msurface_t *surf);
		// true when the style programs drew surf this frame: a pass over it then uses kp_Transform, else
		// kp_FixedTransform. A brush model drawn by several entities counts as drawn if any of them was
void RW_CountPage (int page);		// r_speeds' lmaps: a lightmap page bound for a world draw, counted once a frame
// what a lit surface's lightmap needs before its draw: two bits, tested with kind & RW_DEFER_STYLE and
// kind & RW_DEFER_DYNAMIC
typedef enum {
	RW_DEFER_PAGE = 0,			// drawn from its own page as it is
	RW_DEFER_STYLE = 1,			// its lightmap rebuilt into its own page first (a changed switched or constant
								// style, or SURF_RECACHE)
	RW_DEFER_DYNAMIC = 2,		// its lightmap rebuilt into LM_DYNAMIC_PAGE and drawn from there (dynamic lights,
								// or a changed animated style)
	RW_DEFER_STYLE_DYNAMIC = 3	// both: a SURF_RECACHE surface with dynamic lights
} rwdefer_t;
qboolean RW_Defer (msurface_t *surf, image_t *image, rwdefer_t kind);
		// draws surf at the end of the traversal (RW_Flush), in the order deferred, with the alpha test RW_AlphaTest
		// last set; a full list is drawn and emptied first. False when no traversal is collected: the caller
		// draws surf at once
void RW_UploadLightmap (const msurface_t *surf, int page, const byte *block);
		// block, surf's lightmap, uploaded at surf's place in lightmap page 'page' (bound on unit 1)

// gl_rovl.c: map overlays
void OVL_Begin (model_t *mod, const byte *bsp, int bsplen, const bspinfo_t *info);
int OVL_Present (const model_t *mod);	// gl_rovl.c: the map being loaded has an overlay with surfaces
msurface_t *OVL_SurfaceArray (model_t *mod, int count);
void OVL_BuildSurfaces (model_t *mod, int count);
void OVL_BuildPages (model_t *mod);
void OVL_Finish (model_t *mod);
void OVL_FreeModel (model_t *mod);
int OVL_NumPages (model_t *mod);
int OVL_DynamicPage (const msurface_t *surf);
byte *OVL_SlotImage (int p, int k, int *w, int *h);
void OVL_Frame (void);
void OVL_Draw (void);
void OVL_DrawHosted (msurface_t *f);
void OVL_ShotLine (int frame);
void OVL_LightPaint (lightpaint_t *lp, msurface_t *f);
int OVL_QueueAlpha (msurface_t *s);		// a visible blended overlay surface joins the frame's translucent group; 0 = not taken
msurface_t **OVL_AlphaSorted (int *n);		// the group back to front (handed over once per frame)
int OVL_AlphaSameDistance (int first, int n);	// how many of the group's surfaces, from first on, are at first's distance from the eye
int OVL_DrawAlpha (msurface_t *s);			// a water surface of the overlay in the translucent pass (lit); 0 = not one
int OVL_Fog (float *color, float *density);	// the overlay's fog: 0 the map's own, 1 color / density, 2 off
int OVL_Bloom (float *v);			// the overlay's asset.extras.kingpin.bloom over v (strength, threshold, radius); 0 none
int OVL_DrawEmissive (void (*color) (const float *rgb), void (*polygon) (const glpoly_t *p));
									// this frame's visible emissive overlay surfaces (the bloom's source): each
									// material's colour, then its polygons
// the post-frame pipeline (gl_post.c)
#include "gl_clarity.h"
void POST_Register (void);			// R_Register: cvars r_post, r_bloom, r_bloom_strength / _threshold / _radius
void POST_Begin (void);				// R_RenderView, before the view is drawn: the offscreen frame bound when an effect needs it
void POST_End (void);				// R_RenderView, after R_Flash: the view's bloom and composite, then the modules' view passes
void POST_Shutdown (void);			// R_Shutdown, context current
unsigned int POST_SceneFramebuffer (void);	// the framebuffer the 3D view is drawn into (0: the window)
void OVL_DrawRelief (void);					// the frame's relief surfaces (normal maps lit by the overlay's lamps), after RW_Flush
void OVL_Shutdown (void);
// map overlay drip emitters (gl_rdrip.c): a node of the overlay with extras.kingpin.drip drops water drops, client-side and visual only
typedef struct
{
	char	name[64];				// the node's name (messages)
	float	org[3];					// game space
	float	rate, jitter, size, color[3], alpha, streak, gravity, fall, splash_speed, brightness;
	int		has_gravity, has_fall, splash, ring, lit;
} drip_def_t;
#define DRIP_MAXEMITTERS	64		// per overlay (more refuse the overlay)
#define DRIP_MAXLIVE		256		// drops in the air or splashing, all emitters together; drops beyond are not drawn (counted)
#define DRIP_MAXFALL		4096.0f	// the trace below an emitter (units)
void DRIP_Clear (void);
int DRIP_Add (const drip_def_t *d);			// 0: more than DRIP_MAXEMITTERS
int DRIP_Count (void);
const char *DRIP_Finish (model_t *mod, const char *file);	// end of the map load: what is below each emitter; NULL, or why the overlay is refused
void DRIP_Draw (void);						// R_RenderView, after the particles
int OVL_DripsOn (void);						// gl_rovl.c: the overlay's emitters are drawn (its surfaces are, or it has none)
float OVL_SolidFrac (model_t *mod, const float *p1, const float *p2);	// gl_rovl.c: first solid fraction of the segment in the world BSP, > 1 none
int OVL_DownHit (const float *p, float maxdown, float *z, int *water, int *surf, char *what, int wsize);	// gl_rovl.c: the highest overlay surface below p
int OVL_SurfaceLight (int idx, const float *p, float *color);	// gl_rovl.c: the light of overlay surface idx at p (as RecursiveLightPoint)
void R_DrawOverlaySurface (msurface_t *surf);
void LM_PageImage (int page, int w, int h, const byte *bgra);	// gl_rsurf.c: a lightmap page's texture in the pages' format (bgra NULL: texels undefined)
// the surface drawing, lightmap and light paint code (gl_rsurf.c, gl_light.c, gl_lpaint.c)
const float *R_ModelOrg (void);					// gl_rsurf.c: the view origin in the space of what is being drawn (the world shader's eye)
qboolean R_AreaVisible (int area);				// gl_rsurf.c: whether the view's area bits show an area (refdef_t.areabits)
image_t *R_TextureAnimation (const mtexinfo_t *tex, const entity_t *ent);	// gl_rsurf.c: the texture's picture for ent's frame
qboolean R_IsFence (const mtexinfo_t *ti);		// gl_rsurf.c: a SURF_ALPHA texture whose alpha decides which texels are drawn
GLenum	R_AlphaTestFunc (const rm_wmat_t *mat);	// gl_rsurf.c: the alpha test function of a masked surface's material
int LM_NumPages (void);
int LM_Texture (int page);				// gl_rsurf.c: a lightmap page's texture name, 0 when the page has no texture
int LM_MonoLightmap (void);				// gl_rsurf.c: gl_monolightmap's first letter, upper-cased, as read when the map's lightmaps were built
qboolean LM_PageHasAlpha (void);		// gl_rsurf.c: the lightmap pages' format has an alpha channel (gl_monolightmap A, C, I)
qboolean LM_PageIsIntensity (void);		// gl_rsurf.c: the lightmap pages are intensity pages (gl_monolightmap I)
void LM_Shutdown (void);
void LM_FreeMap (void);					// gl_rsurf.c: the map's page textures, style textures and world buffers are deleted
qboolean LM_OutOfVideoMemory (void);			// gl_rsurf.c: the driver ran out of memory for a texture since the last call
_Noreturn void LM_NoVideoMemory (void);			// gl_rsurf.c: refuses the map being loaded, its lighting's textures deleted
void GL_BuildPolygonFromSurface (msurface_t *fa);
void GL_CreateSurfaceLightmap (msurface_t *surf);
qboolean GL_LightmapFits (int w, int h);
int GL_MaxLightmapSide (void);					// gl_rsurf.c: the largest power of two a lightmap page can be: the driver's largest texture rounded down, at least 128
qboolean R_SurfaceHasLightmap (const msurface_t *surf);
int R_RebuildLightmap (msurface_t *surf, qboolean own_page);
		// gl_rsurf.c: surf's lightmap built and uploaded at its place: in its own page from its styles alone (its style
		// values cached), or in its dynamic page with its dynamic lights (a map overlay face's has its own page's
		// size); returns the page
void R_BindLitSurface (const msurface_t *surf, const image_t *image, int page);
		// gl_rsurf.c: image on unit 0 (clamped in t for SURF_CLAMP_T) and lightmap page on unit 1, for a draw of surf;
		// the page is counted for r_speeds
void R_UnclampLitSurface (const msurface_t *surf);	// gl_rsurf.c: after that draw, the texture's wrap in t back to repeat
void GL_BeginBuildingLightmaps (model_t *m, int widest, int tallest);
void LM_PageSize (int *w, int *h);				// gl_rsurf.c: the size of every lightmap page of the map, in luxels
void GL_EndBuildingLightmaps (void);
void R_SetCacheState (msurface_t *surf);		// gl_light.c
void R_BuildLightMap (msurface_t *surf, byte *dest, int stride);
byte *R_LightmapScratch (int luxels);				// gl_light.c: room for one lightmap of luxels luxels in texture format, asked for before R_BuildLightMap
void R_FreeLightBlock (void);						// gl_light.c: the light block and the scratch are freed
qboolean LP_PaintSurface (lightpaint_t *lp, msurface_t *surf, float dist, int ownOffset);

// the texels of every lightmap page: blue, green, red, alpha, the layout drivers keep textures in (gl_core.h)
#define GL_LIGHTMAP_FORMAT	GLC_BGRA
#define GL_LIGHTMAP_TYPE	GLC_UNSIGNED_INT_8_8_8_8_REV
void GL_SelectTexture( GLenum );

extern int r_lp_dlights;		// R_LightPoint adds the dynamic lights (1) or not (0)
extern float r_lp_dlscale;		// the dynamic light falloff of a model that sets its own (0: the plain formula)
extern int r_lp_paint;			// RecursiveLightPoint reads the light paint's samples (1) or the map's own (0)
extern vec3_t pointcolor;		// the light RecursiveLightPoint found
int RecursiveLightPoint (mnode_t *node, vec3_t start, vec3_t end);	// traces a segment through the world for the lightmap colour it first meets
void R_LightPoint (vec3_t p, vec3_t color);
void R_LightPointGround (vec3_t p, float depth, vec3_t color);

// extra rules of the directional model lighting, per draw (gl_mlight.c): all zero = the plain sum of the lights
typedef struct
{
	vec3_t	floor_color;		// the world light under the model (rule 1), white for a full-bright entity
	float	floor_k;			// 0 = no floor
	vec3_t	dlight;				// dynamic light added to every vertex (rule 2)
	int		keep_hue;			// rule 3
	int		glow;				// rule 4
	float	glow_pulse, glow_floor;
} ml_post_t;
extern ml_post_t	ml_post;
extern int			ml_post_off;		// the model-picture tests draw with the plain 12-light sum
// the model drawing state shared by gl_mesh.c, gl_mlight.c, gl_envmap.c and gl_light.c (gl_rmdraw.c reads it)
#define SHADEDOT_QUANT	16			// the angles the shading dot table is quantised to
extern float	r_avertexnormals[NUMVERTEXNORMALS][3];	// the vertex normal directions
extern float	r_avertexnormal_dots[SHADEDOT_QUANT][256];
extern vec3_t	shadevector;
extern float	shadelight[3];
extern float	*shadedots;
extern int		ml_shadows_ok;		// model shadows allowed by the frame rate gate
extern int		em_ray_per_vertex;	// line of sight per vertex (close to the viewer)
// the model lighting lights of the model being drawn (gl_mlight.c): up to 12, from ML_Gather
extern int		ml_directional;		// the 12-light directional model lighting is on
extern int		ml_count;
extern vec3_t	ml_origins[12];
extern vec3_t	ml_dirs[12];
extern vec3_t	ml_shade[12];
extern int		ml_shadowed[12];
extern int		rm_bml_max, rm_bml_static;	// the model's lighting lights: most lights, and how many of them are static
extern int		rm_bml_nodl;		// the dynamic lights are not among the 12 (the shader adds them per vertex)
extern float	rm_lfv_ambient;		// the model's lighting ambient
#include "gl_rposecore.h"	// RM_MAX_POSEVERTS
extern vec3_t	OutVertexColors[RM_MAX_POSEVERTS];
void ML_Gather (const float *sample_origin);	// the light point: the entity's origin, or its pose's lighting origin
void ML_VertexLightNormal (int vert, const float *normal);
void ML_EntityMatrix (float *rot);
// the entity transform and eye ray (gl_envmap.c)
extern float	em_rot[9];			// the entity's model to world rotation, row-major (its transpose maps world to model)
extern float	em_trans[3];
extern float	em_vieworg[3];
extern float	em_eye_ray[3];		// viewer to entity, normalised
void EnvMap_EntityTransform (float *origin, float *angles);
// gl_light.c: the vertices of a pose, from the frame's compressed positions
void GL_LerpVerts (int numVerts, dtrivertx_t *curVert, dtrivertx_t *oldVert, dtrivertx_t *normalVerts, float *outXyz, float *translate, float *curScale, float *oldScale, int reserved1, int reserved2);
void GL_LerpVerts_SameFrame (int numVerts, byte *frameVerts, float *outXyz, float *translate, float *frameScale, int reserved1, int reserved2);
void ML_PostSetup (const entity_t *ent, const float *light_origin, float glow_pulse, float glow_floor);
void ML_PostFloor (float *color, float normal_z);
void ML_PostFinish (float *color);
void R_PushDlights (void);

//====================================================================

extern	model_t	*r_worldmodel;

extern	unsigned	d_8to24table[256];
extern	unsigned	r_rawpalette[256];		// the palette Draw_StretchRaw draws through (set by R_SetPalette)

extern	int		registration_sequence;
extern	int		image_names_changed;	// goes up when an image is made from pixels and at each FreeImages: a name
										// that found no image may find one now


void V_AddBlend (float r, float g, float b, float a, float *v_blend);

qboolean R_Init( void *hinstance, void *hWnd );
void	R_Shutdown( void );
void	R_ModulesStartup (void);		// the renderer parts of the downstream modules (gl_module.c)
void	R_ModulesShutdown (void);
void	R_ModulesAssetSourcesChanged (void);
void	R_ModulesMapRegistering (void);

void R_RenderView (refdef_t *fd);
void R_ReadHostRefdef (refdef_t *to, const refdef_t *host);	// the host's refdef_t into ours: its own size is read, the rest is zero

// view set-up
#define R_ZNEAR	4.0			// the view's near plane; shaders/fx.frag.glsl has the same number
#define R_ZFAR	57344.0		// the least far plane: the sky box of R_SKYSIZE (corners at 1.73 times that) lies inside it
#define R_SKYSIZE	33100	// the least half width of the sky box
extern	float	r_farplane;	// the far plane of the view's projection (R_SetupGL)
float R_SkySize (void);		// for the map loaded
float R_FarPlane (void);
void MYgluPerspective (double *f, GLdouble fovy, GLdouble aspect, GLdouble zNear, GLdouble zFar);	// f = the view's frustum
void R_SetupFog (void);
void R_SetupGL (float zfar);
void R_SetFrustum (void);
void R_SetGL2D (void);
void LP_ApplyFrame (void);
// effects and helpers drawn with the view
void R_DrawNullModel (void);
void RM_QueueEnd (qboolean depth_write);	// draws the quad queue, then turns the depth test on and sets the depth mask to depth_write (the queue leaves both as 2D drawing wants them)
void R_DrawParticles (void);
void REFL_DrawWindows (void);
void REFL_Shutdown (void);		// R_Shutdown: frees the reflections' coordinate buffer
void SPR_Init (void);
void SPR_Shutdown (void);
void SPR_DrawAll (void);
int SPR_Count (void);
void R_DrawViewFlash (void);
void R_BurnPickColor_f (void);
float R_GunNear (void);					// r_gunnear, checked
void R_GunPerspective (double *f, float zNear);	// f = the view weapon's frustum
void GL_ScreenShot_f (void);
void GL_Strings_f (void);
void R_DrawBrushModel (entity_t *e);
// which draw of a mesh model: the base one, a reflecting model's reflection (drawn before its base), or a shadow
// cell's depth draw
typedef enum { RM_PASS_BASE, RM_PASS_REFLECTION, RM_PASS_DEPTH } rm_pass_t;
void R_DrawMeshModel (entity_t *e, rm_pass_t pass);
void R_DrawSpriteModel (entity_t *e);
void R_DrawBeam( entity_t *e );
void R_DrawWorld (void);
void R_SetWorldEntity (void);	// gl_rsurf.c: r_world_entity for this view (R_SetupFrame, when the view draws the map)
void R_RenderDlights (void);
void R_DrawAlphaSurfaces (void);
void R_RotateForBrushEntity (entity_t *e);
void R_BrushEntityBox (const entity_t *ent, float *mins, float *maxs);	// gl_rsurf.c: a brush entity's box in the world; its radius's cube when it is rotated

// the translucent entities of the view, far to near (R_DrawEntitiesOnList); R_DrawAlphaSurfaces draws them between the translucent faces
typedef struct
{
	entity_t	*ent;			// NULL once drawn
	vec3_t		center;			// the entity's origin and the middle of its model's bounds
	float		dist;			// squared distance from the eye to the center
} r_transent_t;
extern r_transent_t	r_transents[MAX_ENTITIES];
extern int			r_num_transents;
void R_DrawTranslucentEntity (entity_t *e);
extern msurface_t	*r_alpha_surfaces;	// translucent surfaces of the frame, drawn and emptied by R_DrawAlphaSurfaces
void R_RenderBrushPoly (msurface_t *fa);
lightstyle_t *GL_NeutralStyles (void);
void R_InitParticleTexture (void);
void Draw_InitLocal (void);
void GL_SubdivideSurface (msurface_t *fa);
qboolean R_CullBox (vec3_t mins, vec3_t maxs);
void R_RotateForEntity (entity_t *e);
void R_MarkLeaves (void);

extern float	r_turbsin[256];		// the water warp table (gl_warp.c)
void EmitWaterPolys (msurface_t *fa, const rwface_t *face);
void R_AddSkySurface (msurface_t *fa);
void R_ClearSkyBox (void);
void R_DrawSkyBox (void);
void R_MarkLights (dlight_t *light, const vec3_t origin, unsigned bit, mnode_t *node);

void COM_StripExtension (char *in, char *out);

void	Draw_GetPicSize (int *w, int *h, char *name);
void	Draw_Pic (int x, int y, char *name);
void	Draw_PicColor (int x, int y, char *name, const float *rgba);	// refexport slot 38
void	Draw_2DQuads (char *name, const r2dvert_t *verts, int count, unsigned flags);	// refexport slot 40
void	Draw_StretchPic (int x, int y, int w, int h, char *name);
void	Draw_Char (int x, int y, int c);
void	Draw_CharColor (int x, int y, int num, const float *rgb);	// refexport slot 36
void	Draw_CharStyle (int x, int y, int num, const float *rgba, unsigned style);	// refexport slot 41
void	Draw_TileClear (int x, int y, int w, int h, char *name);
void	Draw_Fill (int x, int y, int w, int h, int c);
void	Draw_FadeScreen (void);
void	Draw_StretchRaw (int x, int y, int w, int h, int cols, int rows, byte *data);

#include "gl_rlightcore.h"	// the prepared frame: rlframe_t, rlcell_t

// the scene's lights (gl_rlight.c)
int		R_SetLights (const rlights_t *lights);	// refexport_t.SetLights
void	RL_FrameEnd (void);		// the frame the set was given for is drawn: the set is gone
void	RL_Shutdown (void);		// frees the set and what the frame's lights hold: their buffers, atlas and effects
void	RL_Register (void);		// R_Register: the lights' cvars
void	R_LightsBegin (void);	// R_RenderView, once the view is set up: prepares the frame's lights, draws their shadow cells
						// and gives the frame to the world and model draws
const rlframe_t	*RL_Frame (void);	// the frame's prepared lights; an empty frame when there are none

// what a light pass changes and puts back
typedef struct { GLenum src, dst; GLboolean depth_write; qboolean blended; } rlpassstate_t;
// a light pass's state: the light added where depth_func passes (times the draw's alpha when blended), no depth written
void	RL_PassStateBegin (rlpassstate_t *saved, qboolean blended, GLenum depth_func);
// the caller's blend function and depth mask, the frame's depth function, and blending off after an unblended draw
void	RL_PassStateEnd (const rlpassstate_t *saved);

// the draws that take the scene's lights: each is given the prepared frame for the draws that follow (NULL: no
// lights), and answers false when it cannot build a light program it needs (it then draws no light)
qboolean	RW_LightsUse (const rlframe_t *frame);			// the world and brush entities (gl_rworld.c)
// the cell's surfaces and brush models, depth only: its slices of frame's lists (other entities skipped)
void		RW_DrawLightDepth (const rlframe_t *frame, const rlcell_t *cell);
qboolean	RW_EntityShadowBox (const entity_t *ent, float *mins, float *maxs);		// a brush entity's world box; false if it casts no shadow
qboolean	RM_LightsUse (const rlframe_t *frame);			// the mesh models (gl_rmdraw.c)
qboolean	RM_LightsFailed (void);							// true after a model light program failed to build
// the cell's mesh models, depth only: its slice of frame->entities (other entities skipped)
void		RM_DrawLightDepth (const rlframe_t *frame, const rlcell_t *cell);
qboolean	RM_EntityShadowBox (entity_t *ent, float *mins, float *maxs);		// a model's world box, its frame numbers corrected first; false if it casts no shadow

// beams and flares (gl_rlightfx.c)
void	RL_DrawBeams (const rlframe_t *frame);		// the spot lights' cones in the air, inside R_DrawSceneEffects' legacy bracket
void	RL_DrawFlares (const rlframe_t *frame);		// the glow of each light with a flare, the same
void	RL_InitImages (void);						// R_Init: the flare's picture
qboolean RL_IsOwnImage (const image_t *image);		// GL_FreeImages: true for the renderer's flare picture
void	RL_BuildEffects (void);						// a lit frame: the beam's program and cone, built once
void	RL_FreeEffects (void);						// R_Shutdown: frees the beam's program and cone, forgets the flare's picture

void	R_BeginFrame( float camera_separation );
void	R_SwapBuffers( int );
void	R_SetPalette ( const unsigned char *palette);

int		Draw_GetPalette (void);

void GL_ResampleTexture (unsigned *in, int inwidth, int inheight, unsigned *out,  int outwidth, int outheight);

struct image_s *R_RegisterSkin (char *name);

void LoadPCX (char *filename, byte **pic, byte **palette, int *width, int *height);
image_t *GL_LoadPic (char *name, byte *pic, int width, int height, imagetype_t type, int bits);
qboolean GL_ImageIsLive (const image_t *image);	// an entry of the registry in use
image_t	*GL_FindImage (char *name, imagetype_t type);	// every type but it_pic loads on the loader thread when r_async allows it (gl_imgasync.c)
image_t	*GL_FindWorldImage (char *name);				// GL_FindImage of an it_wall image with the world's upload rule (specular alpha)
image_t	*GL_TintBase (image_t *image);	// the picture's brightness copy (grey = largest channel, same alpha), made on first use
image_t *GL_LoadPicPalette (char *name, byte *pic, int width, int height, imagetype_t type, int bits, byte *palette);
qboolean GL_UploadAlphaWall (unsigned *data, int width, int height, image_t *image);
void	GL_TextureMode( char *string );
void	GL_ImageList_f (void);


void	GL_InitImages (void);
void	GL_ShutdownImages (void);

void	GL_FreeUnusedImages (void);
void	GL_FreeImages (void);	// refexport slot 39
image_t	*GL_RegisterImageRGBA (const char *name, int width, int height, const unsigned char *rgba, unsigned flags);
								// refexport_t.RegisterImageRGBA (ref_ex.h)
extern cvar_t	*r_async;						// 1: images (but pictures) load on a thread, except while a map registers
void	GL_ImageAsyncUpdate (void);				// R_BeginFrame: uploads what the loader thread has finished
void	GL_ImageAsyncRegistering (qboolean on);	// images load at once while the renderer starts (R_Init) or a map registers

void GL_TextureAlphaMode( char *string );
void GL_TextureSolidMode( char *string );

/*
** GL extension emulation functions
*/
void PART_Draw( int n, const particle_t particles[], const unsigned colortable[256] );
void PART_DrawSprites (int n, const particle_t particles[]);
void PART_DrawWeather (int n, const particle_t particles[], const unsigned colortable[256]);
void PART_DrawWeatherSprites (int n, const particle_t particles[]);

// marking the surfaces a dynamic light or a light paint reaches
extern const entity_t	*r_dlight_ent;		// the brush entity being drawn (its surfaces are lit in its own space), NULL for the world
void R_BrushEntitySpace (const entity_t *ent, const vec3_t point, vec3_t out);
void R_DlightOrigin (const dlight_t *light, vec3_t origin);
void R_TexAxisScale (float (*vecs)[4], float *scale);
int R_TexAxisInt (double value);
void R_MarkLineLight (dlight_t *light, unsigned bit);
void LP_MarkSurfaces (lightpaint_t *paint, mnode_t *node, model_t *model);

// fog
extern cvar_t	*gl_fog;
extern vec3_t	map_fog_color;
extern float	map_fog_density;

// colour marker square drawn at the end of the frame
extern cvar_t	*burn_enabled;
extern cvar_t	*burn_r, *burn_g, *burn_b;

// environment, reflection and overlay images
extern image_t	*env_model_image;
extern image_t	*env_refl_image;
extern image_t	*env_spec_image;
extern image_t	*refl_window_image;
extern image_t	*fire_overlay_image;	// screen fire overlay (R_PolyBlend)

// mirror surfaces collected for the reflection pass
#define	MAX_REFL_LIST	4096
extern int			refl_count;
extern msurface_t	*refl_list[MAX_REFL_LIST];

// one live SFX sprite
typedef struct spr_s
{
	image_t		*image;
	int			type;
	int			flags;
	vec3_t		origin;
	vec3_t		dir;
	float		fallspeed;
	float		starttime;
	float		life;
	float		size0, size1;
	float		a9;
	float		size;
	float		a11, a12, a13;
	int			rnd;
	int			flip;
	float		age;
	double		lasttime;		// refclock when the sprite was last advanced
	vec3_t		right, up;
	struct spr_s	*next, *prev;
	mleaf_t		*leaf;			// leaf of a fixed sprite, for the visibility cull (NULL: never culled)
	int			leafseq;		// registration_sequence when leaf was found (0: not looked up)
} spr_t;

#define	MAX_SPR_TYPES	256
extern spr_t	*spr_lists[MAX_SPR_TYPES];
void SPR_Free (spr_t *sprite);
// sprite-effect timers (gl_sprfx.c): the reftime at which each interval last elapsed (see R_DrawEntitiesOnList)
extern float	spr_tick_005;
extern float	spr_tick_010;
extern float	spr_tick_020;
extern float	spr_tick_050;
extern float	spr_tick_100;
extern int		spr_ticks;			// the intervals that elapsed this frame: 1 = 0.05 s, 2 = 0.1 s, 4 = 0.2 s, 8 = 0.5 s, 0x10 = 1 s
// r_modeltest (gl_rmtest.c) records the calls instead of spawning
extern void		(*rm_sprite_hook) (int type, int flags, vec3_t origin, vec3_t dir, int extra, float life, float alpha_start, float alpha_end, float fade_time, float width_start, float width_end, float height_start, float height_end);

// the view weapon's muzzle flash quad
typedef struct
{
	float		matrix[16];		// weapon modelview
	image_t		*image;
	int			active;
	float		alpha;
	vec3_t		right, up;
	vec3_t		origin;
	float		halfwidth, halfheight;
} viewflash_t;






extern int		view_flash_type;		// the SFX type of view_flash.image
extern viewflash_t	view_flash;		// the flash armed by the weapon draw
extern image_t		*spr_images[MAX_SPR_TYPES];		// image of each SFX type

void	R_BeginRegistration (char *map);
struct model_s	*R_RegisterModel (char *name);
struct image_s	*R_RegisterSkin (char *name);
void R_SetSky (char *name, float rotate, vec3_t axis);
void	R_EndRegistration (void);
void	R_AddModelSkin (struct model_s *model, char *name);
void	R_SetMapEnvironment (float density, vec3_t fogval, float density2, vec3_t fogval2);
void	R_ClearDepth (void);
GLenum	R_FrameDepthFunc (void);	// the depth function the frame's draws test with (gl_ztrick turns it round every second frame)
void	Draw_GetPicSize (int *w, int *h, char *name);
// 2D drawing with alpha and the extra character sets
void	Draw_PicFaded (int x, int y, char *name, float alpha);
void	Draw_StretchPicFaded (int x, int y, int w, int h, char *name, float alpha);
void	Draw_FillColor (int x, int y, int w, int h, float r, float g, float b, float a);
void	Draw_AltChar (int x, int y, int ch);
void	Draw_NoteChar (int x, int y, int ch);
void	Draw_ScoreChar (int x, int y, int num, const float *color, float scale, float alpha);

void	R_EndFrame (void);
void	R_FinishPicture (void);	// draws what ends the frame's picture, once a frame: before its first read and the swap
void	SPR_Spawn (int type, int flags, vec3_t origin, vec3_t dir, int extra, float life, float alpha_start, float alpha_end,
			float fade_time, float width_start, float width_end, float height_start, float height_end);

void	R_RenderFrame (refdef_t *fd);

struct image_s	*Draw_FindPic (char *name);

/*
** GL config stuff
*/
typedef struct
{
	const char *renderer_string;
	const char *vendor_string;
	const char *version_string;
	const char *extensions_string;
} glconfig_t;

typedef struct
{
	float inverse_intensity;
	qboolean fullscreen;

	int     prev_mode;

	int	currenttextures[16];	// the texture bound on each unit (one for each of GLP_TEXTURE_UNITS, gl_core.h); -1: unknown
	int currenttmu;

	float camera_separation;
	qboolean stereo_enabled;

	unsigned char originalRedGammaTable[256];
	unsigned char originalGreenGammaTable[256];
	unsigned char originalBlueGammaTable[256];
} glstate_t;

extern glconfig_t  gl_config;
extern glstate_t   gl_state;

/*
====================================================================

IMPORTED FUNCTIONS

====================================================================
*/

extern	refimport_t	ri;
extern	qboolean	ref_retail_host;

// the log (kplog.h, refimport_t slots 18-20). The test comes first, so a disabled call formats nothing.
//   RLOG (LA_MODEL, LL_WARN, "gltf.tangent", "file=%s tris=%d", KPLOG_RQ (name), n);		a structured event
//   RLOGF (LA_RENDER, LL_DEBUG, "...\n", ...);												text, ri.Con_Printf style
#define RLOG_ON(area, level)			((level) <= ri.log_max[area])
#define RLOG(area, level, event, ...)	do { if (RLOG_ON (area, level)) ri.Log_Event (area, level, event, __VA_ARGS__); } while (0)
#define RLOGF(area, level, ...)			do { if (RLOG_ON (area, level)) ri.Log_Printf (area, level, __VA_ARGS__); } while (0)
#define KPLOG_RQ(s)						R_LogQ ((const char *)(s))

// ri.Con_Printf in this file's log area. A file that defines R_LOG_AREA before including gl_local.h (the
// model loaders: LA_MODEL, the world and overlay: LA_MAP, the window and GL setup: LA_VIDEO) prints with R_Printf; the
// others' ri.Con_Printf is LA_RENDER. Falls back to ri.Con_Printf where slot 21 is not set (the offline tools' dummy imports).
#ifndef R_LOG_AREA
#define R_LOG_AREA	LA_RENDER
#endif
#define R_Printf(print_level, ...)	(ri.Con_PrintfArea ? ri.Con_PrintfArea (R_LOG_AREA, print_level, __VA_ARGS__) : ri.Con_Printf (print_level, __VA_ARGS__))
const char	*R_LogQ (const char *s);	// s quoted for a logfmt value when it needs it (gl_rmisc.c; 8 rotating buffers)

// the renderer's fields for the engine's wide events (gl_logstats.c, refexport slot 37). Filled where the
// numbers are computed; the steps themselves print at debug.
typedef struct
{
	int		world_surfs;						// gl_rworld.c: the surfaces the buckets can take,
	int		world_verts;						// the vertices of the world's vertex buffer,
	double	world_bytes;						// and the bytes of all the world's buffers
	int		lightgrid;							// gl_model.c: the map's light grid used (1), ignored (-1), or none (0)
	int		lightgrid_points;
	char	lightgrid_reason[256];				// why it is ignored: as long as a map's refusal (RBSP_ERRORLEN, gl_bsp.h)
	int		finelm;								// gl_model.c: the map has a fine lightmap lump (DECOUPLED_LM), usable or not, or a damaged BSPX directory
	int		finelm_faces, finelm_kept16;		// faces with a fine lightmap, faces kept at 16 units
	char	finelm_reason[256];					// why the lump is not used, or the first face kept and why: as long as lightgrid_reason
	int		lightmap_pages, overlay_pages;		// gl_rworld.c: shader path pages of the map, of its overlay
	char	overlay_file[64];					// gl_rovl.c: the map overlay, "" without one
	int		overlay_pieces, overlay_surfs, overlay_hidden, overlay_used;
	int		overlay_lights_ignored;				// KHR_lights_punctual lights not applied
	int		overlay_drips;						// drip emitters
	int		model_buffers;						// gl_rmgpu.c: models with GPU buffers, and their bytes
	double	model_bytes;
} r_logmap_t;

typedef struct
{
	int			mode_w, mode_h, fullscreen, msaa;	// R_SetMode, glimp: the mode that took effect
	r_logmap_t	map;
} r_logstats_t;

extern r_logstats_t	r_logstats;
void	R_LogStatsNewMap (void);
int		R_LogFields (int what, char *buf, int size);


/*
====================================================================

IMPLEMENTATION SPECIFIC FUNCTIONS

====================================================================
*/

// the window and its GL context: glw_imp.c (Win32 and wgl: the original kingpin.exe, and any host that does not offer
// SDL3) or glw_sdl.c (SDL3: an extended host with REFEX_HOST_SDL). GetRefAPI / GetRefAPIEx choose one before
// anything else runs.
typedef struct
{
	qboolean	(*Init) (void *hinstance, void *wndproc);	// true when it can make windows; the arguments of R_Init
	void	(*Shutdown) (void);							// destroys the window and context (SetMode calls it too)
	rserr_t	(*SetMode) (int *pwidth, int *pheight, int mode, qboolean fullscreen);	// a new window and context
	void	(*CheckResize) (void);						// follows a resized window (vid_nativefs)
	void	(*EndFrame) (void);							// swaps the buffers
	void	(*AppActivate) (qboolean active);			// the refexport_t slot
} glimp_t;

extern const glimp_t	*glimp;
#ifdef _WIN32
extern const glimp_t	glimp_wgl;
#endif
extern const glimp_t	glimp_sdl;
qboolean	GLimp_SDLUsable (void);		// glw_sdl.c: SDL3 is in the process, new enough for this renderer
void		R_WindowResized (int w, int h);	// gl_rmain.c: CheckResize found a new client size

