// Lighting: one colour per side.
uniform vec3 u_shade;
uniform vec3 u_back_shade;

vec3 light_front (vec3 n)
{
	return u_shade;
}

vec3 light_back (vec3 n)
{
	return u_back_shade;
}
