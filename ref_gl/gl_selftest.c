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
 * gl_selftest.c: development console command "gl_selftest" for the shared GL layer (gl_core.h).
 *
 * Exercises the layer once and prints PASS / FAIL per step. A GLSL 3.30 program that reads every member of the frame
 * block, kp_Model and kp_Fog is drawn over a 2 x 1 pixel corner of the framebuffer (which the next frame redraws) and
 * its two pixels are checked; so are those of one textured quad drawn through the queue with a base program. The other
 * triangles are drawn with the colour mask off. Everything else the test changes is restored, then checked against what
 * was saved: current program, array / element buffer bindings, generic attribute enables, the legacy attribute state it
 * pushed, and the error flag. Run between frames, from the console.
 */
#include "gl_local.h"
#include "gl_core.h"

static int st_fail;

static void Step (const char *name, int ok)
{
	ri.Con_Printf (PRINT_ALL, "gl_selftest: %-40s %s\n", name, ok ? "PASS" : "FAIL");
	if (!ok)
		st_fail++;
}

static int GetI (GLenum pname)
{
	GLint v = 0;

	qglGetIntegerv (pname, &v);
	return v;
}

#define NSAVE 8

static const char *st_vs =
	"attribute vec3 a_position;\n"
	"void main () { gl_Position = gl_ModelViewProjectionMatrix * vec4 (a_position, 1.0); }\n";
static const char *st_fs =
	"uniform vec4 u_color;\n"
	"void main () { gl_FragColor = u_color; }\n";

// Pixel 0: each block member and kp_Model compared with the same value sent as a plain uniform. Pixel 1: one kp_Fog result.
static const char st_block_vs[] =
	"void main ()\n"
	"{\n"
	"\tgl_Position = vec4 (kp_Position.xy, 0.0, 1.0);\n"
	"}\n";
static const char st_block_fs[] =
	"uniform mat4 t_projection, t_view, t_view_projection, t_model;\n"
	"uniform vec4 t_fog_color, t_misc, t_viewport;\n"
	"void main ()\n"
	"{\n"
	"\tif (gl_FragCoord.x < 1.0)\n"
	"\t{\n"
	"\t\tbool matrices = kp_Projection == t_projection && kp_View == t_view && kp_ViewProjection == t_view_projection;\n"
	"\t\tbool values = kp_FogColor == t_fog_color && vec4 (kp_FogDensity, kp_FogOn, kp_Time, kp_Pad0) == t_misc\n"
	"\t\t\t&& kp_Viewport == t_viewport;\n"
	"\t\tkp_FragColor = vec4 (matrices ? 1.0 : 0.0, values ? 1.0 : 0.0, kp_Model == t_model ? 1.0 : 0.0, 1.0);\n"
	"\t}\n"
	"\telse\n"
	"\t\tkp_FragColor = kp_Fog (vec4 (1.0, 0.5, 0.25, 1.0), 2.0);\n"
	"}\n";

typedef struct {
	int		viewport[4], scissor_test, depth_test, blend, cull, alpha_test, program;
	byte	color_mask[4];
	glframe_t frame;
} stblockstate_t;

static void Block_Save (stblockstate_t *s)
{
	GLboolean mask[4];

	qglGetIntegerv (GL_VIEWPORT, s->viewport);
	s->scissor_test = qglIsEnabled (GL_SCISSOR_TEST);
	s->depth_test = qglIsEnabled (GL_DEPTH_TEST);
	s->blend = qglIsEnabled (GL_BLEND);
	s->cull = qglIsEnabled (GL_CULL_FACE);
	s->alpha_test = qglIsEnabled (GL_ALPHA_TEST);
	s->program = GetI (GLC_CURRENT_PROGRAM);
	qglGetBooleanv (GL_COLOR_WRITEMASK, mask);
	memcpy (s->color_mask, mask, sizeof (s->color_mask));
	s->frame = *GLF_Frame ();
}

static void Block_SetEnable (GLenum what, int on)
{
	if (on)
		qglEnable (what);
	else
		qglDisable (what);
}

