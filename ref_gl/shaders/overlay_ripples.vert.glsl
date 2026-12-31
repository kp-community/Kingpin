varying vec2 v_st, v_lm;
varying vec3 v_pos;
void main ()
{
	vec4 eye = gl_ModelViewMatrix * gl_Vertex;
	gl_Position = ftransform ();
	v_st = gl_MultiTexCoord0.st;
	v_lm = gl_MultiTexCoord1.st;
	v_pos = gl_Vertex.xyz;
	fog_vertex (eye);
}
