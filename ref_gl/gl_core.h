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
 * gl_core.h: model-independent shared OpenGL layer. Include after gl_local.h.
 *
 *   gl_caps.c     capability detection and entry points; OpenGL 3.3 is the minimum
 *   gl_matrix.c   projection, view and model matrices (their arithmetic: gl_matcore.c)
 *   gl_ublock.c   the frame uniform block KpFrame
 *   gl_program.c  program builds (GLSL 3.30 with the prelude, and the GLSL 1.20 ones not yet converted), cached uniforms
 *   gl_env.c      base programs standing in for the texture environments, the fog and the alpha test
 *   gl_vstate.c   vertex set-up, the bound-object cache, the draw target, the legacy brackets and the state audit
 *   gl_buffer.c   static buffers and streamed rings
 *   gl_quad.c     the quad and triangle queue
 *   gl_selftest.c development console command gl_selftest
 *
 * Nothing in the layer knows models, entities or surfaces. Texture bindings stay owned by GL_Bind / GL_MBind.
 *
 * The context is a compatibility one, so fixed-function code can run, but only between GLV_LegacyBegin and
 * GLV_LegacyEnd. A converted draw is a GLSL 3.30 program drawn through GLV_Draw or GLQ_Flush.
 */
#ifndef GL_CORE_H
#define GL_CORE_H

#include <stddef.h>
#include "gl_matcore.h"

// puts w_<name> in front of the qgl entry point <name>, keeping the driver's in o_<name>; a second call changes nothing
#define GLC_WRAP(name)	do { if (qgl##name && qgl##name != w_##name) { o_##name = qgl##name; qgl##name = w_##name; } } while (0)

/* ---- types and enums missing from the Windows GL 1.1 header ------------------------------------------------ */

typedef ptrdiff_t	glc_sizeiptr;		/* GLsizeiptr */
typedef char		glc_char;			/* GLchar */
typedef void (APIENTRY *glc_debugproc) (GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
	const glc_char *message, const void *user);	/* GLDEBUGPROC */

#define GLC_ARRAY_BUFFER				0x8892
#define GLC_ELEMENT_ARRAY_BUFFER		0x8893
#define GLC_PIXEL_UNPACK_BUFFER			0x88EC
#define GLC_UNIFORM_BUFFER				0x8A11
#define GLC_ARRAY_BUFFER_BINDING		0x8894
#define GLC_ELEMENT_ARRAY_BUFFER_BINDING 0x8895
#define GLC_UNIFORM_BUFFER_BINDING		0x8A28
#define GLC_UNIFORM_BUFFER_OFFSET_ALIGNMENT	0x8A34
#define GLC_VERTEX_ARRAY_BINDING		0x85B5
#define GLC_DRAW_FRAMEBUFFER_BINDING	0x8CA6
#define GLC_FRAMEBUFFER					0x8D40
#define GLC_READ_FRAMEBUFFER			0x8CA8
#define GLC_DRAW_FRAMEBUFFER			0x8CA9
#define GLC_READ_FRAMEBUFFER_BINDING	0x8CAA
#define GLC_RENDERBUFFER				0x8D41
#define GLC_COLOR_ATTACHMENT0			0x8CE0
#define GLC_DEPTH_ATTACHMENT			0x8D00
#define GLC_DEPTH_STENCIL_ATTACHMENT	0x821A
#define GLC_FRAMEBUFFER_COMPLETE		0x8CD5
#define GLC_DEPTH_STENCIL				0x84F9
#define GLC_UNSIGNED_INT_24_8			0x84FA
#define GLC_DEPTH24_STENCIL8			0x88F0
#define GLC_RGBA8						0x8058
#define GLC_RGBA16F						0x881A
#define GLC_DEPTH_COMPONENT24			0x81A6
#define GLC_TEXTURE_COMPARE_MODE		0x884C
#define GLC_TEXTURE_COMPARE_FUNC		0x884D
#define GLC_COMPARE_REF_TO_TEXTURE		0x884E
#define GLC_HALF_FLOAT					0x140B
#define GLC_MAX_SAMPLES					0x8D57
#define GLC_SAMPLES						0x80A9		// the samples a pixel of the bound framebuffer has
#define GLC_MAX_RENDERBUFFER_SIZE		0x84E8
#define GLC_FRAMEBUFFER_SRGB			0x8DB9
#define GLC_SAMPLE_POSITION				0x8E50
#define GLC_FRAMEBUFFER_PROGRAMMABLE_SAMPLE_LOCATIONS	0x9342	/* ARB and NV_sample_locations: the same value */
#define GLC_STREAM_DRAW					0x88E0
#define GLC_STATIC_DRAW					0x88E4
#define GLC_DYNAMIC_DRAW				0x88E8
#define GLC_FRAGMENT_SHADER				0x8B30
#define GLC_VERTEX_SHADER				0x8B31
#define GLC_COMPILE_STATUS				0x8B81
#define GLC_LINK_STATUS					0x8B82
#define GLC_INFO_LOG_LENGTH				0x8B84
#define GLC_CURRENT_PROGRAM				0x8B8D
#define GLC_SHADING_LANGUAGE_VERSION	0x8B8C
#define GLC_INVALID_INDEX				0xFFFFFFFFu
#define GLC_MAX_VERTEX_ATTRIBS			0x8869
#define GLC_MAX_VERTEX_UNIFORM_COMPONENTS 0x8B4A
#define GLC_MAX_FRAGMENT_UNIFORM_COMPONENTS 0x8B49
#define GLC_MAX_VARYING_FLOATS			0x8B4B
#define GLC_MAX_TEXTURE_UNITS			0x84E2
#define GLC_MAX_TEXTURE_IMAGE_UNITS		0x8872
#define GLC_MAX_ELEMENTS_VERTICES		0x80E8
#define GLC_MAX_ELEMENTS_INDICES		0x80E9
#define GLC_TEXTURE0					0x84C0
#define GLC_ACTIVE_TEXTURE				0x84E0
#define GLC_CLIENT_ACTIVE_TEXTURE		0x84E1
#define GLC_BLEND_SRC_RGB				0x80C9
#define GLC_BLEND_DST_RGB				0x80C8
#define GLC_VERTEX_ATTRIB_ARRAY_ENABLED	0x8622
#define GLC_MAP_WRITE_BIT				0x0002
#define GLC_MAP_INVALIDATE_RANGE_BIT	0x0004
#define GLC_MAP_INVALIDATE_BUFFER_BIT	0x0008
#define GLC_MAP_UNSYNCHRONIZED_BIT		0x0020
#define GLC_CONTEXT_PROFILE_MASK		0x9126
#define GLC_CONTEXT_CORE_PROFILE_BIT	0x0001
#define GLC_BGRA						0x80E1
#define GLC_UNSIGNED_INT_8_8_8_8_REV	0x8367
#define GLC_CLAMP_TO_EDGE				0x812F
#define GLC_MIRRORED_REPEAT				0x8370
#define GLC_SRGB8_ALPHA8				0x8C43
#define GLC_R8							0x8229
#define GLC_TEXTURE_SWIZZLE_RGBA		0x8E46
#define GLC_TEXTURE_SRGB_DECODE_EXT		0x8A48			/* GL_EXT_texture_sRGB_decode */
#define GLC_SKIP_DECODE_EXT				0x8A4A
#define GLC_TEXTURE_MAX_ANISOTROPY		0x84FE			/* GL_EXT_texture_filter_anisotropic */
#define GLC_MAX_TEXTURE_MAX_ANISOTROPY	0x84FF

