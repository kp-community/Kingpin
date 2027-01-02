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
 * gl_post.c: the view's own post effects (bloom). The 3D view is drawn into the window and copied out (r_post_frame 0), or
 * drawn into an offscreen frame with the window's sample count (r_post_frame 1); the bloom is made from that copy and added in
 * the window's view rectangle before the 2D. Off (r_post 0, no effect asks for it, or a GL object could not be made): the view
 * is drawn into the window and nothing here touches it.
 */
#include "gl_local.h"
#include "gl_core.h"
#include "ref_shaders.h"
#include "gl_glstate.h"

#define POST_MAXLEVELS	8
#define POST_KNEE		0.05f		// soft knee of the bloom threshold (display value): nothing below threshold - knee contributes
#define POST_EMIS_BYTES	(256 * 1024)	// size of the emissive triangles' vertex stream
#define POST_EMIS_VERTEX	((int) sizeof (vec3_t))	// bytes of one vertex: a position
#define POST_EMIS_TRIS	(POST_EMIS_BYTES / (3 * POST_EMIS_VERTEX))	// the most triangles that fit in the stream

static const glvattr_t		post_emis_attrs[] = { { GLA_POSITION, 3, GL_FLOAT, 0, 0 } };
static const glvformat_t	post_emis_format = { post_emis_attrs, 1, POST_EMIS_VERTEX };

static cvar_t	*r_post, *r_post_frame, *r_post_resolve, *r_bloom, *r_bloom_strength, *r_bloom_threshold, *r_bloom_radius, *r_bloom_emissive;

// the accepted values (a refused cvar value keeps these: post_CheckCvar)
static float	pv_post = 1, pv_frame = 0, pv_resolve = 1, pv_bloom = 1, pv_strength = 1, pv_threshold = 0.65f, pv_radius = 4, pv_emissive = 1;

static struct
{
	int		probed;					// the driver's limits and the sRGB decode test were read
	int		failed;					// creation or a program failed: the view is drawn without post effects until vid_restart (printed once)
	int		skip_decode;			// EXT_texture_sRGB_decode: an sRGB texture can be read as its stored bytes
	int		srgb;					// the scene is resolved gamma-correctly (sRGB storage, resolved with FRAMEBUFFER_SRGB)
	int		located;				// the frame's sample locations were set to the window's (ARB / NV_sample_locations)
	int		max_samples, max_rb;
	// the scene (window-sized)
	GLuint	fbo, rb_color, rb_depth;	// mode 1's frame; rb_color only when multisampled
	gltarget_t	copy;				// the view as a texture: copied out of the window (mode 0), resolved out of fbo, or fbo's own
										// colour when fbo is single-sampled
	int		w, h, samples, resolve;
	int		mode;					// 0: the view is drawn into the window and copied out; 1: drawn into fbo (r_post_frame)
	// bloom levels (view-sized)
	gltarget_t	level[POST_MAXLEVELS + 1];	// level[0] is not used
	int		nlevels;				// levels allocated (1..POST_MAXLEVELS)
	int		vw, vh;					// the view size they were made for
	// the emissive source
	GLuint	rdepth, bdepth;			// the scene's depth: full size on copy, half on level 1 (made when first needed)
	int		emis_failed;
	glbuf_t	emis_stream;			// the emissive surfaces' triangles (made at the first emissive frame)
	int		emis_first, emis_verts;	// the triangles in it not drawn yet: the first vertex and how many vertices
	// programs
	int		prog_built, prog_ok;
	glprog_t	pre, down, up, comp, compb, compa;
	int		pre_inv, pre_org, pre_thr;
	int		down_inv;
	int		up_inv, up_gain;
	int		comp_inv;
	int		compb_inv, compb_view, compb_str;
	int		compa_view, compa_str;
	glprog_t	emis;
	int		emis_col;
	// this frame
	int		active;					// this view gets post effects: it is copied out of the window, or drawn into fbo
	int		bloom;					// and gets bloom
	float	strength, threshold, radius, emissive;
	int		vx, vy, vwid, vhei;		// the view rectangle in window pixels (GL: origin bottom left)
} post;

/*
=====================================================================================================================================
Cvars: refused when bad (a console line; the last accepted value is kept), as cl_demofov
=====================================================================================================================================
*/
static void post_CheckCvar (cvar_t *var, float lo, float hi, int integer, const char *what, float *good)
{
	char	*end;
	double	v;
	char	buf[32];

	if (!var->modified)
		return;
	var->modified = false;
	v = strtod (var->string, &end);
	while (*end == ' ')
		end++;
	if (end == var->string || *end || !(v >= lo && v <= hi) || (integer && v != (int)v))
	{
		ri.Con_Printf (PRINT_ALL, "%s \"%s\" rejected: %s; keeping %g\n", var->name, var->string, what, *good);
		Com_sprintf (buf, sizeof(buf), "%g", *good);
		ri.Cvar_Set (var->name, buf);
		var->modified = false;
		return;
	}
	*good = (float)v;
}

