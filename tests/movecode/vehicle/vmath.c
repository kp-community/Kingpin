/*
SPDX-License-Identifier: MIT

Copyright (C) 2026 The Community Kingpin contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/
// vmath.c: the maths the example vehicle module needs, written for it: a module has no host library. sin and cos reduce
// the angle by quarter turns (pi/2 in two parts, so the reduction loses nothing for the angles a vehicle meets) and sum
// their Taylor series to the 15th and 16th power on -pi/4 .. pi/4; atan2 reduces its ratio to 0 .. 1, then below
// tan(pi/8), halves the angle once and sums the arctangent series to the 19th power. sqrt and floor are WebAssembly
// instructions. Measured against a host C library on about two million points each (sin and cos on -10 .. 10, atan2 on
// a grid of ratios and signs): sin and cos within 2.3e-16 of the library's (2 units in the last place of a double),
// atan2 within 4.5e-16 (5 units), far below the float the module stores.
#include "vmath.h"

#define PIO2_HI		(1686629713.0 / 1073741824.0)	// pi/2 to 30 bits: k * PIO2_HI is exact for every k used
#define PIO2_LO		6.07710050650619224932e-11		// pi/2 - PIO2_HI
#define TAN_PI_8	0.41421356237309504880
#define LARGEST		1.0e300

double v_sqrt (double x)
{
	return x > 0 ? __builtin_sqrt (x) : 0;
}

double v_floor (double x)
{
	return __builtin_floor (x);
}

double v_hold (double x, double lo, double hi)
{
	if (x >= lo && x <= hi)
		return x;
	if (x < lo)
		return lo;
	if (x > hi)
		return hi;
	return 0;
}

// sin of r and cos of r, |r| <= pi/4
static double sin_near (double r)
{
	double	z = r * r;

	return r * (1 + z * (-1 / 6.0 + z * (1 / 120.0 + z * (-1 / 5040.0 + z * (1 / 362880.0
		+ z * (-1 / 39916800.0 + z * (1 / 6227020800.0 + z * (-1 / 1307674368000.0))))))));
}

static double cos_near (double r)
{
	double	z = r * r;

	return 1 + z * (-1 / 2.0 + z * (1 / 24.0 + z * (-1 / 720.0 + z * (1 / 40320.0 + z * (-1 / 3628800.0
		+ z * (1 / 479001600.0 + z * (-1 / 87178291200.0 + z * (1 / 20922789888000.0))))))));
}

// sin (want 0) or cos (want 1) of x; an angle beyond a million radians (or not a number) counts as 0
static double sincos (double x, int want)
{
	double	k, r;
	int		q;

	if (!(x >= -1.0e6 && x <= 1.0e6))
		x = 0;
	k = v_floor (x * (2 / V_PI) + 0.5);
	r = (x - k * PIO2_HI) - k * PIO2_LO;
	q = ((int)k + want) & 3;
	if (q == 0)
		return sin_near (r);
	if (q == 1)
		return cos_near (r);
	if (q == 2)
		return -sin_near (r);
	return -cos_near (r);
}

double v_sin (double x)
{
	return sincos (x, 0);
}

double v_cos (double x)
{
	return sincos (x, 1);
}

// atan of t, 0 <= t <= 1
static double atan_unit (double t)
{
	double	base = 0, z, sum;
	int		n;

	if (t > TAN_PI_8)
	{	// atan t = pi/4 + atan ((t - 1) / (t + 1))
		base = V_PI / 4;
		t = (t - 1) / (t + 1);
	}
	t = t / (1 + v_sqrt (1 + t * t));	// half the angle: |t| < 0.2
	z = t * t;
	sum = 0;
	for (n = 9; n >= 0; n--)
		sum = (n & 1 ? -1.0 : 1.0) / (2 * n + 1) + z * sum;
	return base + 2 * t * sum;
}

double v_atan2 (double y, double x)
{
	double	ax = x < 0 ? -x : x;
	double	ay = y < 0 ? -y : y;
	double	a;

	if (!(ax <= LARGEST && ay <= LARGEST) || (ax == 0 && ay == 0))
		return 0;
	if (ay > ax)
		a = V_PI / 2 - atan_unit (ax / ay);
	else
		a = atan_unit (ay / ax);
	if (x < 0)
		a = V_PI - a;
	return y < 0 ? -a : a;
}
