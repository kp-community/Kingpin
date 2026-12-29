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
 * The projection, view and model matrices are kept on the CPU, equal to GL's, instead of read back with glGet* (a glGet*
 * makes a threaded driver finish the work it has queued: the lag trace found 68-100 ms stalls inside glGetFloatv
 * (GL_MODELVIEW_MATRIX) in R_SetupGL). GL's modelview is the view times the model. The arithmetic and the stacks are
 * gl_matcore.c's.
 *
 * A GLM_ call makes the GL call the old code made, through the original entry point, and updates the stacks itself. The
 * qgl matrix entry points are wrapped once after QGL_Init, so the old code's calls update the stacks too and still go
 * to GL. Every call draws the queued quads first, so they are drawn with the matrices they were queued under.
 * Old code's calls through the wrappers belong inside a legacy bracket; KP_GL_CHECKS builds report one that is not
 * (GLV_LegacyCheck).
 */
#include "gl_local.h"
#include "gl_core.h"

_Static_assert (GLM_DEPTH == GLMC_DEPTH && GLM_PROJECTION == GLMC_PROJECTION && GLM_VIEW == GLMC_VIEW && GLM_MODEL == GLMC_MODEL,
	"glmstack_t and gl_matcore.h number the stacks alike");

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


// The stack old code's multiply, push or pop acts on in GL's current mode: the projection or the model. -1 when the mode
// has no stack (the texture matrix).
static int ModeTarget (void)
{
	return glm_mode == MODE_PROJECTION ? GLM_PROJECTION : glm_mode == MODE_MODELVIEW ? GLM_MODEL : -1;
}

// The stack old code's load sets: the projection or the view. -1 when the mode has no stack.
static int LoadTarget (void)
{
	return glm_mode == MODE_PROJECTION ? GLM_PROJECTION : glm_mode == MODE_MODELVIEW ? GLM_VIEW : -1;
}

static void APIENTRY w_MatrixMode (GLenum m)
{
	GLV_LegacyCheck ("glMatrixMode");
	GLQ_Flush ();
	glm_mode = m == GL_PROJECTION ? MODE_PROJECTION : m == GL_MODELVIEW ? MODE_MODELVIEW : MODE_OTHER;
	o_MatrixMode (m);
}

static void APIENTRY w_LoadIdentity (void)
{
	GLV_LegacyCheck ("glLoadIdentity");
	GLQ_Flush ();
	if (LoadTarget () >= 0)
		GLMC_Identity (&glm, LoadTarget ());
	o_LoadIdentity ();
}

static void APIENTRY w_LoadMatrixf (const GLfloat *a)
{
	GLV_LegacyCheck ("glLoadMatrixf");
	GLQ_Flush ();
	if (LoadTarget () >= 0)
		GLMC_Load (&glm, LoadTarget (), a);
	o_LoadMatrixf (a);
}

static void APIENTRY w_LoadMatrixd (const GLdouble *a)
{
	float	m[16];
	int		i;

	GLV_LegacyCheck ("glLoadMatrixd");
	GLQ_Flush ();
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

	GLV_LegacyCheck ("glMultMatrixf");
	GLQ_Flush ();
	for (i = 0; i < 16; i++)
		b[i] = a[i];
	if (ModeTarget () >= 0)
		GLMC_Mul (&glm, ModeTarget (), b);
	o_MultMatrixf (a);
}

