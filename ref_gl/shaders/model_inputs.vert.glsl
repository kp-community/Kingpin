// What every model vertex stage starts with: the old position and the normal streams, the entity's orientation, two
// helpers, and PRECISE.
// PRECISE goes on the variable that holds a position result (the pose's, the shell's, the shadow's). It is "precise"
// where the driver has GL_ARB_gpu_shader5 (KP_FMA): the position is then computed exactly as written, so every program
// of a model puts a vertex at the same place and depth. Without the extension it is empty, and the prelude's
// "invariant gl_Position" alone keeps the programs equal.
#ifdef KP_FMA
#define PRECISE precise
#else
#define PRECISE
#endif

layout(location = 1) in vec4 a_old_position;
layout(location = 2) in vec4 a_normal;
layout(location = 3) in vec4 a_old_normal;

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