/* ---- capabilities --------------------------------------------------------------------------------------- */

typedef struct {
	int      version_major, version_minor;		// parsed from GL_VERSION (0.0 if unparsable)
	int      glsl_major, glsl_minor;			// parsed from GL_SHADING_LANGUAGE_VERSION (0.0 when GL < 2.0)
	qboolean gl33;								// GL >= 3.3
	qboolean glsl330;							// GLSL >= 3.30
	qboolean core_profile;						// the context is a core profile one (else compatibility)
	qboolean entry_points;						// every entry point OpenGL 3.3 must provide was found
	qboolean gpu_ok;							// gl33 && glsl330 && entry_points: what the renderer needs to start
	int      max_vertex_attribs;				// >= 16
	int      max_vertex_uniform_components;		// >= 1024
	int      max_fragment_uniform_components;
	int      max_varying_floats;
	int      max_texture_units;					// fixed-function units
	int      max_texture_image_units;			// fragment samplers
	int      max_texture_size;
	int      max_elements_vertices, max_elements_indices;
	float    max_anisotropy;					// GL_EXT_texture_filter_anisotropic: GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, 0 = absent
	qboolean shader_fma;						// the driver lists GL_ARB_gpu_shader5, so programs can use fma (GLP_FmaDefines)
	qboolean sample_locations;					// a framebuffer's sample positions can be set: qglFramebufferParameteri and
												// qglFramebufferSampleLocationsfv are loaded
} glcaps_t;

extern glcaps_t glcaps;

void     GLC_Init (void);						// R_Init, after context creation and the extension block; repeats on vid_restart
void     GLC_Shutdown (void);					// R_Shutdown, context still current: frees buffers and programs, drops entry points
qboolean GLC_OkForGpuPath (void);				// glcaps.gpu_ok: R_Init refuses to start the renderer without it
qboolean GLC_IsCoreProfile (void);			// glcaps.core_profile: the context has no fixed-function GL (KP_GL_CHECKS builds can ask for one)
void     GLC_Print (void);						// capabilities to the console
void     GLC_ClearErrors (void);				// clears pending GL errors (at most 16: a lost context reports one for ever)
const char *GLC_RequirementText (void);			// "OpenGL 3.3 with GLSL 3.30 is required; driver reports OpenGL a.b, GLSL c.d" (static buffer)
// what gates an optional feature (never "the entry point is not NULL": some drivers return a stub for any name; qgl.h)
qboolean GLC_Version (int major, int minor);		// the context is OpenGL major.minor or later (false before GLC_Init)
qboolean GLC_Extension (const char *name);			// the driver lists the extension (the string, or glGetStringi on GL 3.0+)
qboolean GLC_NameInList (const char *list, const char *name);	// name is a whole word of the space-separated list (an extension string)
void     GLC_SelfTest_Register (void);			// used by GLC_Init / GLC_Shutdown (gl_selftest.c)
void     GLC_SelfTest_Unregister (void);
void     GLD_Init (void);						// gl_debug.c: the driver's debug messages to the log, when gl_debug asks for them (after GLC_Init)
void     GLD_Shutdown (void);					// before the context goes: unhooks them and logs the totals
qboolean GLD_CoreRequested (void);				// KP_GL_CHECKS builds: true when KP_GL_CORE=1 asks the window adapters for a core
												// debug context

