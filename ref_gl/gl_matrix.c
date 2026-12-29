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
 * gl_matrix.c: the matrices of the shared GL layer (gl_core.h).
 *
 * GL's matrix stacks are copied on the CPU instead of read back with glGet* (a glGet* makes a threaded driver finish
 * the work it has queued: the lag trace found 68-100 ms stalls inside glGetFloatv (GL_MODELVIEW_MATRIX) in R_SetupGL).
 * The qgl matrix entry points are wrapped once after QGL_Init: every call still goes to GL, and the copy follows it.
 * The arithmetic is gl_matcore.c's.
 *
 * The GLM_ calls make the same qgl calls the code made before them. The copy is of GL's modelview, not of a view and a
 * model kept apart: GLM_Top (GLM_VIEW) is the modelview and GLM_Top (GLM_MODEL) the identity.
 */
#include "gl_local.h"
#include "gl_core.h"

static float	glm_stack[3][GLM_DEPTH][16];	// modelview, projection, texture
static int		glm_sp[3];
static int		glm_mode;					// 0 modelview, 1 projection, 2 texture

static const float	glm_identity[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };

static void (APIENTRY *o_MatrixMode) (GLenum);
static void (APIENTRY *o_LoadIdentity) (void);
static void (APIENTRY *o_LoadMatrixf) (const GLfloat *);
static void (APIENTRY *o_LoadMatrixd) (const GLdouble *);
static void (APIENTRY *o_MultMatrixf) (const GLfloat *);
static void (APIENTRY *o_MultMatrixd) (const GLdouble *);
static void (APIENTRY *o_PushMatrix) (void);
static void (APIENTRY *o_PopMatrix) (void);
static void (APIENTRY *o_Translatef) (GLfloat, GLfloat, GLfloat);
static void (APIENTRY *o_Translated) (GLdouble, GLdouble, GLdouble);
static void (APIENTRY *o_Rotatef) (GLfloat, GLfloat, GLfloat, GLfloat);
static void (APIENTRY *o_Rotated) (GLdouble, GLdouble, GLdouble, GLdouble);
static void (APIENTRY *o_Scalef) (GLfloat, GLfloat, GLfloat);
static void (APIENTRY *o_Scaled) (GLdouble, GLdouble, GLdouble);
static void (APIENTRY *o_Frustum) (GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
static void (APIENTRY *o_Ortho) (GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);

static float *Cur (void)
{
	return glm_stack[glm_mode][glm_sp[glm_mode]];
}

static void Ident (float *m)
{
	memcpy (m, glm_identity, sizeof (glm_identity));
}

static void APIENTRY w_MatrixMode (GLenum m)
{
	glm_mode = m == GL_PROJECTION ? 1 : m == GL_TEXTURE ? 2 : 0;
	o_MatrixMode (m);
}

static void APIENTRY w_LoadIdentity (void)
{
	Ident (Cur ());
	o_LoadIdentity ();
}

static void APIENTRY w_LoadMatrixf (const GLfloat *a)
{
	memcpy (Cur (), a, 16 * sizeof (float));
	o_LoadMatrixf (a);
}

static void APIENTRY w_LoadMatrixd (const GLdouble *a)
{
	int		i;

	for (i = 0; i < 16; i++)
		Cur ()[i] = (float)a[i];
	o_LoadMatrixd (a);
}

static void APIENTRY w_MultMatrixf (const GLfloat *a)
{
	double	b[16];
	int		i;

	for (i = 0; i < 16; i++)
		b[i] = a[i];
	GLM_Mul (Cur (), b);
	o_MultMatrixf (a);
}

static void APIENTRY w_MultMatrixd (const GLdouble *a)
{
	GLM_Mul (Cur (), a);
	o_MultMatrixd (a);
}

static void APIENTRY w_PushMatrix (void)
{
	if (glm_sp[glm_mode] < GLM_DEPTH - 1)
	{
		memcpy (glm_stack[glm_mode][glm_sp[glm_mode] + 1], Cur (), 16 * sizeof (float));
		glm_sp[glm_mode]++;
	}
	o_PushMatrix ();
}

static void APIENTRY w_PopMatrix (void)
{
	if (glm_sp[glm_mode] > 0)
		glm_sp[glm_mode]--;
	o_PopMatrix ();
}

static void APIENTRY w_Translatef (GLfloat x, GLfloat y, GLfloat z)		{ GLM_TranslateM (Cur (), x, y, z); o_Translatef (x, y, z); }
static void APIENTRY w_Translated (GLdouble x, GLdouble y, GLdouble z)	{ GLM_TranslateM (Cur (), x, y, z); o_Translated (x, y, z); }
static void APIENTRY w_Rotatef (GLfloat a, GLfloat x, GLfloat y, GLfloat z)		{ GLM_RotateM (Cur (), a, x, y, z); o_Rotatef (a, x, y, z); }
static void APIENTRY w_Rotated (GLdouble a, GLdouble x, GLdouble y, GLdouble z)	{ GLM_RotateM (Cur (), a, x, y, z); o_Rotated (a, x, y, z); }
static void APIENTRY w_Scalef (GLfloat x, GLfloat y, GLfloat z)			{ GLM_ScaleM (Cur (), x, y, z); o_Scalef (x, y, z); }
static void APIENTRY w_Scaled (GLdouble x, GLdouble y, GLdouble z)		{ GLM_ScaleM (Cur (), x, y, z); o_Scaled (x, y, z); }

static void APIENTRY w_Frustum (GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
	double	m[16];

	GLM_FrustumMatrix (m, l, r, b, t, n, f);
	GLM_Mul (Cur (), m);
	o_Frustum (l, r, b, t, n, f);
}

static void APIENTRY w_Ortho (GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
	double	m[16];

	GLM_OrthoMatrix (m, l, r, b, t, n, f);
	GLM_Mul (Cur (), m);
	o_Ortho (l, r, b, t, n, f);
}

#define WRAP(name)	do { if (qgl##name && qgl##name != w_##name) { o_##name = qgl##name; qgl##name = w_##name; } } while (0)

void GLM_Install (void)
{
	WRAP (MatrixMode); WRAP (LoadIdentity); WRAP (LoadMatrixf); WRAP (LoadMatrixd); WRAP (MultMatrixf); WRAP (MultMatrixd);
	WRAP (PushMatrix); WRAP (PopMatrix); WRAP (Translatef); WRAP (Translated); WRAP (Rotatef); WRAP (Rotated);
	WRAP (Scalef); WRAP (Scaled); WRAP (Frustum); WRAP (Ortho);
}

// a new context: GL's initial matrices
void GLM_Reset (void)
{
	int		k;

	for (k = 0; k < 3; k++)
	{
		glm_sp[k] = 0;
		Ident (glm_stack[k][0]);
	}
	glm_mode = 0;
}

// GL's matrix mode for stack s, selected only when it is not already
static void SelectMode (glmstack_t s)
{
	int		mode = s == GLM_PROJECTION ? 1 : 0;

	if (glm_mode != mode)
		qglMatrixMode (mode ? GL_PROJECTION : GL_MODELVIEW);
}

void GLM_Load (glmstack_t s, const float *m)
{
	SelectMode (s);
	qglLoadMatrixf (m);
}

void GLM_Identity (glmstack_t s)
{
	SelectMode (s);
	qglLoadIdentity ();
}

void GLM_Push (glmstack_t s)
{
	SelectMode (s);
	qglPushMatrix ();
}

void GLM_Pop (glmstack_t s)
{
	SelectMode (s);
	qglPopMatrix ();
}

void GLM_Translate (glmstack_t s, float x, float y, float z)
{
	SelectMode (s);
	qglTranslatef (x, y, z);
}

void GLM_Rotate (glmstack_t s, float degrees, float x, float y, float z)
{
	SelectMode (s);
	qglRotatef (degrees, x, y, z);
}

void GLM_Scale (glmstack_t s, float x, float y, float z)
{
	SelectMode (s);
	qglScalef (x, y, z);
}

// the product is loaded, so GL and the copy hold the same floats (glFrustum's matrix differed in the last bits between runs)
void GLM_MulTop (glmstack_t s, const double *b)
{
	float	m[16];

	SelectMode (s);
	memcpy (m, Cur (), sizeof (m));
	GLM_Mul (m, b);
	qglLoadMatrixf (m);
}

void GLM_Ortho (float left, float right, float bottom, float top, float znear, float zfar)
{
	SelectMode (GLM_PROJECTION);
	qglOrtho (left, right, bottom, top, znear, zfar);
}

const float *GLM_Top (glmstack_t s)
{
	if (s == GLM_MODEL)
		return glm_identity;
	return s == GLM_PROJECTION ? glm_stack[1][glm_sp[1]] : glm_stack[0][glm_sp[0]];
}

const float *GLM_ModelView (void)
{
	return glm_stack[0][glm_sp[0]];
}

unsigned GLM_Serial (glmstack_t s)
{
	return 1;
}
