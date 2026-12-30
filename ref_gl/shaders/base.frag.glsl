in vec2 v_st;
in vec4 v_color;
uniform sampler2D s_tex0;
void main ()
{
	vec4 c = v_color;
#ifdef GLE_TEXTURE
#ifdef GLE_REPLACE
	c = texture (s_tex0, v_st);
#else
	c *= texture (s_tex0, v_st);
#endif
#endif
	kp_AlphaTest (c.a);
	kp_FragColor = c;
}
