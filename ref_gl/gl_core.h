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
 *   gl_caps.c     capability detection and entry points: the OpenGL 3.3 floor
 *   gl_matrix.c   projection, view and model matrices
 *   gl_ublock.c   the frame uniform block KpFrame
 *   gl_program.c  program builds (GLSL 3.30 with the prelude, and the GLSL 1.20 ones not yet converted), cached uniforms
 *   gl_env.c      base programs standing in for the texture environments and the alpha test
 *   gl_vstate.c   vertex arrays per vertex format, bound-object cache, the legacy brackets and the state audit
 *   gl_buffer.c   static buffers and streamed rings
 *   gl_quad.c     the quad and triangle queue
 *   gl_selftest.c development console command gl_selftest
 *
 * Nothing in the layer knows models, entities or surfaces. Texture bindings stay owned by GL_Bind / GL_MBind.
 *
 * The context is still a compatibility one, so fixed-function code still runs, but only between GLV_LegacyBegin and
 * GLV_LegacyEnd. A converted draw is a GLSL 3.30 program drawn through GLV_Draw or GLQ_Flush.
 */
#ifndef GL_CORE_H
#define GL_CORE_H

#include <stddef.h>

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
#define GLC_VERTEX_ARRAY_BINDING		0x85B5
#define GLC_DRAW_FRAMEBUFFER_BINDING	0x8CA6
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
#define GLC_VERTEX_ATTRIB_ARRAY_ENABLED	0x8622
#define GLC_MAP_WRITE_BIT				0x0002
#define GLC_MAP_INVALIDATE_RANGE_BIT	0x0004
#define GLC_MAP_INVALIDATE_BUFFER_BIT	0x0008
#define GLC_MAP_UNSYNCHRONIZED_BIT		0x0020
#define GLC_CONTEXT_PROFILE_MASK		0x9126
#define GLC_CONTEXT_CORE_PROFILE_BIT	0x0001
#define GLC_BGRA						0x80E1
#define GLC_UNSIGNED_INT_8_8_8_8_REV	0x8367

/* ---- capabilities --------------------------------------------------------------------------------------- */

typedef struct {
	int      version_major, version_minor;		// parsed from GL_VERSION (0.0 if unparsable)
	int      glsl_major, glsl_minor;			// parsed from GL_SHADING_LANGUAGE_VERSION (0.0 when GL < 2.0)
	qboolean gl33;								// GL >= 3.3
	qboolean glsl330;							// GLSL >= 3.30
	qboolean core_profile;						// the context is a core profile one (else compatibility)
	qboolean entry_points;						// every entry point the floor needs was found
	qboolean gpu_ok;							// gl33 && glsl330 && entry_points: the renderer's floor
	int      max_vertex_attribs;				// >= 16
	int      max_vertex_uniform_components;		// >= 1024
	int      max_fragment_uniform_components;
	int      max_varying_floats;
	int      max_texture_units;					// fixed-function units
	int      max_texture_image_units;			// fragment samplers
	int      max_texture_size;
	int      max_elements_vertices, max_elements_indices;
	float    max_anisotropy;					// GL_EXT_texture_filter_anisotropic: GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, 0 = absent
	qboolean pbr_ok;							// the pbr program fits the driver (texture image units, fragment uniforms, varyings, attributes)
	char     pbr_reason[96];					// why not
} glcaps_t;

extern glcaps_t glcaps;

// what the pbr program needs (gl_caps.c checks them; the counts are of rmg_pbr_fs_body / vs_body, gl_rmgpu.c)
#define PBR_TEXTURE_UNITS			6
#define PBR_FS_UNIFORM_COMPONENTS	268
#define PBR_VARYING_FLOATS			14

