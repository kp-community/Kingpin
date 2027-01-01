// Pose: a skeletal model, each vertex blended from four joints of the draw's palette.
layout(location = 7) in vec4 a_joints;
layout(location = 8) in vec4 a_weights;
uniform vec3 u_frame_offset;
uniform vec4 u_joints[3 * PALETTE_SIZE];
#ifdef NORMAL_MAP
layout(location = 12) in vec4 a_tangent;
#endif

vec4 skin_row0, skin_row1, skin_row2;

void skin_add_joint (float j, float w)
{
	int b = int (j + 0.5) * 3;
	skin_row0 += u_joints[b] * w;
	skin_row1 += u_joints[b + 1] * w;
	skin_row2 += u_joints[b + 2] * w;
}

void pose_begin ()
{
	skin_row0 = skin_row1 = skin_row2 = vec4 (0.0);
	skin_add_joint (a_joints.x, a_weights.x);
	skin_add_joint (a_joints.y, a_weights.y);
	skin_add_joint (a_joints.z, a_weights.z);
	skin_add_joint (a_joints.w, a_weights.w);
}

vec3 pose_position ()
{
	vec4 bp = vec4 (kp_Position, 1.0);
	PRECISE vec3 pos = vec3 (dot (skin_row0, bp), dot (skin_row1, bp), dot (skin_row2, bp)) + u_frame_offset;
	return pos;
}

// not normalised
vec3 pose_normal ()
{
	return vec3 (dot (skin_row0.xyz, a_normal.xyz), dot (skin_row1.xyz, a_normal.xyz), dot (skin_row2.xyz, a_normal.xyz));
}

vec3 pose_shell_normal ()
{
	return safe_normalize (pose_normal ());
}

vec3 pose_world_normal ()
{
	return to_world_axes (safe_normalize (pose_normal ()));
}

#ifdef NORMAL_MAP
// the tangent's xyz goes through the blended matrix of the normal; w (the handedness) does not change
vec4 pose_tangent ()
{
	return vec4 (dot (skin_row0.xyz, a_tangent.xyz), dot (skin_row1.xyz, a_tangent.xyz), dot (skin_row2.xyz, a_tangent.xyz), a_tangent.w);
}
#endif