static void POST_CheckCvars (void)
{
	post_CheckCvar (r_post, 0, 2, 1, "0 (never), 1 (when an effect needs it) or 2 (always: the identity test)", &pv_post);
	post_CheckCvar (r_post_frame, 0, 1, 1, "0 (the view is drawn into the window; the bloom is added onto it) or 1 (into an offscreen frame, composited)", &pv_frame);
	post_CheckCvar (r_post_resolve, 0, 1, 1, "0 (average the samples as stored) or 1 (average in linear light, as NVIDIA's gamma-correct antialiasing)", &pv_resolve);
	post_CheckCvar (r_bloom, 0, 2, 1, "0 (off), 1 (where the map's overlay asks for it) or 2 (every map, with the r_bloom_* values)", &pv_bloom);
	post_CheckCvar (r_bloom_strength, 0, 4, 0, "a number from 0 to 4 (the share of the bright light spread as glow)", &pv_strength);
	post_CheckCvar (r_bloom_threshold, 0, 1, 0, "a number from 0 to 1 (the display value above which a pixel glows)", &pv_threshold);
	post_CheckCvar (r_bloom_radius, 0.5f, 25, 0, "a number from 0.5 to 25 (the glow's reach in % of the view height)", &pv_radius);
	post_CheckCvar (r_bloom_emissive, 0, 16, 0, "a number from 0 to 16 (the glow of an overlay's emissive surfaces per unit of emission)", &pv_emissive);
}

void POST_Register (void)
{
	r_post = ri.Cvar_Get ("r_post", "0", 0);
	r_post_frame = ri.Cvar_Get ("r_post_frame", "0", 0);
	r_post_resolve = ri.Cvar_Get ("r_post_resolve", "1", 0);
	r_bloom = ri.Cvar_Get ("r_bloom", "0", CVAR_ARCHIVE);
	r_bloom_strength = ri.Cvar_Get ("r_bloom_strength", "1", CVAR_ARCHIVE);
	r_bloom_threshold = ri.Cvar_Get ("r_bloom_threshold", "0.65", CVAR_ARCHIVE);
	r_bloom_radius = ri.Cvar_Get ("r_bloom_radius", "4", CVAR_ARCHIVE);
	r_bloom_emissive = ri.Cvar_Get ("r_bloom_emissive", "1", CVAR_ARCHIVE);
	r_post->modified = r_post_frame->modified = r_post_resolve->modified = r_bloom->modified = r_bloom_strength->modified = r_bloom_threshold->modified = r_bloom_radius->modified = r_bloom_emissive->modified = true;
	POST_CheckCvars ();
}

/*
=====================================================================================================================================
GL objects
=====================================================================================================================================
*/
// The driver's limits, and whether an sRGB texture can be read as its stored bytes, read once
static void POST_Probe (void)
{
	GLint	v = 0;

	if (post.probed)
		return;
	post.probed = 1;
	GLC_ClearErrors ();
	qglGetIntegerv (GLC_MAX_SAMPLES, &v);
	post.max_samples = v > 0 ? v : 1;
	v = 0;
	qglGetIntegerv (GLC_MAX_RENDERBUFFER_SIZE, &v);
	post.max_rb = v > 0 ? v : 4096;
	GLC_ClearErrors ();
	post.skip_decode = GLC_Extension ("GL_EXT_texture_sRGB_decode");
}

// Binds the window first, so the binding cache does not keep the name of fbo, which is deleted here
static void POST_FreeScene (void)
{
	GLT_Bind (GLC_FRAMEBUFFER, 0);
	if (post.fbo)
		qglDeleteFramebuffers (1, &post.fbo);
	if (post.rb_color)
		qglDeleteRenderbuffers (1, &post.rb_color);
	if (post.rb_depth)
		qglDeleteRenderbuffers (1, &post.rb_depth);
	GLT_Free (&post.copy);
	if (post.rdepth)
		qglDeleteRenderbuffers (1, &post.rdepth);
	post.fbo = post.rb_color = post.rb_depth = post.rdepth = 0;
	post.w = post.h = post.samples = 0;
}

static void POST_FreeLevels (void)
{
	int		i;

	for (i = 1; i <= POST_MAXLEVELS; i++)
		GLT_Free (&post.level[i]);
	if (post.bdepth)
		qglDeleteRenderbuffers (1, &post.bdepth);
	post.bdepth = 0;
	post.nlevels = 0;
	post.vw = post.vh = 0;
}

