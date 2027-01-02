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
 * ref_ex.h: the engine <-> renderer interface, retail and extended (not original Kingpin source).
 *
 * A renderer DLL exports up to two entry points:
 *
 *   GetRefAPI    the Kingpin 1.21 interface, frozen: refimport_retail_t (17 slots) passed by value, refexport_retail_t
 *                (api_version + 32 slots) returned by value, api_version REF_API_VERSION_RETAIL. Retail kingpin.exe
 *                only knows this one, so a renderer called through it is in a retail host and uses no extension.
 *   GetRefAPIEx  the extended interface: both tables by pointer, each starting with its own size. An engine that knows it
 *                calls it first. This project's engine refuses a renderer that does not export it, declines it or
 *                leaves REFEX_REF_SDL clear.
 *
 * Rules for the extended tables (both directions):
 *   - read a slot only when it lies inside the peer's size and is not NULL; NULL = feature absent;
 *   - slots are only ever appended: never removed, reordered or retyped (a withdrawn feature leaves a NULL slot);
 *   - the engine sets re->size to its own sizeof before the call; the renderer writes no byte at or past re->size;
 *   - the retail slots sit in the same order and with the same types in both families (the X lists below).
 *
 * Data passed by pointer keeps its retail layout and meaning: entity_t (0xEC stride on 32-bit), the first
 * REFDEF_SIZE_RETAIL bytes of refdef_t, dlight_t, particle_t, lightpaint_t. Engine-side extensions of that data are
 * read by the renderer only when the host declares them in refimport_t:
 *   - refdef_t fields past REFDEF_SIZE_RETAIL (gun_fov_y): only below refimport_t.refdef_size;
 *   - entity_t.anim (0x56, retail padding): only with REFEX_HOST_ENTITY_ANIM, and only as a handle into this frame's
 *     SetEntityAnims requests (a retail host never sends any, so the bytes are never used there); at or above
 *     RPOSE_HANDLE, a reference into this frame's SetEntityPoses (the same host bit);
 *   - entity_t.renderfx2 RF2_TRAIL_BEAM and RF2_TRAIL_FLARE (below): only with REFEX_HOST_TRAIL_FX;
 *   - refdef_t.areabytes, the length of areabits: only with REFEX_HOST_AREABYTES (on 64-bit it lies in the padding
 *     after gun_fov_y, so it is not a size rule). Without the bit, or 0: the original 32 bytes, areas from 256 up drawn
 *     as visible; above 0: that many bytes, areas past them drawn as visible; below 0: no area bits. With areabits NULL
 *     the length is not read. A bit is read only when (area >> 3) < length.
 *
 * The renderer's arithmetic counts on the default masked floating-point exceptions (it tests and clamps infinite and NaN
 * results), so a host calls it with the x87 and SSE exceptions masked, as the engine does. A refdef_t with lightstyles
 * NULL draws every light style at full.
 */
#ifndef REF_EX_H
#define REF_EX_H

#include <stddef.h>
#include <stdint.h>

#define REF_API_VERSION_RETAIL	3		// refexport_retail_t.api_version that retail kingpin.exe 1.21 accepts
#define REFEX_ABI				1		// bumped only by an incompatible change of the extended interface (ideally never)
#define REFDEF_SIZE_RETAIL		((int)offsetof (refdef_t, gun_fov_y))	// the first refdef_t extension field (0x80 on 32-bit)

// refimport_t.caps: what the host promises beyond the retail interface
#define REFEX_HOST_ENTITY_ANIM	0x00000001	// entity_t.anim is a handle into this frame's SetEntityAnims requests or
											// SetEntityPoses references (else ignore it)
#define REFEX_HOST_TRAIL_FX		0x00000002	// entity_t.renderfx2 may hold RF2_TRAIL_BEAM or RF2_TRAIL_FLARE (else ignore them)
#define REFEX_HOST_SDL			0x00000004	// SDL3 is loaded in the process, its video is started before Init and the host pumps
											// its events: create the window and GL context with SDL3
#define REFEX_HOST_AREABYTES	0x00000008	// refdef_t.areabytes is the length of areabits (the rule above)