static void Block_Restore (const stblockstate_t *s)
{
	GLV_Reset ();
	qglUseProgram (s->program);
	GLP_InvalidateCache ();
	Block_SetEnable (GL_SCISSOR_TEST, s->scissor_test);
	Block_SetEnable (GL_DEPTH_TEST, s->depth_test);
	Block_SetEnable (GL_BLEND, s->blend);
	Block_SetEnable (GL_CULL_FACE, s->cull);
	Block_SetEnable (GL_ALPHA_TEST, s->alpha_test);
	qglColorMask (s->color_mask[0], s->color_mask[1], s->color_mask[2], s->color_mask[3]);
	GLF_SetFog (s->frame.fog_on != 0, s->frame.fog_color, s->frame.fog_density);
	GLF_SetTime (s->frame.time);
	GLF_SetViewport (s->viewport[0], s->viewport[1], s->viewport[2], s->viewport[3]);
}

// Sends the CPU's copies of the block's values and the model matrix as plain uniforms, then draws one triangle that covers
// the viewport.
static void Block_Draw (glprog_t *prog, const glbuf_t *vbo)
{
	static const glvattr_t attrs[1] = { { GLA_POSITION, 3, GL_FLOAT, 0, 0 } };
	static const glvformat_t fmt = { attrs, 1, 12 };
	const glframe_t *f = GLF_Frame ();
	float misc[4] = { f->fog_density, f->fog_on, f->time, f->pad0 };

	GLP_Use (prog);
	qglUniformMatrix4fv (qglGetUniformLocation (prog->id, "t_projection"), 1, GL_FALSE, f->projection);
	qglUniformMatrix4fv (qglGetUniformLocation (prog->id, "t_view"), 1, GL_FALSE, f->view);
	qglUniformMatrix4fv (qglGetUniformLocation (prog->id, "t_view_projection"), 1, GL_FALSE, f->view_projection);
	qglUniformMatrix4fv (qglGetUniformLocation (prog->id, "t_model"), 1, GL_FALSE, GLM_Top (GLM_MODEL));
	GLP_Set4fv (prog, GLP_Uniform (prog, "t_fog_color"), f->fog_color);
	GLP_Set4fv (prog, GLP_Uniform (prog, "t_misc"), misc);
	GLP_Set4fv (prog, GLP_Uniform (prog, "t_viewport"), f->viewport);
	GLV_SetStream (&fmt, vbo, 0);
	GLV_Draw (GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, NULL, 0);
}

static int Block_Near (int got, float want)
{
	return fabs (got - want * 255.0f) <= 2.0f;
}

