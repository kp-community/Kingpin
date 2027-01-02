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
 * gl_program.c: program builds of the shared GL layer (gl_core.h): GLSL 3.30 with the prelude, and the GLSL 1.20 programs
 * not yet converted.
 */
#include "gl_local.h"
#include "gl_core.h"
#include "ref_shaders.h"
#include "gl_prof.h"

const char *glp_attrib_names[GLA_COUNT] = {
	"a_position", "a_position_old", "a_normal", "a_normal_old", "a_texcoord0", "a_texcoord1",
	"a_color", "a_joints", "a_weights", "a_misc", "a_position_3", "a_normal_3", "a_tangent", "a_tangent_old", "a_tangent_3"
};

int glp_stats_uniform_sets, glp_stats_uniform_skipped;

enum { UT_1I = 1, UT_1F, UT_1FV, UT_2FV, UT_3FV, UT_4FV, UT_M34 };

static unsigned *preg;
static int       preg_count, preg_max;
static unsigned  cur_program = (unsigned) -1;	// -1: unknown
static glprog_t *cur_glprog;					// the glprog_t behind cur_program; NULL when that was bound by id or is unknown

// the layout locations in shaders/prelude_common.glsl and prelude_core.glsl
_Static_assert (GLA_POSITION == 0 && GLA_TEXCOORD0 == 4 && GLA_TEXCOORD1 == 5 && GLA_COLOR == 6,
	"the prelude's attribute locations are the layer's attribute numbers");

// the alpha functions in shaders/prelude_core.glsl
_Static_assert (GLE_ALPHA_NONE == 0 && GLE_ALPHA_GREATER == 1 && GLE_ALPHA_GEQUAL == 2,
	"kp_AlphaTest tests these numbers");

static void Prog_Register (unsigned id)
{
	if (preg_count == preg_max)
	{
		preg_max = preg_max ? preg_max * 2 : 16;
		preg = (unsigned *) R_Realloc (preg, preg_max * sizeof (unsigned), "Prog_Register");
	}
	preg[preg_count++] = id;
}

static void Prog_Unregister (unsigned id)
{
	int i;

	for (i = 0; i < preg_count; i++)
		if (preg[i] == id)
		{
			preg[i] = preg[--preg_count];
			return;
		}
}

static void Prog_PrintLog (const char *name, const char *what, unsigned obj, int is_shader)
{
	GLint len = 0;
	char *log;

	if (is_shader)
		qglGetShaderiv (obj, GLC_INFO_LOG_LENGTH, &len);
	else
		qglGetProgramiv (obj, GLC_INFO_LOG_LENGTH, &len);
	if (len <= 1)
		return;
	log = (char *) R_Malloc (len + 1, "Prog_PrintLog");
	log[0] = 0;
	if (is_shader)
		qglGetShaderInfoLog (obj, len, NULL, log);
	else
		qglGetProgramInfoLog (obj, len, NULL, log);
	log[len] = 0;
	ri.Con_Printf (PRINT_ALL, "GLP %s: %s log:\n%s\n", name, what, log);
	free (log);
}

static unsigned Prog_CompileParts (const char *name, GLenum type, const char **parts, int count)
{
	GLint ok = 0;
	unsigned sh = qglCreateShader (type);

	qglShaderSource (sh, count, parts, NULL);
	qglCompileShader (sh);
	qglGetShaderiv (sh, GLC_COMPILE_STATUS, &ok);
	Prog_PrintLog (name, type == GLC_VERTEX_SHADER ? "vertex shader" : "fragment shader", sh, 1);
	if (!ok)
	{
		qglDeleteShader (sh);
		return 0;
	}
	return sh;
}

static unsigned Prog_Compile (const char *name, GLenum type, const char *defines, const char *src)
{
	const char *parts[3];

	parts[0] = "#version 120\n";
	parts[1] = defines ? defines : "";
	parts[2] = src;
	return Prog_CompileParts (name, type, parts, 3);
}

