// Lighting: the ambient light plus up to twelve directional lights, then the post-light rules.
uniform vec3 u_light_vectors[12];
uniform vec3 u_light_colors[12];
uniform vec4 u_post_floor;
uniform vec3 u_post_dlight;
uniform vec4 u_post_options;

vec3 post_light (vec3 c, float nz)
{
	if (u_post_floor.w > 0.0)
		c = max (c, u_post_floor.xyz * (u_post_floor.w * (1.0 + max (nz, 0.0)) + 0.1));
	c = min (c, vec3 (1.0)) + u_post_dlight;
	float m = max (c.r, max (c.g, c.b));
	if (u_post_options.x > 0.0 && m > 1.0)
		c *= 1.0 / m;
	c = min (c, vec3 (1.0));
	if (u_post_options.y > 0.0)
		c = max (c + u_post_options.z, c * u_post_options.w);
	return c;
}

vec3 light_front (vec3 n)
{
	vec3 col = props_ambient ();
	for (int j = 0; j < 12; j++)
	{
		float d = dot (u_light_vectors[j], n);
		col += (d >= 0.0 ? min (d, 1.0) : 0.0) * u_light_colors[j];
	}
	return post_light (col, n.z);
}

// glTF doubleSided: the back face is lit with the normal reversed (glTF 2.0 3.9.5)
vec3 light_back (vec3 n)
{
	vec3 col = props_ambient ();
	for (int j = 0; j < 12; j++)
	{
		float d = -dot (u_light_vectors[j], n);
		col += (d >= 0.0 ? min (d, 1.0) : 0.0) * u_light_colors[j];
	}
	return post_light (col, -n.z);
}
