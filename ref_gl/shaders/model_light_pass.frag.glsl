// The scene lights' pass over a lit model: each light's colour on the skin, with its highlight, added to the base
// draw's colour by kp_SceneLightsFinish and faded by the base draw's fog.
in float v_fog_depth;
in vec3 v_world_position;
in vec3 v_world_normal;

// the scene's lights on the skin: each one's colour times the surface's wrap and the skin's colour, plus its highlight
vec3 scene_lights_sum (vec3 normal, vec3 skin, vec3 f0, bool front)
{
	vec3 arrived = vec3 (0.0);
	vec3 shine = vec3 (0.0);
	int count = kp_SceneLightCount ();
	for (int i = 0; i < count; i++)
	{
		vec3 to_light;
		vec3 arriving = kp_SceneLightArriving (i, v_world_position, to_light);
		arrived += arriving * kp_SceneLightWrap (normal, to_light);
#ifdef HIGHLIGHT
		highlight_add (shine, f0, front, normalize (to_model_axes (to_light)), arriving);
#endif
	}
	return arrived * skin + shine;
}

void main ()
{
	bool front = material_front ();
	vec4 texel;
	vec3 f0;
	vec4 base = surface_color (front, texel, f0);
	kp_AlphaTest (base.a);
	vec3 light = scene_lights_sum (material_normal (v_world_normal, front), texel.rgb, f0, front);
	kp_FragColor = vec4 (kp_SceneLightsFinish (base.rgb, light) * kp_FogFraction (v_fog_depth), base.a);
}
