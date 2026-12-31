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
 * gl_caps.c: capability detection and entry points of the shared GL layer (gl_core.h).
 *
 * GLC_Init detects and prints; it refuses nothing. R_Init asks GLC_OkForGpuPath () and refuses to start below OpenGL 3.3.
 */
#define R_LOG_AREA	LA_VIDEO		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_core.h"
#include "gl_rmodel.h"

glcaps_t glcaps;

void   (APIENTRY *qglGenBuffers) (GLsizei, GLuint *);
void   (APIENTRY *qglDeleteBuffers) (GLsizei, const GLuint *);
void   (APIENTRY *qglBindBuffer) (GLenum, GLuint);
void   (APIENTRY *qglBufferData) (GLenum, glc_sizeiptr, const void *, GLenum);
void   (APIENTRY *qglBufferSubData) (GLenum, glc_sizeiptr, glc_sizeiptr, const void *);
void   (APIENTRY *qglGetBufferSubData) (GLenum, glc_sizeiptr, glc_sizeiptr, void *);
GLboolean (APIENTRY *qglUnmapBuffer) (GLenum);
void * (APIENTRY *qglMapBufferRange) (GLenum, glc_sizeiptr, glc_sizeiptr, GLbitfield);
void   (APIENTRY *qglBindBufferBase) (GLenum, GLuint, GLuint);
void   (APIENTRY *qglBindBufferRange) (GLenum, GLuint, GLuint, glc_sizeiptr, glc_sizeiptr);

void   (APIENTRY *qglGenVertexArrays) (GLsizei, GLuint *);
void   (APIENTRY *qglDeleteVertexArrays) (GLsizei, const GLuint *);
void   (APIENTRY *qglBindVertexArray) (GLuint);

