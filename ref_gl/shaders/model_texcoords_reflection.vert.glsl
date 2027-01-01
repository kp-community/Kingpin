// Texture coordinates: the reflection map, looked up by the reflected line of sight.
vec2 texcoords (vec3 pos)
{
	vec3 los = sight_line (pos);
	vec3 rn = pose_world_normal ();
	vec3 rr = safe_normalize (los - rn * (dot (los, rn) * 2.0));
	return vec2 (rr.y * 0.5 + 0.5, 0.5 - rr.z * 0.5);
}

vec4 reflection_color (vec4 c)
{
	return props_scale_reflection (c);
}
