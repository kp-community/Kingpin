// A model with a pbr material: shaded per pixel in linear light, encoded to display.
uniform float u_alpha;
uniform vec3 u_eye;
in float v_fog_depth;

void main ()
{
	bool front = material_front ();
	pbr_surface_begin (v_st);
	vec3 n = pbr_normal (v_model_normal, front, v_st);
	vec3 v = normalize (u_eye - v_model_position);
	vec4 c = vec4 (pbr_color (n, v, front), pbr_alpha * u_alpha);
	kp_AlphaTest (c.a);
	kp_FragColor = kp_Fog (c, v_fog_depth);
}
