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
 * gl_vstate.c: vertex set-up, the bound-object cache, the draw target, the legacy brackets and the state audit of the
 * shared GL layer (gl_core.h).
 *
 * Cached: the bound vertex array, the bound array buffer, and for each vertex array its element buffer and its enabled
 * generic attribute arrays with their pointers; the current program is gl_program.c's. Textures stay GL_Bind's.
 *
 * Two vertex arrays are used. Inside a legacy bracket it is vertex array 0, the default object, which fixed-function
 * code uses too. Outside every bracket it is the layer's own, made at the first draw there; fixed-function code never
 * runs in it. GLV_SetStream records what the next draw wants; GLV_Draw applies the difference to the vertex array it
 * draws from.
 *
 * The audit and the checks in front of the fixed-function entry points exist only in KP_GL_CHECKS builds.
 */
#include "gl_local.h"
#include "gl_core.h"
#include "gl_glstate.h"

#define UNKNOWN ((unsigned) -1)

typedef struct {
	unsigned buf;
	int      size;
	GLenum   type;
	int      normalized;
	int      stride;
	size_t   offset;
} attrptr_t;

// what one vertex array holds: its element buffer and its generic attribute arrays
typedef struct {
	int       known;				// 0 until Reset_Arrays has put this vertex array's arrays and buffers in a known state
	unsigned  element;
	int       enabled[GLA_COUNT];	// -1 unknown, 0 off, 1 on
	attrptr_t cur[GLA_COUNT];		// what the GL pointer was last set to (meaningful when enabled)
} vertexarray_t;

static vertexarray_t legacy_va;				// vertex array 0, used inside a bracket
static vertexarray_t layer_va;				// the layer's own, used outside every bracket
static unsigned      layer_vao;				// its name; 0 until the first draw outside a bracket
static unsigned      bound_vao = UNKNOWN;
static unsigned      bound_array = UNKNOWN;
static attrptr_t     want[GLA_COUNT];		// recorded by GLV_SetStream since the last draw
static int           want_on[GLA_COUNT];
static int           legacy_depth;
static const char   *legacy_where = "";		// the outermost open bracket's call site
static glvtarget_t   target_gl = { 0, 1, true, false };	// what GLV_SetTarget last put in GL
static qboolean      target_known;			// false until GLV_SetTarget has applied target_gl to the current context
static qboolean      target_set;			// a target other than the frame's own is in force

static void Forget_VertexArray (vertexarray_t *va)
{
	int i;

	va->known = 0;
	va->element = UNKNOWN;
	for (i = 0; i < GLA_COUNT; i++)
		va->enabled[i] = -1;
}

// the cache of the vertex array GL has bound, NULL when that is not known
static vertexarray_t *Bound_VertexArray (void)
{
	if (bound_vao == 0)
		return &legacy_va;
	if (layer_vao && bound_vao == layer_vao)
		return &layer_va;
	return NULL;
}

static void Bind_VertexArray (unsigned id)
{
	if (bound_vao == id)
		return;
	qglBindVertexArray (id);
	bound_vao = id;
}

void GLV_BindBuffer (GLenum target, unsigned id)
{
	unsigned      *slot;
	vertexarray_t *va;

	if (target == GLC_ARRAY_BUFFER)
		slot = &bound_array;
	else if (target == GLC_ELEMENT_ARRAY_BUFFER)
	{
		va = Bound_VertexArray ();
		slot = va ? &va->element : NULL;
	}
	else
	{
		qglBindBuffer (target, id);		// e.g. pixel unpack: not cached
		return;
	}
	if (slot && *slot == id)
		return;
	qglBindBuffer (target, id);
	if (slot)
		*slot = id;
}

unsigned GLV_BoundBuffer (GLenum target)
{
	vertexarray_t *va;

	if (target != GLC_ELEMENT_ARRAY_BUFFER)
		return bound_array;
	va = Bound_VertexArray ();
	return va ? va->element : UNKNOWN;
}

void GLV_SetStream (const glvformat_t *fmt, const glbuf_t *vbo, int base_offset)
{
	int i;

	for (i = 0; i < fmt->num_attrs; i++)
	{
		const glvattr_t *a = &fmt->attrs[i];

		if (a->attrib >= GLA_COUNT || a->attrib >= glcaps.max_vertex_attribs)
			continue;
		want_on[a->attrib] = 1;
		want[a->attrib].buf = vbo->id;
		want[a->attrib].size = a->size;
		want[a->attrib].type = a->type;
		want[a->attrib].normalized = a->normalized;
		want[a->attrib].stride = fmt->stride;
		want[a->attrib].offset = (size_t) base_offset + a->offset;
	}
}

