// A glTF texture transform: the coordinate through two rows of three (KHR_texture_transform).
vec2 texture_transform (vec3 r[2], vec2 st)
{
	vec3 h = vec3 (st, 1.0);
	return vec2 (dot (r[0], h), dot (r[1], h));
}
