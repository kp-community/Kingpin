// The scene lights' pass over a lit model: the base draw's colour, position and fog, and the world position and normal
// the lights are read at.
out float v_fog_depth;
out vec3 v_world_position;
out vec3 v_world_normal;

void main ()
{
	pose_begin ();
	vec3 pos = pose_position ();
	vec3 outpos = place (pos);
	vec3 n = safe_normalize (pose_normal ());
	surface_color_varyings (pos, n);
	v_world_position = (kp_Model * vec4 (outpos, 1.0)).xyz;
	v_world_normal = mat3 (kp_Model) * n;
	gl_Position = kp_TransformPoint (outpos);
	v_fog_depth = kp_FogDepth (outpos);
}
