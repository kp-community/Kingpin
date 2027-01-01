// Pose: two frames blended by the old frame's share.
uniform vec3 u_frame_scale;
uniform vec3 u_old_frame_scale;
uniform vec3 u_frame_offset;
uniform float u_backlerp;
#ifdef NORMAL_MAP
layout(location = 12) in vec4 a_tangent;
layout(location = 13) in vec4 a_old_tangent;
#endif

void pose_begin ()
{
}

vec3 pose_position ()
{
	PRECISE vec3 pos = kp_Position * u_frame_scale + a_old_position.xyz * u_old_frame_scale + u_frame_offset;
	return pos;
}

// not normalised
vec3 pose_normal ()
{
	return a_normal.xyz * (1.0 - u_backlerp) + a_old_normal.xyz * u_backlerp;
}

vec3 pose_shell_normal ()
{
	return a_normal.xyz;
}

vec3 pose_world_normal ()
{
	return to_world_axes (a_normal.xyz) * (1.0 - u_backlerp) + to_world_axes (a_old_normal.xyz) * u_backlerp;
}

#ifdef NORMAL_MAP
vec4 pose_tangent ()
{
	return vec4 (a_tangent.xyz * (1.0 - u_backlerp) + a_old_tangent.xyz * u_backlerp, a_tangent.w);
}
#endif