/* entity_t.renderfx2 values the host makes for the railgun's trail; never in an entity_state_t. Both go with RF_BEAM and
   RF_TRANSLUCENT, so a renderer that does not know them draws a plain beam, and both are drawn in the additive beam pass.
   Colour: skinnum as 0x00BBGGRR (not a palette index). Alpha: alpha. scale: in units, half the width of the strip's wide
   pass (its narrow pass is 1.25 units) / half the size of the flare.
   RF2_TRAIL_BEAM   a textured strip facing the viewer from origin to oldorigin.
   RF2_TRAIL_FLARE  a textured square centred on origin, lying in the plane that has the unit vector in oldorigin as its
                    normal. */
#define RF2_TRAIL_BEAM			(1<<16)
#define RF2_TRAIL_FLARE			(1<<17)

// refexport_t.caps: renderer behaviours that are not a slot
#define REFEX_REF_SDL			0x00000001	// REFEX_HOST_SDL accepted: the window is an SDL3 window and Init's two arguments are
											// ignored (the host passes NULL). Without it a Windows renderer makes its own Win32
											// window from Init's arguments, as through GetRefAPI

/* the 32 retail export slots (after api_version), retail order */
#define REF_EXPORTS_RETAIL \
	qboolean	(*Init) (void *hinstance, void *wndproc);			/*  1 */ \
	void	(*Shutdown) (void);										/*  2 */ \
	void	(*BeginRegistration) (char *map);						/*  3 */ \
	struct model_s *(*RegisterModel) (char *name);					/*  4 */ \
	struct image_s *(*RegisterSkin) (char *name);					/*  5 */ \
	struct image_s *(*RegisterPic) (char *name);					/*  6 */ \
	void	(*SetSky) (char *name);									/*  7 */ \
	void	(*SetEnvironmentMap) (float density, vec3_t fogval, float density2, vec3_t fogval2);	/*  8 the two fog colours and densities */ \
	void	(*RegisterModelSkin) (struct model_s *model, char *name);	/*  9 */ \
	void	(*EndRegistration) (void);								/* 10 */ \
	void	(*RenderFrame) (refdef_t *fd);							/* 11 */ \
	void	(*ClearDepthBuffer) (void);								/* 12 */ \
	void	(*DrawGetPicSize) (int *w, int *h, char *name);			/* 13 */ \
	void	(*DrawPic) (int x, int y, char *name);					/* 14 */ \
	void	(*DrawPicAlpha) (int x, int y, char *name, float alpha);	/* 15 */ \
	void	(*DrawStretchPic) (int x, int y, int w, int h, char *name);	/* 16 */ \
	void	(*DrawStretchPicAlpha) (int x, int y, int w, int h, char *name, float alpha);	/* 17 */ \
	void	(*DrawChar) (int x, int y, int c);						/* 18 */ \
	void	(*DrawNewChar) (int x, int y, int c);					/* 19 */ \
	void	(*DrawCharNote) (int x, int y, int c);					/* 20 */ \
	void	(*DrawCharScoreboard) (int x, int y, int c, const float *color, float scale, float alpha);	/* 21 color: a float[3] */ \
	void	(*DrawTileClear) (int x, int y, int w, int h, char *name);	/* 22 */ \
	void	(*DrawFill) (int x, int y, int w, int h, int c);		/* 23 */ \
	void	(*DrawFillRGBAlpha) (int x, int y, int w, int h, float r, float g, float b, float a);	/* 24 */ \
	void	(*DrawFadeScreen) (void);								/* 25 */ \
	void	(*DrawStretchRaw) (int x, int y, int w, int h, int cols, int rows, byte *data);	/* 26 */ \
	void	(*CinematicSetPalette) (const unsigned char *palette);	/* 27 NULL = game palette */ \
	void	(*BeginFrame) (float camera_separation);				/* 28 */ \
	void	(*EndFrame) (void);										/* 29 */ \
	void	(*AppActivate) (qboolean activate);						/* 30 */ \
	void	(*SFXSpritesNew) (int a1, int a2, vec3_t a3, vec3_t a4, int a5, float a6, float a7, float a8, float a9, float a10, float a11, float a12, float a13);	/* 31 */ \
	/* 32: retail ref_gl never sets it (stack garbage) but retail kingpin.exe calls it for TE_FOG_BRUSH. A renderer of  */ \
	/* this family always sets it (a no-op is fine); an engine treats a retail renderer's slot 32 as absent.            */ \
	void	(*AddFogBrush) (void *pos, float f);					/* 32 */

