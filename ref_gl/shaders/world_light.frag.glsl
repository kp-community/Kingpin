// The light programs' fragment stage, drawn over a face the base draw drew: the face's colour (world_color), then the
// scene's lights added to it, faded by the fog as the face is. The pass blends the result onto the picture.
in vec3 v_world;
// the eye's place in the world, from the view matrix
vec3 world_eye ()
{
	return -(transpose (mat3 (kp_View)) * kp_View[3].xyz);
}
// the face's normal from how its world position changes across the screen, turned to the side the eye is on
vec3 face_normal_to (vec3 to_eye)
{
	vec3 n = cross (dFdx (v_world), dFdy (v_world));
	float len = length (n);
	n = len > 0.0 ? n / len : to_eye;
	return dot (n, to_eye) < 0.0 ? -n : n;
}
// the scene's lights on this face, each one's colour times the face's wrap and its albedo, plus its highlight; a light
// behind the face's plane adds nothing
vec3 scene_lights_sum (vec3 n, vec3 to_eye)
{
	vec3 albedo = light_albedo ();
	vec3 sum = vec3 (0.0);
	for (int i = 0; i < kp_SceneLightCount (); i++)
	{
		vec3 to_light;
		vec3 arriving = kp_SceneLightArriving (i, v_world, to_light);
		float facing = step (0.0, dot (n, to_light));
		sum += facing * (arriving * (kp_SceneLightWrap (n, to_light) * albedo) + light_highlight (to_light, arriving, n, to_eye));
	}
	return sum;
}
void main ()
{
	vec4 c = world_color ();
	vec3 to_eye = normalize (world_eye () - v_world);
	vec3 n = face_normal_to (to_eye);
	kp_AlphaTest (c.a);
	vec3 added = kp_SceneLightsFinish (c.rgb, scene_lights_sum (n, to_eye));
	kp_FragColor = vec4 (added * light_fog_fraction (), c.a);
}
