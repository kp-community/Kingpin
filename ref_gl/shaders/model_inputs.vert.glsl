// What every model vertex program reads: the posed vertex streams and the entity's orientation, and two helpers.
// Where the driver has GL_ARB_gpu_shader5 (GLP_FmaDefines), a vertex's position is computed as written, with no
// reordering, so that every program puts the same vertex on the same pixel.
#ifdef KP_FMA
#define PRECISE precise
#else
#define PRECISE
#endif

attribute vec4 a_position;
attribute vec4 a_position_old;
attribute vec4 a_normal;
attribute vec4 a_normal_old;
attribute vec2 a_texcoord0;

uniform vec3 u_rotation[3];
uniform vec3 u_origin;

vec3 safe_normalize (vec3 v)
{
	float l = length (v);
	return l > 0.0 ? v / l : v;
}

// the model-space vector v in the world's axes
vec3 to_world_axes (vec3 v)
{
	return vec3 (dot (u_rotation[0], v), dot (u_rotation[1], v), dot (u_rotation[2], v));
}