static void Apply_Attribs (vertexarray_t *va)
{
	int i;

	for (i = 0; i < GLA_COUNT && i < glcaps.max_vertex_attribs; i++)
	{
		if (want_on[i])
		{
			if (va->enabled[i] != 1)
			{
				qglEnableVertexAttribArray (i);
				va->enabled[i] = 1;
				memset (&va->cur[i], 0xff, sizeof (va->cur[i]));	// pointer unknown after (re-)enable
			}
			if (memcmp (&va->cur[i], &want[i], sizeof (va->cur[i])))
			{
				GLV_BindBuffer (GLC_ARRAY_BUFFER, want[i].buf);
				qglVertexAttribPointer (i, want[i].size, want[i].type, (GLboolean) want[i].normalized, want[i].stride, (const void *) want[i].offset);
				va->cur[i] = want[i];
			}
		}
		else if (va->enabled[i] != 0)
		{
			qglDisableVertexAttribArray (i);
			va->enabled[i] = 0;
		}
	}
	memset (want_on, 0, sizeof (want_on));
}

/*
 * Turns off the generic arrays of the bound vertex array (va) and unbinds the array and element buffers, leaving what
 * GLV_SetStream recorded for the coming draw and the current program alone.
 */
static void Reset_Arrays (vertexarray_t *va)
{
	int i;

	for (i = 0; i < GLA_COUNT && i < glcaps.max_vertex_attribs; i++)
	{
		if (va->enabled[i] != 0)
			qglDisableVertexAttribArray (i);
		va->enabled[i] = 0;
	}
	GLV_BindBuffer (GLC_ARRAY_BUFFER, 0);
	GLV_BindBuffer (GLC_ELEMENT_ARRAY_BUFFER, 0);
	va->known = 1;
}

// binds the vertex array a draw uses here (vertex array 0 inside a bracket, else the layer's) and returns its cache
static vertexarray_t *Draw_VertexArray (void)
{
	if (legacy_depth > 0)
	{
		Bind_VertexArray (0);
		return &legacy_va;
	}
	if (!layer_vao)
	{
		qglGenVertexArrays (1, &layer_vao);
		Forget_VertexArray (&layer_va);
	}
	Bind_VertexArray (layer_vao);
	return &layer_va;
}

// sets up a draw: the vertex array with the recorded streams, the frame block and kp_Model for a GLSL 3.30 program, and
// ibo (NULL: none) as the element buffer; outside a bracket it then audits GL's state
static void Draw_Prepare (const glbuf_t *ibo)
{
	vertexarray_t *va = Draw_VertexArray ();

	if (!va->known)
		Reset_Arrays (va);
	Apply_Attribs (va);
	if (GLP_CurrentIs330 ())	// only GLSL 3.30 programs read the frame block
		GLF_Commit ();
	GLP_CommitModel ();
	if (ibo)
		GLV_BindBuffer (GLC_ELEMENT_ARRAY_BUFFER, ibo->id);
	if (!legacy_depth)
		GLV_Audit (GLP_CurrentName ());
}

void GLV_Draw (GLenum mode, int count, GLenum index_type, const glbuf_t *ibo, int index_offset)
{
	Draw_Prepare (ibo);
	if (ibo)
		qglDrawElements (mode, count, index_type, (const void *) (size_t) index_offset);
	else
		qglDrawArrays (mode, index_offset, count);
}

void GLV_MultiDraw (GLenum mode, GLenum index_type, const glbuf_t *ibo, const glvruns_t *runs)
{
	if (runs->num_runs <= 0)
		return;
	Draw_Prepare (ibo);
	if (ibo)
		qglMultiDrawElements (mode, runs->counts, index_type, runs->offsets, runs->num_runs);
	else
		qglMultiDrawArrays (mode, runs->firsts, runs->counts, runs->num_runs);
}

// Unbinds the program and drops the streams recorded for the next draw. In a compatibility context it also binds
// vertex array 0 with no arrays and no buffers, the state fixed-function code expects; a core context does not let
// vertex array 0 be used.
void GLV_Reset (void)
{
	if (!GLC_IsCoreProfile ())
	{
		Bind_VertexArray (0);
		Reset_Arrays (&legacy_va);
	}
	memset (want_on, 0, sizeof (want_on));
	GLP_Use (NULL);
}

