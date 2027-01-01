// A shadow cell's depth: the surface's place through the cell's matrices; the texture's coordinates go on for a fence.
layout(location = 9) in vec4 a_tex_st;	// GLA_RW_TEX_ST: (s, t, 0, 1)
out vec2 v_st;
void main ()
{
	gl_Position = kp_Transform ();
	v_st = a_tex_st.xy;
}
