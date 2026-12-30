uniform vec4 t_color;
void main ()
{
	kp_AlphaTest (t_color.a);
	kp_FragColor = t_color;
}
