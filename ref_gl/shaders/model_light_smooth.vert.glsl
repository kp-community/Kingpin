// Lighting: the shade scaled by the smooth light's cosine with the vertex's own normal.
uniform vec3 u_shade;
uniform vec3 u_smooth_light_direction;

vec3 light_front (vec3 n)
{
	return smooth_term (u_shade, dot (n, u_smooth_light_direction));
}

vec3 light_back (vec3 n)
{
	return smooth_term (u_shade, -dot (n, u_smooth_light_direction));
}
