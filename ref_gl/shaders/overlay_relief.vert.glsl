attribute vec3 a_nrm;
attribute vec4 a_tan;
attribute vec4 a_l0, a_l1;
varying vec2 v_st, v_lm;
varying vec3 v_pos, v_nrm;
varying vec4 v_tan, v_l0, v_l1;
void main ()
{
	vec4 eye = gl_ModelViewMatrix * gl_Vertex;
// the position the draw under it used, so the depths are equal: the style variants' ftransform, or the page
// variants' fused product (kp_FixedTransform's)
#if defined (KP_FMA) && !defined (OVER_STYLES)
	gl_Position = fma (gl_ModelViewProjectionMatrix[3], vec4 (gl_Vertex.w), fma (gl_ModelViewProjectionMatrix[2], vec4 (gl_Vertex.z), fma (gl_ModelViewProjectionMatrix[1], vec4 (gl_Vertex.y), gl_ModelViewProjectionMatrix[0] * gl_Vertex.x)));
#else
	gl_Position = ftransform ();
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
