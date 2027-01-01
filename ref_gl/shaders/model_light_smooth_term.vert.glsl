// The smooth light's response: the shade scaled by the light's cosine t, softer on the dark side.
vec3 smooth_term (vec3 shade, float t)
{
	return shade * (t >= 0.0 ? 1.0 + t : 1.0 + 0.3 * t);
}
