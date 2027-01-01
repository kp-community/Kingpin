// Pose: three frames (a pose fading into two others), blended by their weights.
layout(location = 10) in vec4 a_third_position;
layout(location = 11) in vec4 a_third_normal;
uniform vec3 u_frame_scale;
uniform vec3 u_old_frame_scale;
uniform vec3 u_third_frame_scale;
uniform vec3 u_frame_offset;
uniform vec3 u_normal_weights;
#ifdef NORMAL_MAP
layout(location = 12) in vec4 a_tangent;
layout(location = 13) in vec4 a_old_tangent;
layout(location = 14) in vec4 a_third_tangent;
#endif

void pose_begin ()
{
}

vec3 pose_position ()
{
	PRECISE vec3 pos = kp_Position * u_frame_scale + a_old_position.xyz * u_old_frame_scale
		+ a_third_position.xyz * u_third_frame_scale + u_frame_offset;
	return pos;
}

// not normalised
vec3 pose_normal ()
{
	return a_normal.xyz * u_normal_weights.x + a_old_normal.xyz * u_normal_weights.y + a_third_normal.xyz * u_normal_weights.z;
}

vec3 pose_shell_normal ()
{
	return a_normal.xyz;
}

vec3 pose_world_normal ()
{
	return to_world_axes (a_normal.xyz) * u_normal_weights.x + to_world_axes (a_old_normal.xyz) * u_normal_weights.y
		+ to_world_axes (a_third_normal.xyz) * u_normal_weights.z;
}

#ifdef NORMAL_MAP
vec4 pose_tangent ()
{
	return vec4 (a_tangent.xyz * u_normal_weights.x + a_old_tangent.xyz * u_normal_weights.y + a_third_tangent.xyz * u_normal_weights.z, a_tangent.w);
}
#endif
