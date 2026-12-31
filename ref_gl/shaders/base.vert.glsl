out vec2 v_st;
out vec4 v_color;
void main ()
{
	gl_Position = kp_Transform ();
	v_st = kp_TexCoord0;
	v_color = clamp (kp_Color, 0.0, 1.0);
}
