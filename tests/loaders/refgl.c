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
// the OpenGL the renderer runs on in kploader: every entry point is a function that does nothing, and the few the
// renderer asks questions of answer (a 3.3 compatibility context with GLSL 3.30, shaders that compile, buffers that map
// to memory).
// The renderer's own window and GL binding (glw_*.c, qgl_*.c) are not part of kploader: this file takes their place.
#include <stdlib.h>
#include <string.h>
#include "../../ref_gl/gl_local.h"
#include "../../ref_gl/gl_core.h"

// OpenGL 1.1, from qgl_funcs.h: each pointer starts out on a stub of its own type
#define QGL_PROC(ret, name, params, args)	static void APIENTRY stub_##name params { } void (APIENTRY *qgl##name) params = stub_##name;
#define QGL_FUNC(ret, name, params, args)	static ret APIENTRY stub_##name params { return (ret)0; } ret (APIENTRY *qgl##name) params = stub_##name;
#include "../../ref_gl/qgl_funcs.h"

// the later ones, from the renderer's declarations (glstubs.py)
#include "loader_glstubs.h"

void (APIENTRY *qglPointParameterfEXT) (GLenum param, GLfloat value);
void (APIENTRY *qglPointParameterfvEXT) (GLenum param, const GLfloat *value);
void (APIENTRY *qglMTexCoord2fSGIS) (GLenum, GLfloat, GLfloat);
void (APIENTRY *qglSelectTextureSGIS) (GLenum);
void (APIENTRY *qglClientActiveTextureARB) (GLenum);

#ifdef _WIN32
PROC (WINAPI *qwglGetProcAddress) (LPCSTR);
BOOL (WINAPI *qwglSwapIntervalEXT) (int interval);
BOOL (WINAPI *qwglGetDeviceGammaRampEXT) (unsigned char *pRed, unsigned char *pGreen, unsigned char *pBlue);
BOOL (WINAPI *qwglSetDeviceGammaRampEXT) (const unsigned char *pRed, const unsigned char *pGreen, const unsigned char *pBlue);
#endif

static GLuint	names;			// the last texture, buffer, shader or program name handed out
static byte		*mapped;		// the memory of the mapped buffer
static int		teximage_fail;	// Null_FailTextures: the texture image from which the memory has run out (0: never)
static int		teximages;		// the texture images made since
static int		bufdata_fail;	// Null_FailBuffers: the buffer store from which the memory has run out (0: never)
static int		bufdatas;		// the buffer stores made since
static GLenum	error_flag;		// what glGetError gives next

// from the after-th texture image on, counted from now (0: never), the memory has run out: each sets GL_OUT_OF_MEMORY,
// which glGetError gives once
void Null_FailTextures (int after)
{
	teximage_fail = after;
	teximages = 0;
	error_flag = GL_NO_ERROR;
}

// from the after-th buffer store on, counted from now (0: never), the memory has run out as for a texture image
void Null_FailBuffers (int after)
{
	bufdata_fail = after;
	bufdatas = 0;
}

static void APIENTRY Null_BufferData (GLenum target, glc_sizeiptr size, const void *data, GLenum usage)
{
	if (bufdata_fail && ++bufdatas >= bufdata_fail)
		error_flag = GL_OUT_OF_MEMORY;
}

static void APIENTRY Null_TexImage2D (GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height,
	GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
	if (teximage_fail && ++teximages >= teximage_fail)
		error_flag = GL_OUT_OF_MEMORY;
}

static GLenum APIENTRY Null_GetError (void)
{
	GLenum	err = error_flag;

	error_flag = GL_NO_ERROR;
	return err;
}

static const GLubyte * APIENTRY Null_GetString (GLenum name)
{
	switch (name)
	{
	case GL_VENDOR:		return (const GLubyte *)"loader tests";
	case GL_RENDERER:	return (const GLubyte *)"null";
	case GL_VERSION:	return (const GLubyte *)"3.3";
	case GL_EXTENSIONS:	return (const GLubyte *)"GL_ARB_multitexture GL_EXT_texture_filter_anisotropic";
	case 0x8B8C:		return (const GLubyte *)"3.30";		// GL_SHADING_LANGUAGE_VERSION
	}
	return (const GLubyte *)"";
}

