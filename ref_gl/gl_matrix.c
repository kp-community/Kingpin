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
 * The projection, view and model matrices are kept on the CPU, equal to GL's, instead of read back with glGet*: a glGet*
 * makes a threaded driver finish the work it has queued, which stalls the frame. GL's modelview is the view times the
 * model. The arithmetic and the stacks are gl_matcore.c's.
 *
 * A GLM_ call that changes a matrix updates the stacks, then loads GL's matrix from them through the driver's entry
 * point, so both hold the same floats. GLM_Ortho, the GLM_Fixed calls, pushes and pops make the matching GL call
 * instead, so GL holds the driver's own product. A core context has no GL matrices: there only the stacks change.
 *
 * The qgl matrix entry points are wrapped once after QGL_Init, so fixed-function code's calls update the stacks too and
 * still go to GL. Those calls belong inside a legacy bracket; KP_GL_CHECKS builds report one that is not
 * (GLV_LegacyCheck).
 *
 * Every call that changes a matrix draws the queued quads first, so they are drawn with the matrices they were queued
 * under.
 */
#include "gl_local.h"
#include "gl_core.h"

enum { MODE_MODELVIEW, MODE_PROJECTION, MODE_OTHER };

static glmstate_t	glm;
static int			glm_mode;			// GL's current matrix mode, as a MODE_ value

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


// The stack a wrapped multiply, push or pop acts on in GL's current matrix mode: the projection or the model. -1 when
// the mode has no stack (the texture matrix).
static int ModeTarget (void)
{
	return glm_mode == MODE_PROJECTION ? GLM_PROJECTION : glm_mode == MODE_MODELVIEW ? GLM_MODEL : -1;
}

// The stack a wrapped load sets: the projection or the view. -1 when the mode has no stack.
static int LoadTarget (void)
{
	return glm_mode == MODE_PROJECTION ? GLM_PROJECTION : glm_mode == MODE_MODELVIEW ? GLM_VIEW : -1;
}

// what every wrapped matrix call does first: the check for a call outside a bracket, then the queued quads drawn
static void LegacyCall (const char *entry)
{
	GLV_LegacyCheck (entry);
	GLQ_Flush ();
}

static void APIENTRY w_MatrixMode (GLenum m)
{
	LegacyCall ("glMatrixMode");
	glm_mode = m == GL_PROJECTION ? MODE_PROJECTION : m == GL_MODELVIEW ? MODE_MODELVIEW : MODE_OTHER;
	o_MatrixMode (m);
}

static void APIENTRY w_LoadIdentity (void)
{
	LegacyCall ("glLoadIdentity");
	if (LoadTarget () >= 0)
		GLMC_Identity (&glm, LoadTarget ());
	o_LoadIdentity ();
}

static void APIENTRY w_LoadMatrixf (const GLfloat *a)
{
	LegacyCall ("glLoadMatrixf");
	if (LoadTarget () >= 0)
		GLMC_Load (&glm, LoadTarget (), a);
	o_LoadMatrixf (a);
}

static void APIENTRY w_LoadMatrixd (const GLdouble *a)
{
	float	m[16];
	int		i;

	LegacyCall ("glLoadMatrixd");
	for (i = 0; i < 16; i++)
		m[i] = (float)a[i];
	if (LoadTarget () >= 0)
		GLMC_Load (&glm, LoadTarget (), m);
	o_LoadMatrixd (a);
}

static void APIENTRY w_MultMatrixf (const GLfloat *a)
{
	double	b[16];
	int		i;

	LegacyCall ("glMultMatrixf");
	for (i = 0; i < 16; i++)
		b[i] = a[i];
	if (ModeTarget () >= 0)
		GLMC_Mul (&glm, ModeTarget (), b);
	o_MultMatrixf (a);
}

static void APIENTRY w_MultMatrixd (const GLdouble *a)
{
	LegacyCall ("glMultMatrixd");
	if (ModeTarget () >= 0)
		GLMC_Mul (&glm, ModeTarget (), a);
	o_MultMatrixd (a);
}

// says once that a push was refused
static void StackFull (void)
{
	static qboolean	said;

	if (!said)
		R_Printf (PRINT_DEVELOPER, "GLM: matrix stack full\n");
	said = true;
}