static int POST_Fail (const char *what, GLenum err)
{
	char	code[32] = "";

	if (err != GL_NO_ERROR)
		Com_sprintf (code, sizeof (code), " (GL error 0x%x)", err);
	ri.Con_Printf (PRINT_ALL, "post effects: %s%s: bloom off, the frame is drawn as before until vid_restart\n", what, code);
	post.failed = 1;
	POST_FreeScene ();
	POST_FreeLevels ();
	return 0;
}

// The window's sample locations, read with the window bound, given to the frame: a renderbuffer's default pattern is the window's
// mirrored in y (measured on an RTX 5070), so edges would be covered by other samples
static void POST_SampleLocations (int samples)
{
	GLfloat	loc[64];
	int		k;

	if (!glcaps.sample_locations || samples > 32)
		return;
	GLT_Bind (GLC_FRAMEBUFFER, 0);
	for (k = 0; k < samples; k++)
		qglGetMultisamplefv (GLC_SAMPLE_POSITION, k, loc + 2 * k);
	GLT_Bind (GLC_FRAMEBUFFER, post.fbo);
	if (qglGetError () != GL_NO_ERROR)
		return;
	qglFramebufferParameteri (GLC_FRAMEBUFFER, GLC_FRAMEBUFFER_PROGRAMMABLE_SAMPLE_LOCATIONS, GL_TRUE);
	qglFramebufferSampleLocationsfv (GLC_FRAMEBUFFER, 0, samples, loc);
	post.located = qglGetError () == GL_NO_ERROR;
}

// The frame the view is drawn into with r_post_frame 1, with depth and stencil. Multisampled, it is resolved into copy;
// single-sampled, copy's texture is its colour.
static int POST_Frame (int samples)
{
	GLenum	err;

	if (post.srgb)
	{
		GL_SelectUnit0 ();
		GL_BindUnit (0, (int) post.copy.texture);
		qglTexParameteri (GL_TEXTURE_2D, GLC_TEXTURE_SRGB_DECODE_EXT, GLC_SKIP_DECODE_EXT);
	}
	qglGenFramebuffers (1, &post.fbo);
	qglGenRenderbuffers (1, &post.rb_depth);
	GLT_Bind (GLC_FRAMEBUFFER, post.fbo);
	qglBindRenderbuffer (GLC_RENDERBUFFER, post.rb_depth);
	if (samples)
	{
		qglGenRenderbuffers (1, &post.rb_color);
		qglRenderbufferStorageMultisample (GLC_RENDERBUFFER, samples, GLC_DEPTH24_STENCIL8, post.w, post.h);
		qglBindRenderbuffer (GLC_RENDERBUFFER, post.rb_color);
		qglRenderbufferStorageMultisample (GLC_RENDERBUFFER, samples, post.srgb ? GLC_SRGB8_ALPHA8 : GLC_RGBA8, post.w, post.h);
		qglFramebufferRenderbuffer (GLC_FRAMEBUFFER, GLC_COLOR_ATTACHMENT0, GLC_RENDERBUFFER, post.rb_color);
		POST_SampleLocations (samples);
	}
	else
	{
		qglRenderbufferStorage (GLC_RENDERBUFFER, GLC_DEPTH24_STENCIL8, post.w, post.h);
		qglFramebufferTexture2D (GLC_FRAMEBUFFER, GLC_COLOR_ATTACHMENT0, GL_TEXTURE_2D, post.copy.texture, 0);
	}
	qglFramebufferRenderbuffer (GLC_FRAMEBUFFER, GLC_DEPTH_STENCIL_ATTACHMENT, GLC_RENDERBUFFER, post.rb_depth);
	qglBindRenderbuffer (GLC_RENDERBUFFER, 0);
	if ((err = qglGetError ()) != GL_NO_ERROR)
		return POST_Fail ("the offscreen frame could not be made", err);
	if (qglCheckFramebufferStatus (GLC_FRAMEBUFFER) != GLC_FRAMEBUFFER_COMPLETE)
		return POST_Fail ("the offscreen frame is incomplete", 0);
	GLT_Bind (GLC_FRAMEBUFFER, 0);
	post.resolve = (int)pv_resolve;
	R_Printf (PRINT_DEVELOPER, "post effects: offscreen frame %d x %d, %s, %.1f MB\n", post.w, post.h,
		samples ? (post.srgb ? (post.located ? "multisampled as the window (its sample locations), resolved in linear light (gamma-correct)"
			: "multisampled as the window (default sample locations), resolved in linear light (gamma-correct)")
			: (post.located ? "multisampled as the window (its sample locations), resolved linearly" : "multisampled as the window (default sample locations), resolved linearly"))
		: "single-sampled",
		(double)post.w * post.h * 4 * (samples ? 2 * samples + 1 : 2) / (1024.0 * 1024.0));
	return 1;
}