static void APIENTRY w_MultMatrixd (const GLdouble *a)
{
	GLV_LegacyCheck ("glMultMatrixd");
	GLQ_Flush ();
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

// Pushes stack which and GL's matrix together; a push the full stack refuses is not made in GL either
static void Push (int which)
{
	if (GLMC_Push (&glm, which))
		o_PushMatrix ();
	else
		StackFull ();
}

// Pops stack which and GL's matrix together; the pop of a refused push pops neither
static void Pop (int which)
{
	if (GLMC_Pop (&glm, which))
		o_PopMatrix ();
}

static void APIENTRY w_PushMatrix (void)
{
	GLV_LegacyCheck ("glPushMatrix");
	GLQ_Flush ();
	if (ModeTarget () < 0)
		o_PushMatrix ();
	else
		Push (ModeTarget ());
}

static void APIENTRY w_PopMatrix (void)
{
	GLV_LegacyCheck ("glPopMatrix");
	GLQ_Flush ();
	if (ModeTarget () < 0)
		o_PopMatrix ();
	else
		Pop (ModeTarget ());
}

static void APIENTRY w_Translatef (GLfloat x, GLfloat y, GLfloat z)
{
	GLV_LegacyCheck ("glTranslatef");
	GLQ_Flush ();
	if (ModeTarget () >= 0)
		GLMC_Translate (&glm, ModeTarget (), x, y, z);
	o_Translatef (x, y, z);
}

static void APIENTRY w_Translated (GLdouble x, GLdouble y, GLdouble z)
{
	GLV_LegacyCheck ("glTranslated");
	GLQ_Flush ();
	if (ModeTarget () >= 0)
		GLMC_Translate (&glm, ModeTarget (), x, y, z);
	o_Translated (x, y, z);
}

static void APIENTRY w_Rotatef (GLfloat a, GLfloat x, GLfloat y, GLfloat z)
{
	GLV_LegacyCheck ("glRotatef");
	GLQ_Flush ();
	if (ModeTarget () >= 0)
		GLMC_Rotate (&glm, ModeTarget (), a, x, y, z);
	o_Rotatef (a, x, y, z);
}

static void APIENTRY w_Rotated (GLdouble a, GLdouble x, GLdouble y, GLdouble z)
{
	GLV_LegacyCheck ("glRotated");
	GLQ_Flush ();
	if (ModeTarget () >= 0)
		GLMC_Rotate (&glm, ModeTarget (), a, x, y, z);
	o_Rotated (a, x, y, z);
}

static void APIENTRY w_Scalef (GLfloat x, GLfloat y, GLfloat z)
{
	GLV_LegacyCheck ("glScalef");
	GLQ_Flush ();
	if (ModeTarget () >= 0)
		GLMC_Scale (&glm, ModeTarget (), x, y, z);
	o_Scalef (x, y, z);
}

static void APIENTRY w_Scaled (GLdouble x, GLdouble y, GLdouble z)
{
	GLV_LegacyCheck ("glScaled");
	GLQ_Flush ();
	if (ModeTarget () >= 0)
		GLMC_Scale (&glm, ModeTarget (), x, y, z);
	o_Scaled (x, y, z);
}

static void APIENTRY w_Frustum (GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
	double	m[16];

	GLV_LegacyCheck ("glFrustum");
	GLQ_Flush ();
	GLM_FrustumMatrix (m, l, r, b, t, n, f);
	if (ModeTarget () >= 0)
		GLMC_Mul (&glm, ModeTarget (), m);
	o_Frustum (l, r, b, t, n, f);
}

static void APIENTRY w_Ortho (GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
	double	m[16];

	GLV_LegacyCheck ("glOrtho");
	GLQ_Flush ();
	GLM_OrthoMatrix (m, l, r, b, t, n, f);
	if (ModeTarget () >= 0)
		GLMC_Mul (&glm, ModeTarget (), m);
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
	GLMC_Reset (&glm);
	glm_mode = MODE_MODELVIEW;
}

// Draws the queued quads, then selects GL's matrix mode for stack s if it is not already selected.
static void SelectStack (glmstack_t s)
{
	int		mode = s == GLM_PROJECTION ? MODE_PROJECTION : MODE_MODELVIEW;

	GLQ_Flush ();
	if (glm_mode == mode)
		return;
	glm_mode = mode;
	o_MatrixMode (s == GLM_PROJECTION ? GL_PROJECTION : GL_MODELVIEW);
}

// Loads GL's matrix for stack s from the stacks: the projection, or view * model.
static void LoadGL (glmstack_t s)
{
	o_LoadMatrixf (s == GLM_PROJECTION ? GLMC_Top (&glm, s) : GLMC_ModelView (&glm));
}

void GLM_Load (glmstack_t s, const float *m)
{
	SelectStack (s);
	GLMC_Load (&glm, s, m);
	if (s == GLM_MODEL)
		LoadGL (s);
	else
		o_LoadMatrixf (m);
}

void GLM_Identity (glmstack_t s)
{
	SelectStack (s);
	GLMC_Identity (&glm, s);
	if (s == GLM_MODEL)
		LoadGL (s);
	else
		o_LoadIdentity ();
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
	o_Translatef (x, y, z);
}

void GLM_Rotate (glmstack_t s, float degrees, float x, float y, float z)
{
	SelectStack (s);
	GLMC_Rotate (&glm, s, degrees, x, y, z);
	o_Rotatef (degrees, x, y, z);
}

void GLM_Scale (glmstack_t s, float x, float y, float z)
{
	SelectStack (s);
	GLMC_Scale (&glm, s, x, y, z);
	o_Scalef (x, y, z);
}

// the product is loaded, so GL and the stacks hold the same floats (glFrustum's matrix differed in the last bits between runs)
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