void   (APIENTRY *qglGenFramebuffers) (GLsizei, GLuint *);
void   (APIENTRY *qglDeleteFramebuffers) (GLsizei, const GLuint *);
void   (APIENTRY *qglBindFramebuffer) (GLenum, GLuint);
void   (APIENTRY *qglFramebufferTexture2D) (GLenum, GLenum, GLenum, GLuint, GLint);
void   (APIENTRY *qglFramebufferRenderbuffer) (GLenum, GLenum, GLenum, GLuint);
GLenum (APIENTRY *qglCheckFramebufferStatus) (GLenum);
void   (APIENTRY *qglBlitFramebuffer) (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
void   (APIENTRY *qglGenRenderbuffers) (GLsizei, GLuint *);
void   (APIENTRY *qglDeleteRenderbuffers) (GLsizei, const GLuint *);
void   (APIENTRY *qglBindRenderbuffer) (GLenum, GLuint);
void   (APIENTRY *qglRenderbufferStorage) (GLenum, GLenum, GLsizei, GLsizei);
void   (APIENTRY *qglRenderbufferStorageMultisample) (GLenum, GLsizei, GLenum, GLsizei, GLsizei);
void   (APIENTRY *qglGetMultisamplefv) (GLenum, GLuint, GLfloat *);
void   (APIENTRY *qglFramebufferParameteri) (GLenum, GLenum, GLint);
void   (APIENTRY *qglFramebufferSampleLocationsfv) (GLenum, GLuint, GLsizei, const GLfloat *);

GLuint (APIENTRY *qglCreateShader) (GLenum);
void   (APIENTRY *qglShaderSource) (GLuint, GLsizei, const glc_char **, const GLint *);
void   (APIENTRY *qglCompileShader) (GLuint);
void   (APIENTRY *qglGetShaderiv) (GLuint, GLenum, GLint *);
void   (APIENTRY *qglGetShaderInfoLog) (GLuint, GLsizei, GLsizei *, glc_char *);
void   (APIENTRY *qglDeleteShader) (GLuint);
GLuint (APIENTRY *qglCreateProgram) (void);
void   (APIENTRY *qglAttachShader) (GLuint, GLuint);
void   (APIENTRY *qglBindAttribLocation) (GLuint, GLuint, const glc_char *);
void   (APIENTRY *qglLinkProgram) (GLuint);
void   (APIENTRY *qglGetProgramiv) (GLuint, GLenum, GLint *);
void   (APIENTRY *qglGetProgramInfoLog) (GLuint, GLsizei, GLsizei *, glc_char *);
void   (APIENTRY *qglDeleteProgram) (GLuint);
void   (APIENTRY *qglUseProgram) (GLuint);
GLint  (APIENTRY *qglGetUniformLocation) (GLuint, const glc_char *);
void   (APIENTRY *qglUniform1i) (GLint, GLint);
void   (APIENTRY *qglUniform1f) (GLint, GLfloat);
void   (APIENTRY *qglUniform1fv) (GLint, GLsizei, const GLfloat *);
void   (APIENTRY *qglUniform2fv) (GLint, GLsizei, const GLfloat *);
void   (APIENTRY *qglUniform3fv) (GLint, GLsizei, const GLfloat *);
void   (APIENTRY *qglUniform4fv) (GLint, GLsizei, const GLfloat *);
GLuint (APIENTRY *qglGetUniformBlockIndex) (GLuint, const glc_char *);
void   (APIENTRY *qglUniformBlockBinding) (GLuint, GLuint, GLuint);
void   (APIENTRY *qglUniformMatrix3x4fv) (GLint, GLsizei, GLboolean, const GLfloat *);
void   (APIENTRY *qglUniformMatrix4fv) (GLint, GLsizei, GLboolean, const GLfloat *);

void   (APIENTRY *qglEnableVertexAttribArray) (GLuint);
void   (APIENTRY *qglDisableVertexAttribArray) (GLuint);
void   (APIENTRY *qglVertexAttribPointer) (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
void   (APIENTRY *qglGetVertexAttribiv) (GLuint, GLenum, GLint *);
void   (APIENTRY *qglMultiDrawElements) (GLenum, const GLsizei *, GLenum, const void *const *, GLsizei);
void   (APIENTRY *qglMultiDrawArrays) (GLenum, const GLint *, const GLsizei *, GLsizei);

void   (APIENTRY *qglActiveTexture) (GLenum);
void   (APIENTRY *qglGetIntegeri_v) (GLenum, GLuint, GLint *);

/* glGetStringi (GL 3.0): the extension list one name at a time, loaded by GLC_Init when the version has it */
static const GLubyte * (APIENTRY *qglGetStringi) (GLenum, GLuint);
#define GLC_NUM_EXTENSIONS	0x821D

qboolean GLC_NameInList (const char *list, const char *name)
{
	const char *s = list;
	size_t n = strlen (name);

	if (!s)
		return false;
	while ((s = strstr (s, name)) != NULL)
	{
		if ((s == list || s[-1] == ' ') && (s[n] == ' ' || s[n] == 0))
			return true;
		s += n;
	}
	return false;
}

static int GLC_HaveExt (const char *name)
{
	return GLC_NameInList (gl_config.extensions_string, name);
}

/* GLC_Extension (gl_core.h): the extension string first, then on GL 3.0 and later the list that glGetStringi gives (a driver may
   cut the string short for an old game; the list is complete) */
qboolean GLC_Extension (const char *name)
{
	GLint	n = 0, i;

	if (GLC_HaveExt (name))
		return true;
	if (!qglGetStringi)
		return false;
	qglGetIntegerv (GLC_NUM_EXTENSIONS, &n);
	if (qglGetError () != GL_NO_ERROR)
		return false;
	for (i = 0; i < n; i++)
	{
		const char	*e = (const char *) qglGetStringi (GL_EXTENSIONS, (GLuint) i);

		if (e && !strcmp (e, name))
			return true;
	}
	return false;
}

/* GLC_Version (gl_core.h): the context's GL_VERSION is major.minor or later */
qboolean GLC_Version (int major, int minor)
{
	return glcaps.version_major > major || (glcaps.version_major == major && glcaps.version_minor >= minor);
}

static void GLC_ParseVersion (const char *s, int *major, int *minor)
{
	*major = *minor = 0;
	if (!s)
		return;
	while (*s && (*s < '0' || *s > '9'))	// "OpenGL ES 2.0 ..." style prefixes
		s++;
	if (*s)
	{
		*major = atoi (s);
		while (*s >= '0' && *s <= '9')
			s++;
		if (*s == '.')
			*minor = atoi (s + 1);
	}
}

static int GLC_GetInt (GLenum pname, int fallback)
{
	GLint v = 0;

	qglGetIntegerv (pname, &v);
	if (qglGetError () != GL_NO_ERROR || v <= 0)
		return fallback;
	return v;
}

#define LOAD(var, name)	do { *(void **) &(var) = QGL_GetProcAddress (name); if (!(var)) missing++; } while (0)

// Clears the errors earlier calls left, so the checks that follow see only their own. Stops after 16, because a lost
// context reports an error for ever.
void GLC_ClearErrors (void)
{
	int i;

	for (i = 0; i < 16 && qglGetError () != GL_NO_ERROR; i++)
		;
}

// Loads the framebuffer entry points OpenGL 3.3 makes core; returns how many are missing. The two that set sample
// locations are loaded only when the version or the extensions have them (glcaps.sample_locations).
static int GLC_LoadFramebufferEntryPoints (void)
{
	int		missing = 0;

	LOAD (qglGenFramebuffers, "glGenFramebuffers");
	LOAD (qglDeleteFramebuffers, "glDeleteFramebuffers");
	LOAD (qglBindFramebuffer, "glBindFramebuffer");
	LOAD (qglFramebufferTexture2D, "glFramebufferTexture2D");
	LOAD (qglFramebufferRenderbuffer, "glFramebufferRenderbuffer");
	LOAD (qglCheckFramebufferStatus, "glCheckFramebufferStatus");
	LOAD (qglBlitFramebuffer, "glBlitFramebuffer");
	LOAD (qglGenRenderbuffers, "glGenRenderbuffers");
	LOAD (qglDeleteRenderbuffers, "glDeleteRenderbuffers");
	LOAD (qglBindRenderbuffer, "glBindRenderbuffer");
	LOAD (qglRenderbufferStorage, "glRenderbufferStorage");
	LOAD (qglRenderbufferStorageMultisample, "glRenderbufferStorageMultisample");
	LOAD (qglGetMultisamplefv, "glGetMultisamplefv");
	qglFramebufferParameteri = NULL;
	qglFramebufferSampleLocationsfv = NULL;
	if (!GLC_Version (4, 3) && !GLC_Extension ("GL_ARB_framebuffer_no_attachments"))
		return missing;
	*(void **) &qglFramebufferParameteri = QGL_GetProcAddress ("glFramebufferParameteri");
	if (GLC_Extension ("GL_ARB_sample_locations"))
		*(void **) &qglFramebufferSampleLocationsfv = QGL_GetProcAddress ("glFramebufferSampleLocationsfvARB");
	if (!qglFramebufferSampleLocationsfv && GLC_Extension ("GL_NV_sample_locations"))
		*(void **) &qglFramebufferSampleLocationsfv = QGL_GetProcAddress ("glFramebufferSampleLocationsfvNV");
	glcaps.sample_locations = qglFramebufferParameteri && qglFramebufferSampleLocationsfv;
	return missing;
}

// Loads the entry points OpenGL 3.3 makes core, by their core names; returns how many are missing.
static int GLC_LoadEntryPoints (void)
{
	int		missing = 0;

	LOAD (qglGenBuffers, "glGenBuffers");
	LOAD (qglDeleteBuffers, "glDeleteBuffers");
	LOAD (qglBindBuffer, "glBindBuffer");
	LOAD (qglBufferData, "glBufferData");
	LOAD (qglBufferSubData, "glBufferSubData");
	LOAD (qglGetBufferSubData, "glGetBufferSubData");
	LOAD (qglUnmapBuffer, "glUnmapBuffer");
	LOAD (qglMapBufferRange, "glMapBufferRange");
	LOAD (qglBindBufferBase, "glBindBufferBase");
	LOAD (qglBindBufferRange, "glBindBufferRange");
	LOAD (qglGenVertexArrays, "glGenVertexArrays");
	LOAD (qglDeleteVertexArrays, "glDeleteVertexArrays");
	LOAD (qglBindVertexArray, "glBindVertexArray");
	LOAD (qglCreateShader, "glCreateShader");
	LOAD (qglShaderSource, "glShaderSource");
	LOAD (qglCompileShader, "glCompileShader");
	LOAD (qglGetShaderiv, "glGetShaderiv");
	LOAD (qglGetShaderInfoLog, "glGetShaderInfoLog");
	LOAD (qglDeleteShader, "glDeleteShader");
	LOAD (qglCreateProgram, "glCreateProgram");
	LOAD (qglAttachShader, "glAttachShader");
	LOAD (qglBindAttribLocation, "glBindAttribLocation");
	LOAD (qglLinkProgram, "glLinkProgram");
	LOAD (qglGetProgramiv, "glGetProgramiv");
	LOAD (qglGetProgramInfoLog, "glGetProgramInfoLog");
	LOAD (qglDeleteProgram, "glDeleteProgram");
	LOAD (qglUseProgram, "glUseProgram");
	LOAD (qglGetUniformLocation, "glGetUniformLocation");
	LOAD (qglUniform1i, "glUniform1i");
	LOAD (qglUniform1f, "glUniform1f");
	LOAD (qglUniform1fv, "glUniform1fv");
	LOAD (qglUniform2fv, "glUniform2fv");
	LOAD (qglUniform3fv, "glUniform3fv");
	LOAD (qglUniform4fv, "glUniform4fv");
	LOAD (qglGetUniformBlockIndex, "glGetUniformBlockIndex");
	LOAD (qglUniformBlockBinding, "glUniformBlockBinding");
	LOAD (qglUniformMatrix3x4fv, "glUniformMatrix3x4fv");
	LOAD (qglUniformMatrix4fv, "glUniformMatrix4fv");
	LOAD (qglEnableVertexAttribArray, "glEnableVertexAttribArray");
	LOAD (qglDisableVertexAttribArray, "glDisableVertexAttribArray");
	LOAD (qglVertexAttribPointer, "glVertexAttribPointer");
	LOAD (qglGetVertexAttribiv, "glGetVertexAttribiv");
	LOAD (qglMultiDrawElements, "glMultiDrawElements");
	LOAD (qglMultiDrawArrays, "glMultiDrawArrays");
	LOAD (qglActiveTexture, "glActiveTexture");
	LOAD (qglGetIntegeri_v, "glGetIntegeri_v");
	missing += GLC_LoadFramebufferEntryPoints ();
	return missing;
}

void GLC_Init (void)
{
	const char *ver, *glslver;
	int missing = 0;
	int ver_num;

	memset (&glcaps, 0, sizeof (glcaps));
	GLC_ClearErrors ();

	ver = (const char *) qglGetString (GL_VERSION);
	GLC_ParseVersion (ver, &glcaps.version_major, &glcaps.version_minor);
	ver_num = glcaps.version_major * 10 + glcaps.version_minor;
	glcaps.gl33 = ver_num >= 33;
	*(void **) &qglGetStringi = ver_num >= 30 ? QGL_GetProcAddress ("glGetStringi") : NULL;

	if (glcaps.version_major >= 2)
	{
		glslver = (const char *) qglGetString (GLC_SHADING_LANGUAGE_VERSION);
		if (qglGetError () != GL_NO_ERROR)
			glslver = NULL;
		GLC_ParseVersion (glslver, &glcaps.glsl_major, &glcaps.glsl_minor);
		glcaps.glsl330 = glcaps.glsl_major * 100 + glcaps.glsl_minor >= 330;
	}

	if (glcaps.gl33)
		missing = GLC_LoadEntryPoints ();
	glcaps.entry_points = glcaps.gl33 && missing == 0;
	glcaps.gpu_ok = glcaps.gl33 && glcaps.glsl330 && glcaps.entry_points;
	if (glcaps.gl33)
		glcaps.core_profile = (GLC_GetInt (GLC_CONTEXT_PROFILE_MASK, 0) & GLC_CONTEXT_CORE_PROFILE_BIT) != 0;

	if (glcaps.entry_points)
	{
		/* limits (only queried where the enum is valid); a failed query gives OpenGL 3.3's minimum, or 0 for the element limits */
		glcaps.max_vertex_attribs = GLC_GetInt (GLC_MAX_VERTEX_ATTRIBS, 16);
		glcaps.max_vertex_uniform_components = GLC_GetInt (GLC_MAX_VERTEX_UNIFORM_COMPONENTS, 1024);
		{
			// joints per draw of a skeletal model: 12 uniform components each, minus what the rest of the model program uses (<= 640)
			int			n = (glcaps.max_vertex_uniform_components - 640) / 12;

			rm_palette_size_gpu = n > 128 ? 128 : n;
		}
		glcaps.max_fragment_uniform_components = GLC_GetInt (GLC_MAX_FRAGMENT_UNIFORM_COMPONENTS, 1024);
		glcaps.max_varying_floats = GLC_GetInt (GLC_MAX_VARYING_FLOATS, 60);
		glcaps.max_texture_image_units = GLC_GetInt (GLC_MAX_TEXTURE_IMAGE_UNITS, 16);
		glcaps.max_elements_vertices = GLC_GetInt (GLC_MAX_ELEMENTS_VERTICES, 0);
		glcaps.max_elements_indices = GLC_GetInt (GLC_MAX_ELEMENTS_INDICES, 0);
	}
	if (!glcaps.core_profile)		// a core context has no fixed-function texture units to count
		glcaps.max_texture_units = GLC_GetInt (GLC_MAX_TEXTURE_UNITS, 0);
	glcaps.max_texture_size = GLC_GetInt (GL_MAX_TEXTURE_SIZE, 0);

	if (GLC_HaveExt ("GL_EXT_texture_filter_anisotropic"))
	{
		GLfloat a = 0;

		qglGetFloatv (GLC_MAX_TEXTURE_MAX_ANISOTROPY, &a);
		if (qglGetError () == GL_NO_ERROR && a >= 1)
			glcaps.max_anisotropy = a;
	}
	glcaps.shader_fma = GLC_Extension ("GL_ARB_gpu_shader5");


	/* a buffer layer built on a previous context is gone with that context */
	memset (&glb_stats, 0, sizeof (glb_stats));
	GLV_Invalidate ();
	GLP_InvalidateCache ();

	GLC_Print ();
	GLC_SelfTest_Register ();
}

void GLC_Shutdown (void)
{
	GLC_SelfTest_Unregister ();
	if (glcaps.entry_points)
	{
		GLV_Reset ();		// leaves no program bound and, outside a core context, no arrays or buffers
		GLV_Shutdown ();
		GLQ_Shutdown ();
		GLT_Shutdown ();
		GLF_Shutdown ();
		GLP_FreeAll ();
		// buffers a part of the renderer did not free itself
		ri.Con_Printf (glb_stats.buffers ? PRINT_ALL : PRINT_DEVELOPER,
			"R_Shutdown: GL buffers still allocated %d (%d static bytes, %d stream bytes)\n",
			glb_stats.buffers, glb_stats.static_bytes, glb_stats.stream_bytes);
		GLB_FreeAll ();
	}
	memset (&glcaps, 0, sizeof (glcaps));
	qglGenBuffers = NULL;	// the rest is overwritten by the next GLC_Init; one NULL marks "no layer"
	qglGetStringi = NULL;
}

qboolean GLC_OkForGpuPath (void)
{
	return glcaps.gpu_ok;
}

qboolean GLC_IsCoreProfile (void)
{
	return glcaps.core_profile;
}

const char *GLC_RequirementText (void)
{
	static char text[160];

	Com_sprintf (text, sizeof (text), "OpenGL 3.3 with GLSL 3.30 is required; driver reports OpenGL %d.%d, GLSL %d.%02d%s",
		glcaps.version_major, glcaps.version_minor, glcaps.glsl_major, glcaps.glsl_minor,
		glcaps.gl33 && !glcaps.entry_points ? ", but some of its functions are missing" : "");
	return text;
}

void GLC_Print (void)
{
	R_Printf (PRINT_DEVELOPER, "GL_VERSION: %d.%d, GLSL %d.%02d\n", glcaps.version_major, glcaps.version_minor, glcaps.glsl_major, glcaps.glsl_minor);
	R_Printf (PRINT_DEVELOPER, "GL profile: %s\n", glcaps.core_profile ? "core" : "compatibility");
	// a missing GPU path is a warning every player sees: R_Init then refuses to start
	if (glcaps.gpu_ok)
		R_Printf (PRINT_DEVELOPER, "GL layer: GPU path available\n");
	else
		R_Printf (PRINT_ALL, "WARNING: GL layer: GPU path NOT available (%s)\n", GLC_RequirementText ());
	R_Printf (PRINT_ALL, "...limits: attribs %d, vs uniforms %d, fs uniforms %d, varyings %d, tex units %d, tex image units %d, tex size %d, elements %d/%d\n",
		glcaps.max_vertex_attribs, glcaps.max_vertex_uniform_components, glcaps.max_fragment_uniform_components, glcaps.max_varying_floats,
		glcaps.max_texture_units, glcaps.max_texture_image_units, glcaps.max_texture_size, glcaps.max_elements_vertices, glcaps.max_elements_indices);
	R_Printf (PRINT_ALL, "...anisotropic filtering: %s (max %.0f)\n", glcaps.max_anisotropy ? "yes" : "no", glcaps.max_anisotropy);
}