void GLV_FrameTarget (glvtarget_t *t)
{
	t->depth_near = gldepthmin;
	t->depth_far = gldepthmax;
	if (gldepthmin == gldepthmax)		// both 0 until the first 3D frame sets them: GL's default range
	{
		t->depth_near = 0;
		t->depth_far = 1;
	}
	t->color_write = true;
	t->stencil_once = false;
}

// Flushes the queue, then sets the depth range, colour mask and stencil test where they differ from what was last set.
void GLV_SetTarget (const glvtarget_t *t)
{
	glvtarget_t frame;

	GLQ_Flush ();
	target_set = t != NULL;
	if (!t)
	{
		GLV_FrameTarget (&frame);
		t = &frame;
	}
	if (!target_known || t->depth_near != target_gl.depth_near || t->depth_far != target_gl.depth_far)
		qglDepthRange (t->depth_near, t->depth_far);
	if (!target_known || t->color_write != target_gl.color_write)
		qglColorMask (t->color_write, t->color_write, t->color_write, t->color_write);
	if (!target_known || t->stencil_once != target_gl.stencil_once)
	{
		if (t->stencil_once)
		{
			qglEnable (GL_STENCIL_TEST);
			qglStencilFunc (GL_EQUAL, 0, ~0u);
			qglStencilOp (GL_KEEP, GL_KEEP, GL_INCR);
		}
		else
			qglDisable (GL_STENCIL_TEST);
	}
	target_gl = *t;
	target_known = true;
}

void GLV_Invalidate (void)
{
	bound_vao = bound_array = UNKNOWN;
	Forget_VertexArray (&legacy_va);
	Forget_VertexArray (&layer_va);
	memset (want_on, 0, sizeof (want_on));
	target_known = false;
	GLP_InvalidateCache ();
}

void GLV_Shutdown (void)
{
	target_known = false;
	target_set = false;
	if (!layer_vao)
		return;
	if (bound_vao == layer_vao)
		Bind_VertexArray (0);
	qglDeleteVertexArrays (1, &layer_vao);
	layer_vao = 0;
	Forget_VertexArray (&layer_va);
}

/* ---- the audit (KP_GL_CHECKS builds) ------------------------------------------------------------------------- */

#ifndef KP_GL_CHECKS

void GLV_LegacyCheck (const char *entry)
{
}

void GLV_Audit (const char *where)
{
}

void GLV_AuditInstall (void)
{
}

static void Audit_BracketEnd (const char *where)
{
}

static void Audit_NoBracket (void)
{
}

#else

#define AUDIT_MAX_LINES				4096	// distinct lines remembered; past that every line is written

static unsigned audit_seen[AUDIT_MAX_LINES];	// hashes of the lines written so far (0: free slot)

static unsigned Audit_Hash (unsigned h, const char *s)
{
	for (; *s; s++)
		h = (h ^ (byte) *s) * 16777619u;
	return (h ^ 0xff) * 16777619u;
}

// true the first time where and subject come together: each difference is written once, not at every draw
static qboolean Audit_FirstTime (const char *where, const char *subject)
{
	unsigned h = Audit_Hash (Audit_Hash (2166136261u, where), subject);
	unsigned i, n;

	if (!h)
		h = 1;
	for (i = h % AUDIT_MAX_LINES, n = 0; n < AUDIT_MAX_LINES; i = (i + 1) % AUDIT_MAX_LINES, n++)
	{
		if (audit_seen[i] == h)
			return false;
		if (!audit_seen[i])
		{
			audit_seen[i] = h;
			return true;
		}
	}
	return true;
}

static void Audit_Say (const char *where, const char *subject, const char *text)
{
	if (Audit_FirstTime (where, subject))
		ri.Con_Printf (PRINT_ALL, "gl audit: %s: %s\n", where, text);
}

static void Audit_Int (const char *where, const char *state, int actual, int expected)
{
	char text[160];

	if (actual == expected)
		return;
	Com_sprintf (text, sizeof (text), "%s is %i, the cache says %i", state, actual, expected);
	Audit_Say (where, state, text);
}

// equal, allowing for the driver's products differing from ours in the last bits
static qboolean Audit_Near (float actual, float expected)
{
	return fabs (actual - expected) <= 1e-4 * (1 + fabs (expected));
}