// Pushes stack which, and GL's matrix outside a core context; a push the full stack refuses is not made in GL either
static void Push (int which)
{
	if (!GLMC_Push (&glm, which))
		StackFull ();
	else if (!GLC_IsCoreProfile ())
		o_PushMatrix ();
}

// Pops stack which, and GL's matrix outside a core context; the pop of a refused push pops neither
static void Pop (int which)
{
	if (GLMC_Pop (&glm, which) && !GLC_IsCoreProfile ())
		o_PopMatrix ();
}

static void APIENTRY w_PushMatrix (void)
{
	LegacyCall ("glPushMatrix");
	if (ModeTarget () < 0)
		o_PushMatrix ();
	else
		Push (ModeTarget ());
}

static void APIENTRY w_PopMatrix (void)
{
	LegacyCall ("glPopMatrix");
	if (ModeTarget () < 0)
		o_PopMatrix ();
	else
		Pop (ModeTarget ());
}

// Translates stack which, and GL's matrix outside a core context
static void Translate (int which, float x, float y, float z)
{
	GLMC_Translate (&glm, which, x, y, z);
	if (!GLC_IsCoreProfile ())
		o_Translatef (x, y, z);
}

static void APIENTRY w_Translatef (GLfloat x, GLfloat y, GLfloat z)
{
	LegacyCall ("glTranslatef");
	if (ModeTarget () < 0)
		o_Translatef (x, y, z);
	else
		Translate (ModeTarget (), x, y, z);
}

static void APIENTRY w_Translated (GLdouble x, GLdouble y, GLdouble z)
{
	LegacyCall ("glTranslated");
	if (ModeTarget () >= 0)
		GLMC_Translate (&glm, ModeTarget (), x, y, z);
	o_Translated (x, y, z);
}

// Rotates stack which, and GL's matrix outside a core context
static void Rotate (int which, float degrees, float x, float y, float z)
{
	GLMC_Rotate (&glm, which, degrees, x, y, z);
	if (!GLC_IsCoreProfile ())
		o_Rotatef (degrees, x, y, z);
}

static void APIENTRY w_Rotatef (GLfloat a, GLfloat x, GLfloat y, GLfloat z)
{
	LegacyCall ("glRotatef");
	if (ModeTarget () < 0)
		o_Rotatef (a, x, y, z);
	else
		Rotate (ModeTarget (), a, x, y, z);
}

static void APIENTRY w_Rotated (GLdouble a, GLdouble x, GLdouble y, GLdouble z)
{
	LegacyCall ("glRotated");
	if (ModeTarget () >= 0)
		GLMC_Rotate (&glm, ModeTarget (), a, x, y, z);
	o_Rotated (a, x, y, z);
}

// Scales stack which, and GL's matrix outside a core context
static void Scale (int which, float x, float y, float z)
{
	GLMC_Scale (&glm, which, x, y, z);
	if (!GLC_IsCoreProfile ())
		o_Scalef (x, y, z);
}

static void APIENTRY w_Scalef (GLfloat x, GLfloat y, GLfloat z)
{
	LegacyCall ("glScalef");
	if (ModeTarget () < 0)
		o_Scalef (x, y, z);
	else
		Scale (ModeTarget (), x, y, z);
}

static void APIENTRY w_Scaled (GLdouble x, GLdouble y, GLdouble z)
{
	LegacyCall ("glScaled");
	if (ModeTarget () >= 0)
		GLMC_Scale (&glm, ModeTarget (), x, y, z);
	o_Scaled (x, y, z);
}

static void APIENTRY w_Frustum (GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
	double	m[16];

	LegacyCall ("glFrustum");
	GLM_FrustumMatrix (m, l, r, b, t, n, f);
	if (ModeTarget () >= 0)
		GLMC_Mul (&glm, ModeTarget (), m);
	o_Frustum (l, r, b, t, n, f);
}

static void APIENTRY w_Ortho (GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
	double	m[16];

	LegacyCall ("glOrtho");
	GLM_OrthoMatrix (m, l, r, b, t, n, f);
	if (ModeTarget () >= 0)
		GLMC_Mul (&glm, ModeTarget (), m);
	o_Ortho (l, r, b, t, n, f);
}