// links v and f into a registered program (attribs[i], when not NULL, bound to location i) and deletes the shaders; 0 on failure
static unsigned Prog_Link (const char *name, unsigned v, unsigned f, const char **attribs, int num_attribs)
{
	GLint ok = 0;
	unsigned prog = qglCreateProgram ();
	int i;

	qglAttachShader (prog, v);
	qglAttachShader (prog, f);
	for (i = 0; i < num_attribs; i++)
		if (attribs[i])
			qglBindAttribLocation (prog, i, attribs[i]);
	qglLinkProgram (prog);
	qglGetProgramiv (prog, GLC_LINK_STATUS, &ok);
	Prog_PrintLog (name, "link", prog, 0);
	qglDeleteShader (v);	// flagged for deletion with the program
	qglDeleteShader (f);
	if (!ok)
	{
		qglDeleteProgram (prog);
		return 0;
	}
	Prog_Register (prog);
	return prog;
}

static qboolean GLP_Build_ (glprog_t *p, const char *name, const char *vs, const char *fs,
                    const char *defines, const char **attribs, int num_attribs);
// timed (lag trace: a section and a load event, kind "program")
qboolean GLP_Build (glprog_t *p, const char *name, const char *vs, const char *fs,
                    const char *defines, const char **attribs, int num_attribs)
{
	qboolean	ok;
	double		t0 = Lag_Active () ? Prof_NowMs () : 0;

	PROF_BEGIN (PROF_PROGBUILD);
	ok = GLP_Build_ (p, name, vs, fs, defines, attribs, num_attribs);
	PROF_END (PROF_PROGBUILD);
	if (Lag_Active ())
		Lag_Event ("program", name, Prof_NowMs () - t0);
	return ok;
}

static qboolean GLP_Build_ (glprog_t *p, const char *name, const char *vs, const char *fs,
                    const char *defines, const char **attribs, int num_attribs)
{
	unsigned v, f;

	memset (p, 0, sizeof (*p));
	Com_sprintf (p->name, sizeof (p->name), "%s", name);
	p->model_loc = -1;
	p->alpha_handle = -1;
	v = Prog_Compile (name, GLC_VERTEX_SHADER, defines, vs);
	f = v ? Prog_Compile (name, GLC_FRAGMENT_SHADER, defines, fs) : 0;
	if (!v || !f)
	{
		if (v)
			qglDeleteShader (v);
		return false;
	}
	p->id = Prog_Link (name, v, f, attribs, num_attribs);
	return p->id != 0;
}

int GLP_Uniform (glprog_t *p, const char *name)
{
	int i, loc;

	if (!p->id)
		return -1;
	for (i = 0; i < p->num_uniforms; i++)
		if (!strcmp (p->u[i].name, name))
			return p->u[i].loc < 0 ? -1 : i;
	loc = qglGetUniformLocation (p->id, name);
	if (loc < 0 || p->num_uniforms == GLP_MAX_UNIFORMS || strlen (name) >= sizeof (p->u[0].name))
		return -1;
	i = p->num_uniforms++;
	memset (&p->u[i], 0, sizeof (p->u[i]));
	p->u[i].loc = loc;
	strcpy (p->u[i].name, name);
	return i;
}

void GLP_Use (glprog_t *pr)
{
	unsigned id = pr ? pr->id : 0;

#ifdef KP_GL_CHECKS
	if (pr && !pr->glsl330)
		GLV_LegacyCheck (va ("GLP_Use (%s)", pr->name));	// a GLSL 1.20 program reads fixed-function state, so it belongs in a bracket
#endif
	GLQ_Flush ();		// queued quads are drawn before this program's draws
	cur_glprog = pr;
	if (cur_program == id)
		return;
	qglUseProgram (id);
	cur_program = id;
}

static int Set_Prepare (glprog_t *p, int h, int type, int count, const float *v, int n)
{
	// returns 1 when the call must be issued
	if (h < 0 || h >= p->num_uniforms)
		return 0;
	GLP_Use (p);
	if (n <= 16 && p->u[h].valid && p->u[h].type == type && p->u[h].count == count && !memcmp (p->u[h].cache, v, n * sizeof (float)))
	{
		glp_stats_uniform_skipped++;
		return 0;
	}
	if (n <= 16)
	{
		memcpy (p->u[h].cache, v, n * sizeof (float));
		p->u[h].type = type;
		p->u[h].count = count;
		p->u[h].valid = 1;
	}
	else
		p->u[h].valid = 0;
	glp_stats_uniform_sets++;
	return 1;
}

void GLP_Set1i (glprog_t *p, int h, int v)
{
	float f = (float) v;	// exact for |v| < 2^24, enough for sampler units and small counts

	if (Set_Prepare (p, h, UT_1I, 1, &f, 1))
		qglUniform1i (p->u[h].loc, v);
}

