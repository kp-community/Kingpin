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
 * gl_matcore.h: the renderer's matrix maths and matrix stacks on plain column-major arrays, with no GL and no host
 * calls. Products are formed in double and stored as float, in the order of the calls (GL post-multiplies). gl_matrix.c
 * is its caller in the renderer; the unit tests call it directly.
 */
#ifndef GL_MATCORE_H
#define GL_MATCORE_H

void GLM_Mul (float *m, const double *b);											// m = m * b
void GLM_RotateM (float *m, double degrees, double x, double y, double z);			// m = m * glRotate's matrix
void GLM_TranslateM (float *m, double x, double y, double z);						// m = m * glTranslate's matrix
void GLM_ScaleM (float *m, double x, double y, double z);							// m = m * glScale's matrix
void GLM_FrustumMatrix (double *b, double l, double r, double bottom, double top, double n, double f);	// b = glFrustum's matrix
void GLM_OrthoMatrix (double *b, double l, double r, double bottom, double top, double n, double f);		// b = glOrtho's matrix

/*
 * The stacks: the projection, and the view and the model of GL's modelview (modelview = view * model). The view and the
 * model share one stack depth, so a push or pop saves or restores both. Each stack's serial changes whenever its top
 * changes and is never 0.
 */
typedef enum { GLM_PROJECTION, GLM_VIEW, GLM_MODEL, GLM_NUM_STACKS } glmstack_t;
#define GLM_MAX_DEPTH	32		// entries a stack holds; a push onto a full stack is refused (one developer line) and its pop does nothing

typedef struct
{
	float		stack[GLM_NUM_STACKS][GLM_MAX_DEPTH][16];
	int			depth[2];				// pushes outstanding: projection, modelview (view and model)
	int			refused[2];				// pushes refused because the stack was full, not yet popped
	unsigned	count[GLM_NUM_STACKS];	// changes made to each stack's top; a serial is count + 1
	float		modelview[16];			// view * model, formed when asked for
} glmstate_t;

void         GLMC_Reset (glmstate_t *st);									// every stack the identity, depth 0
const float *GLMC_Top (glmstate_t *st, glmstack_t which);
unsigned     GLMC_Serial (const glmstate_t *st, glmstack_t which);
const float *GLMC_ModelView (glmstate_t *st);								// view * model
void         GLMC_Load (glmstate_t *st, glmstack_t which, const float *m);			// loading the view makes the model the identity
void         GLMC_Identity (glmstate_t *st, glmstack_t which);						// the identity; on the view, the model becomes the identity too
void         GLMC_Mul (glmstate_t *st, glmstack_t which, const double *b);			// top = top * b
void         GLMC_Translate (glmstate_t *st, glmstack_t which, double x, double y, double z);
void         GLMC_Rotate (glmstate_t *st, glmstack_t which, double degrees, double x, double y, double z);
void         GLMC_Scale (glmstate_t *st, glmstack_t which, double x, double y, double z);
int          GLMC_Push (glmstate_t *st, glmstack_t which);							// on the modelview, saves the view and the model together; 0 when the stack is full
int          GLMC_Pop (glmstate_t *st, glmstack_t which);							// 0 when nothing is pushed, or when its push was refused

#endif