void     GLC_Init (void);						// R_Init, after context creation and the extension block; repeats on vid_restart
void     GLC_Shutdown (void);					// R_Shutdown, context still current: frees buffers and programs, drops entry points
qboolean GLC_OkForGpuPath (void);				// glcaps.gpu_ok: R_Init refuses to start the renderer without it
qboolean GLC_CoreProfile (void);				// glcaps.core_profile, read once in GLC_Init: picks the prelude's form
void     GLC_Print (void);						// capabilities to the console
const char *GLC_RequirementText (void);			// "OpenGL 3.3 with GLSL 3.30 is required; driver reports OpenGL a.b, GLSL c.d" (static buffer)
#define  glc_ok_for_gpu_path()	GLC_OkForGpuPath ()
// what gates an optional feature (never "the entry point is not NULL": some drivers return a stub for any name; qgl.h)
qboolean GLC_Version (int major, int minor);		// the context is OpenGL major.minor or later (false before GLC_Init)
qboolean GLC_Extension (const char *name);			// the driver lists the extension (the string, or glGetStringi on GL 3.0+)
qboolean GLC_NameInList (const char *list, const char *name);	// name is a whole word of the space-separated list (an extension string)
void     GLC_SelfTest_Register (void);			// used by GLC_Init / GLC_Shutdown (gl_selftest.c)
void     GLC_SelfTest_Unregister (void);
void     GLD_Init (void);						// gl_debug.c: the driver's debug messages to the log, when gl_debug asks for them (after GLC_Init)
void     GLD_Shutdown (void);					// before the context goes: unhooks them and logs the totals

/* ---- entry points (OpenGL 3.3 core names, loaded by GLC_Init; NULL when absent) -------------------------------- */

extern void   (APIENTRY *qglGenBuffers) (GLsizei n, GLuint *buffers);
extern void   (APIENTRY *qglDeleteBuffers) (GLsizei n, const GLuint *buffers);
extern void   (APIENTRY *qglBindBuffer) (GLenum target, GLuint buffer);
extern void   (APIENTRY *qglBindBufferBase) (GLenum, GLuint, GLuint);
extern void   (APIENTRY *qglBufferData) (GLenum target, glc_sizeiptr size, const void *data, GLenum usage);
extern void   (APIENTRY *qglBufferSubData) (GLenum target, glc_sizeiptr offset, glc_sizeiptr size, const void *data);
extern void   (APIENTRY *qglGetBufferSubData) (GLenum target, glc_sizeiptr offset, glc_sizeiptr size, void *data);
extern GLboolean (APIENTRY *qglUnmapBuffer) (GLenum target);
extern void * (APIENTRY *qglMapBufferRange) (GLenum target, glc_sizeiptr offset, glc_sizeiptr length, GLbitfield access);

extern void   (APIENTRY *qglGenVertexArrays) (GLsizei, GLuint *);
extern void   (APIENTRY *qglDeleteVertexArrays) (GLsizei, const GLuint *);
extern void   (APIENTRY *qglBindVertexArray) (GLuint);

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
extern void   (APIENTRY *qglUniform3fv) (GLint loc, GLsizei count, const GLfloat *v);
extern void   (APIENTRY *qglUniform4fv) (GLint loc, GLsizei count, const GLfloat *v);
extern void   (APIENTRY *qglUniformMatrix3x4fv) (GLint loc, GLsizei count, GLboolean transpose, const GLfloat *v);
extern void   (APIENTRY *qglUniformMatrix4fv) (GLint, GLsizei, GLboolean, const GLfloat *);

extern void   (APIENTRY *qglEnableVertexAttribArray) (GLuint index);
extern void   (APIENTRY *qglDisableVertexAttribArray) (GLuint index);
extern void   (APIENTRY *qglVertexAttribPointer) (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer);
extern void   (APIENTRY *qglGetVertexAttribiv) (GLuint index, GLenum pname, GLint *params);

extern void   (APIENTRY *qglActiveTexture) (GLenum);
extern void   (APIENTRY *qglGetIntegeri_v) (GLenum, GLuint, GLint *);	// the audit's read of indexed bindings

/* ---- matrices (gl_matrix.c) --------------------------------------------------------------------------- */

/*
 * Projection, view and model stacks of column-major floats, kept equal to GL's matrices for fixed-function code: every
 * GLM_ call makes the GL call the old code made, and old code's qgl matrix calls update the stacks through GLM_Install's
 * wrappers. GL's modelview is view * model: a load on it sets the view and makes the model the identity; a translate,
 * rotate, scale or multiply acts on the model; a push or pop saves or restores both. A call on the projection selects
 * GL_PROJECTION, on the view or the model GL_MODELVIEW, and leaves that mode selected. Each mutator, and each wrapper,
 * flushes the quad queue before it changes anything.
 */
typedef enum { GLM_PROJECTION, GLM_VIEW, GLM_MODEL, GLM_NUM_STACKS } glmstack_t;
#define GLM_DEPTH	32		// entries per stack; a push past it is refused (one developer line) and its pop does nothing

