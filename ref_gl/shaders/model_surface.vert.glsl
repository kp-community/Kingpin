// A lit model, its shell and its reflection pass.
uniform float u_alpha;
out vec4 v_color;
out vec2 v_st;
out float v_fog_depth;
#ifdef GLTF_MATERIAL
out vec4 v_back_color;
#endif

void main ()
{
	pose_begin ();
	vec3 pos = pose_position ();
	vec3 outpos = place (pos);
	vec3 n = safe_normalize (pose_normal ());
	vec3 c = dlights_add (light_front (n), pos, n);
	v_color = reflection_color (clamp (vec4 (c, u_alpha), 0.0, 1.0));
	v_st = texcoords (pos);
#ifdef GLTF_MATERIAL
	v_back_color = clamp (vec4 (dlights_add (light_back (n), pos, n), u_alpha), 0.0, 1.0);
#endif
#ifdef HIGHLIGHT
	highlight_varyings (pos, n);
#endif
	gl_Position = kp_TransformPoint (outpos);
	v_fog_depth = kp_FogDepth (outpos);
}
