out vec2 v_st;
void main ()
{
	v_st = kp_TexCoord0;
	gl_Position = vec4 (kp_Position.xy, 0.0, 1.0);
}
