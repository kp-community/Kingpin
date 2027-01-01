// A model with a pbr material: its pose, and the position, normal and texture coordinates for the pixel's shading.
varying vec3 v_model_position;
varying vec3 v_model_normal;
varying vec2 v_st;

invariant gl_Position;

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
	v_st = a_texcoord0;
	gl_Position = gl_ModelViewProjectionMatrix * vec4 (pos, 1.0);
	fog_vertex (gl_ModelViewMatrix * vec4 (pos, 1.0));
}