static void APIENTRY Null_GetIntegerv (GLenum pname, GLint *params)
{
	switch (pname)
	{
	case 0x9126:		// GL_CONTEXT_PROFILE_MASK: a compatibility context
		*params = 0;
		return;
	case GL_VIEWPORT:
		params[0] = params[1] = 0;
		params[2] = 640;
		params[3] = 480;
		return;
	case GL_MAX_VIEWPORT_DIMS:
		params[0] = params[1] = 4096;
		return;
	case GL_MAX_TEXTURE_SIZE:
	case 0x84E8:		// GL_MAX_RENDERBUFFER_SIZE
		*params = 4096;
		return;
	case 0x84E2:		// GL_MAX_TEXTURE_UNITS
	case 0x8D57:		// GL_MAX_SAMPLES
		*params = 8;
		return;
	case 0x8872:		// GL_MAX_TEXTURE_IMAGE_UNITS
	case 0x8869:		// GL_MAX_VERTEX_ATTRIBS
	case 0x8B4C:		// GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS
	case 0x8B4D:		// GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS
		*params = 16;
		return;
	case 0x8B49:		// GL_MAX_FRAGMENT_UNIFORM_COMPONENTS
	case 0x8B4A:		// GL_MAX_VERTEX_UNIFORM_COMPONENTS
		*params = 4096;
		return;
	case 0x8B4B:		// GL_MAX_VARYING_FLOATS
		*params = 64;
		return;
	}
	*params = 0;
}

static void APIENTRY Null_GetFloatv (GLenum pname, GLfloat *params)
{
	int		i;

	switch (pname)
	{
	case GL_MODELVIEW_MATRIX:
	case GL_PROJECTION_MATRIX:
		for (i = 0; i < 16; i++)
			params[i] = (i % 5 == 0);
		return;
	case GL_DEPTH_RANGE:
		params[0] = 0;
		params[1] = 1;
		return;
	case 0x84FF:		// GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
		*params = 16;
		return;
	}
	*params = 0;
}

static void APIENTRY Null_GetBooleanv (GLenum pname, GLboolean *params) { *params = 0; }
static void APIENTRY Null_GetTexEnviv (GLenum target, GLenum pname, GLint *params) { *params = 0; }
static void APIENTRY Null_GetTexParameteriv (GLenum target, GLenum pname, GLint *params) { *params = 0; }
static void APIENTRY Null_GetTexLevelParameteriv (GLenum target, GLint level, GLenum pname, GLint *params) { *params = 1; }

static void APIENTRY Null_GetTexImage (GLenum target, GLint level, GLenum format, GLenum type, GLvoid *pixels)
{
	memset (pixels, 0, 4);		// the 1 x 1 texture Null_GetTexLevelParameteriv says it is
}

static void APIENTRY Null_ReadPixels (GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLvoid *pixels)
{
	if ((uintptr_t)pixels >= 4096)		// a small value is an offset into a pixel buffer
		memset (pixels, 0, (size_t)width * height * (format == GL_RGB ? 3 : 4));
}

static void APIENTRY Null_GenNames (GLsizei n, GLuint *list)
{
	while (n-- > 0)
		*list++ = ++names;
}

static GLuint APIENTRY Null_CreateProgram (void) { return ++names; }
static GLuint APIENTRY Null_CreateShader (GLenum type) { return ++names; }

static void APIENTRY Null_GetObjectiv (GLuint object, GLenum pname, GLint *params)
{
	*params = (pname == 0x8B81 || pname == 0x8B82);		// GL_COMPILE_STATUS, GL_LINK_STATUS: yes; the log is empty
}

static void APIENTRY Null_GetInfoLog (GLuint object, GLsizei size, GLsizei *length, glc_char *log)
{
	if (length)
		*length = 0;
	if (size > 0)
		log[0] = 0;
}

static GLint APIENTRY Null_GetUniformLocation (GLuint program, const glc_char *name) { return 1; }
static void APIENTRY Null_GetVertexAttribiv (GLuint index, GLenum pname, GLint *params) { *params = 0; }

static void * APIENTRY Null_MapBufferRange (GLenum target, glc_sizeiptr offset, glc_sizeiptr length, GLbitfield access)
{
	free (mapped);
	mapped = calloc (length > 0 ? (size_t)length : 1, 1);
	return mapped;
}

static GLboolean APIENTRY Null_UnmapBuffer (GLenum target)
{
	free (mapped);
	mapped = NULL;
	return GL_TRUE;
}

static void APIENTRY Null_GetBufferSubData (GLenum target, glc_sizeiptr offset, glc_sizeiptr size, void *data)
{
	memset (data, 0, (size_t)size);
}

