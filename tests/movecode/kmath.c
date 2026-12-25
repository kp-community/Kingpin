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
 * kmath.c: the test movement module's own maths, with no host library: sin, cos, atan2 and the memory functions the
 * compiler calls.
 *
 * sin and cos use a Cody-Waite reduction by pi/2 in three parts and the kernel polynomials of fdlibm's __kernel_sin and
 * __kernel_cos; atan and atan2 use fdlibm's argument split and polynomial. They are accurate to a few ulp for
 * |x| < 2^20; beyond that the reduction loses accuracy but stays a fixed function of x. Only WebAssembly instructions
 * are used (f64 add, sub, mul, div, sqrt, floor, nearest, abs, copysign), so every conforming runtime gives the same
 * bits, NaN results aside.
 *
 * The coefficients and the algorithm of the kernels are derived from fdlibm, whose notice is:
 *
 * Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 *
 * Developed at SunSoft, a Sun Microsystems, Inc. business. Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice is preserved.
 */
#include <stddef.h>
#include <stdint.h>
#include <math.h>

static const double
	S1 = -1.66666666666666324348e-01, S2 = 8.33333333332248946124e-03, S3 = -1.98412698298579493134e-04,
	S4 = 2.75573137070700676789e-06, S5 = -2.50507602534068634195e-08, S6 = 1.58969099521155010221e-10,
	C1 = 4.16666666666666019037e-02, C2 = -1.38888888888741095749e-03, C3 = 2.48015872894767294178e-05,
	C4 = -2.75573143513906633035e-07, C5 = 2.08757232129817482790e-09, C6 = -1.13596475577881948265e-11,
	invpio2 = 6.36619772367581382433e-01,
	pio2_1 = 1.57079632673412561417e+00, pio2_2 = 6.07710050630396597660e-11, pio2_3 = 2.02226624871116645580e-21,
	pi = 3.1415926535897931160e+00, pi_lo = 1.2246467991473531772e-16,
	pio2_hi = 1.57079632679489655800e+00, pio4 = 7.85398163397448278999e-01;

static double ksin (double x)
{
	double z = x * x;
	double r = S2 + z * (S3 + z * (S4 + z * (S5 + z * S6)));
	return x + (x * z) * (S1 + z * r);
}

static double kcos (double x)
{
	double z = x * x;
	double r = z * (C1 + z * (C2 + z * (C3 + z * (C4 + z * (C5 + z * C6)))));
	double hz = 0.5 * z;
	double w = 1.0 - hz;
	return w + (((1.0 - w) - hz) + z * r);
}

/* x reduced to r in [-pi/4, pi/4] (about); the quadrant in 0..3 */
static double reduce (double x, int *q)
{
	double fn = __builtin_rint (x * invpio2);
	double r = ((x - fn * pio2_1) - fn * pio2_2) - fn * pio2_3;
	double m = fn - 4.0 * __builtin_floor (fn * 0.25);	/* fn mod 4, exact while fn is an integer below 2^53 */

	*q = m >= 0 && m < 4 ? (int)m : 0;
	return r;
}

static double kp_sin (double x)
{
	int		q;
	double	r;

	if (x != x || x - x != x - x)
		return x - x;			/* NaN, infinity */
	if (__builtin_fabs (x) < pio4)
		return ksin (x);
	r = reduce (x, &q);
	switch (q)
	{
	case 0: return ksin (r);
	case 1: return kcos (r);
	case 2: return -ksin (r);
	default: return -kcos (r);
	}
}

static double kp_cos (double x)
{
	int		q;
	double	r;

	if (x != x || x - x != x - x)
		return x - x;
	if (__builtin_fabs (x) < pio4)
		return kcos (x);
	r = reduce (x, &q);
	switch (q)
	{
	case 0: return kcos (r);
	case 1: return -ksin (r);
	case 2: return -kcos (r);
	default: return ksin (r);
	}
}

static const double atanhi[] = { 4.63647609000806093515e-01, 7.85398163397448278999e-01, 9.82793723247329054082e-01, 1.57079632679489655800e+00 };
static const double atanlo[] = { 2.26987774529616870924e-17, 3.06161699786838301793e-17, 1.39033110312309984516e-17, 6.12323399573676603587e-17 };
static const double aT[] = {
	3.33333333333329318027e-01, -1.99999999998764832476e-01, 1.42857142725034663711e-01, -1.11111104054623557880e-01,
	9.09088713343650656196e-02, -7.69187620504482999495e-02, 6.66107313738753120669e-02, -5.83357013379057348645e-02,
	4.97687799461593236017e-02, -3.65315727442169155270e-02, 1.62858201153657823623e-02 };

