uniform sampler2D s_tex0;
in vec4 v_st;
in vec4 v_colour;
in float v_fogz;
void main ()
{
	vec4 c = kp_FixedTexture (s_tex0, v_st) * v_colour;	// GL_MODULATE
	kp_AlphaTest (c.a);
	kp_FragColor = kp_FixedFog (c, v_fogz);
}