void         GLM_Install (void);			// after QGL_Init: wraps the qgl matrix entry points
void         GLM_Reset (void);				// a new context: every stack the identity, depth 0
void         GLM_Load (glmstack_t s, const float *m);		// the top of s = m (16 floats)
void         GLM_Identity (glmstack_t s);
void         GLM_Push (glmstack_t s);
void         GLM_Pop (glmstack_t s);
void         GLM_Translate (glmstack_t s, float x, float y, float z);
void         GLM_Rotate (glmstack_t s, float degrees, float x, float y, float z);
void         GLM_Scale (glmstack_t s, float x, float y, float z);
void         GLM_MulTop (glmstack_t s, const double *b);	// top = top * b, loaded with glLoadMatrixf (a frustum the scene built)
void         GLM_Ortho (float left, float right, float bottom, float top, float znear, float zfar);	// on the projection's top
const float *GLM_Top (glmstack_t s);
const float *GLM_ModelView (void);			// view * model
unsigned     GLM_Serial (glmstack_t s);		// changes whenever the top of s changes
// the matrix maths on plain arrays: m = m * b, formed in double and stored as float
void         GLM_Mul (float *m, const double *b);
void         GLM_RotateM (float *m, double degrees, double x, double y, double z);
void         GLM_TranslateM (float *m, double x, double y, double z);
void         GLM_FrustumMatrix (double *b, double l, double r, double bottom, double top, double n, double f);	// b = glFrustum's matrix

/* ---- the frame uniform block (gl_ublock.c): std140; the C struct is the block byte for byte ------------------- */

#define GLU_FRAME_BINDING	0

typedef struct {
	float	projection[16];
	float	view[16];
	float	view_projection[16];		// projection * view: clip space from world space
	float	fog_color[4];				// rgb; a = 1
	float	fog_density;				// GL_EXP, as the original's fog
	float	fog_on;						// 0 or 1
	float	time;						// the scene's time in seconds (refdef_t.time)
	float	pad0;
	float	viewport[4];				// x, y, width, height in pixels, GL's origin (bottom left)
} glu_frame_t;							// block KpFrame

_Static_assert (sizeof (glu_frame_t) == 240, "glu_frame_t is the std140 block KpFrame");
_Static_assert (offsetof (glu_frame_t, fog_color) == 192 && offsetof (glu_frame_t, fog_density) == 208
	&& offsetof (glu_frame_t, viewport) == 224, "glu_frame_t members at their std140 offsets");

void               GLU_Init (void);		// after GLC_Init: the block's buffer, bound to GLU_FRAME_BINDING
void               GLU_Shutdown (void);	// before GLC_Shutdown's GLB_FreeAll
void               GLU_SetFog (qboolean on, const float *rgb, float density);	// also sets GL's fog, for fixed-function code
void               GLU_SetTime (float seconds);
void               GLU_SetViewport (int x, int y, int width, int height);		// also calls glViewport
void               GLU_Commit (void);	// uploads the block when a value, or the projection or view serial, changed
const glu_frame_t *GLU_Frame (void);	// the values as set, for code that needs them on the CPU
// The three setters flush the quad queue before they change anything. The block follows the projection and the view
// only: a change of the model matrix never uploads it.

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
qboolean GLB_TryCreateStream (glbuf_t *b, GLenum target, int size);				// GL_STREAM_DRAW ring; false (and none) without its memory
void  GLB_CreateStream (glbuf_t *b, GLenum target, int size);						// GL_STREAM_DRAW ring; ends the game without its memory
void *GLB_StreamAlloc  (glbuf_t *b, int bytes, int align, int *offset);			// CPU pointer + offset in the buffer; NULL if bytes > size
void  GLB_StreamCommit (glbuf_t *b);												// writes what was allocated since the last commit into a mapped range
void  GLB_Free (glbuf_t *b);
void  GLB_FreeAll (void);															// vid_restart / shutdown
void  GLB_ResetFrameStats (void);													// clears streamed_bytes and orphans

/* ---- programs -------------------------------------------------------------------------------------------- */

#define GLP_MAX_UNIFORMS	48	/* the pbr program's count, with room; GLP_Uniform returns -1 beyond it */
#define GLP_TEXTURE_UNITS	8	/* the prelude's samplers s_tex0 .. s_tex7 on units 0 .. 7, the units the audit reads */