/* the 17 retail import slots, retail order */
#define REF_IMPORTS_RETAIL \
	void	(*Sys_Error) (int err_level, char *str, ...) KP_PRINTF (2, 3);			/*  0 */ \
	void	(*Cmd_AddCommand) (char *name, void (*cmd) (void));		/*  1 */ \
	void	(*Cmd_RemoveCommand) (char *name);						/*  2 */ \
	int		(*Cmd_Argc) (void);										/*  3 */ \
	char	*(*Cmd_Argv) (int i);									/*  4 */ \
	void	(*Cmd_ExecuteText) (int exec_when, char *text);			/*  5 */ \
	void	(*Con_Printf) (int print_level, char *str, ...) KP_PRINTF (2, 3);		/*  6 */ \
	int		(*FS_LoadFile) (char *name, void **buf);				/*  7 -1 = absent; buf NULL = existence test */ \
	void	(*FS_FreeFile) (void *buf);								/*  8 */ \
	char	*(*FS_Gamedir) (void);									/*  9 */ \
	cvar_t	*(*Cvar_Get) (char *name, char *value, int flags);		/* 10 */ \
	cvar_t	*(*Cvar_Set) (char *name, char *value);					/* 11 */ \
	void	(*Cvar_SetValue) (char *name, float value);				/* 12 */ \
	qboolean	(*Vid_GetModeInfo) (int *width, int *height, int mode);	/* 13 */ \
	void	(*Vid_MenuInit) (void);									/* 14 */ \
	void	(*Vid_NewWindow) (int width, int height);				/* 15 */ \
	int		(*Com_ServerState) (void);								/* 16 */

// ---- the retail interface (GetRefAPI), frozen ----

typedef struct
{
	int		api_version;			// REF_API_VERSION_RETAIL
	REF_EXPORTS_RETAIL
} refexport_retail_t;

typedef struct
{
	REF_IMPORTS_RETAIL
} refimport_retail_t;

typedef refexport_retail_t	(*GetRefAPI_t) (refimport_retail_t);

// ---- the extended interface (GetRefAPIEx) ----

// a vertex of Draw2DQuads: a point of the 2D screen, the picture's coordinates there (0..1 across it) and a colour (0..1)
typedef struct
{
	float	x, y;
	float	s, t;
	float	rgba[4];
} r2dvert_t;

// Draw2DQuads flags
#define R2D_ADDITIVE			0x00000001	// added to what is under it (its colour times its alpha) instead of blended over it
#define R2D_REPEAT				0x00000002	// the picture repeats where s or t lies outside 0..1 (otherwise its edge texels)

// DrawCharStyle styles
#define R2D_CHAR_ITALIC			0x00000001	// slanted: the character's top edge is moved right by a quarter of its height

// RegisterImageRGBA flags
#define RIMG_SKIN				0x00000001	// mipmapped, filtered and brightened as a model skin's file (intensity,
												// gl_picmip); otherwise as a 2D picture
#define RIMG_REPEAT				0x00000002	// the image repeats beyond its edges; otherwise its edge texels continue
#define RIMG_EXACT				0x00000004	// each texel is the pixel given: not brightened, at the image's own size
												// (gl_pow2, gl_picmip and gl_round_down do not apply), and filtered
												// linearly whatever gl_texturemode is
#define RIMG_NEAREST			0x00000008	// not filtered: a sample is the nearest texel (of the nearest mipmap with
												// RIMG_SKIN), whatever gl_texturemode is

