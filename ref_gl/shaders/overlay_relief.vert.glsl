attribute vec3 a_nrm;
attribute vec4 a_tan;
attribute vec4 a_l0, a_l1;
varying vec2 v_st, v_lm;
varying vec3 v_pos, v_nrm;
varying vec4 v_tan, v_l0, v_l1;
// the position the draw under this one used, so the depths are equal: OVER_STYLES when that was the styles program
#ifdef OVER_STYLES
vec4 position_under () { return ftransform (); }
#else
vec4 position_under () { return kp_FixedTransform (); }
#endif
void main ()
{
	vec4 eye = gl_ModelViewMatrix * gl_Vertex;
	gl_Position = position_under ();
	v_st = gl_MultiTexCoord0.st;
	v_lm = gl_MultiTexCoord1.st;
	v_pos = gl_Vertex.xyz;
	v_nrm = a_nrm;
	v_tan = a_tan;
	v_l0 = a_l0;
	v_l1 = a_l1;
	fog_vertex (eye);
}
