// The page variants' fragment stage: the face's colour (world_page_color.frag.glsl), alpha-tested and fogged.
in float v_fogz;
void main ()
{
	vec4 c = world_color ();
	kp_AlphaTest (c.a);
	kp_FragColor = kp_FixedFog (c, v_fogz);
}
