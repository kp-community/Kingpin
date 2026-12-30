attribute vec3 a_nrm;
attribute vec4 a_tan;
attribute vec4 a_l0, a_l1;
varying vec2 v_st, v_lm;
varying vec3 v_pos, v_nrm;
varying vec4 v_tan, v_l0, v_l1;
void main ()
{
	vec4 eye = gl_ModelViewMatrix * gl_Vertex;
// the position the draw under it used, so the depths are equal
#ifdef OVER_STYLES
	gl_Position = ftransform ();
#else
	gl_Position = kp_FixedTransform ();
#endif
	v_st = gl_MultiTexCoord0.st;
	v_lm = gl_MultiTexCoord1.st;
	v_pos = gl_Vertex.xyz;
	v_nrm = a_nrm;
	v_tan = a_tan;
	v_l0 = a_l0;
	v_l1 = a_l1;
	fog_vertex (eye);
}
