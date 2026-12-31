varying vec2 v_st, v_lm;
void main ()
{
	vec4 eye = gl_ModelViewMatrix * gl_Vertex;
	gl_Position = ftransform ();
	v_st = gl_MultiTexCoord0.st;
	v_lm = gl_MultiTexCoord1.st;
	fog_vertex (eye);
}
