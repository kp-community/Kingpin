// A shadow cell's depth: nothing is written but the depth; a fence's texels that its alpha test refuses leave none.
uniform sampler2D s_tex0;
in vec2 v_st;
void main ()
{
	float alpha = texture (s_tex0, v_st).a;
	kp_AlphaTest (alpha);
	kp_FragColor = vec4 (0.0, 0.0, 0.0, alpha);
}
