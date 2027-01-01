// The highlight of one light on the material.
uniform vec3 u_eye;
in vec3 v_model_normal;
in vec3 v_model_position;

// adds the light's highlight to c; returns the Fresnel term
vec3 highlight_add (inout vec3 c, vec3 f0, bool front, vec3 light_direction, vec3 light_color)
{
	vec3 sn = material_normal (v_model_normal, front);
	vec3 sv = normalize (u_eye - v_model_position);
	vec3 sh = normalize (light_direction + sv);
	float sp = pow (max (dot (sn, sh), 0.0), shininess ()) * step (0.0, dot (sn, light_direction));
	vec3 fr = f0 + (vec3 (1.0) - f0) * pow (1.0 - max (dot (sv, sh), 0.0), 5.0);
	c += fr * light_color * (sp * u_material.z);
	return fr;
}