void GLP_Set1f (glprog_t *p, int h, float v)
{
	if (Set_Prepare (p, h, UT_1F, 1, &v, 1))
		qglUniform1f (p->u[h].loc, v);
}

void GLP_Set1fv (glprog_t *p, int h, int count, const float *v)
{
	if (Set_Prepare (p, h, UT_1FV, count, v, count))
		qglUniform1fv (p->u[h].loc, count, v);
}

void GLP_Set2fv (glprog_t *p, int h, const float *v)
{
	if (Set_Prepare (p, h, UT_2FV, 1, v, 2))
		qglUniform2fv (p->u[h].loc, 1, v);
}

void GLP_Set3fv (glprog_t *p, int h, const float *v)
{
	if (Set_Prepare (p, h, UT_3FV, 1, v, 3))
		qglUniform3fv (p->u[h].loc, 1, v);
}

void GLP_Set4fv (glprog_t *p, int h, const float *v)
{
	if (Set_Prepare (p, h, UT_4FV, 1, v, 4))
		qglUniform4fv (p->u[h].loc, 1, v);
}

void GLP_Set3fvN (glprog_t *p, int h, int count, const float *v)
{
	if (Set_Prepare (p, h, UT_3FV, count, v, count * 3))
		qglUniform3fv (p->u[h].loc, count, v);
}

void GLP_Set4fvN (glprog_t *p, int h, int count, const float *v)
{
	if (Set_Prepare (p, h, UT_4FV, count, v, count * 4))
		qglUniform4fv (p->u[h].loc, count, v);
}

void GLP_SetMatrix3x4fv (glprog_t *p, int h, int count, const float *v)
{
	if (Set_Prepare (p, h, UT_M34, count, v, count * 12))
		qglUniformMatrix3x4fv (p->u[h].loc, count, GL_FALSE, v);
}

void GLP_Free (glprog_t *p)
{
	if (!p->id)
		return;
	if (cur_program == p->id)
		GLP_Use (NULL);
	if (cur_glprog == p)
		cur_glprog = NULL;
	qglDeleteProgram (p->id);
	Prog_Unregister (p->id);
	memset (p, 0, sizeof (*p));
}

void GLP_FreeAll (void)
{
	int i;

	GLP_Use (NULL);
	for (i = 0; i < preg_count; i++)
		qglDeleteProgram (preg[i]);
	preg_count = 0;
	free (preg);
	preg = NULL;
	preg_max = 0;
	cur_glprog = NULL;
}

// back to a program id from GLP_Current () (a builder that sets its samplers restores what was bound before it)
void GLP_UseId (unsigned id)
{
	if (id == (unsigned)-1)
		id = 0;
	GLQ_Flush ();
	if (cur_program == id)
		return;
	qglUseProgram (id);
	cur_program = id;
	cur_glprog = NULL;
}

unsigned GLP_Current (void)
{
	return cur_program;
}

qboolean GLP_CurrentIs330 (void)
{
	return cur_glprog && cur_glprog->glsl330;
}

void GLP_InvalidateCache (void)
{
	cur_program = (unsigned) -1;
	cur_glprog = NULL;
}

const char *GLP_FmaDefines (void)
{
	return glcaps.shader_fma ? "#extension GL_ARB_gpu_shader5 : enable\n#define KP_FMA 1\n" : "";
}

// Compiles one stage of a GLSL 3.30 program: the source parts (a list ending in NULL) behind the version line, the
// prelude and the defines. A list of more than GLP_MAX_PARTS parts is refused.
static unsigned Prog_Compile330 (const char *name, GLenum type, const char *defines, const char *const *src)
{
	enum { HEAD_PARTS = 7 };	// the version line, the fma line, the stage's define, the preludes and the defines
	const char *parts[HEAD_PARTS + GLP_MAX_PARTS];
	qboolean core = GLC_IsCoreProfile ();
	int num_src;

	parts[0] = core ? "#version 330 core\n" : "#version 330 compatibility\n";
	parts[1] = GLP_FmaDefines ();
	parts[2] = type == GLC_VERTEX_SHADER ? "#define KP_VERTEX 1\n" : "#define KP_FRAGMENT 1\n";
	parts[3] = glsl_prelude_common;
	parts[4] = core ? glsl_prelude_core : glsl_prelude_compat;
	parts[5] = !core && type == GLC_VERTEX_SHADER ? glsl_fixed_transform : "";
	parts[6] = defines ? defines : "";
	for (num_src = 0; src[num_src]; num_src++)
	{
		if (num_src == GLP_MAX_PARTS)
		{
			ri.Con_Printf (PRINT_ALL, "GLP %s: more than %d source parts in one stage\n", name, GLP_MAX_PARTS);
			return 0;
		}
		parts[HEAD_PARTS + num_src] = src[num_src];
	}
	return Prog_CompileParts (name, type, parts, HEAD_PARTS + num_src);
}

