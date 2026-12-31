varying vec2 v_st;
varying vec4 v_col;
void main ()
{
	vec4 eye = gl_ModelViewMatrix * gl_Vertex;
	gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
	v_st = gl_MultiTexCoord0.st;
	v_col = gl_Color;
	fog_vertex (eye);
}
