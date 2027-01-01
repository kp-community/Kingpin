// Lighting: the shade scaled by the shadedots table's entry for the vertex's normal index;
// the back face uses the smooth light.
uniform vec3 u_shade;
uniform vec4 u_shadedots[64];
uniform vec3 u_smooth_light_direction;

float shadedot_value (float idx)
{
	float q = floor (idx * 0.25);
	float r = idx - q * 4.0;
	vec4 sel = max (vec4 (1.0) - abs (vec4 (0.0, 1.0, 2.0, 3.0) - r), vec4 (0.0));
	return dot (u_shadedots[int (q)], sel);
}

vec3 light_front (vec3 n)
{
	return u_shade * shadedot_value (kp_Vertex.w);
}

vec3 light_back (vec3 n)
{
	return smooth_term (u_shade, -dot (n, u_smooth_light_direction));
}
