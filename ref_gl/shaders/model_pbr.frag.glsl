// A model with a pbr material: shaded per pixel in linear light, encoded to display.
uniform float u_alpha;
uniform vec3 u_eye;
varying vec3 v_model_position;
varying vec3 v_model_normal;
varying vec2 v_st;

void main ()
{
	bool front = material_front ();
	pbr_surface_begin (v_st);
	vec3 n = pbr_normal (v_model_normal, front, v_st);
	vec3 v = normalize (u_eye - v_model_position);
	pbr_light_sums (n, v);
	pbr_dlight_sums (n, v, v_model_normal, front, v_model_position);
	pbr_ambient_terms (n, v, pbr_occlusion (v_st));
	pbr_ceiling ();
	vec3 color = material_emission (diffuse_sum + specular_sum, v_st);
	gl_FragColor = fog_apply (vec4 (to_display (color), pbr_alpha * u_alpha));
}
