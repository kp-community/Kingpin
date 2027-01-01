// A planar shadow; a shell entity's shadow is its shell's.
out float v_fog_depth;

void main ()
{
	pose_begin ();
	vec3 outpos = shadow_place (place (pose_position ()));
	gl_Position = kp_TransformPoint (outpos);
	v_fog_depth = kp_FogDepth (outpos);
}
