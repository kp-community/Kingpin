// The scene lights' pass over a model with a pbr material: the model's own shading gives the base colour, then each
// scene light is added as the pbr lights are, through kp_SceneLightsFinish, faded by the base draw's fog.
uniform float u_alpha;
uniform vec3 u_eye;
in float v_fog_depth;

// the scene's lights through the pbr light function, in display colour
vec3 scene_lights_sum (vec3 n, vec3 v)
{
	vec3 world_position = (kp_Model * vec4 (v_model_position, 1.0)).xyz;
	float nv = clamp (dot (n, v), 0.0, 1.0);
	diffuse_sum = vec3 (0.0);
	specular_sum = vec3 (0.0);
	int count = kp_SceneLightCount ();
	for (int i = 0; i < count; i++)
	{
		vec3 to_light;
		vec3 arriving = kp_SceneLightArriving (i, world_position, to_light);
		if (dot (arriving, arriving) > 0.0)
			pbr_add_light (n, v, nv, normalize (to_model_axes (to_light)), to_linear (arriving));
	}
	return to_display (diffuse_sum + specular_sum);
}

void main ()
{
	bool front = material_front ();
	pbr_surface_begin (v_st);
	vec3 n = pbr_normal (v_model_normal, front, v_st);
	vec3 v = normalize (u_eye - v_model_position);
	vec3 base = pbr_color (n, v, front);
	float alpha = pbr_alpha * u_alpha;
	kp_AlphaTest (alpha);
	kp_FragColor = vec4 (kp_SceneLightsFinish (base, scene_lights_sum (n, v)) * kp_FogFraction (v_fog_depth), alpha);
}
