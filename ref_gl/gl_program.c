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
#include "gl_prof.h"

const char *glp_attrib_names[GLA_COUNT] = {
	"a_position", "a_position_old", "a_normal", "a_normal_old", "a_texcoord0", "a_texcoord1",
	"a_color", "a_joints", "a_weights", "a_misc", "a_position_3", "a_normal_3", "a_tangent", "a_tangent_old", "a_tangent_3"
};

int glp_stats_uniform_sets, glp_stats_uniform_skipped;

enum { UT_1I = 1, UT_1F, UT_1FV, UT_3FV, UT_4FV, UT_M34 };

static unsigned *preg;
static int       preg_count, preg_max;
static unsigned  cur_program = (unsigned) -1;	// -1: unknown
static glprog_t *cur_glprog;					// the glprog_t behind cur_program; NULL when that was bound by id or is unknown

/* fog from the fixed-function state, so a program honours the same glFog calls as the legacy path. GL_EXP, evaluated per fragment from
 * the eye-space distance (what the fixed-function pipeline does; interpolating the factor per vertex would differ across long polygons).
 * u_fogon (0 / 1) stands for glEnable (GL_FOG): the client sets it from glIsEnabled. */
const char glp_snip_fog_vs[] =
	"varying float v_fogz;\n"
	"void fog_vertex (vec4 eye)\n"
	"{\n"
	"\tv_fogz = abs (eye.z);\n"
	"}\n";
const char glp_snip_fog_fs[] =
	"varying float v_fogz;\n"
	"uniform float u_fogon;\n"
	"vec4 fog_apply (vec4 c)\n"
	"{\n"
	"\tfloat f = clamp (exp (-gl_Fog.density * v_fogz), 0.0, 1.0);\n"
	"\treturn vec4 (mix (c.rgb, mix (gl_Fog.color.rgb, c.rgb, f), u_fogon), c.a);\n"
	"}\n";

_Static_assert (GLA_POSITION == 0 && GLA_TEXCOORD0 == 4 && GLA_TEXCOORD1 == 5 && GLA_COLOR == 6,
	"the prelude's attribute locations are the layer's attribute numbers");

/*
 * Text put in front of every GLSL 3.30 program. The common part is the same in both profiles: the frame block, kp_Model,
 * the vertex inputs and the fragment's fog. The vertex transforms differ: a compatibility context uses the driver's own
 * matrices, so a converted draw lands on the same pixels as the fixed-function draws beside it.
 */
static const char glp_prelude_common[] =
	"layout(std140) uniform KpFrame {\n"
	"\tmat4 kp_Projection;\n\tmat4 kp_View;\n\tmat4 kp_ViewProjection;\n"
	"\tvec4 kp_FogColor;\n\tfloat kp_FogDensity;\n\tfloat kp_FogOn;\n\tfloat kp_Time;\n\tfloat kp_Pad0;\n"
	"\tvec4 kp_Viewport;\n};\n"
	"uniform mat4 kp_Model;\n"
	"#ifdef KP_VERTEX\n"
	"invariant gl_Position;\n"
	"layout(location = 4) in vec2 kp_TexCoord0;\n"
	"layout(location = 5) in vec2 kp_TexCoord1;\n"
	"layout(location = 6) in vec4 kp_Color;\n"
	"#endif\n"
	"#ifdef KP_FRAGMENT\n"
	"layout(location = 0) out vec4 kp_FragColor;\n"
	"vec4 kp_Fog (vec4 c, float fogdepth)\n"
	"{\n"
	"\tfloat f = clamp (exp (-kp_FogDensity * fogdepth), 0.0, 1.0);\n"
	"\treturn vec4 (mix (c.rgb, mix (kp_FogColor.rgb, c.rgb, f), kp_FogOn), c.a);\n"
	"}\n"
	"#endif\n";

static const char glp_prelude_compat[] =
	"#ifdef KP_VERTEX\n"
	"#define kp_Position (gl_Vertex.xyz)\n"
	"vec4 kp_Transform () { return ftransform (); }\n"
	"vec4 kp_TransformPoint (vec3 p) { return gl_ModelViewProjectionMatrix * vec4 (p, 1.0); }\n"
	"float kp_FogDepth (vec3 p) { return abs ((gl_ModelViewMatrix * vec4 (p, 1.0)).z); }\n"
	"#endif\n";

