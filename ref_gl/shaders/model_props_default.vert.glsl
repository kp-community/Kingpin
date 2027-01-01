// Property values of a model without .props values: the compiled-in ones.
vec3 props_ambient ()
{
	return vec3 (0.05);
}

float props_shell_offset ()
{
	return 4.0;
}

vec4 props_scale_reflection (vec4 c)
{
	return c;
}