static double kp_atan (double x)
{
	double	ax, z, w, s1, s2;
	int		id, neg = x < 0;

	if (x != x)
		return x + x;
	ax = __builtin_fabs (x);
	if (ax >= 7.3786976294838206464e19)	/* 2^66 */
		return neg ? -(atanhi[3] + atanlo[3]) : atanhi[3] + atanlo[3];
	if (ax < 0.4375)
	{
		if (ax < 7.4505805969238281e-09)	/* 2^-27 */
			return x;
		id = -1;
	}
	else if (ax < 1.1875)
	{
		if (ax < 0.6875) { id = 0; x = (2.0 * ax - 1.0) / (2.0 + ax); }
		else { id = 1; x = (ax - 1.0) / (ax + 1.0); }
	}
	else
	{
		if (ax < 2.4375) { id = 2; x = (ax - 1.5) / (1.0 + 1.5 * ax); }
		else { id = 3; x = -1.0 / ax; }
	}
	z = x * x;
	w = z * z;
	s1 = z * (aT[0] + w * (aT[2] + w * (aT[4] + w * (aT[6] + w * (aT[8] + w * aT[10])))));
	s2 = w * (aT[1] + w * (aT[3] + w * (aT[5] + w * (aT[7] + w * aT[9]))));
	if (id < 0)
		return x - x * (s1 + s2);
	z = atanhi[id] - ((x * (s1 + s2) - atanlo[id]) - x);
	return neg ? -z : z;
}

static double kp_atan2 (double y, double x)
{
	double	z;
	int		xinf, yinf;

	if (x != x || y != y)
		return x + y;
	if (y == 0)
	{
		if (__builtin_copysign (1.0, x) > 0)
			return y;			/* +0 or x > 0 */
		return __builtin_copysign (pi, y);
	}
	if (x == 0)
		return y > 0 ? pio2_hi : -pio2_hi;
	xinf = x - x != x - x;
	yinf = y - y != y - y;
	if (xinf)
	{
		if (yinf)
			return x > 0 ? __builtin_copysign (pio4, y) : __builtin_copysign (3.0 * pio4, y);
		return x > 0 ? __builtin_copysign (0.0, y) : __builtin_copysign (pi, y);
	}
	if (yinf)
		return y > 0 ? pio2_hi : -pio2_hi;
	z = kp_atan (__builtin_fabs (y / x));
	if (x > 0)
		return y < 0 ? -z : z;
	z = pi - (z - pi_lo);
	return y < 0 ? -z : z;
}

/* the names the engine's code calls */
double sin (double x) { return kp_sin (x); }
double cos (double x) { return kp_cos (x); }
double atan2 (double y, double x) { return kp_atan2 (y, x); }
double sqrt (double x) { return __builtin_sqrt (x); }
double fabs (double x) { return __builtin_fabs (x); }

/* word at a time when both ends are aligned (clang calls these for struct copies and clears; -fno-builtin keeps
   them from being turned back into calls to themselves) */
void *memset (void *d, int c, size_t n)
{
	unsigned char	*p = d;
	uint32_t		w = (unsigned char)c * 0x01010101u;

	if (!((uintptr_t)p & 3))
		for ( ; n >= 4 ; n -= 4, p += 4)
			*(uint32_t *)(void *)p = w;
	while (n--)
		*p++ = (unsigned char)c;
	return d;
}

void *memcpy (void *d, const void *s, size_t n)
{
	unsigned char		*p = d;
	const unsigned char	*q = s;

	if (!(((uintptr_t)p | (uintptr_t)q) & 3))
		for ( ; n >= 4 ; n -= 4, p += 4, q += 4)
			*(uint32_t *)(void *)p = *(const uint32_t *)(const void *)q;
	while (n--)
		*p++ = *q++;
	return d;
}

void *memmove (void *d, const void *s, size_t n)
{
	unsigned char		*p = d;
	const unsigned char	*q = s;

	if (p < q)
		while (n--)
			*p++ = *q++;
	else
		while (n--)
			p[n] = q[n];
	return d;
}