static const char glp_prelude_core[] =
	"#ifdef KP_VERTEX\n"
	"layout(location = 0) in vec3 kp_Position;\n"
	"vec4 kp_Transform () { return kp_ViewProjection * (kp_Model * vec4 (kp_Position, 1.0)); }\n"
	"vec4 kp_TransformPoint (vec3 p) { return kp_ViewProjection * (kp_Model * vec4 (p, 1.0)); }\n"
	"float kp_FogDepth (vec3 p) { return abs ((kp_View * (kp_Model * vec4 (p, 1.0))).z); }\n"
	"#endif\n";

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
	if (!glcaps.gpu_ok)
	{
		ri.Con_Printf (PRINT_ALL, "GLP %s: not built (%s)\n", name, GLC_RequirementText ());
		return false;
	}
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

	if (pr && !pr->glsl330 && !GLV_LegacyDepth ())	// a GLSL 1.20 program reads the driver's matrices and fog: old code
	{
		char entry[48];

		Com_sprintf (entry, sizeof (entry), "GLP_Use (%s)", pr->name);
		GLV_LegacyCheck (entry);
	}
	if (cur_program != id)
		GLQ_Flush ();		// queued quads are drawn before anything drawn with this program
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

	if (glcaps.entry_points)
	{
		GLP_Use (NULL);
		for (i = 0; i < preg_count; i++)
			qglDeleteProgram (preg[i]);
	}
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
	if (cur_program == id)
		return;
	GLQ_Flush ();
	qglUseProgram (id);
	cur_program = id;
	cur_glprog = NULL;
}

unsigned GLP_Current (void)
{
	return cur_program;
}

void GLP_InvalidateCache (void)
{
	cur_program = (unsigned) -1;
	cur_glprog = NULL;
}

// Compiles one stage: the version line, the prelude for the context's profile, the defines, then the source.
static unsigned Prog_Compile330 (const char *name, GLenum type, const char *defines, const char *src)
{
	const char *parts[6];
	qboolean core = GLC_CoreProfile ();

	parts[0] = core ? "#version 330 core\n" : "#version 330 compatibility\n";
	parts[1] = type == GLC_VERTEX_SHADER ? "#define KP_VERTEX 1\n" : "#define KP_FRAGMENT 1\n";
	parts[2] = glp_prelude_common;
	parts[3] = core ? glp_prelude_core : glp_prelude_compat;
	parts[4] = defines ? defines : "";
	parts[5] = src;
	return Prog_CompileParts (name, type, parts, 6);
}

// binds the frame block and sets the samplers s_tex0 .. s_tex7 to units 0 .. 7, leaving the bound program as it was
static void Prog_SetBindings (const glprog_t *p)
{
	unsigned block = qglGetUniformBlockIndex (p->id, "KpFrame");
	unsigned previous = cur_program == (unsigned) -1 ? 0 : cur_program;
	char sampler[16];
	int i, loc;

	if (block != GLC_INVALID_INDEX)
		qglUniformBlockBinding (p->id, block, GLF_FRAME_BINDING);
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

static qboolean GLP_BuildCore_ (glprog_t *p, const char *name, const char *vs, const char *fs, const char *defines)
{
	unsigned v, f;

	memset (p, 0, sizeof (*p));
	Com_sprintf (p->name, sizeof (p->name), "%s", name);
	p->model_loc = -1;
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
	Prog_SetBindings (p);
	return true;
}

// timed (lag trace: a section and a load event, kind "program")
qboolean GLP_BuildCore (glprog_t *p, const char *name, const char *vs, const char *fs, const char *defines)
{
	qboolean	ok;
	double		t0 = Lag_Active () ? Prof_NowMs () : 0;

	PROF_BEGIN (PROF_PROGBUILD);
	ok = GLP_BuildCore_ (p, name, vs, fs, defines);
	PROF_END (PROF_PROGBUILD);
	if (Lag_Active ())
		Lag_Event ("program", name, Prof_NowMs () - t0);
	return ok;
}

// Uploads the model matrix to the bound GLSL 3.30 program, if it changed since that program last got it.
void GLP_CommitModel (void)
{
	glprog_t *p = cur_glprog;
	unsigned serial;

	if (!p || p->id != cur_program || p->model_loc < 0)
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
	return cur_glprog && cur_glprog->id == cur_program ? cur_glprog->name : "a program";
}