typedef struct refexport_s
{
	int			size;				// set by the engine before the call (its sizeof); the renderer fills no byte past it
	int			abi;				// REFEX_ABI, set by the renderer
	unsigned	caps;				// REFEX_REF_*

	REF_EXPORTS_RETAIL

	// --- extensions (append only) ---
	// 2D drawing (all Draw* calls) in a virtual screen of width/s x height/s until the next BeginFrame/RenderFrame; s=1 resets
	void	(*Set2DScale) (float s);
	// the animation layer (ranim.h): a model's declaration from its X.frames sidecar (NULL = none; valid until the model is freed)
	const ranim_def_t	*(*ModelAnimDef) (struct model_s *model);
	// this frame's animation requests (copied); entity_t.anim = 1 + index. Call before every RenderFrame
	void	(*SetEntityAnims) (const ranim_req_t *reqs, int count);
	// DrawChar in a colour (rgb, 0..1)
	void	(*DrawCharColor) (int x, int y, int num, const float *rgb);
	// the renderer's logfmt fields for the engine's wide log events: what 0 = video/GL, 1 = the last map load, 2 = the
	// frame just drawn (sprites=N, for cl_stats)
	int		(*LogFields) (int what, char *buf, int size);
	// DrawPicAlpha recoloured by brightness: each texel draws as its largest channel (max of r, g, b) times rgba[0..2] (0..1),
	// so a red or a white picture both draw in the colour at full strength; rgba[3] multiplies the texel's alpha
	void	(*DrawPicColor) (int x, int y, char *name, const float *rgba);
	// frees every image but the fonts and the renderer's own; each loads again from the game directories when it is
	// next drawn or registered
	void	(*FreeImages) (void);
	// count quads (4 vertices each, in order around the quad) in the 2D screen (Set2DScale applies), blended; each is the
	// triangles of its vertices 0 1 2 and 0 2 3, the colours interpolated over each. name as DrawPic; NULL = the colours
	// alone (solid or gradient). s and t run 0..1 across the picture. A picture is clamped to its own edges unless
	// R2D_REPEAT is set: outside 0..1, s and t give its edge texels, or with R2D_REPEAT the picture again (its own
	// wrap mode is put back afterwards). NULL name ignores R2D_REPEAT.
	// flags: 0, R2D_ADDITIVE and R2D_REPEAT. A missing picture, verts NULL, count below 1 or a flag bit not defined
	// here draws nothing
	void	(*Draw2DQuads) (char *name, const r2dvert_t *verts, int count, unsigned flags);
	// DrawChar in a colour (rgba, 0..1; rgba[3] multiplies the font's alpha) and a style (0 or R2D_CHAR_ITALIC). rgba NULL
	// or a style bit not defined here draws nothing
	void	(*DrawCharStyle) (int x, int y, int num, const float *rgba, unsigned style);
	// this scene's poses (rpose.h; copied, checked): entity_t.anim = RPOSE_HANDLE + reference. The set and the posed
	// results made from it end with the RenderFrame that follows: call before every RenderFrame that draws a posed
	// entity, a second RenderFrame of the same scene included. Kept only when the host sets REFEX_HOST_ENTITY_ANIM;
	// NULL, a size below the end of refs or a count outside the limits sends none. The engine's client makes this call;
	// a module's own call would replace the scene's poses
	void	(*SetEntityPoses) (const rposes_t *poses);
	// the binding of a model's points to pieces (copied, checked against the model; NULL clears it), freed with the
	// model. 1 kept, 0 refused (at most one line at the debug level for each reason until the next map or renderer
	// restart): a NULL model, not an alias model, no render data, a bad binding
	int		(*SetModelPoseBinding) (struct model_s *model, const rpose_binding_t *binding);
	// the model as a frame shows it: 1 and out filled, 0 for a model it cannot pose (query or out NULL or of a size it
	// does not know, model NULL, not an alias model, no render data, a skeletal replacement, more than RPOSE_MAX_PIECES
	// pieces, a frame or old frame outside its frames, a backlerp outside 0..1, no memory). query->with names other
	// models of the body: out->joins then gives where their pieces join this model's and each other's; a with model it
	// cannot use (or whose frames do not include frame and old frame) gives no joins, never a refusal of the points; there are
	// no joins when a model is named twice or is the asked model, or when the points of the body's models together pass 32768
	int		(*ModelPosePoints) (const rpose_query_t *query, rpose_points_t *out);
	// Makes an image from pixels: rgba is width x height x 4 bytes, rows from the top; the renderer keeps none of it.
	// The pixels are colours, brightened by the texture settings as a file of the same kind is, unless RIMG_EXACT is set.
	// name is the image's key (5 to MAX_QPATH - 1 characters, never opened as a file): RegisterSkin, DrawPic with "/"
	// before it and a post pass find it as any image. Called again with the name, it remakes the image under the same
	// handle, with the new size and flags. Freed by FreeImages; with RIMG_SKIN also by a registration that does not
	// touch it. NULL, with one developer line, for a bad argument, the name of an image loaded from a file, a side above
	// the renderer's limit (1024 is always accepted) or no room.
	struct image_s	*(*RegisterImageRGBA) (const char *name, int width, int height, const unsigned char *rgba, unsigned flags);
	// the scene's lights (rlights.h; copied, checked) for the RenderFrame that follows, and gone after it: call before
	// every RenderFrame that draws them. NULL is no lights, and is never refused. A set whose sizes, counts, arrays or
	// keys are bad, or with no memory, is refused whole (RLIGHTS_REFUSED); a light that breaks a rule of rlights.h is
	// left out and the others kept; each reason prints one developer line. Otherwise the answer is RLIGHTS_DRAWN while
	// the player's r_lights is on, and RLIGHTS_KEPT when it is off or, from the next set on, after the renderer could
	// not build its light programs.
	// The renderer lights the map, brush entities and opaque models, with the shadows, cookies, beams and flares that
	// the player's r_light_* settings allow (a scrap-packed 2D pic cannot be a cookie and falls back to a round spot;
	// use RegisterSkin or RegisterImageRGBA for cookies); water, the sky, sprites, particles, translucent and fading
	// models, shells and a model's reflection get no light yet, and a view drawn without a map gets none. The client
	// makes this call; a module adds lights to the scene (kpframe.h)
	int		(*SetLights) (const rlights_t *lights);
} refexport_t;

