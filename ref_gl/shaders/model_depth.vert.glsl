// A model's depth in a shadow cell: its pose, placed as the base draw placed it, and the skin's coordinate for the
// alpha mask.
out vec2 v_st;

void main ()
{
	pose_begin ();
	vec3 pos = pose_position ();
	v_st = texcoords (pos);
	gl_Position = kp_TransformPoint (place (pos));
}
