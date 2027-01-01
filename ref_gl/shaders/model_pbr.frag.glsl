// A model with a pbr material: shaded per pixel in linear light, encoded to display.
uniform float u_alpha;
uniform vec3 u_eye;
in vec3 v_model_position;
in vec3 v_model_normal;
in vec2 v_st;
in float v_fog_depth;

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
	vec4 c = vec4 (to_display (color), pbr_alpha * u_alpha);
	kp_AlphaTest (c.a);
	kp_FragColor = kp_Fog (c, v_fog_depth);
}
