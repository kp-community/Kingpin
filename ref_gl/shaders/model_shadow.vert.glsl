// A planar shadow, projected from the placed position: the shell's pushed-out one when the draw is a shell.
out float v_fog_depth;

void main ()
{
	pose_begin ();
	vec3 outpos = shadow_place (place (pose_position ()));
	gl_Position = kp_TransformPoint (outpos);
	v_fog_depth = kp_FogDepth (outpos);
}