/* ---- entry points (OpenGL 3.3 core names, loaded by GLC_Init; NULL when absent) -------------------------------- */

extern void   (APIENTRY *qglGenBuffers) (GLsizei n, GLuint *buffers);
extern void   (APIENTRY *qglDeleteBuffers) (GLsizei n, const GLuint *buffers);
extern void   (APIENTRY *qglBindBuffer) (GLenum target, GLuint buffer);
extern void   (APIENTRY *qglBindBufferBase) (GLenum, GLuint, GLuint);
extern void   (APIENTRY *qglBindBufferRange) (GLenum, GLuint, GLuint, glc_sizeiptr, glc_sizeiptr);
extern void   (APIENTRY *qglBufferData) (GLenum target, glc_sizeiptr size, const void *data, GLenum usage);
extern void   (APIENTRY *qglBufferSubData) (GLenum target, glc_sizeiptr offset, glc_sizeiptr size, const void *data);
extern void   (APIENTRY *qglGetBufferSubData) (GLenum target, glc_sizeiptr offset, glc_sizeiptr size, void *data);
extern GLboolean (APIENTRY *qglUnmapBuffer) (GLenum target);
extern void * (APIENTRY *qglMapBufferRange) (GLenum target, glc_sizeiptr offset, glc_sizeiptr length, GLbitfield access);

extern void   (APIENTRY *qglGenVertexArrays) (GLsizei, GLuint *);
extern void   (APIENTRY *qglDeleteVertexArrays) (GLsizei, const GLuint *);
extern void   (APIENTRY *qglBindVertexArray) (GLuint);

