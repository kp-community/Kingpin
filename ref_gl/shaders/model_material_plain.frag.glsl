// Material: a plain one; the skin's coordinates, the model's own normal, no emission.
bool material_front ()
{
	return true;
}

vec2 base_texcoord (vec2 st)
{
	return st;
}

vec2 metal_texcoord (vec2 st)
{
	return st;
}

vec3 material_normal (vec3 n, bool front)
{
	return dot (n, n) > 0.0 ? normalize (n) : vec3 (0.0);
}

vec3 material_emission (vec3 c, vec2 st)
{
	return c;
}
