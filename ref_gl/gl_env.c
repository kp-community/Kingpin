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
 * environments, fog and alpha test: one source, a variant per combination of the GLE_ flags, all built at start.
 */
#include "gl_local.h"
#include "gl_core.h"
#include "ref_shaders.h"

static glprog_t	gle_prog[GLE_VARIANTS];

_Static_assert (!(GLE_ATEST & (GLE_VARIANTS - 1)), "GLE_ATEST is outside the bits that number a program");

static void Env_Defines (int flags, char *defines, int size)
{
	Com_sprintf (defines, size, "%s%s%s",
		(flags & GLE_TEXTURE) ? "#define GLE_TEXTURE 1\n" : "",
		(flags & GLE_REPLACE) ? "#define GLE_REPLACE 1\n" : "",
		(flags & GLE_FOG) ? "#define GLE_FOG 1\n" : "");
}

void GLE_Init (void)
{
	char defines[128], name[32];
	int flags;

	for (flags = 0; flags < GLE_VARIANTS; flags++)
	{
		Env_Defines (flags, defines, sizeof (defines));
		Com_sprintf (name, sizeof (name), "base%d", flags);
		if (!GLP_Build330 (&gle_prog[flags], name, glsl_base_vert, glsl_base_frag, defines))
			ri.Sys_Error (ERR_FATAL, "The OpenGL driver could not build the renderer's program %s. "
				"The driver's message is in the console log.", name);
	}
}

void GLE_Use (int flags, float alpha_ref)
{
	glprog_t *p = &gle_prog[flags & (GLE_VARIANTS - 1)];

	GLP_Use (p);
	GLE_AlphaTest (p, (flags & GLE_ATEST) ? GL_GREATER : 0, alpha_ref);
}

void GLE_AlphaTest (glprog_t *p, GLenum func, float ref)
{
	qboolean test = func == GL_GREATER || func == GL_GEQUAL;

	if (GLC_IsCoreProfile ())
	{
		float alpha_func[4] = { 0, 0, 0, 0 };	// kp_AlphaFunc's value (the prelude lists its parts)

		if (test)
		{
			alpha_func[0] = func == GL_GREATER ? GLE_ALPHA_GREATER : GLE_ALPHA_GEQUAL;
			alpha_func[1] = ref;
		}
		GLP_Set4fv (p, p->alpha_handle, alpha_func);
		return;
	}
	if (!test)
	{
		qglDisable (GL_ALPHA_TEST);
		qglAlphaFunc (GL_GREATER, 0.666f);	// the function fixed-function code expects (GL_SetDefaultState)
		return;
	}
	qglEnable (GL_ALPHA_TEST);
	qglAlphaFunc (func, ref);
}