// The window-sized copy of the view, and with r_post_frame 1 the frame it is drawn into, with the window's sample count
static int POST_Scene (void)
{
	GLint	s = 0;
	int		samples;

	POST_Probe ();
	qglGetIntegerv (GLC_SAMPLES, &s);			// of the default framebuffer (bound): what gl_multisample really got
	samples = s > 1 ? s : 0;
	if (samples > post.max_samples)
		samples = post.max_samples;
	if (post.copy.fbo && post.w == vid.width && post.h == vid.height && post.samples == samples && post.mode == (int)pv_frame
		&& (post.mode == 0 || post.resolve == (int)pv_resolve))
		return 1;
	POST_FreeScene ();
	if (vid.width > post.max_rb || vid.height > post.max_rb)
		return POST_Fail ("the window is larger than the largest framebuffer", 0);
	// a multisampled frame is stored as sRGB (written and blended as plain bytes: FRAMEBUFFER_SRGB stays off while the view is drawn)
	// so the resolve can average in linear light, as the driver's resolve of the window does (NVIDIA's gamma-correct antialiasing,
	// measured); read back as the stored bytes (sRGB decode skipped)
	post.srgb = pv_frame == 1 && samples && post.skip_decode && pv_resolve == 1;
	post.located = 0;
	if (!GLT_Make (&post.copy, vid.width, vid.height, post.srgb ? GLC_SRGB8_ALPHA8 : GLC_RGBA8, GL_NEAREST))
		return POST_Fail ("the copy of the view could not be made", 0);
	post.w = vid.width;
	post.h = vid.height;
	post.samples = samples;
	post.mode = (int)pv_frame;
	if (post.mode == 1)
		return POST_Frame (samples);
	// r_post_frame 0: the view stays in the window, drawn as it is without post effects; its rectangle is copied (resolved) into the copy for
	// the bloom, and the glow is added onto the window
	R_Printf (PRINT_DEVELOPER, "post effects: the view is drawn into the window (%d x %d%s) and copied out for the bloom, %.1f MB\n", post.w, post.h,
		samples ? ", multisampled" : "", (double)post.w * post.h * 4 / (1024.0 * 1024.0));
	return 1;
}

// the bloom levels for a view of vw x vh: level 1 is half size, each next one half again, as many as POST_MAXLEVELS allows down to 2 pixels
static int POST_Levels (int vw, int vh)
{
	int		i, w, h;

	if (post.nlevels && post.vw == vw && post.vh == vh)
		return 1;
	POST_FreeLevels ();
	w = vw;
	h = vh;
	for (i = 1; i <= POST_MAXLEVELS; i++)
	{
		w /= 2;
		h /= 2;
		if (w < 2 || h < 2)
			break;
		if (!GLT_Make (&post.level[i], w, h, GLC_RGBA16F, GL_LINEAR))
			return POST_Fail ("the bloom levels could not be made", 0);
		post.nlevels = i;
	}
	if (!post.nlevels)
		return 0;
	post.vw = vw;
	post.vh = vh;
	return 1;
}

/*
=====================================================================================================================================
Programs (GLSL 3.30, after the layer's prelude; shaders/post*.glsl). The passes draw the full-screen triangles in clip space (no matrices), reading
their source on unit 2 (s_tex2) and the bloom on unit 3 (s_tex3); texel addresses come from gl_FragCoord. The emissive one draws
the overlay's surfaces in the view.
=====================================================================================================================================
*/

static int POST_Programs (void)
{
	if (post.prog_built)
		return post.prog_ok;
	post.prog_built = 1;
	post.prog_ok = GLP_Build330 (&post.pre, "post_bloom_prefilter", glsl_post_vert, glsl_post_bloom_prefilter_frag, NULL)
		&& GLP_Build330 (&post.down, "post_bloom_down", glsl_post_vert, glsl_post_bloom_down_frag, NULL)
		&& GLP_Build330 (&post.up, "post_bloom_up", glsl_post_vert, glsl_post_bloom_up_frag, NULL)
		&& GLP_Build330 (&post.comp, "post_composite", glsl_post_vert, glsl_post_composite_frag, NULL)
		&& GLP_Build330 (&post.compb, "post_composite_bloom", glsl_post_vert, glsl_post_composite_frag, "#define BLOOM\n")
		&& GLP_Build330 (&post.compa, "post_bloom_add", glsl_post_vert, glsl_post_composite_frag, "#define ADD\n")
		&& GLP_Build330 (&post.emis, "post_bloom_emissive", glsl_post_bloom_emissive_vert, glsl_post_bloom_emissive_frag, NULL);
	if (!post.prog_ok)
	{
		ri.Con_Printf (PRINT_ALL, "post effects: a post program did not build (the log is above): bloom off, the frame is drawn as before\n");
		return 0;
	}
	post.pre_inv = GLP_Uniform (&post.pre, "u_inv");
	post.pre_org = GLP_Uniform (&post.pre, "u_org");
	post.pre_thr = GLP_Uniform (&post.pre, "u_thr");
	post.down_inv = GLP_Uniform (&post.down, "u_inv");
	post.up_inv = GLP_Uniform (&post.up, "u_inv");
	post.up_gain = GLP_Uniform (&post.up, "u_gain");
	post.comp_inv = GLP_Uniform (&post.comp, "u_inv");
	post.compb_inv = GLP_Uniform (&post.compb, "u_inv");
	post.compb_view = GLP_Uniform (&post.compb, "u_view");
	post.compb_str = GLP_Uniform (&post.compb, "u_str");
	post.compa_view = GLP_Uniform (&post.compa, "u_view");
	post.compa_str = GLP_Uniform (&post.compa, "u_str");
	post.emis_col = GLP_Uniform (&post.emis, "u_col");
	return 1;
}