/* framebuffers: always loaded (OpenGL 3.3 has them), except the last two, which are NULL without glcaps.sample_locations */
extern void   (APIENTRY *qglGenFramebuffers) (GLsizei, GLuint *);
extern void   (APIENTRY *qglDeleteFramebuffers) (GLsizei, const GLuint *);
extern void   (APIENTRY *qglBindFramebuffer) (GLenum, GLuint);			// only gl_target.c calls it
extern void   (APIENTRY *qglFramebufferTexture2D) (GLenum, GLenum, GLenum, GLuint, GLint);
extern void   (APIENTRY *qglFramebufferRenderbuffer) (GLenum, GLenum, GLenum, GLuint);
extern GLenum (APIENTRY *qglCheckFramebufferStatus) (GLenum);
extern void   (APIENTRY *qglBlitFramebuffer) (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
extern void   (APIENTRY *qglGenRenderbuffers) (GLsizei, GLuint *);
extern void   (APIENTRY *qglDeleteRenderbuffers) (GLsizei, const GLuint *);
extern void   (APIENTRY *qglBindRenderbuffer) (GLenum, GLuint);
extern void   (APIENTRY *qglRenderbufferStorage) (GLenum, GLenum, GLsizei, GLsizei);
extern void   (APIENTRY *qglRenderbufferStorageMultisample) (GLenum, GLsizei, GLenum, GLsizei, GLsizei);
extern void   (APIENTRY *qglGetMultisamplefv) (GLenum, GLuint, GLfloat *);
extern void   (APIENTRY *qglFramebufferParameteri) (GLenum, GLenum, GLint);
extern void   (APIENTRY *qglFramebufferSampleLocationsfv) (GLenum, GLuint, GLsizei, const GLfloat *);

extern GLuint (APIENTRY *qglCreateShader) (GLenum type);
extern void   (APIENTRY *qglShaderSource) (GLuint shader, GLsizei count, const glc_char **string, const GLint *length);
extern void   (APIENTRY *qglCompileShader) (GLuint shader);
extern void   (APIENTRY *qglGetShaderiv) (GLuint shader, GLenum pname, GLint *params);
extern void   (APIENTRY *qglGetShaderInfoLog) (GLuint shader, GLsizei bufsize, GLsizei *length, glc_char *infolog);
extern void   (APIENTRY *qglDeleteShader) (GLuint shader);
extern GLuint (APIENTRY *qglCreateProgram) (void);
extern void   (APIENTRY *qglAttachShader) (GLuint program, GLuint shader);
extern void   (APIENTRY *qglBindAttribLocation) (GLuint program, GLuint index, const glc_char *name);
extern void   (APIENTRY *qglLinkProgram) (GLuint program);
extern void   (APIENTRY *qglGetProgramiv) (GLuint program, GLenum pname, GLint *params);
extern void   (APIENTRY *qglGetProgramInfoLog) (GLuint program, GLsizei bufsize, GLsizei *length, glc_char *infolog);
extern void   (APIENTRY *qglDeleteProgram) (GLuint program);
extern void   (APIENTRY *qglUseProgram) (GLuint program);
extern GLint  (APIENTRY *qglGetUniformLocation) (GLuint program, const glc_char *name);
extern GLuint (APIENTRY *qglGetUniformBlockIndex) (GLuint, const glc_char *);
extern void   (APIENTRY *qglUniformBlockBinding) (GLuint, GLuint, GLuint);
extern void   (APIENTRY *qglUniform1i) (GLint loc, GLint v);
extern void   (APIENTRY *qglUniform1f) (GLint loc, GLfloat v);
extern void   (APIENTRY *qglUniform1fv) (GLint loc, GLsizei count, const GLfloat *v);
extern void   (APIENTRY *qglUniform2fv) (GLint loc, GLsizei count, const GLfloat *v);
extern void   (APIENTRY *qglUniform3fv) (GLint loc, GLsizei count, const GLfloat *v);
extern void   (APIENTRY *qglUniform4fv) (GLint loc, GLsizei count, const GLfloat *v);
extern void   (APIENTRY *qglUniformMatrix3x4fv) (GLint loc, GLsizei count, GLboolean transpose, const GLfloat *v);
extern void   (APIENTRY *qglUniformMatrix4fv) (GLint, GLsizei, GLboolean, const GLfloat *);

extern void   (APIENTRY *qglEnableVertexAttribArray) (GLuint index);
extern void   (APIENTRY *qglDisableVertexAttribArray) (GLuint index);
extern void   (APIENTRY *qglVertexAttribPointer) (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer);
extern void   (APIENTRY *qglGetVertexAttribiv) (GLuint index, GLenum pname, GLint *params);
extern void   (APIENTRY *qglMultiDrawElements) (GLenum mode, const GLsizei *count, GLenum type, const void *const *indices, GLsizei drawcount);
extern void   (APIENTRY *qglMultiDrawArrays) (GLenum mode, const GLint *first, const GLsizei *count, GLsizei drawcount);

extern void   (APIENTRY *qglActiveTexture) (GLenum);
extern void   (APIENTRY *qglGetIntegeri_v) (GLenum, GLuint, GLint *);	// the audit's read of indexed bindings

/* ---- matrices (gl_matrix.c) --------------------------------------------------------------------------- */

/*
 * Projection, view and model stacks (column-major floats). In a compatibility context GL's own matrices are kept equal
 * to them for the fixed-function code: each GLM_ call also sets GL's matrix, and fixed-function code's qgl matrix calls
 * reach the stacks through GLM_Install's wrappers. GL's modelview is view * model: loading it sets the view and makes
 * the model the identity; translate, rotate, scale and multiply change the model; push and pop save and restore both. A
 * call that sets, pushes or pops a stack flushes the quad queue first and leaves its GL matrix mode selected.
 */

void         GLM_Install (void);			// after QGL_Init: wraps the qgl matrix entry points
void         GLM_Reset (void);				// a new context: every stack the identity, depth 0
void         GLM_Load (glmstack_t s, const float *m);		// the top of s = m (16 floats)
void         GLM_Identity (glmstack_t s);
void         GLM_Push (glmstack_t s);
void         GLM_Pop (glmstack_t s);
void         GLM_Translate (glmstack_t s, float x, float y, float z);
void         GLM_Rotate (glmstack_t s, float degrees, float x, float y, float z);
void         GLM_Scale (glmstack_t s, float x, float y, float z);
/*
 * GLM_Translate, GLM_Rotate and GLM_Scale for the models until the core switch. The stacks change the same way; in a
 * compatibility context the driver also multiplies GL's matrix, as a fixed-function call does, so a model lands on
 * the same pixels as fixed-function code. Not for GLM_VIEW. Between a model's push and pop, change its stack with
 * these alone.
 */
void         GLM_FixedTranslate (glmstack_t s, float x, float y, float z);
void         GLM_FixedRotate (glmstack_t s, float degrees, float x, float y, float z);
void         GLM_FixedScale (glmstack_t s, float x, float y, float z);
void         GLM_MulTop (glmstack_t s, const double *b);	// top = top * b (a frustum the scene built)
void         GLM_Ortho (float left, float right, float bottom, float top, float znear, float zfar);	// on the projection's top
const float *GLM_Top (glmstack_t s);
const float *GLM_ModelView (void);			// view * model
unsigned     GLM_Serial (glmstack_t s);		// changes whenever the top of s changes; never 0, so a zeroed glprog_t
											// uploads kp_Model at its first draw

/* ---- the frame uniform block (gl_ublock.c): std140; the C struct is the block byte for byte ------------------- */

#define GLF_FRAME_BINDING	0

typedef struct {
	float	projection[16];
	float	view[16];
	float	view_projection[16];		// projection * view: clip space from world space
	float	fog_color[4];				// rgb; a = 1
	float	fog_density;				// GL_EXP, as the original's fog
	float	fog_on;						// 0 or 1
	float	time;						// the scene's time in seconds (refdef_t.time)
	float	fog_exp2;					// fog_density * log2 (e), multiplied in double and rounded once: kp_FixedFog's exponent factor
	float	viewport[4];				// x, y, width, height in pixels, GL's origin (bottom left)
} glframe_t;							// block KpFrame

_Static_assert (sizeof (glframe_t) == 240, "glframe_t is the std140 block KpFrame");
_Static_assert (offsetof (glframe_t, fog_color) == 192 && offsetof (glframe_t, fog_density) == 208
	&& offsetof (glframe_t, viewport) == 224, "glframe_t members at their std140 offsets");

void             GLF_Init (void);		// after GLC_Init: the block's buffer, bound to GLF_FRAME_BINDING
void             GLF_Shutdown (void);	// before GLC_Shutdown's GLB_FreeAll
void             GLF_SetFog (qboolean on, const float *rgb, float density);	// also GL's fog, outside a core context
void             GLF_SetTime (float seconds);
void             GLF_SetViewport (int x, int y, int width, int height);		// also calls glViewport
void             GLF_Commit (void);	// uploads and binds a new copy of the block when a value, the projection or the
									// view changed
const glframe_t *GLF_Frame (void);		// the values as set, for code that needs them on the CPU
unsigned         GLF_Buffer (void);		// the block's buffer name, for the audit (0 before GLF_Init)
// The three setters flush the quad queue before they change anything. The block follows the projection and the view
// only: a change of the model matrix never uploads it.

#define GLF_LIGHTS_BINDING	1		// the scene's lights: the block KpLights (gl_rlightcore.h's rlblock_t)

qboolean         GLF_SetBlocks (int binding, const void *data, int stride, int count);
								// uploads count blocks of stride bytes for binding, each at an offset glBindBufferRange
								// can bind. The set stays until the next call, whatever else is uploaded; false, with no
								// set, when the arguments are invalid or allocation fails
void             GLF_UseBlock (int binding, int index);	// binds block index of the held set, when it was uploaded
								// for binding; nothing for an index past its count

/* ---- buffers --------------------------------------------------------------------------------------------- */

/*
 * A glbuf_t is a plain value (it may be copied into a model's gpu block). The layer keeps its own registry of ids so
 * GLB_FreeAll can release everything on context loss; owners must reset their copies (memset 0) after GLB_FreeAll and
 * recreate through their reload paths.
 */
typedef struct {
	unsigned id;
	GLenum   target;
	GLenum   usage;
	int      size;
	int      head;			// stream: next free byte
	int      committed;		// stream: bytes below this are already in the GL buffer
	byte    *shadow;		// stream: CPU block that allocations hand out (owned by the registry)
} glbuf_t;

typedef struct {
	int static_bytes;		// currently allocated static bytes
	int stream_bytes;		// currently allocated stream capacity
	int buffers;			// live buffers
	int streamed_bytes;		// bytes committed since GLB_ResetFrameStats
	int orphans;			// stream buffer wraps since GLB_ResetFrameStats
} glbstats_t;

extern glbstats_t glb_stats;

void  GLB_CreateStatic (glbuf_t *b, GLenum target, const void *data, int size);	// GL_STATIC_DRAW, uploaded once
void  GLB_CreateDynamic (glbuf_t *b, GLenum target, const void *data, int size);	// GL_DYNAMIC_DRAW: changed in place (GLB_Update)
void  GLB_Update (glbuf_t *b, int offset, int bytes, const void *data);			// writes bytes of data into the buffer from offset
qboolean GLB_TryCreateStream (glbuf_t *b, GLenum target, int size);				// GL_STREAM_DRAW ring; false (and none) without its memory
void  GLB_CreateStream (glbuf_t *b, GLenum target, int size);						// GL_STREAM_DRAW ring; ends the game without its memory
void *GLB_StreamAlloc  (glbuf_t *b, int bytes, int align, int *offset);			// CPU pointer + offset in the buffer; NULL if bytes > size
void  GLB_StreamCommit (glbuf_t *b);												// uploads what was allocated since the last commit
void  GLB_Free (glbuf_t *b);
void  GLB_FreeAll (void);															// vid_restart / shutdown
void  GLB_ResetFrameStats (void);													// clears streamed_bytes and orphans

/* ---- render targets (gl_target.c) ---------------------------------------------------------------------- */
/*
 * A render target is a colour texture and the framebuffer that draws into it. Every framebuffer binding in the renderer
 * goes through GLT_Bind, so the layer knows the draw framebuffer (the audit compares GL's with it), and a change of it
 * flushes the quad queue first.
 */
typedef struct {
	unsigned	fbo;			// 0: none made
	unsigned	texture;		// its colour texture
	int			width, height;
} gltarget_t;

qboolean GLT_Make (gltarget_t *t, int width, int height, GLenum internal_format, GLenum filter);
								// a colour texture clamped to its edges, and its framebuffer; false, with nothing made and
								// the GL error cleared, when GL refuses (the caller prints why). Texture unit 0 is left
								// active, holding what it held
qboolean GLT_MakeDepth (gltarget_t *t, int width, int height);
								// a 24-bit depth texture read with a comparison (less or equal), linear and clamped, and
								// its framebuffer with no colour buffer; false, with nothing made and the GL error
								// cleared, when GL refuses. t->texture is the depth texture
void     GLT_ClearDepth (void);							// the bound target's depth to 1
unsigned GLT_EmptyDepth (void);							// a 1 x 1 depth texture with a comparison, made at first use and freed
								// by GLT_Shutdown: what a shadow sampler reads when there is no atlas
void     GLT_Free (gltarget_t *t);						// t zeroed; a zeroed t is ignored
void     GLT_Bind (GLenum which, unsigned fbo);		// GLC_FRAMEBUFFER, GLC_READ_FRAMEBUFFER or GLC_DRAW_FRAMEBUFFER; 0 the
														// window. Flushes the queue first when the draw framebuffer changes
unsigned GLT_DrawBound (void);							// the draw framebuffer as GLT_Bind left it
void     GLT_Copy (unsigned from, unsigned to, int x, int y, int width, int height);
								// copies the rectangle's colour to the same place in the other framebuffer (a multisampled
								// one is resolved); flushes the queue first and keeps both bindings. The scissor test must be off
void     GLT_PlainState (void);	// flushes the queue, then depth test, blending, culling, scissor and the alpha test off,
								// every colour channel written: the state of a full-screen draw that replaces the picture
void     GLT_DrawFullScreen (void);	// draws two triangles covering the viewport with the bound program: clip-space x, y
									// in attribute 0, 0 to 1 from the bottom left in kp_TexCoord0
void     GLT_Shutdown (void);		// frees the full-screen buffer and binds the window

/* ---- programs -------------------------------------------------------------------------------------------- */

#define GLP_MAX_UNIFORMS	48	/* the pbr program's count, with room; GLP_Uniform returns -1 beyond it */
#define GLP_TEXTURE_UNITS	16	/* the samplers s_tex0 .. s_tex15 bound to units 0 .. 15, and the units the audit reads */

/* one shared attribute enum: the location of an attribute is the same in every program */
typedef enum {
	GLA_POSITION, GLA_POSITION_OLD, GLA_NORMAL, GLA_NORMAL_OLD, GLA_TEXCOORD0, GLA_TEXCOORD1,
	GLA_COLOR, GLA_JOINTS, GLA_WEIGHTS, GLA_MISC,
	GLA_POSITION_3, GLA_NORMAL_3,		/* the third frame stream of a model that fades (three frames) */
	GLA_TANGENT, GLA_TANGENT_OLD, GLA_TANGENT_3,	/* tangents of the models with a pbr normal map (xyz, w), per frame for morph models with tangent deltas */
	GLA_COUNT
} glattrib_t;

extern const char *glp_attrib_names[GLA_COUNT];	// "a_position", "a_position_old", ... usable as the attribs argument of GLP_Build

typedef struct {
	unsigned id;
	int      num_uniforms;
	struct { int loc; int type; int count; int valid; float cache[16]; char name[32]; } u[GLP_MAX_UNIFORMS];
	char     name[32];			// as given to the builder, for the log and the audit
	qboolean glsl330;			// built by GLP_Build330; false: a GLSL 1.20 program of GLP_Build
	int      model_loc;			// kp_Model's location, -1 when the program does not read it
	int      alpha_handle;		// kp_AlphaFunc's handle (GLP_Uniform), -1 when the program does not read it
	unsigned model_serial;		// GLM_Serial (GLM_MODEL) when kp_Model was last uploaded
} glprog_t;

/*
 * Builds a GLSL 1.20 program, for the ones not yet converted: "#version 120\n" + defines + source for both stages,
 * attribs[i] (NULL skipped) bound to location i. On failure prints the log with name and returns false.
 */
qboolean GLP_Build (glprog_t *p, const char *name, const char *vs, const char *fs,
                    const char *defines, const char **attribs, int num_attribs);
/*
 * Builds a GLSL 3.30 program: the prelude of the context's profile (shaders/prelude_*.glsl), the defines, the source.
 * Binds the frame and lights blocks and s_tex0 .. s_tex15 to units 0 .. 15. On failure logs the driver's message with
 * name and returns false.
 */
qboolean GLP_Build330 (glprog_t *p, const char *name, const char *vs, const char *fs, const char *defines);
#define GLP_MAX_PARTS	24		/* the most source parts one stage may give GLP_Build330Parts */
/*
 * GLP_Build330 with each stage given as a list of source parts ending in NULL, put after the prelude and the defines in
 * order. A stage of more than GLP_MAX_PARTS parts fails the build with a message.
 */
qboolean GLP_Build330Parts (glprog_t *p, const char *name, const char *const *vs, const char *const *fs, const char *defines);
const char *GLP_FmaDefines (void);					// where the driver has fma (glcaps.shader_fma): the line that enables
														// GL_ARB_gpu_shader5 and "#define KP_FMA 1", for a program's text to test; else ""
void  GLP_CommitModel (void);							// called by GLV_Draw: uploads the model matrix to the bound GLSL 3.30
														// program if it changed since that program last had it
const char *GLP_CurrentName (void);					// the name of the program the cache believes is bound ("none", "unknown")
int   GLP_Uniform (glprog_t *p, const char *name);		// handle resolved once after link; -1 if optimised out
void  GLP_Set1i (glprog_t *p, int h, int v);			// the Set calls make p current if it is not; handle -1 is ignored
void  GLP_Set1f (glprog_t *p, int h, float v);
void  GLP_Set1fv (glprog_t *p, int h, int count, const float *v);
void  GLP_Set2fv (glprog_t *p, int h, const float *v);
void  GLP_Set3fv (glprog_t *p, int h, const float *v);
void  GLP_Set4fv (glprog_t *p, int h, const float *v);
void  GLP_Set3fvN (glprog_t *p, int h, int count, const float *v);	// vec3 arrays
void  GLP_Set4fvN (glprog_t *p, int h, int count, const float *v);	// vec4 arrays
void  GLP_SetMatrix3x4fv (glprog_t *p, int h, int count, const float *v);	// bone palettes, uncached
void  GLP_Use (glprog_t *p);							// cached; GLP_Use (NULL) binds no program
void  GLP_Free (glprog_t *p);
void  GLP_FreeAll (void);
void  GLP_UseId (unsigned id);						// restore an id from GLP_Current ((unsigned)-1 = 0)
unsigned GLP_Current (void);							// program id the cache believes is bound (0 = none), (unsigned)-1 if unknown
qboolean GLP_CurrentIs330 (void);						// the bound program is a GLSL 3.30 one (GLP_Build330)
void  GLP_InvalidateCache (void);						// after state was changed behind the layer's back

extern int glp_stats_uniform_sets, glp_stats_uniform_skipped;	// uniform calls issued / skipped by the cache

/* ---- base programs (gl_env.c): one source, a variant per combination of the flags below ------------------- */

#define GLE_TEXTURE		1	// unit 0's texture; without it the vertex colour alone
#define GLE_REPLACE		2	// the texture alone (GL_REPLACE); without it texture * vertex colour (GL_MODULATE)
#define GLE_FOG			4	// a 3D draw in place of a fixed-function one: the fixed function's position and the frame's fog
#define GLE_VARIANTS	8	// the programs: one per combination of the flags above
#define GLE_ATEST		8	// GLE_Use's alpha test: keeps alpha above alpha_ref. It does not select a program

void GLE_Init (void);						// R_Init, after GLF_Init: builds every variant; one that fails refuses to start the renderer
void GLE_Use (int flags, float alpha_ref);	// binds the variant and sets its alpha test with GLE_AlphaTest, on every call
											// (no cache: a bracket may have changed the driver's test)
// The vertex colour is clamped to 0..1 in the vertex stage, as fixed function clamps it.
/*
 * Sets the alpha test: func GL_GREATER or GL_GEQUAL against ref, or 0 for none. A compatibility context uses the
 * driver's test, which every later draw sees: set none after the tested draws (that also puts back GL_GREATER 0.666,
 * which fixed-function code expects). In a core context p's kp_AlphaTest discards, and the setting belongs to p alone.
 */
void GLE_AlphaTest (glprog_t *p, GLenum func, float ref);
enum { GLE_ALPHA_NONE, GLE_ALPHA_GREATER, GLE_ALPHA_GEQUAL };	// a core program's kp_AlphaFunc.x: the test's function

/* ---- vertex set-up, state cache, the draw target and the legacy brackets (gl_vstate.c) ---------------------- */

typedef struct { byte attrib; byte size; GLenum type; byte normalized; unsigned short offset; } glvattr_t;
typedef struct { const glvattr_t *attrs; int num_attrs; int stride; } glvformat_t;

void GLV_BindBuffer (GLenum target, unsigned id);							// cached per target
void GLV_SetStream  (const glvformat_t *fmt, const glbuf_t *vbo, int base_offset);	// records one stream of the next draw; several per draw (frame / oldframe / static)
void GLV_Draw       (GLenum mode, int count, GLenum index_type, const glbuf_t *ibo, int index_offset);
																			// draws (ibo NULL: glDrawArrays from index_offset) from the layer's
																			// vertex array or, inside a bracket, vertex array 0; a GLSL 3.30
																			// program gets the frame block and kp_Model committed first
// several runs of one buffer, for GLV_MultiDraw
typedef struct {
	const GLsizei		*counts;	// indices in each run, or vertices without an index buffer
	const void *const	*offsets;	// with an index buffer: each run's first index, a byte offset into it
	const GLint			*firsts;	// without one: each run's first vertex
	int					num_runs;
} glvruns_t;
void GLV_MultiDraw  (GLenum mode, GLenum index_type, const glbuf_t *ibo, const glvruns_t *runs);
																			// draws the runs in one call (ibo NULL: glMultiDrawArrays),
																			// set up and checked as GLV_Draw's draw
void GLV_Reset      (void);													// no program; in a compatibility context also vertex array 0
																			// with no arrays and no buffers bound
void GLV_Shutdown   (void);													// GLC_Shutdown, after GLV_Reset: deletes the layer's vertex array
void GLV_Invalidate (void);													// forget what is bound (after code changed it behind our back)
unsigned GLV_BoundBuffer (GLenum target);									// cached id, (unsigned)-1 if unknown

/*
 * What a draw writes to besides the blend and the depth mask: the depth range, whether colour is written, the planar
 * shadows' stencil test, which lets each pixel be drawn once (equal to 0, then incremented), and the polygon offset
 * of its filled faces. The audit compares GL with it.
 */
typedef struct {
	double		depth_near, depth_far;		// doubles, as glDepthRange takes them
	qboolean	color_write;
	qboolean	stencil_once;
	float		offset_factor, offset_units;	// glPolygonOffset's two numbers; both 0: no offset
} glvtarget_t;
void GLV_SetTarget (const glvtarget_t *t);		// NULL: back to the frame's own target
void GLV_FrameTarget (glvtarget_t *t);			// the frame's own target: its depth range, colour written, no stencil test, no polygon offset

/*
 * Fixed-function code (immediate mode, GL's matrix stack, texture environments, fixed fog and alpha test, client arrays,
 * the 1.20 programs) runs only between GLV_LegacyBegin and GLV_LegacyEnd; brackets nest. The outermost Begin flushes the
 * queue, unbinds the program, the vertex array and the buffers, and makes texture unit 0 active. The outermost End makes
 * the caches forget what was bound; it leaves the driver's alpha test as it is.
 */
void GLV_LegacyBegin (const char *where);	// where: a string literal naming the call site
void GLV_LegacyEnd (void);
int  GLV_LegacyDepth (void);				// 0 outside every bracket
void GLV_LegacyReset (void);				// R_BeginFrame: no bracket is open (an error can leave one without its End)
void GLV_LegacyCheck (const char *entry);	// KP_GL_CHECKS builds: reports "gl audit: <entry> outside a legacy bracket" when
											// no bracket is open; other builds: nothing
/*
 * KP_GL_CHECKS builds: compares GL's state (read with glGet) with the caches, one line per difference:
 * "gl audit: <where>: <state> is <actual>, the cache says <expected>". Other builds: an empty function.
 */
void GLV_Audit (const char *where);
void GLV_AuditInstall (void);				// R_Init, after GLM_Install: in KP_GL_CHECKS builds the fixed-function entry points
											// report "gl audit: <entry> outside a legacy bracket"; other builds: nothing

/* ---- the quad and triangle queue (gl_quad.c) ---------------------------------------------------------------- */

typedef struct {
	float	xyz[3];
	float	st[2];
	float	rgba[4];		// floats, as the callers give them: bytes would round some colours
} glqvert_t;

_Static_assert (sizeof (glqvert_t) == 36, "glqvert_t is 9 floats");

typedef struct {
	unsigned	texnum;		// GL texture name bound on unit 0; 0: none
	int			env;		// GLE_ flags
	float		alpha_ref;	// with GLE_ATEST
	GLenum		blend_src, blend_dst;	// GL_ONE, GL_ZERO: blending off
	byte		depth_test, depth_write;
} glqstate_t;

/*
 * GLQ_Quads returns room for quads * 4 vertices; each quad is drawn as the triangles (0,1,2) (0,2,3). It flushes first
 * when st differs from the queued run or the ring has no room. quads must be 1 .. GLQ_MaxQuads (): more is a programming
 * error (ri.Sys_Error (ERR_FATAL) naming the count). A caller whose count comes from outside splits it into pieces.
 * The pointer is good until the next GLQ_ call or flush point: write every vertex before calling anything else in the layer.
 */
glqvert_t *GLQ_Quads (const glqstate_t *st, int quads);
glqvert_t *GLQ_Tris (const glqstate_t *st, int tris);	// tris * 3 vertices; the same rules, at most GLQ_MaxQuads () * 2
void       GLQ_Flush (void);							// draws the queued run with one draw call; returns at once when nothing is queued.
														// Leaves blending, the depth test and the alpha test off and depth writes on.
int        GLQ_MaxQuads (void);							// how many quads the ring holds
qboolean   GLQ_IsEmpty (void);							// nothing is queued (the audit checks it at every converted draw)
void       GLQ_Shutdown (void);							// GLC_Shutdown, before GLB_FreeAll: drops what is queued, frees the ring
/*
 * Whoever changes what queued quads are drawn with (a matrix, the frame block, a texture's contents or parameters, the
 * program) or reads or clears the picture calls GLQ_Flush first. GLP_Use, the GLM_ and GLF_ setters and GLV_LegacyBegin
 * do it themselves; a converted draw starts with GLP_Use.
 */

#endif