/* one shared attribute enum: the location of an attribute is the same in every program */
typedef enum {
	GLA_POSITION, GLA_POSITION_OLD, GLA_NORMAL, GLA_NORMAL_OLD, GLA_TEXCOORD0, GLA_TEXCOORD1,
	GLA_COLOR, GLA_JOINTS, GLA_WEIGHTS, GLA_MISC,
	GLA_POSITION_3, GLA_NORMAL_3,		/* the third frame stream of a model that fades (BLEND3) */
	GLA_TANGENT, GLA_TANGENT_OLD, GLA_TANGENT_3,	/* tangents of the models with a pbr normal map (xyz, w), per frame for morph models with tangent deltas */
	GLA_COUNT
} glattrib_t;

extern const char *glp_attrib_names[GLA_COUNT];	// "a_position", "a_position_old", ... usable as the attribs argument of GLP_Build

typedef struct {
	unsigned id;
	int      num_uniforms;
	struct { int loc; int type; int count; int valid; float cache[16]; char name[32]; } u[GLP_MAX_UNIFORMS];
	char     name[32];			// as given to the builder, for the log and the audit
	qboolean core;				// built by GLP_BuildCore (GLSL 3.30); false: GLP_Build (1.20)
	int      model_loc;			// kp_Model's location, -1 when the program does not read it
	unsigned model_serial;		// GLM_Serial (GLM_MODEL) when kp_Model was last uploaded
} glprog_t;

/*
 * Builds "#version 120\n" + defines + source for both stages. attribs[i] (NULL entries skipped) is bound to location i
 * before linking. Returns false and prints the compile / link log (prefixed with name) on failure; the caller decides
 * whether that is fatal. For the programs not yet written in GLSL 3.30.
 */
qboolean GLP_Build (glprog_t *p, const char *name, const char *vs, const char *fs,
                    const char *defines, const char **attribs, int num_attribs);
/*
 * Builds a GLSL 3.30 program: the version line and prelude of the context's profile, the defines, the source. After
 * linking the block is bound to GLU_FRAME_BINDING and s_tex0 .. s_tex7 to units 0 .. 7. A failure logs the name and the
 * driver's log once and returns false; the renderer's own programs treat that as a refusal to start.
 */
qboolean GLP_BuildCore (glprog_t *p, const char *name, const char *vs, const char *fs, const char *defines);
/*
 * The prelude (KP_VERTEX or KP_FRAGMENT is defined for the stage). Both stages: the block KpFrame (kp_Projection,
 * kp_View, kp_ViewProjection, kp_FogColor, kp_FogDensity, kp_FogOn, kp_Time, kp_Viewport) and uniform mat4 kp_Model.
 * Vertex stage: kp_Position (attribute GLA_POSITION), kp_TexCoord0, kp_TexCoord1, kp_Color (at their GLA_ numbers),
 * vec4 kp_Transform () for kp_Position, vec4 kp_TransformPoint (vec3 p) for a position the shader computes, and
 * float kp_FogDepth (vec3 p). Fragment stage: out vec4 kp_FragColor and vec4 kp_Fog (vec4 c, float fogdepth), GL_EXP.
 * In a compatibility context kp_Transform is ftransform () and the others use the driver's matrices, so converted
 * draws land on the pixels fixed-function draws do; in a core context they use the block and kp_Model.
 */
void  GLP_CommitModel (void);							// GLV_Draw and GLQ_Flush: uploads kp_Model of the bound program when GLM_Serial (GLM_MODEL) moved
const char *GLP_CurrentName (void);					// the name of the program the cache believes is bound ("none", "unknown")
int   GLP_Uniform (glprog_t *p, const char *name);		// handle resolved once after link; -1 if optimised out
void  GLP_Set1i (glprog_t *p, int h, int v);			// the Set calls make p current if it is not; handle -1 is ignored
void  GLP_Set1f (glprog_t *p, int h, float v);
void  GLP_Set1fv (glprog_t *p, int h, int count, const float *v);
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
void  GLP_InvalidateCache (void);						// after state was changed behind the layer's back

extern int glp_stats_uniform_sets, glp_stats_uniform_skipped;	// uniform calls issued / skipped by the cache