/*
=====================================================================================================================================
The frame
=====================================================================================================================================
*/

// draws the emissive triangles streamed since the last draw
static void POST_EmisDraw (void)
{
	if (!post.emis_verts)
		return;
	GLB_StreamCommit (&post.emis_stream);
	GLV_SetStream (&post_emis_format, &post.emis_stream, 0);
	GLV_Draw (GL_TRIANGLES, post.emis_verts, 0, NULL, post.emis_first);
	post.emis_verts = 0;
}

// Sets the glow of the material whose polygons follow, after drawing the triangles streamed for the one before it
static void POST_EmisColor (const float *rgb)
{
	float	c[3];

	POST_EmisDraw ();
	c[0] = rgb[0] * post.emissive;
	c[1] = rgb[1] * post.emissive;
	c[2] = rgb[2] * post.emissive;
	GLP_Set3fv (&post.emis, post.emis_col, c);
}

// Adds the polygon to the stream as the triangles (0, i, i + 1). Triangles waiting in the stream are drawn before it
// starts again at its beginning; a polygon larger than the stream goes in several pieces.
static void POST_EmisPolygon (const glpoly_t *p)
{
	int		first, left, n, k, offset, bytes;
	float	*v;

	for (first = 1, left = p->numverts - 2; left > 0; first += n, left -= n)
	{
		n = left < POST_EMIS_TRIS ? left : POST_EMIS_TRIS;
		bytes = n * 3 * POST_EMIS_VERTEX;
		if (post.emis_stream.head + bytes > post.emis_stream.size)
			POST_EmisDraw ();
		v = (float *) GLB_StreamAlloc (&post.emis_stream, bytes, POST_EMIS_VERTEX, &offset);
		if (!v)
			return;
		if (!post.emis_verts)
			post.emis_first = offset / POST_EMIS_VERTEX;
		for (k = first; k < first + n; k++, v += 3 * 3)
		{
			memcpy (v, p->verts[0], POST_EMIS_VERTEX);
			memcpy (v + 3, p->verts[k], POST_EMIS_VERTEX);
			memcpy (v + 6, p->verts[k + 1], POST_EMIS_VERTEX);
		}
		post.emis_verts += n * 3;
	}
}

// Makes the emissive pass's vertex stream and depth buffers (full size on copy, half size on level 1) if they are missing.
// On failure prints one line, turns the emissive glow off and returns false.
static qboolean POST_EmisMake (void)
{
	GLenum	err;

	if (!post.emis_stream.id)
		GLB_CreateStream (&post.emis_stream, GLC_ARRAY_BUFFER, POST_EMIS_BYTES);
	if (post.rdepth && post.bdepth)
		return true;
	GLC_ClearErrors ();
	if (!post.rdepth)
	{
		qglGenRenderbuffers (1, &post.rdepth);
		qglBindRenderbuffer (GLC_RENDERBUFFER, post.rdepth);
		qglRenderbufferStorage (GLC_RENDERBUFFER, GLC_DEPTH24_STENCIL8, post.w, post.h);
		GLT_Bind (GLC_FRAMEBUFFER, post.copy.fbo);
		qglFramebufferRenderbuffer (GLC_FRAMEBUFFER, GLC_DEPTH_ATTACHMENT, GLC_RENDERBUFFER, post.rdepth);
	}
	if (!post.bdepth)
	{
		qglGenRenderbuffers (1, &post.bdepth);
		qglBindRenderbuffer (GLC_RENDERBUFFER, post.bdepth);
		qglRenderbufferStorage (GLC_RENDERBUFFER, GLC_DEPTH24_STENCIL8, post.level[1].width, post.level[1].height);
		GLT_Bind (GLC_FRAMEBUFFER, post.level[1].fbo);
		qglFramebufferRenderbuffer (GLC_FRAMEBUFFER, GLC_DEPTH_ATTACHMENT, GLC_RENDERBUFFER, post.bdepth);
	}
	qglBindRenderbuffer (GLC_RENDERBUFFER, 0);
	err = qglGetError ();
	if (err == GL_NO_ERROR && qglCheckFramebufferStatus (GLC_FRAMEBUFFER) == GLC_FRAMEBUFFER_COMPLETE)
		return true;
	ri.Con_Printf (PRINT_ALL, "post effects: the emissive glow's depth could not be made%s: bulbs glow by their display value only\n",
		err != GL_NO_ERROR ? va (" (GL error 0x%x)", err) : "");
	post.emis_failed = 1;
	return false;
}