static GLenum APIENTRY Null_CheckFramebufferStatus (GLenum target) { return 0x8CD5; }	// GL_FRAMEBUFFER_COMPLETE

// GL_ARB_multitexture, which the extension string names
static void APIENTRY Null_MultiTexCoord2f (GLenum unit, GLfloat s, GLfloat t) { }
static void APIENTRY Null_SelectUnit (GLenum unit) { }

static const struct { const char *name; void *fn; } answers[] =
{
	{ "glGenBuffers", (void *)Null_GenNames }, { "glGenFramebuffers", (void *)Null_GenNames },
	{ "glGenRenderbuffers", (void *)Null_GenNames },
	{ "glCreateShader", (void *)Null_CreateShader }, { "glCreateProgram", (void *)Null_CreateProgram },
	{ "glGetShaderiv", (void *)Null_GetObjectiv }, { "glGetProgramiv", (void *)Null_GetObjectiv },
	{ "glGetShaderInfoLog", (void *)Null_GetInfoLog }, { "glGetProgramInfoLog", (void *)Null_GetInfoLog },
	{ "glGetUniformLocation", (void *)Null_GetUniformLocation }, { "glGetVertexAttribiv", (void *)Null_GetVertexAttribiv },
	{ "glMapBufferRange", (void *)Null_MapBufferRange }, { "glUnmapBuffer", (void *)Null_UnmapBuffer },
	{ "glGetBufferSubData", (void *)Null_GetBufferSubData }, { "glBufferData", (void *)Null_BufferData },
	{ "glCheckFramebufferStatus", (void *)Null_CheckFramebufferStatus },
	{ "glMultiTexCoord2fARB", (void *)Null_MultiTexCoord2f }, { "glActiveTextureARB", (void *)Null_SelectUnit },
	{ "glClientActiveTextureARB", (void *)Null_SelectUnit },
	{ NULL, NULL }
};

void *QGL_GetProcAddress (const char *name)
{
	int		i;

	for (i = 0; answers[i].name; i++)
		if (!strcmp (answers[i].name, name))
			return answers[i].fn;
	for (i = 0; glstubs[i].name; i++)
		if (!strcmp (glstubs[i].name, name))
			return glstubs[i].fn;
	return NULL;
}

qboolean QGL_SetSwapInterval (int interval) { return true; }

qboolean QGL_Init (const char *dllname)
{
	qglGetString = Null_GetString;
	qglGetIntegerv = Null_GetIntegerv;
	qglGetFloatv = Null_GetFloatv;
	qglGetBooleanv = Null_GetBooleanv;
	qglGetTexEnviv = Null_GetTexEnviv;
	qglGetTexParameteriv = Null_GetTexParameteriv;
	qglGetTexLevelParameteriv = Null_GetTexLevelParameteriv;
	qglGetTexImage = Null_GetTexImage;
	qglReadPixels = Null_ReadPixels;
	qglGenTextures = Null_GenNames;
	qglTexImage2D = Null_TexImage2D;
	qglGetError = Null_GetError;

	// the extensions: R_Init looks them up, as after qgl_sdl.c's QGL_Init (a restart with gl_ext_multitexture 0 has none)
	qglPointParameterfEXT = NULL;
	qglPointParameterfvEXT = NULL;
	qglSelectTextureSGIS = NULL;
	qglClientActiveTextureARB = NULL;
	qglMTexCoord2fSGIS = NULL;
	return true;
}

void QGL_Shutdown (void) { }

// ---- the window ----

qboolean GLimp_SDLUsable (void) { return false; }

static qboolean Window_Init (void *hinstance, void *wndproc) { return true; }
static void Window_Shutdown (void) { }
static void Window_CheckResize (void) { }
static void Window_EndFrame (void) { }
static void Window_AppActivate (qboolean active) { }

static rserr_t Window_SetMode (int *pwidth, int *pheight, int mode, qboolean fullscreen)
{
	*pwidth = 640;
	*pheight = 480;
	ri.Vid_NewWindow (640, 480);
	return rserr_ok;
}

// the renderer takes its window from one of these tables (gl_local.h): both are this one
const glimp_t glimp_sdl = { Window_Init, Window_Shutdown, Window_SetMode, Window_CheckResize, Window_EndFrame, Window_AppActivate };
#ifdef _WIN32
const glimp_t glimp_wgl = { Window_Init, Window_Shutdown, Window_SetMode, Window_CheckResize, Window_EndFrame, Window_AppActivate };
#endif
