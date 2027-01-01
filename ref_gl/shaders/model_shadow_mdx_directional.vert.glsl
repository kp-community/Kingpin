// Shadow projection of an MDX model along a direction in the world's axes, each vertex lifted by its own shadow height.
layout(location = 9) in float a_shadow_z;
uniform vec3 u_shadow_vector;
uniform float u_height_above_floor;
uniform float u_floor_z;

vec3 shadow_place (vec3 pos)
{
	PRECISE vec3 outpos = to_world_axes (pos);
	outpos.xy += (outpos.z + u_height_above_floor) * u_shadow_vector.xy;
	outpos.z = a_shadow_z * 0.01 + u_floor_z;
	outpos += u_origin;
	return outpos;
}