typedef struct refimport_s
{
	int			size;				// sizeof as the engine compiled it
	int			abi;				// REFEX_ABI
	unsigned	caps;				// REFEX_HOST_*
	int			refdef_size;		// sizeof the engine's refdef_t (>= REFDEF_SIZE_RETAIL)

	REF_IMPORTS_RETAIL

	// --- extensions (append only) ---
	// rank of the game directory FS_LoadFile would read the file from (higher = higher priority), -1 if absent
	int		(*FS_FileGamedir) (char *name);
	// the log (kplog.h). log_max[area] is the most verbose level any sink wants; test it before formatting
	void	(*Log_Event) (int area, int level, const char *event, const char *fmt, ...) KP_PRINTF (4, 5);
	void	(*Log_Printf) (int area, int level, const char *fmt, ...) KP_PRINTF (3, 4);
	const unsigned char	*log_max;	// [LA_NUM]
	// Con_Printf in a log area
	void	(*Con_PrintfArea) (int area, int print_level, char *str, ...) KP_PRINTF (3, 4);
} refimport_t;

// returns REFEX_ABI when it filled re, 0 when it declines (the engine then falls back to GetRefAPI, or refuses the renderer)
typedef int	(*GetRefAPIEx_t) (const refimport_t *ri, refexport_t *re);

// the end offset of a field: a peer table of size n has the field when n >= REFEX_END (type, field). Both sides clear
// every slot past the peer's size right after the handshake (RefEx_Clip), so code after it only tests for NULL.
#define REFEX_END(type, field)	(offsetof (type, field) + sizeof (((type *)0)->field))

// clears the bytes of a table past the peer's size n (the slots the peer does not know) and stores the clipped size
#define RefEx_Clip(table, n)	do { if ((size_t)(n) < sizeof (*(table))) memset ((char *)(table) + (n), 0, sizeof (*(table)) - (n)); \
									 (table)->size = (int)((size_t)(n) < sizeof (*(table)) ? (size_t)(n) : sizeof (*(table))); } while (0)

// the size an extended table has when it carries only the retail slots
#define REFEXPORT_SIZE_RETAIL	REFEX_END (refexport_t, AddFogBrush)
#define REFIMPORT_SIZE_RETAIL	REFEX_END (refimport_t, Com_ServerState)

/*
 * GetRefVersion (export of this renderer family; absent from the retail ref_gl.dll): returns
 * (major << 16) | (minor << 8) | patch, and when text is not NULL sets *text to a static string
 * ("Community Kingpin 1.3.0"). Detect it with GetProcAddress (dll, "GetRefVersion").
 */
typedef int	(*GetRefVersion_t) (const char **text);

// the retail tables are part of the ABI: 33 and 17 dwords on x86
_Static_assert (sizeof (refexport_retail_t) == 33 * sizeof (void *), "refexport_retail_t size");
_Static_assert (sizeof (refimport_retail_t) == 17 * sizeof (void *), "refimport_retail_t size");
_Static_assert (sizeof (r2dvert_t) == 32, "r2dvert_t size");