// Draws with a GLSL 3.30 program and checks two pixels: the block's members and kp_Model arrive as set (the model is moved
// off the identity, so a missed upload shows), and kp_Fog gives GL_EXP fog.
static void SelfTest_FrameBlock (void)
{
	static const float tri[9] = { -1, -1, 0, 3, -1, 0, -1, 3, 0 };
	static const float fog_color[3] = { 0.2f, 0.4f, 0.6f };
	float projection[16], view[16], fog_factor, want[3];
	glprog_t prog;
	glbuf_t vbo;
	stblockstate_t saved;
	byte px[8];
	int i, built;

	for (i = 0; i < 16; i++)
	{
		projection[i] = 0.5f + 0.25f * i;
		view[i] = 2.0f - 0.125f * i;
	}
	Block_Save (&saved);
	while (qglGetError () != GL_NO_ERROR)
		;
	built = GLP_BuildCore (&prog, "selftest330", st_block_vs, st_block_fs, "");
	Step ("GLP_BuildCore (GLSL 3.30, block and kp_Fog)", built);
	if (!built)
		return;
	GLB_CreateStatic (&vbo, GLC_ARRAY_BUFFER, tri, sizeof (tri));
	GLM_Push (GLM_PROJECTION);
	GLM_Push (GLM_VIEW);
	GLM_Load (GLM_PROJECTION, projection);
	GLM_Load (GLM_VIEW, view);
	GLM_Translate (GLM_MODEL, 1, 2, 3);
	GLF_SetFog (true, fog_color, 0.3f);
	GLF_SetTime (12.5f);
	GLF_SetViewport (0, 0, 2, 1);
	qglDisable (GL_SCISSOR_TEST);
	qglDisable (GL_DEPTH_TEST);
	qglDisable (GL_BLEND);
	qglDisable (GL_CULL_FACE);
	qglDisable (GL_ALPHA_TEST);
	qglColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	Block_Draw (&prog, &vbo);
	memset (px, 0, sizeof (px));
	qglReadPixels (0, 0, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
	fog_factor = expf (-0.3f * 2.0f);
	want[0] = fog_color[0] + (1.0f - fog_color[0]) * fog_factor;
	want[1] = fog_color[1] + (0.5f - fog_color[1]) * fog_factor;
	want[2] = fog_color[2] + (0.25f - fog_color[2]) * fog_factor;
	Step ("block: projection, view, projection * view", px[0] == 255);
	Step ("block: fog, time, padding, viewport", px[1] == 255);
	Step ("kp_Model uploaded at the draw", px[2] == 255);
	Step ("kp_Fog (GL_EXP)", Block_Near (px[4], want[0]) && Block_Near (px[5], want[1]) && Block_Near (px[6], want[2]));
	GLM_Translate (GLM_MODEL, 4, 5, 6);
	Block_Draw (&prog, &vbo);
	memset (px, 0, sizeof (px));
	qglReadPixels (0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
	Step ("kp_Model uploaded again after it moved", px[2] == 255);
	GLB_Free (&vbo);
	GLP_Free (&prog);
	GLM_Pop (GLM_VIEW);
	GLM_Pop (GLM_PROJECTION);
	Step ("no GL error", qglGetError () == GL_NO_ERROR);
	Block_Restore (&saved);
}

// one quad over the whole viewport: texture coordinates 0..1 across it, colour (1, 0.5, 1, 1)
static void Quad_Write (glqvert_t *v)
{
	static const float corner[4][4] = { { -1, -1, 0, 0 }, { 1, -1, 1, 0 }, { 1, 1, 1, 1 }, { -1, 1, 0, 1 } };	// x, y, s, t
	int i;

	for (i = 0; i < 4; i++)
	{
		VectorSet (v[i].xyz, corner[i][0], corner[i][1], 0);
		v[i].st[0] = corner[i][2];
		v[i].st[1] = corner[i][3];
		v[i].rgba[0] = v[i].rgba[2] = v[i].rgba[3] = 1;
		v[i].rgba[1] = 0.5f;
	}
}

// Draws one quad through the queue with the textured base program over the 2 x 1 corner. Each pixel must show its texel
// of a 2 x 1 texture times the vertex colour, so texture coordinates, colours and GLE_Use all reach the draw.
static void SelfTest_Quad (void)
{
	static const byte texels[8] = { 255, 255, 0, 255, 0, 255, 255, 255 };
	static const float identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	glqstate_t st;
	glqvert_t *v;
	stblockstate_t saved;
	GLuint tex = 0;
	byte px[8];

	Block_Save (&saved);
	qglGenTextures (1, &tex);
	GL_SelectTexture (GL_TEXTURE0_SGIS);
	GL_Bind (tex);
	qglTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA, 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	GLM_Push (GLM_PROJECTION);
	GLM_Push (GLM_VIEW);
	GLM_Load (GLM_PROJECTION, identity);
	GLM_Load (GLM_VIEW, identity);
	GLF_SetViewport (0, 0, 2, 1);
	qglDisable (GL_SCISSOR_TEST);
	qglDisable (GL_CULL_FACE);
	qglColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	memset (&st, 0, sizeof (st));
	st.texnum = tex;
	st.env = GLE_TEXTURE;
	st.blend_src = GL_ONE;
	st.blend_dst = GL_ZERO;
	st.depth_write = 1;
	v = GLQ_Quads (&st, 1);
	if (v)
		Quad_Write (v);
	GLQ_Flush ();
	memset (px, 0, sizeof (px));
	qglReadPixels (0, 0, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
	Step ("GLQ_Quads, base program: texel * colour", v && Block_Near (px[0], 1) && Block_Near (px[1], 0.5f)
		&& Block_Near (px[2], 0) && Block_Near (px[4], 0) && Block_Near (px[5], 0.5f) && Block_Near (px[6], 1));
	GLM_Pop (GLM_VIEW);
	GLM_Pop (GLM_PROJECTION);
	qglDeleteTextures (1, &tex);
	if (gl_state.currenttextures[0] == (int) tex)
		gl_state.currenttextures[0] = -1;	// GL_Bind's cache must not keep a deleted name
	Block_Restore (&saved);
}

// The GLSL 1.20 program, the buffers and the vertex layer on vertex array 0, inside a legacy bracket; the triangles are
// drawn with the colour mask off, and the state is checked against what was saved.
static void SelfTest_Legacy (void)
{
	static const glvattr_t attrs[1] = { { GLA_POSITION, 3, GL_FLOAT, 0, 0 } };
	static const glvformat_t fmt = { attrs, 1, 12 };
	static const float tri[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
	static const unsigned short idx[3] = { 0, 1, 2 };
	static const float color[4] = { 1, 0, 0, 1 };
	glprog_t prog;
	glbuf_t vbo, ibo, stream;
	float back[9];
	unsigned short iback[3];
	int saved_prog, saved_arr, saved_elem, saved_en[NSAVE], i, h, off, ok;
	int before_buffers, before_sets;
	void *p;

	GLV_LegacyBegin ("SelfTest_Legacy");
	while (qglGetError () != GL_NO_ERROR)
		;
	saved_prog = GetI (GLC_CURRENT_PROGRAM);
	saved_arr = GetI (GLC_ARRAY_BUFFER_BINDING);
	saved_elem = GetI (GLC_ELEMENT_ARRAY_BUFFER_BINDING);
	for (i = 0; i < NSAVE; i++)
	{
		GLint e = 0;

		qglGetVertexAttribiv (i, GLC_VERTEX_ATTRIB_ARRAY_ENABLED, &e);
		saved_en[i] = e;
	}
	qglPushAttrib (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT | GL_CURRENT_BIT);
	before_buffers = glb_stats.buffers;
	before_sets = glp_stats_uniform_sets;

	/* program */
	ok = GLP_Build (&prog, "selftest", st_vs, st_fs, "#define SELFTEST 1\n", glp_attrib_names, 1);
	Step ("GLP_Build (GLSL 1.20)", ok);
	if (ok)
	{
		h = GLP_Uniform (&prog, "u_color");
		Step ("GLP_Uniform u_color", h >= 0);
		Step ("GLP_Uniform missing name returns -1", GLP_Uniform (&prog, "u_nothing") == -1);
		GLP_Set4fv (&prog, h, color);
		GLP_Set4fv (&prog, h, color);
		Step ("uniform cache skips an unchanged set", glp_stats_uniform_sets == before_sets + 1);
	}
	else
		h = -1;

	/* static buffers: create, read back */
	GLB_CreateStatic (&vbo, GLC_ARRAY_BUFFER, tri, sizeof (tri));
	GLB_CreateStatic (&ibo, GLC_ELEMENT_ARRAY_BUFFER, idx, sizeof (idx));
	memset (back, 0, sizeof (back));
	GLV_BindBuffer (GLC_ARRAY_BUFFER, vbo.id);
	qglGetBufferSubData (GLC_ARRAY_BUFFER, 0, sizeof (back), back);
	Step ("static vertex buffer create + readback", vbo.id && !memcmp (back, tri, sizeof (tri)));
	memset (iback, 0, sizeof (iback));
	GLV_BindBuffer (GLC_ELEMENT_ARRAY_BUFFER, ibo.id);
	qglGetBufferSubData (GLC_ELEMENT_ARRAY_BUFFER, 0, sizeof (iback), iback);
	Step ("static index buffer create + readback", ibo.id && !memcmp (iback, idx, sizeof (idx)));

	/* stream buffer: alloc, fill, commit, read back, wrap */
	GLB_CreateStream (&stream, GLC_ARRAY_BUFFER, 128);
	p = GLB_StreamAlloc (&stream, sizeof (tri), 16, &off);
	Step ("stream alloc", p != NULL && off == 0);
	if (p)
	{
		memcpy (p, tri, sizeof (tri));
		GLB_StreamCommit (&stream);
		memset (back, 0, sizeof (back));
		GLV_BindBuffer (GLC_ARRAY_BUFFER, stream.id);
		qglGetBufferSubData (GLC_ARRAY_BUFFER, off, sizeof (back), back);
		Step ("stream commit + readback", !memcmp (back, tri, sizeof (tri)));
		p = GLB_StreamAlloc (&stream, sizeof (tri), 16, &off);
		Step ("stream second alloc is aligned", p && off == 48);
		p = GLB_StreamAlloc (&stream, sizeof (tri), 16, &off);
		Step ("stream wraps (orphan) when full", p && off == 0 && glb_stats.orphans >= 1);
		Step ("stream oversize alloc refused", GLB_StreamAlloc (&stream, 256, 1, &off) == NULL);
	}

	/* vertex format + program + draw with the colour mask off */
	if (ok)
	{
		GLenum pending = qglGetError ();

		if (pending != GL_NO_ERROR)
			ri.Con_Printf (PRINT_ALL, "gl_selftest: GL error 0x%x pending before the draws (from the buffer steps)\n", pending);
		qglColorMask (GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
		qglDepthMask (GL_FALSE);
		GLP_Use (&prog);
		GLV_SetStream (&fmt, &vbo, 0);
		GLV_Draw (GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, &ibo, 0);
		{
			GLint en = 0;

			GLenum err;

			qglGetVertexAttribiv (GLA_POSITION, GLC_VERTEX_ATTRIB_ARRAY_ENABLED, &en);
			err = qglGetError ();
			if (err != GL_NO_ERROR || en != 1)
				ri.Con_Printf (PRINT_ALL, "gl_selftest: indexed draw: glGetError 0x%x, position array enabled %i\n", err, en);
			Step ("GLV_SetStream + GLV_Draw (indexed)", err == GL_NO_ERROR && en == 1);
		}
		GLV_SetStream (&fmt, &stream, 0);
		GLV_Draw (GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, NULL, 0);
		Step ("GLV_Draw (arrays, stream buffer)", qglGetError () == GL_NO_ERROR);
	}

	/* update, free */
	GLV_Reset ();
	Step ("GLV_Reset: no program, no buffers, no arrays",
		GetI (GLC_CURRENT_PROGRAM) == 0 && GetI (GLC_ARRAY_BUFFER_BINDING) == 0 && GetI (GLC_ELEMENT_ARRAY_BUFFER_BINDING) == 0);
	GLB_Free (&stream);
	GLB_Free (&ibo);
	GLB_Free (&vbo);
	if (ok)
		GLP_Free (&prog);
	Step ("buffers freed, counters back", glb_stats.buffers == before_buffers);

	/* restore and verify */
	qglPopAttrib ();
	GLV_Invalidate ();
	qglUseProgram (saved_prog);
	qglBindBuffer (GLC_ARRAY_BUFFER, saved_arr);
	qglBindBuffer (GLC_ELEMENT_ARRAY_BUFFER, saved_elem);
	for (i = 0; i < NSAVE; i++)
	{
		if (saved_en[i])
			qglEnableVertexAttribArray (i);
		else
			qglDisableVertexAttribArray (i);
	}
	ok = GetI (GLC_CURRENT_PROGRAM) == saved_prog && GetI (GLC_ARRAY_BUFFER_BINDING) == saved_arr
		&& GetI (GLC_ELEMENT_ARRAY_BUFFER_BINDING) == saved_elem;
	for (i = 0; i < NSAVE; i++)
	{
		GLint e = 0;

		qglGetVertexAttribiv (i, GLC_VERTEX_ATTRIB_ARRAY_ENABLED, &e);
		if (e != saved_en[i])
			ok = 0;
	}
	Step ("GL state restored", ok);
	Step ("no GL error", qglGetError () == GL_NO_ERROR);
	GLV_LegacyEnd ();
}


static void GL_SelfTest_f (void)
{
	st_fail = 0;
	ri.Con_Printf (PRINT_ALL, "gl_selftest: %s\n", GLC_RequirementText ());
	if (!glc_ok_for_gpu_path ())
	{
		Step ("GPU path available (GL 3.3, GLSL 3.30)", 0);
		return;
	}
	Step ("GPU path available (GL 3.3, GLSL 3.30)", 1);
	SelfTest_FrameBlock ();
	SelfTest_Quad ();
	if (GLC_CoreProfile ())
		ri.Con_Printf (PRINT_ALL, "gl_selftest: the GLSL 1.20 steps are skipped in a core profile context\n");
	else
		SelfTest_Legacy ();
	ri.Con_Printf (PRINT_ALL, "gl_selftest: %s (%d failed)\n", st_fail ? "FAILED" : "all passed", st_fail);
}

void GLC_SelfTest_Register (void)
{
	ri.Cmd_AddCommand ("gl_selftest", GL_SelfTest_f);
}

void GLC_SelfTest_Unregister (void)
{
	ri.Cmd_RemoveCommand ("gl_selftest");
}
