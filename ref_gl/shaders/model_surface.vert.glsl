// A lit model, its shell and its reflection pass.
out float v_fog_depth;

void main ()
{
	pose_begin ();
	vec3 pos = pose_position ();
	vec3 outpos = place (pos);
	surface_color_varyings (pos, safe_normalize (pose_normal ()));
	gl_Position = kp_TransformPoint (outpos);
	v_fog_depth = kp_FogDepth (outpos);
}