static void Audit_Float (const char *where, const char *state, float actual, float expected)
{
	char text[160];

	if (Audit_Near (actual, expected))
		return;
	Com_sprintf (text, sizeof (text), "%s is %g, the cache says %g", state, actual, expected);
	Audit_Say (where, state, text);
}

static int Audit_GetInt (GLenum pname)
{
	GLint v = 0;

	qglGetIntegerv (pname, &v);
	return v;
}

// checks a bound object's name against the cache; skipped when the cache does not know it
static void Audit_Name (const char *where, const char *state, GLenum pname, unsigned cached)
{
	if (cached != UNKNOWN)
		Audit_Int (where, state, Audit_GetInt (pname), (int) cached);
}

// the bound objects and the bound vertex array's generic arrays
static void Audit_Objects (const char *where)
{
	vertexarray_t *va = Bound_VertexArray ();
	GLint          ubo = 0;
	int            i;

	Audit_Name (where, "the program", GLC_CURRENT_PROGRAM, GLP_Current ());
	Audit_Name (where, "the vertex array", GLC_VERTEX_ARRAY_BINDING, bound_vao);
	Audit_Name (where, "the array buffer", GLC_ARRAY_BUFFER_BINDING, bound_array);
	if (va)
		Audit_Name (where, "the element buffer", GLC_ELEMENT_ARRAY_BUFFER_BINDING, va->element);
	qglGetIntegeri_v (GLC_UNIFORM_BUFFER_BINDING, GLF_FRAME_BINDING, &ubo);
	Audit_Int (where, "the frame block's buffer", ubo, (int) GLF_Buffer ());
	for (i = 0; va && i < GLA_COUNT && i < glcaps.max_vertex_attribs; i++)
	{
		GLint on = 0;
		char  state[48];

		if (va->enabled[i] < 0)
			continue;
		qglGetVertexAttribiv (i, GLC_VERTEX_ATTRIB_ARRAY_ENABLED, &on);
		Com_sprintf (state, sizeof (state), "generic array %i", i);
		Audit_Int (where, state, on != 0, va->enabled[i]);
	}
}

// the 2D texture on each unit, read by making it active; the active unit is put back
static void Audit_ReadUnits (int *names)
{
	int active = Audit_GetInt (GLC_ACTIVE_TEXTURE);
	int u;

	for (u = 0; u < GLP_TEXTURE_UNITS; u++)
	{
		qglActiveTexture (GLC_TEXTURE0 + u);
		names[u] = Audit_GetInt (GL_TEXTURE_BINDING_2D);
	}
	qglActiveTexture (active);
}

// every unit against the texture cache; a unit the cache does not know is skipped
static void Audit_Textures (const char *where)
{
	int  names[GLP_TEXTURE_UNITS];
	int  u;
	char state[48];

	Audit_Int (where, "the active texture unit", Audit_GetInt (GLC_ACTIVE_TEXTURE) - GLC_TEXTURE0, gl_state.currenttmu);
	Audit_ReadUnits (names);
	for (u = 0; u < GLP_TEXTURE_UNITS; u++)
	{
		if (gl_state.currenttextures[u] < 0)
			continue;
		Com_sprintf (state, sizeof (state), "the texture on unit %i", u);
		Audit_Int (where, state, names[u], gl_state.currenttextures[u]);
	}
}

// the target in force: the one GLV_SetTarget was given, else the frame's own
static void Current_Target (glvtarget_t *t)
{
	if (target_set)
		*t = target_gl;
	else
		GLV_FrameTarget (t);
}

