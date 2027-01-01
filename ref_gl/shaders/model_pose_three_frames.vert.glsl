// Pose: three frames (a pose fading into two others), blended by their weights.
attribute vec4 a_position_3;
attribute vec4 a_normal_3;
uniform vec3 u_frame_scale;
uniform vec3 u_old_frame_scale;
uniform vec3 u_third_frame_scale;
uniform vec3 u_frame_offset;
uniform vec3 u_normal_weights;
#ifdef NORMAL_MAP
attribute vec4 a_tangent;
attribute vec4 a_tangent_old;
attribute vec4 a_tangent_3;
#endif

void pose_begin ()
{
}

vec3 pose_position ()
{
	PRECISE vec3 pos = a_position.xyz * u_frame_scale + a_position_old.xyz * u_old_frame_scale + a_position_3.xyz * u_third_frame_scale + u_frame_offset;
	return pos;
}

// not normalised
vec3 pose_normal ()
{
	return a_normal.xyz * u_normal_weights.x + a_normal_old.xyz * u_normal_weights.y + a_normal_3.xyz * u_normal_weights.z;
}

vec3 pose_shell_normal ()
{
	return a_normal.xyz;
}

vec3 pose_world_normal ()
{
	return to_world_axes (a_normal.xyz) * u_normal_weights.x + to_world_axes (a_normal_old.xyz) * u_normal_weights.y + to_world_axes (a_normal_3.xyz) * u_normal_weights.z;
}

#ifdef NORMAL_MAP
vec4 pose_tangent ()
{
	return vec4 (a_tangent.xyz * u_normal_weights.x + a_tangent_old.xyz * u_normal_weights.y + a_tangent_3.xyz * u_normal_weights.z, a_tangent.w);
}
#endif
