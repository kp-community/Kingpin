// The pbr normal: the vertex normal, facing the viewer.
vec3 pbr_normal (vec3 n, bool front, vec2 st)
{
	return normalize (front ? n : -n);
}
