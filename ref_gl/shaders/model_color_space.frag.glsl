// Colour space: sRGB to linear light and back.

// the sRGB decode (IEC 61966-2-1), continued above 1 by its power segment
vec3 to_linear (vec3 x)
{
	vec3 lo = x / 12.92;
	vec3 hi = pow ((max (x, vec3 (0.0)) + 0.055) / 1.055, vec3 (2.4));
	return mix (lo, hi, step (vec3 (0.04045), x));
}

vec3 to_display (vec3 x)
{
	x = clamp (x, 0.0, 1.0);
	vec3 lo = x * 12.92;
	vec3 hi = 1.055 * pow (x, vec3 (1.0 / 2.4)) - 0.055;
	return mix (lo, hi, step (vec3 (0.0031308), x));
}
