// Shadow projection of a model with one shadow plane: along the shadow vector onto the floor.
uniform vec3 u_shadow_vector;
uniform float u_height_above_floor;
uniform float u_floor_z;

vec3 shadow_place (vec3 pos)
{
	PRECISE vec3 outpos = pos;
	outpos.xy -= u_shadow_vector.xy * (pos.z + u_height_above_floor);
	outpos.z = u_floor_z;
	return outpos;
}
