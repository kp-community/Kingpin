varying vec2 v_uv;
void main ()
{
	gl_Position = vec4 (gl_Vertex.xy, 0.0, 1.0);
	v_uv = gl_MultiTexCoord0.xy;
}