// the entity pose data (rpose.h), frozen with the slots that carry it, on 32-bit and 64-bit builds
ASSERT_SIZE_32_64 (rpose_piece_t, 48, 48);
ASSERT_SIZE_32_64 (rpose_t, 36, 36);
ASSERT_SIZE_32_64 (rpose_ref_t, 8, 8);
ASSERT_SIZE_32_64 (rposes_t, 28, 48);
ASSERT_SIZE_32_64 (rpose_binding_t, 20, 32);
ASSERT_SIZE_32_64 (rpose_join_t, 20, 20);
ASSERT_SIZE_32_64 (rpose_query_t, 28, 40);
ASSERT_SIZE_32_64 (rpose_points_t, 36, 56);

// the scene's lights (rlights.h), frozen with the slot that carries them, on 32-bit and 64-bit builds
ASSERT_SIZE_32_64 (rlight_t, 104, 112);
ASSERT_SIZE_32_64 (rlights_t, 24, 32);

// the sizes of the structures the engine shares with the renderer and the game library, on 32-bit builds (those of
// Kingpin 1.21) and on 64-bit ones
ASSERT_SIZE_32_64 (entity_t, 236, 248);
ASSERT_SIZE_32_64 (refdef_t, 136, 192);
ASSERT_SIZE_32_64 (dlight_t, 44, 44);
ASSERT_SIZE_32_64 (particle_t, 28, 28);
ASSERT_SIZE_32_64 (lightpaint_t, 36, 36);
ASSERT_SIZE_32_64 (lightstyle_t, 16, 16);
ASSERT_SIZE_32_64 (entity_state_t, 848, 928);
ASSERT_SIZE_32_64 (player_state_t, 768, 840);
ASSERT_SIZE_32_64 (usercmd_t, 16, 16);
ASSERT_SIZE_32_64 (cvar_t, 28, 48);

// where the fields of ref.h's structures lie, on 32-bit builds (as in Kingpin 1.21) and on 64-bit ones
ASSERT_OFFSET_32_64 (entity_t, flags, 68, 80);
ASSERT_OFFSET_32_64 (entity_t, renderfx2, 72, 84);
ASSERT_OFFSET_32_64 (entity_t, invisible_objects, 76, 88);
ASSERT_OFFSET_32_64 (entity_t, skinnum_parts, 77, 89);
ASSERT_OFFSET_32_64 (entity_t, has_parts, 85, 97);
ASSERT_OFFSET_32_64 (entity_t, anim, 86, 98);
ASSERT_OFFSET_32_64 (entity_t, model_lighting, 88, 100);
ASSERT_OFFSET_32_64 (entity_t, scale, 228, 240);
ASSERT_OFFSET_32_64 (entity_t, drawn, 232, 244);
ASSERT_OFFSET_32_64 (refdef_t, num_weather_particles, 104, 136);
ASSERT_OFFSET_32_64 (refdef_t, weather_particles, 108, 144);
ASSERT_OFFSET_32_64 (refdef_t, num_flare_dlights, 112, 152);
ASSERT_OFFSET_32_64 (refdef_t, flare_dlights, 116, 160);
ASSERT_OFFSET_32_64 (refdef_t, num_lightpaints, 120, 168);
ASSERT_OFFSET_32_64 (refdef_t, lightpaints, 124, 176);
ASSERT_OFFSET_32_64 (refdef_t, gun_fov_y, 128, 184);
ASSERT_OFFSET_32_64 (dlight_t, kp_ext, 28, 28);
ASSERT_OFFSET_32_64 (particle_t, color, 12, 12);
ASSERT_OFFSET_32_64 (particle_t, alpha, 16, 16);
ASSERT_OFFSET_32_64 (particle_t, kp_type, 20, 20);
ASSERT_OFFSET_32_64 (particle_t, kp_extra, 24, 24);
ASSERT_OFFSET_32_64 (lightpaint_t, origin, 4, 4);
ASSERT_OFFSET_32_64 (lightpaint_t, radius, 16, 16);
ASSERT_OFFSET_32_64 (lightpaint_t, kp_param, 20, 20);

#endif	// REF_EX_H
