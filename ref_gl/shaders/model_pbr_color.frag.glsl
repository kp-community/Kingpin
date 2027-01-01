// A pbr material's colour under the model's own lights, in display colour.
in vec3 v_model_position;
in vec3 v_model_normal;
in vec2 v_st;

// the colour at normal n seen along v: the lights, the dynamic lights, the ambient terms, the ceiling and the emission
vec3 pbr_color (vec3 n, vec3 v, bool front)
{
	pbr_light_sums (n, v);
	pbr_dlight_sums (n, v, v_model_normal, front, v_model_position);
	pbr_ambient_terms (n, v, pbr_occlusion (v_st));
	pbr_ceiling ();
	return to_display (material_emission (diffuse_sum + specular_sum, v_st));
}
