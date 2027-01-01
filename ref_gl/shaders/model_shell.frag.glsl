// A shell: the vertex colour, with no texture.
in vec4 v_color;
in float v_fog_depth;

void main ()
{
	kp_AlphaTest (v_color.a);
	kp_FragColor = kp_Fog (v_color, v_fog_depth);
}