// binds program id's uniform block called name to binding, when the program has one
static void Prog_BindBlock (unsigned id, const char *name, unsigned binding)
{
	unsigned block = qglGetUniformBlockIndex (id, name);

	if (block != GLC_INVALID_INDEX)
		qglUniformBlockBinding (id, block, binding);
}

// binds the frame block and the lights block, and sets the samplers s_tex0 .. s_tex15 to units 0 .. 15, leaving the
// bound program as it was
static void Prog_SetBindings (const glprog_t *p)
{
	unsigned previous = cur_program == (unsigned) -1 ? 0 : cur_program;
	char sampler[16];
	int i, loc;

	Prog_BindBlock (p->id, "KpFrame", GLF_FRAME_BINDING);
	Prog_BindBlock (p->id, "KpLights", GLF_LIGHTS_BINDING);
	qglUseProgram (p->id);
	for (i = 0; i < GLP_TEXTURE_UNITS; i++)
	{
		Com_sprintf (sampler, sizeof (sampler), "s_tex%d", i);
		loc = qglGetUniformLocation (p->id, sampler);
		if (loc >= 0)
			qglUniform1i (loc, i);
	}
	qglUseProgram (previous);
}

static qboolean Prog_Build330 (glprog_t *p, const char *name, const char *const *vs, const char *const *fs, const char *defines)
{
	unsigned v, f;

	memset (p, 0, sizeof (*p));
	Com_sprintf (p->name, sizeof (p->name), "%s", name);
	p->model_loc = -1;
	p->alpha_handle = -1;
	v = Prog_Compile330 (name, GLC_VERTEX_SHADER, defines, vs);
	f = v ? Prog_Compile330 (name, GLC_FRAGMENT_SHADER, defines, fs) : 0;
	if (!v || !f)
	{
		if (v)
			qglDeleteShader (v);
		return false;
	}
	p->id = Prog_Link (name, v, f, NULL, 0);
	if (!p->id)
		return false;
	p->glsl330 = true;
	p->model_loc = qglGetUniformLocation (p->id, "kp_Model");
	p->alpha_handle = GLP_Uniform (p, "kp_AlphaFunc");
	Prog_SetBindings (p);
	return true;
}

// timed (lag trace: a section and a load event, kind "program")
qboolean GLP_Build330Parts (glprog_t *p, const char *name, const char *const *vs, const char *const *fs, const char *defines)
{
	qboolean	ok;
	double		t0 = Lag_Active () ? Prof_NowMs () : 0;

	PROF_BEGIN (PROF_PROGBUILD);
	ok = Prog_Build330 (p, name, vs, fs, defines);
	PROF_END (PROF_PROGBUILD);
	if (Lag_Active ())
		Lag_Event ("program", name, Prof_NowMs () - t0);
	return ok;
}

qboolean GLP_Build330 (glprog_t *p, const char *name, const char *vs, const char *fs, const char *defines)
{
	const char *const vs_parts[2] = { vs, NULL };
	const char *const fs_parts[2] = { fs, NULL };

	return GLP_Build330Parts (p, name, vs_parts, fs_parts, defines);
}

// Uploads the model matrix to the bound GLSL 3.30 program, if it changed since that program last got it.
void GLP_CommitModel (void)
{
	glprog_t *p = cur_glprog;
	unsigned serial;

	if (!p || p->model_loc < 0)
		return;
	serial = GLM_Serial (GLM_MODEL);
	if (serial == p->model_serial)
		return;
	qglUniformMatrix4fv (p->model_loc, 1, GL_FALSE, GLM_Top (GLM_MODEL));
	p->model_serial = serial;
}

const char *GLP_CurrentName (void)
{
	if (cur_program == (unsigned) -1)
		return "unknown";
	if (!cur_program)
		return "none";
	return cur_glprog ? cur_glprog->name : "a program";
}
