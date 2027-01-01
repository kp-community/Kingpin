// A model with a pbr material: its pose, and the position, normal and texture coordinates for the pixel's shading.
out vec3 v_model_position;
out vec3 v_model_normal;
out vec2 v_st;
out float v_fog_depth;

void main ()
{
	pose_begin ();
	vec3 pos = pose_position ();
	vec3 n = pose_normal ();
#ifdef NORMAL_MAP
	tangent_varying (n);
#endif
	v_model_position = pos;
	v_model_normal = n;
	v_st = kp_TexCoord0;
	gl_Position = kp_TransformPoint (pos);
	v_fog_depth = kp_FogDepth (pos);
}
