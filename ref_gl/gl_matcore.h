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
 * gl_matcore.h: the renderer's matrix maths on plain column-major arrays, with no GL and no host calls. Products are
 * formed in double and stored as float, in the order of the calls (GL post-multiplies). gl_matrix.c is its caller in the
 * renderer; the unit tests call it directly.
 */
#ifndef GL_MATCORE_H
#define GL_MATCORE_H

void GLM_Mul (float *m, const double *b);											// m = m * b
void GLM_RotateM (float *m, double degrees, double x, double y, double z);			// m = m * glRotate's matrix
void GLM_TranslateM (float *m, double x, double y, double z);						// m = m * glTranslate's matrix
void GLM_ScaleM (float *m, double x, double y, double z);							// m = m * glScale's matrix
void GLM_FrustumMatrix (double *b, double l, double r, double bottom, double top, double n, double f);	// b = glFrustum's matrix
void GLM_OrthoMatrix (double *b, double l, double r, double bottom, double top, double n, double f);		// b = glOrtho's matrix

#endif
