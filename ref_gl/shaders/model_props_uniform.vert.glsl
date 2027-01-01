// Property values from the model's .props, as uniforms.
uniform vec4 u_prop_values[2];	// [0].xyz ambient light; [1].x shell offset, .y reflection strength, .z dynamic light divisor (this part)

vec3 props_ambient ()
{
	return u_prop_values[0].xyz;
}

float props_shell_offset ()
{
	return u_prop_values[1].x;
}

float props_dlight_divisor ()
{
	return u_prop_values[1].z;
}

vec4 props_scale_reflection (vec4 c)
{
	c.rgb *= u_prop_values[1].y;
	return c;
}