/*
The emissive source: the scene's depth copied (resolved) out of the frame it was drawn into, scaled to level 1, and the overlay's
visible emissive surfaces drawn into level 1 on top of the thresholded scene, depth-tested, added. The bulb's glow then follows its emission
(KHR_materials_emissive_strength), not its display value, which the fog and the 8-bit frame cap below the threshold.
*/
static void POST_Emissive (GLuint src)
{
	GLenum	err;
	GLboolean	dm = GL_TRUE;
	glvtarget_t	target;
	int		x0 = post.vx, y0 = post.vy;

	if (post.emissive <= 0 || post.emis_failed || !POST_EmisMake ())
		return;
	GLC_ClearErrors ();
	GLT_Bind (GLC_READ_FRAMEBUFFER, src);
	GLT_Bind (GLC_DRAW_FRAMEBUFFER, post.copy.fbo);
	qglBlitFramebuffer (x0, y0, x0 + post.vwid, y0 + post.vhei, x0, y0, x0 + post.vwid, y0 + post.vhei, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
	GLT_Bind (GLC_READ_FRAMEBUFFER, post.copy.fbo);
	GLT_Bind (GLC_DRAW_FRAMEBUFFER, post.level[1].fbo);
	qglBlitFramebuffer (x0, y0, x0 + post.vwid, y0 + post.vhei, 0, 0, post.level[1].width, post.level[1].height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
	err = qglGetError ();
	GLT_Bind (GLC_FRAMEBUFFER, post.level[1].fbo);
	if (err != GL_NO_ERROR)
	{
		ri.Con_Printf (PRINT_ALL, "post effects: the scene's depth could not be copied (GL error 0x%x): bulbs glow by their display value only\n", err);
		post.emis_failed = 1;
		return;
	}
	R_SetupGL (r_farplane);					// the view's projection and modelview (R_Flash left 2D ones); its viewport is replaced
	GLF_SetViewport (0, 0, post.level[1].width, post.level[1].height);
	qglGetBooleanv (GL_DEPTH_WRITEMASK, &dm);
	qglDisable (GL_CULL_FACE);
	qglEnable (GL_DEPTH_TEST);
	qglDepthFunc (GL_LEQUAL);
	qglDepthMask (GL_FALSE);
	GLV_FrameTarget (&target);
	target.offset_factor = -1;
	target.offset_units = -8;				// the half-size depth is the nearest texel's: the surface itself must pass
	GLV_SetTarget (&target);
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_ONE, GL_ONE);
	GLP_Use (&post.emis);
	OVL_DrawEmissive (POST_EmisColor, POST_EmisPolygon);
	POST_EmisDraw ();
	qglDisable (GL_BLEND);
	GLV_SetTarget (NULL);
	qglDepthMask (dm);
	qglDisable (GL_DEPTH_TEST);
}

// what this frame's bloom is: r_bloom 2 the cvars, 1 the map's overlay (asset.extras.kingpin.bloom), 0 none
static int POST_BloomWanted (void)
{
	float	v[4];

	if (pv_bloom == 2)
	{
		post.strength = pv_strength;
		post.threshold = pv_threshold;
		post.radius = pv_radius;
		post.emissive = pv_emissive;
	}
	else if (pv_bloom == 1)
	{
		v[0] = pv_strength;
		v[1] = pv_threshold;
		v[2] = pv_radius;
		v[3] = pv_emissive;
		if (!OVL_Bloom (v))
			return 0;
		post.strength = v[0];
		post.threshold = v[1];
		post.radius = v[2];
		post.emissive = v[3];
	}
	else
		return 0;
	return post.strength > 0;
}

unsigned int POST_SceneFramebuffer (void)
{
	return post.active && post.mode == 1 ? post.fbo : 0;
}

/*
POST_Begin (R_RenderView, before anything of the view is drawn): decides whether this view gets post effects and, with r_post_frame 1,
binds the offscreen frame it is drawn into.
*/
void POST_Begin (void)
{
	int		need;

	post.active = post.bloom = 0;
	if (!r_post)
		return;
	POST_CheckCvars ();
	if (pv_post == 0 || post.failed)
		return;
	if (!r_worldmodel || (r_newrefdef.rdflags & (RDF_NOWORLDMODEL | RDF_NOWORLDMODELALPHA)) || r_newrefdef.width <= 0 || r_newrefdef.height <= 0)
		return;
	if (gl_state.stereo_enabled)
		return;
	post.bloom = POST_BloomWanted ();
	need = post.bloom || pv_post == 2;
	if (!need)
		return;
	if (gl_ztrick->value)
	{
		if (KPLog_Once (LO_RUN, "post.ztrick", 0))
			ri.Con_Printf (PRINT_ALL, "post effects: off while gl_ztrick is set\n");
		post.bloom = 0;
		return;
	}
	if (!POST_Programs () || !POST_Scene ())
	{
		post.bloom = 0;
		return;
	}
	post.vx = r_newrefdef.x;
	post.vwid = r_newrefdef.width;
	post.vhei = r_newrefdef.height;
	post.vy = vid.height - r_newrefdef.y - r_newrefdef.height;
	if (post.vx < 0 || post.vy < 0 || post.vx + post.vwid > post.w || post.vy + post.vhei > post.h)
	{
		post.bloom = 0;
		return;
	}
	if (post.bloom && !POST_Levels (post.vwid, post.vhei))
	{
		post.bloom = 0;
		if (post.failed || pv_post != 2)
			return;
	}
	post.active = 1;
	if (post.mode == 0)
		return;					// the window stays the target
	GLT_Bind (GLC_FRAMEBUFFER, post.fbo);
	// the window got R_Clear in R_BeginFrame (gl_ztrick is off here): the same for this frame
	{
		GLboolean	dm = GL_TRUE;

		qglGetBooleanv (GL_DEPTH_WRITEMASK, &dm);
		if (!dm)
			qglDepthMask (GL_TRUE);
		qglClear (gl_clear->value ? (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT) : (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT));
		if (!dm)
			qglDepthMask (GL_FALSE);
	}
}

// The view's rectangle copied out of the window, or resolved out of the multisampled frame; a single-sampled frame was drawn into
// the copy itself
static void POST_CopyView (void)
{
	if (post.mode == 1 && !post.samples)
		return;
	GLQ_Flush ();		// queued quads belong to the view, drawn before FRAMEBUFFER_SRGB changes how colours are written
	if (post.srgb)
		qglEnable (GLC_FRAMEBUFFER_SRGB);
	GLT_Copy (post.mode == 0 ? 0 : post.fbo, post.copy.fbo, post.vx, post.vy, post.vwid, post.vhei);
	if (post.srgb)
		qglDisable (GLC_FRAMEBUFFER_SRGB);
}

// The number of bloom levels the glow's reach uses (1 to nlevels) and the weight of the deepest one
static int POST_BloomDepth (float *deepest_weight)
{
	float	reach = post.radius * 0.01f * post.vhei, lv;
	int		n;

	// reach is the glow's reach in pixels; it uses log2 (reach) - 1 levels, and the part past a whole number is the deepest
	// level's weight
	lv = (float)(log (reach > 2 ? reach : 2) / log (2.0)) - 1;
	if (lv < 1)
		lv = 1;
	if (lv > post.nlevels)
		lv = (float)post.nlevels;
	n = (int)ceil (lv);
	*deepest_weight = lv - (n - 1);		// 1 when lv is a whole number
	return n;
}

// Fills level 1 with the glow: the thresholded view and the emissive surfaces, spread down n levels and added back up,
// the deepest level times deepest_weight. inv is 1 / the copy's size.
static void POST_BloomChain (int n, float deepest_weight, const float *inv)
{
	float	v4[4];
	int		i;

	// 1: the prefilter, scene -> level 1
	GLT_Bind (GLC_FRAMEBUFFER, post.level[1].fbo);
	GLF_SetViewport (0, 0, post.level[1].width, post.level[1].height);
	GLP_Use (&post.pre);
	GLP_Set2fv (&post.pre, post.pre_inv, inv);
	v4[0] = (float)post.vx;
	v4[1] = (float)post.vy;
	GLP_Set2fv (&post.pre, post.pre_org, v4);
	v4[0] = post.threshold;
	v4[1] = POST_KNEE;
	GLP_Set2fv (&post.pre, post.pre_thr, v4);
	GL_BindUnit (2, (int) post.copy.texture);
	GLT_DrawFullScreen ();
	POST_Emissive (post.mode == 1 ? post.fbo : 0);

	// 2: down the chain
	GLP_Use (&post.down);
	for (i = 1; i < n; i++)
	{
		GLT_Bind (GLC_FRAMEBUFFER, post.level[i + 1].fbo);
		GLF_SetViewport (0, 0, post.level[i + 1].width, post.level[i + 1].height);
		v4[0] = 1.0f / post.level[i].width;
		v4[1] = 1.0f / post.level[i].height;
		GLP_Set2fv (&post.down, post.down_inv, v4);
		GL_BindUnit (2, (int) post.level[i].texture);
		GLT_DrawFullScreen ();
	}

	// 3: up the chain, each level added onto the one above (the deepest with its fractional weight)
	if (n == 1)
		return;
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_ONE, GL_ONE);
	GLP_Use (&post.up);
	for (i = n - 1; i >= 1; i--)
	{
		GLT_Bind (GLC_FRAMEBUFFER, post.level[i].fbo);
		GLF_SetViewport (0, 0, post.level[i].width, post.level[i].height);
		v4[0] = 1.0f / post.level[i + 1].width;
		v4[1] = 1.0f / post.level[i + 1].height;
		GLP_Set2fv (&post.up, post.up_inv, v4);
		GLP_Set1f (&post.up, post.up_gain, i == n - 1 ? deepest_weight : 1.0f);
		GL_BindUnit (2, (int) post.level[i + 1].texture);
		GLT_DrawFullScreen ();
	}
	qglDisable (GL_BLEND);
}

