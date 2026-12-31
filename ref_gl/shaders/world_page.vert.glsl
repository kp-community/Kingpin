// Fixed function's position and fog depth; the texture's and the page's coordinates go on unchanged.
layout(location = 9) in vec4 a_tex_st;	// GLA_RW_TEX_ST and GLA_RW_PAGE_ST: (s, t, 0, 1)
layout(location = 10) in vec4 a_page_st;
out vec4 v_t0, v_t1;
out float v_fogz;
void main ()
{
	gl_Position = kp_FixedTransform ();
	v_t0 = a_tex_st;
	v_t1 = a_page_st;
	v_fogz = kp_FixedFogDepth ();
}