/* snippets shared by GLSL 1.20 shader sources (compatibility built-ins), until their programs are converted */
extern const char glp_snip_fog_vs[];	// declares "varying float v_fogz;" and "void fog_vertex (vec4 eye)" (eye-space distance for the fragment stage)
extern const char glp_snip_fog_fs[];	// declares "varying float v_fogz;", "uniform float u_fogon" (0 / 1) and "vec4 fog_apply (vec4 c)": GL_EXP per fragment from gl_Fog.density, mixing gl_Fog.color (the legacy fog mode is not read)

/* ---- base programs (gl_env.c): one source, a variant per combination of flags ------------------------------ */

#define GLE_TEXTURE		1	// unit 0's texture; without it the vertex colour alone
#define GLE_REPLACE		2	// the texture alone (GL_REPLACE); without it texture * vertex colour (GL_MODULATE)
#define GLE_ATEST		4	// alpha test GL_GREATER against the reference (the driver's; discard in a core context)
#define GLE_VARIANTS	8
// reserved for their first users: GLE_FOG (KpFrame's fog), GLE_FLAT (the provoking vertex's colour),
// GLE_ATEST_GE (GL_GEQUAL, as the models and the world test)

void GLE_Init (void);						// R_Init, after GLU_Init: builds every variant; one that fails refuses to start the renderer
void GLE_Use (int flags, float alpha_ref);	// binds the variant; in a compatibility context also sets the driver's alpha test
// The vertex colour is clamped to 0..1 in the vertex stage, as fixed function clamps it.

/* ---- vertex set-up, state cache and the legacy brackets (gl_vstate.c) --------------------------------------- */

typedef struct { byte attrib; byte size; GLenum type; byte normalized; unsigned short offset; } glvattr_t;
typedef struct { const glvattr_t *attrs; int num_attrs; int stride; } glvformat_t;

void GLV_BindBuffer (GLenum target, unsigned id);							// cached per target
void GLV_SetStream  (const glvformat_t *fmt, const glbuf_t *vbo, int base_offset);	// binds the format's vertex array; several per draw (frame / oldframe / static)
void GLV_Draw       (GLenum mode, int count, GLenum index_type, const glbuf_t *ibo, int index_offset);
																			// glDrawElements (ibo NULL: glDrawArrays from index_offset) after
																			// flushing the queue and committing the block and kp_Model; inside a
																			// bracket it binds vertex array 0 and array buffer 0 again after it
void GLV_Reset      (void);													// no arrays, no buffers, no program
void GLV_Invalidate (void);													// forget what is bound (after code changed it behind our back)
unsigned GLV_BoundBuffer (GLenum target);									// cached id, (unsigned)-1 if unknown

/*
 * Fixed-function code (immediate mode, the matrix stack, texture environments, fixed fog and alpha test, client arrays,
 * the 1.20 programs) runs only between GLV_LegacyBegin and GLV_LegacyEnd. Brackets nest by depth. At depth 1 Begin
 * flushes the queue, binds no program, vertex array 0, no array, element or uniform buffer, disables the layer's attribute
 * arrays and makes texture unit 0 active; at depth 0 End makes the caches forget what they believed (the driver's alpha
 * test is left as it is). An End at depth 0 is reported by the audit and ignored.
 */
void GLV_LegacyBegin (const char *where);	// where: a string literal naming the call site
void GLV_LegacyEnd (void);
int  GLV_LegacyDepth (void);				// 0 outside every bracket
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
	float	rgba[4];		// float, as glColor4f gave the fixed-function path: bytes would round some colours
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
 */
glqvert_t *GLQ_Quads (const glqstate_t *st, int quads);
glqvert_t *GLQ_Tris (const glqstate_t *st, int tris);	// tris * 3 vertices; the same rules, at most GLQ_MaxQuads () * 2
void       GLQ_Flush (void);							// one draw per run of the same state; one test when the queue is empty
int        GLQ_MaxQuads (void);							// how many quads the ring holds
void       GLQ_Shutdown (void);							// GLC_Shutdown, before GLB_FreeAll: frees the queue's ring
/*
 * The queue is flushed: on a state change or a full ring; before any matrix or frame-block value changes; by GLV_Draw
 * and GLV_LegacyBegin; on entry to R_BeginFrame, R_RenderFrame and R_EndFrame; by the texture component's upload,
 * parameter and free functions; before every read of the picture.
 */

#endif