void GLM_Install (void)
{
	GLC_WRAP (MatrixMode); GLC_WRAP (LoadIdentity); GLC_WRAP (LoadMatrixf); GLC_WRAP (LoadMatrixd);
	GLC_WRAP (MultMatrixf); GLC_WRAP (MultMatrixd); GLC_WRAP (PushMatrix); GLC_WRAP (PopMatrix);
	GLC_WRAP (Translatef); GLC_WRAP (Translated); GLC_WRAP (Rotatef); GLC_WRAP (Rotated);
	GLC_WRAP (Scalef); GLC_WRAP (Scaled); GLC_WRAP (Frustum); GLC_WRAP (Ortho);
}

// a new context: GL's initial matrices
void GLM_Reset (void)
{
	GLMC_Reset (&glm);
	glm_mode = MODE_MODELVIEW;
}

// Draws the queued quads, then selects GL's matrix mode for stack s if it is not already selected. A core context has
// no matrix mode to select.
static void SelectStack (glmstack_t s)
{
	int		mode = s == GLM_PROJECTION ? MODE_PROJECTION : MODE_MODELVIEW;

	GLQ_Flush ();
	if (glm_mode == mode || GLC_IsCoreProfile ())
		return;
	glm_mode = mode;
	o_MatrixMode (s == GLM_PROJECTION ? GL_PROJECTION : GL_MODELVIEW);
}

// Loads GL's matrix for stack s from the stacks: the projection, or view * model. A core context has no matrix to load.
static void LoadGL (glmstack_t s)
{
	if (!GLC_IsCoreProfile ())
		o_LoadMatrixf (s == GLM_PROJECTION ? GLMC_Top (&glm, s) : GLMC_ModelView (&glm));
}

void GLM_Load (glmstack_t s, const float *m)
{
	SelectStack (s);
	GLMC_Load (&glm, s, m);
	LoadGL (s);
}

void GLM_Identity (glmstack_t s)
{
	SelectStack (s);
	GLMC_Identity (&glm, s);
	LoadGL (s);
}

void GLM_Push (glmstack_t s)
{
	SelectStack (s);
	Push (s);
}

void GLM_Pop (glmstack_t s)
{
	SelectStack (s);
	Pop (s);
}

void GLM_Translate (glmstack_t s, float x, float y, float z)
{
	SelectStack (s);
	GLMC_Translate (&glm, s, x, y, z);
	LoadGL (s);
}

void GLM_Rotate (glmstack_t s, float degrees, float x, float y, float z)
{
	SelectStack (s);
	GLMC_Rotate (&glm, s, degrees, x, y, z);
	LoadGL (s);
}

void GLM_Scale (glmstack_t s, float x, float y, float z)
{
	SelectStack (s);
	GLMC_Scale (&glm, s, x, y, z);
	LoadGL (s);
}

void GLM_FixedTranslate (glmstack_t s, float x, float y, float z)
{
	SelectStack (s);
	Translate (s, x, y, z);
}

void GLM_FixedRotate (glmstack_t s, float degrees, float x, float y, float z)
{
	SelectStack (s);
	Rotate (s, degrees, x, y, z);
}

void GLM_FixedScale (glmstack_t s, float x, float y, float z)
{
	SelectStack (s);
	Scale (s, x, y, z);
}

void GLM_MulTop (glmstack_t s, const double *b)
{
	SelectStack (s);
	GLMC_Mul (&glm, s, b);
	LoadGL (s);
}

void GLM_Ortho (float left, float right, float bottom, float top, float znear, float zfar)
{
	double	m[16];

	SelectStack (GLM_PROJECTION);
	GLM_OrthoMatrix (m, left, right, bottom, top, znear, zfar);
	GLMC_Mul (&glm, GLM_PROJECTION, m);
	if (!GLC_IsCoreProfile ())
		o_Ortho (left, right, bottom, top, znear, zfar);
}

const float *GLM_Top (glmstack_t s)
{
	return GLMC_Top (&glm, s);
}

const float *GLM_ModelView (void)
{
	return GLMC_ModelView (&glm);
}

unsigned GLM_Serial (glmstack_t s)
{
	return GLMC_Serial (&glm, s);
}