// resolve, bloom, and the composite into the window's view rectangle. Leaves the window bound, no program, texture unit 0 active,
// the blend function as it found it
static void POST_Composite (void)
{
	GLenum	sb, db;
	float	inv[2], v4[4];
	int		n, x0, y0;
	float	deepest_weight, wsum = 1;

	if (!post.active)
		return;
	post.active = 0;
	x0 = post.vx;
	y0 = post.vy;
	POST_CopyView ();
	GLS_BlendFunc (&sb, &db);
	GLT_PlainState ();
	inv[0] = 1.0f / post.w;
	inv[1] = 1.0f / post.h;
	if (post.bloom)
	{
		n = POST_BloomDepth (&deepest_weight);
		wsum = (n - 1) + deepest_weight;
		POST_BloomChain (n, deepest_weight, inv);
	}

	// the composite into the window's view rectangle
	GLT_Bind (GLC_FRAMEBUFFER, 0);
	GLF_SetViewport (x0, y0, post.vwid, post.vhei);
	v4[0] = (float)x0;
	v4[1] = (float)y0;
	v4[2] = 1.0f / post.vwid;
	v4[3] = 1.0f / post.vhei;
	if (post.mode == 0)
	{
		// the window holds the view as drawn: only the glow is added (where it is 0 the pixel is not changed)
		if (post.bloom)
		{
			qglEnable (GL_BLEND);
			qglBlendFunc (GL_ONE, GL_ONE);
			GLP_Use (&post.compa);
			GLP_Set4fv (&post.compa, post.compa_view, v4);
			GLP_Set1f (&post.compa, post.compa_str, post.strength / wsum);
			GL_BindUnit (3, (int) post.level[1].texture);
			GLT_DrawFullScreen ();
			qglDisable (GL_BLEND);
		}
	}
	else if (post.bloom)
	{
		GLP_Use (&post.compb);
		GLP_Set2fv (&post.compb, post.compb_inv, inv);
		GLP_Set4fv (&post.compb, post.compb_view, v4);
		GLP_Set1f (&post.compb, post.compb_str, post.strength / wsum);
		GL_BindUnit (3, (int) post.level[1].texture);
	}
	else
	{
		GLP_Use (&post.comp);
		GLP_Set2fv (&post.comp, post.comp_inv, inv);
	}
	if (post.mode == 1)
	{
		GL_BindUnit (2, (int) post.copy.texture);
		GLT_DrawFullScreen ();
	}

	GLP_Use (NULL);
	GL_SelectUnit0 ();
	qglBlendFunc (sb, db);
}