// Where the draw lands: the framebuffer GLT_Bind left bound, with the viewport and blend function the renderer set, and
// the depth range, colour mask and stencil test of the target in force (GLV_SetTarget); the scissor and polygon offset
// tests off.
static void Audit_Target (const char *where)
{
	static const char *const viewport[4] = { "the viewport's x", "the viewport's y", "the viewport's width", "the viewport's height" };
	const glframe_t *f = GLF_Frame ();
	glvtarget_t      want;
	GLint            vp[4];
	GLboolean        mask[4];
	GLfloat          range[2];
	GLenum           src, dst;
	int              i;

	Audit_Int (where, "the draw framebuffer", Audit_GetInt (GLC_DRAW_FRAMEBUFFER_BINDING), (int) GLT_DrawBound ());
	if (!GLT_DrawBound () && !gl_state.stereo_enabled && !Q_stricmp (gl_drawbuffer->string, "GL_BACK"))
		Audit_Int (where, "the draw buffer", Audit_GetInt (GL_DRAW_BUFFER), GL_BACK);
	GLS_BlendFunc (&src, &dst);
	Audit_Int (where, "the blend source factor", Audit_GetInt (GLC_BLEND_SRC_RGB), (int) src);
	Audit_Int (where, "the blend destination factor", Audit_GetInt (GLC_BLEND_DST_RGB), (int) dst);
	qglGetIntegerv (GL_VIEWPORT, vp);
	for (i = 0; i < 4; i++)
		Audit_Int (where, viewport[i], vp[i], (int) f->viewport[i]);
	Audit_Int (where, "the scissor test", qglIsEnabled (GL_SCISSOR_TEST), GL_FALSE);
	Current_Target (&want);
	qglGetBooleanv (GL_COLOR_WRITEMASK, mask);
	Audit_Int (where, "the colour mask",
		(!mask[0] == !want.color_write && !mask[1] == !want.color_write
			&& !mask[2] == !want.color_write && !mask[3] == !want.color_write) ? want.color_write : !want.color_write,
		want.color_write);
	qglGetFloatv (GL_DEPTH_RANGE, range);
	Audit_Float (where, "the depth range's near", range[0], want.depth_near);
	Audit_Float (where, "the depth range's far", range[1], want.depth_far);
	Audit_Int (where, "the polygon offset", qglIsEnabled (GL_POLYGON_OFFSET_FILL), GL_FALSE);
	Audit_Int (where, "the stencil test", qglIsEnabled (GL_STENCIL_TEST), want.stencil_once);
}

// GL's matrix against the stacks; the first element that differs is reported, under the matrix's name
static void Audit_Matrix (const char *where, const char *state, GLenum pname, const float *cached)
{
	GLfloat m[16] = { 0 };
	char    text[160];
	int     i;

	qglGetFloatv (pname, m);
	for (i = 0; i < 16; i++)
	{
		if (Audit_Near (m[i], cached[i]))
			continue;
		Com_sprintf (text, sizeof (text), "%s[%i] is %g, the cache says %g", state, i, m[i], cached[i]);
		Audit_Say (where, state, text);
		return;
	}
}

// the layer's vertex array has no fixed-function array on: that would mean fixed-function code ran in it
static void Audit_ClientArrays (const char *where)
{
	static const GLenum arrays[] = { GL_VERTEX_ARRAY, GL_NORMAL_ARRAY, GL_COLOR_ARRAY };
	int client;
	int i;

	if (!layer_vao || bound_vao != layer_vao)
		return;
	for (i = 0; i < (int) (sizeof (arrays) / sizeof (arrays[0])); i++)
		Audit_Int (where, "a fixed-function array in the layer's vertex array", qglIsEnabled (arrays[i]), GL_FALSE);
	if (!qglClientActiveTextureARB)
		return;
	client = Audit_GetInt (GLC_CLIENT_ACTIVE_TEXTURE);
	for (i = 0; i < 2; i++)
	{
		qglClientActiveTextureARB (GLC_TEXTURE0 + i);
		Audit_Int (where, "a texture coordinate array in the layer's vertex array", qglIsEnabled (GL_TEXTURE_COORD_ARRAY), GL_FALSE);
	}
	qglClientActiveTextureARB (client);
}

// GL's fog switch against the frame block's, at a converted draw and at a bracket's edges: fixed-function draws
// follow the first, programs the second
static void Audit_Fog (const char *where)
{
	int  gl_on = GLS_FogOn () != 0;
	int  block_on = GLF_Frame ()->fog_on != 0;
	char text[80];

	if (gl_on == block_on)
		return;
	Com_sprintf (text, sizeof (text), "fog is %s, the frame block says %s", gl_on ? "on" : "off", block_on ? "on" : "off");
	Audit_Say (where, "fog", text);
}

void GLV_Audit (const char *where)
{
	if (!GLQ_IsEmpty ())
		Audit_Say (where, "the quad queue", "quads still queued at a draw");
	Audit_Objects (where);
	Audit_Textures (where);
	Audit_Target (where);
	if (GLC_IsCoreProfile ())		// a core context has no matrices, client arrays or fog of its own to read
		return;
	Audit_Matrix (where, "the projection", GL_PROJECTION_MATRIX, GLM_Top (GLM_PROJECTION));
	Audit_Matrix (where, "the modelview", GL_MODELVIEW_MATRIX, GLM_ModelView ());
	Audit_ClientArrays (where);
	Audit_Fog (where);
}

