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
 * gl_env.c: the base programs of the shared GL layer (gl_core.h), which stand in for the fixed-function texture
 * environments and the alpha test: one source, a variant per combination of GLE_ flags, all built at start.
 */
#include "gl_local.h"
#include "gl_core.h"

static const char gle_vs[] =
	"out vec2 v_st;\n"
	"out vec4 v_color;\n"
	"void main ()\n"
	"{\n"
	"\tgl_Position = kp_Transform ();\n"
	"\tv_st = kp_TexCoord0;\n"
	"\tv_color = clamp (kp_Color, 0.0, 1.0);\n"
	"}\n";

static const char gle_fs[] =
	"in vec2 v_st;\n"
	"in vec4 v_color;\n"
	"uniform sampler2D s_tex0;\n"
	"uniform float u_alpharef;\n"
	"void main ()\n"
	"{\n"
	"\tvec4 c = v_color;\n"
	"#ifdef GLE_TEXTURE\n"
	"#ifdef GLE_REPLACE\n"
	"\tc = texture (s_tex0, v_st);\n"
	"#else\n"
	"\tc *= texture (s_tex0, v_st);\n"
	"#endif\n"
	"#endif\n"
	"#if defined (GLE_ATEST) && defined (GLE_DISCARD)\n"
	"\tif (!(c.a > u_alpharef))\n"
	"\t\tdiscard;\n"
	"#endif\n"
	"\tkp_FragColor = c;\n"
	"}\n";

static glprog_t	gle_prog[GLE_VARIANTS];
static int		gle_alpha_ref_handle[GLE_VARIANTS];	// u_alpharef's handle; -1 in a program without discard

static void Env_Defines (int flags, char *defines, int size)
{
	Com_sprintf (defines, size, "%s%s%s%s",
		(flags & GLE_TEXTURE) ? "#define GLE_TEXTURE 1\n" : "",
		(flags & GLE_REPLACE) ? "#define GLE_REPLACE 1\n" : "",
		(flags & GLE_ATEST) ? "#define GLE_ATEST 1\n" : "",
		GLC_IsCoreProfile () ? "#define GLE_DISCARD 1\n" : "");
}

void GLE_Init (void)
{
	char defines[128], name[32];
	int flags;

	for (flags = 0; flags < GLE_VARIANTS; flags++)
	{
		Env_Defines (flags, defines, sizeof (defines));
		Com_sprintf (name, sizeof (name), "base%d", flags);
		if (!GLP_Build330 (&gle_prog[flags], name, gle_vs, gle_fs, defines))
			ri.Sys_Error (ERR_FATAL, "The OpenGL driver could not build the renderer's program %s. "
				"The driver's message is in the console log.", name);
		gle_alpha_ref_handle[flags] = GLP_Uniform (&gle_prog[flags], "u_alpharef");
	}
}

void GLE_Use (int flags, float alpha_ref)
{
	flags &= GLE_VARIANTS - 1;
	GLP_Use (&gle_prog[flags]);
	if (GLC_IsCoreProfile ())
	{
		if (flags & GLE_ATEST)
			GLP_Set1f (&gle_prog[flags], gle_alpha_ref_handle[flags], alpha_ref);
		return;
	}
	if (flags & GLE_ATEST)
	{
		qglEnable (GL_ALPHA_TEST);
		qglAlphaFunc (GL_GREATER, alpha_ref);
	}
	else
		qglDisable (GL_ALPHA_TEST);
}
