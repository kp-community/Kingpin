// The style variants' fragment stage: the face's colour (world_styles_color.frag.glsl), alpha-tested and fogged.
in float v_fogz;
void main ()
{
	vec4 c = world_color ();
	kp_AlphaTest (c.a);
	kp_FragColor = kp_Fog (c, v_fogz);
}
