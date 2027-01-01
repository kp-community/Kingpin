// One shell of a spot light's beam: a vertex of the unit cone (its direction around the axis, and 0 at the apex or 1 at
// the far rim) put at the light's apex, axes and length. The shell's normal goes on for the fade where the view grazes it.
uniform vec3 u_origin;	// the light's apex
uniform vec3 u_forward, u_right, u_up;	// its axes: right is forward cross up
uniform vec2 u_shape;	// x the cone's length, y the shell's radius at each unit along the axis (its tangent)
out vec3 v_world;
out vec3 v_normal;
out float v_along;
out float v_fogz;
// the unit cone's direction round the axis, in the world
vec3 shell_radial ()
{
	return u_right * kp_Position.x + u_up * kp_Position.y;
}
void main ()
{
	float along = kp_Position.z * u_shape.x;
	v_world = u_origin + u_forward * along + shell_radial () * (along * u_shape.y);
	v_normal = shell_radial () - u_forward * u_shape.y;
	v_along = kp_Position.z;
	v_fogz = kp_FogDepth (v_world);
	gl_Position = kp_TransformPoint (v_world);
}
