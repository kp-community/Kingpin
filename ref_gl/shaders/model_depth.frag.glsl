// A model's depth in a shadow cell: nothing is written but the depth, and a texel the skin's alpha mask refuses
// leaves none.
uniform sampler2D s_tex0;
in vec2 v_st;

void main ()
{
	float alpha = texture (s_tex0, base_texcoord (v_st)).a;
	kp_AlphaTest (alpha);
	kp_FragColor = vec4 (0.0, 0.0, 0.0, alpha);
}
