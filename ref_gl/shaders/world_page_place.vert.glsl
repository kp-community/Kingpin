// The page variants' place: fixed function's position and fog depth, with the texture's and the page's coordinates
// unchanged. Their light programs call the same place_color, so a light lands at the depth the page draw gave the face.
layout(location = 9) in vec4 a_tex_st;	// GLA_RW_TEX_ST and GLA_RW_PAGE_ST: (s, t, 0, 1)
layout(location = 10) in vec4 a_page_st;
out vec4 v_t0, v_t1;
out float v_fogz;
void place_color ()
{
	gl_Position = kp_FixedTransform ();
	v_t0 = a_tex_st;
	v_t1 = a_page_st;
	v_fogz = kp_FixedFogDepth ();
}
