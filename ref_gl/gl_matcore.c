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
 * gl_matcore.c: the renderer's matrix maths (gl_matcore.h).
 */
#include <math.h>
#include <string.h>
#include "gl_matcore.h"

#ifndef M_PI
#define M_PI	3.14159265358979323846
#endif

void GLM_Mul (float *m, const double *b)
{
	double	r[16];
	int		i, j, k;

	for (j = 0; j < 4; j++)
		for (i = 0; i < 4; i++)
		{
			double	s = 0;

			for (k = 0; k < 4; k++)
				s += (double)m[k * 4 + i] * b[j * 4 + k];
			r[j * 4 + i] = s;
		}
	for (i = 0; i < 16; i++)
		m[i] = (float)r[i];
}

static void SinCosDeg (double deg, double *s, double *c)
{
	double	q = fmod (deg, 360.0);

	if (q < 0)
		q += 360.0;
	// exact values at the quarter turns (the view set-up rotates by -90 and 90 every frame)
	if (q == 0)			{ *s = 0;	*c = 1; }
	else if (q == 90)	{ *s = 1;	*c = 0; }
	else if (q == 180)	{ *s = 0;	*c = -1; }
	else if (q == 270)	{ *s = -1;	*c = 0; }
	else
	{
		*s = sin (deg * (M_PI / 180.0));
		*c = cos (deg * (M_PI / 180.0));
	}
}

void GLM_RotateM (float *m, double angle, double x, double y, double z)
{
	double	b[16], s, c, l = sqrt (x * x + y * y + z * z), t;

	if (l <= 0)
		return;
	x /= l; y /= l; z /= l;
	SinCosDeg (angle, &s, &c);
	t = 1 - c;
	b[0] = x * x * t + c;		b[4] = x * y * t - z * s;	b[8] = x * z * t + y * s;	b[12] = 0;
	b[1] = y * x * t + z * s;	b[5] = y * y * t + c;		b[9] = y * z * t - x * s;	b[13] = 0;
	b[2] = x * z * t - y * s;	b[6] = y * z * t + x * s;	b[10] = z * z * t + c;		b[14] = 0;
	b[3] = 0;					b[7] = 0;					b[11] = 0;					b[15] = 1;
	GLM_Mul (m, b);
}

void GLM_TranslateM (float *m, double x, double y, double z)
{
	double	b[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };

	b[12] = x; b[13] = y; b[14] = z;
	GLM_Mul (m, b);
}

void GLM_ScaleM (float *m, double x, double y, double z)
{
	double	b[16] = { 0 };

	b[0] = x; b[5] = y; b[10] = z; b[15] = 1;
	GLM_Mul (m, b);
}

void GLM_FrustumMatrix (double *b, double l, double r, double bo, double t, double n, double f)
{
	memset (b, 0, 16 * sizeof (double));
	b[0] = 2 * n / (r - l);
	b[5] = 2 * n / (t - bo);
	b[8] = (r + l) / (r - l);
	b[9] = (t + bo) / (t - bo);
	b[10] = -(f + n) / (f - n);
	b[11] = -1;
	b[14] = -2 * f * n / (f - n);
}

void GLM_OrthoMatrix (double *b, double l, double r, double bo, double t, double n, double f)
{
	memset (b, 0, 16 * sizeof (double));
	b[0] = 2 / (r - l);
	b[5] = 2 / (t - bo);
	b[10] = -2 / (f - n);
	b[12] = -(r + l) / (r - l);
	b[13] = -(t + bo) / (t - bo);
	b[14] = -(f + n) / (f - n);
	b[15] = 1;
}