// this view's area for the view passes; false for a scene without a world
static qboolean POST_ViewFrame (kppostframe_t *view)
{
	if (!r_worldmodel || (r_newrefdef.rdflags & (RDF_NOWORLDMODEL | RDF_NOWORLDMODELALPHA)))
		return false;
	view->stage = KP_POST_VIEW;
	view->x = r_newrefdef.x;
	view->y = vid.height - r_newrefdef.y - r_newrefdef.height;
	view->width = r_newrefdef.width;
	view->height = r_newrefdef.height;
	view->window_width = vid.width;
	view->window_height = vid.height;
	view->time = r_newrefdef.time;
	return true;
}

/*
POST_End (R_RenderView, after R_Flash): the view's own post effects, then the modules' view passes over it. R_SetGL2D follows.
*/
void POST_End (void)
{
	kppostframe_t	view;

	POST_Composite ();
	if (POST_ViewFrame (&view))
		KP_PostPassesRun (&view);
}

/*
POST_Shutdown (R_Shutdown, the context still current): removes the modules' passes and frees the GL objects made here. The bloom
programs are only forgotten: GLP_FreeAll (GLC_Shutdown) deletes them.
*/
void POST_Shutdown (void)
{
	KP_PostPassesClear ();
	POST_FreeScene ();
	POST_FreeLevels ();
	GLB_Free (&post.emis_stream);
	memset (&post, 0, sizeof(post));
}
