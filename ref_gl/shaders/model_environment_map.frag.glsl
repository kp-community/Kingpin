// Environment: the environment image's reflection, mixed in by the Fresnel term.
uniform sampler2D s_tex1;
in vec3 v_eye_normal;
in vec3 v_eye_position;

vec3 environment_add (vec3 c, vec3 f0, vec3 fresnel)
{
	vec3 er = reflect (normalize (v_eye_position), normalize (v_eye_normal));
	float em = 2.0 * sqrt (er.x * er.x + er.y * er.y + (er.z + 1.0) * (er.z + 1.0));
	vec3 env = texture (s_tex1, er.xy / em + 0.5).rgb;
	return mix (c, f0 * env * props_environment_gain (), environment_weight (fresnel));
}
