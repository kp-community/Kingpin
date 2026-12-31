// The sky box: its texture alone, as GL_REPLACE drew it, never fogged.
uniform sampler2D s_tex0;
in vec4 v_t0;
void main ()
{
	kp_FragColor = kp_FixedTexture (s_tex0, v_t0);
}