void GLV_LegacyCheck (const char *entry)
{
	if (!legacy_depth && Audit_FirstTime (entry, ""))
		ri.Con_Printf (PRINT_ALL, "gl audit: %s outside a legacy bracket\n", entry);
}

/* the fixed-function entry points, each checked before it runs */
static void (APIENTRY *o_Begin) (GLenum);
static void (APIENTRY *o_EnableClientState) (GLenum);
static void (APIENTRY *o_VertexPointer) (GLint, GLenum, GLsizei, const GLvoid *);
static void (APIENTRY *o_TexCoordPointer) (GLint, GLenum, GLsizei, const GLvoid *);
static void (APIENTRY *o_ColorPointer) (GLint, GLenum, GLsizei, const GLvoid *);
static void (APIENTRY *o_NormalPointer) (GLenum, GLsizei, const GLvoid *);
static void (APIENTRY *o_TexEnvf) (GLenum, GLenum, GLfloat);
static void (APIENTRY *o_TexEnvi) (GLenum, GLenum, GLint);

static void APIENTRY w_Begin (GLenum mode)
{
	GLV_LegacyCheck ("glBegin");
	o_Begin (mode);
}

static void APIENTRY w_EnableClientState (GLenum array)
{
	GLV_LegacyCheck ("glEnableClientState");
	o_EnableClientState (array);
}

static void APIENTRY w_VertexPointer (GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{
	GLV_LegacyCheck ("glVertexPointer");
	o_VertexPointer (size, type, stride, p);
}

static void APIENTRY w_TexCoordPointer (GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{
	GLV_LegacyCheck ("glTexCoordPointer");
	o_TexCoordPointer (size, type, stride, p);
}

static void APIENTRY w_ColorPointer (GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{
	GLV_LegacyCheck ("glColorPointer");
	o_ColorPointer (size, type, stride, p);
}

static void APIENTRY w_NormalPointer (GLenum type, GLsizei stride, const GLvoid *p)
{
	GLV_LegacyCheck ("glNormalPointer");
	o_NormalPointer (type, stride, p);
}

static void APIENTRY w_TexEnvf (GLenum target, GLenum pname, GLfloat param)
{
	GLV_LegacyCheck ("glTexEnvf");
	o_TexEnvf (target, pname, param);
}

static void APIENTRY w_TexEnvi (GLenum target, GLenum pname, GLint param)
{
	GLV_LegacyCheck ("glTexEnvi");
	o_TexEnvi (target, pname, param);
}

void GLV_AuditInstall (void)
{
	GLC_WRAP (Begin); GLC_WRAP (EnableClientState); GLC_WRAP (VertexPointer); GLC_WRAP (TexCoordPointer);
	GLC_WRAP (ColorPointer); GLC_WRAP (NormalPointer); GLC_WRAP (TexEnvf); GLC_WRAP (TexEnvi);
}

// at the end of the outermost bracket, GL's state is checked
static void Audit_BracketEnd (const char *where)
{
	char text[80];

	Com_sprintf (text, sizeof (text), "end of %s", where);
	GLV_Audit (text);
}

static void Audit_NoBracket (void)
{
	Audit_Say ("GLV_LegacyEnd", "", "no bracket is open");
}

#endif

/* ---- the legacy brackets -------------------------------------------------------------------------------------- */

void GLV_LegacyBegin (const char *where)
{
	if (legacy_depth > 0)
	{
		legacy_depth++;
		return;
	}
	GLQ_Flush ();
	legacy_depth = 1;
	legacy_where = where;
	GLV_Reset ();
	if (!GLC_IsCoreProfile ())
		qglColor4f (1, 1, 1, 1);	// a driver may share the current colour with generic attribute 3, which the model draws leave undefined
	qglBindBuffer (GLC_UNIFORM_BUFFER, 0);
	GL_SelectUnit0 ();
	GLV_Audit (where);
}

void GLV_LegacyEnd (void)
{
	if (legacy_depth == 0)
	{
		Audit_NoBracket ();
		return;
	}
	if (--legacy_depth > 0)
		return;
	GLV_Invalidate ();
	GL_ForgetBindings ();
	Audit_BracketEnd (legacy_where);
}

int GLV_LegacyDepth (void)
{
	return legacy_depth;
}

void GLV_LegacyReset (void)
{
	if (legacy_depth == 0)
		return;
	legacy_depth = 0;
	GLV_Invalidate ();
	GL_ForgetBindings ();
}

