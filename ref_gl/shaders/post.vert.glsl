out vec2 v_uv;
void main ()
{
	gl_Position = vec4 (kp_Position.xy, 0.0, 1.0);
	v_uv = kp_TexCoord0;
}
