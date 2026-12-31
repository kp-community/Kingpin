in vec2 v_st;
in vec4 v_color;
uniform sampler2D s_tex0;
uniform float u_alpharef;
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
#if defined (GLE_ATEST) && defined (GLE_DISCARD)
	if (!(c.a > u_alpharef))
		discard;
#endif
	kp_FragColor = c;
}
