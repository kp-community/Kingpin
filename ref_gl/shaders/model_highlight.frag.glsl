// The highlight of one light on the material, and the environment's reflection.
uniform vec3 u_eye;
varying vec3 v_model_normal;
varying vec3 v_model_position;
#ifdef ENVIRONMENT
uniform sampler2D s_tex1;
varying vec3 v_eye_normal;
varying vec3 v_eye_position;
#endif

// adds the light's highlight to c; returns the Fresnel term
vec3 highlight_add (inout vec3 c, vec3 base, bool front, vec3 light_direction, vec3 light_color)
{
	vec3 sn = material_normal (v_model_normal, front);
	vec3 sv = normalize (u_eye - v_model_position);
	vec3 sh = normalize (light_direction + sv);
	float sp = pow (max (dot (sn, sh), 0.0), shininess ()) * step (0.0, dot (sn, light_direction));
	vec3 f0 = mix (vec3 (0.04), base, metal ());
	vec3 fr = f0 + (vec3 (1.0) - f0) * pow (1.0 - max (dot (sv, sh), 0.0), 5.0);
	c += fr * light_color * (sp * u_material.z);
	return fr;
}

vec3 environment_add (vec3 c, vec3 base, vec3 fresnel)
{
#ifdef ENVIRONMENT
	vec3 f0 = mix (vec3 (0.04), base, metal ());
	vec3 er = reflect (normalize (v_eye_position), normalize (v_eye_normal));
	float em = 2.0 * sqrt (er.x * er.x + er.y * er.y + (er.z + 1.0) * (er.z + 1.0));
	vec3 env = texture2D (s_tex1, er.xy / em + 0.5).rgb;
	return mix (c, f0 * env * props_environment_gain (), environment_weight (fresnel));
#else
	return c;
#endif
}
