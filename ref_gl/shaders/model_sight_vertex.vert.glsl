// Line of sight of the reflection: one per vertex, for an entity near the viewer.
uniform vec3 u_view_origin;

vec3 sight_line (vec3 pos)
{
	return safe_normalize (to_world_axes (pos) + u_origin - u_view_origin);
}
