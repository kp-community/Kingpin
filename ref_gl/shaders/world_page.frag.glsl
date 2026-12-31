// The page variants' fragment stage: a face as fixed function's two texture units drew it.
in float v_fogz;
uniform sampler2D s_tex0, s_tex1;	// the texture and the lightmap page
uniform int u_page_mode;	// rwpagemode_t: 0 unit 1's texture environment, 1 GL_ADD, 2 unit 1 off
in vec4 v_t0, v_t1;
in float v_colour_alpha;	// the alpha GL_REPLACE keeps when the texture has no alpha channel; -1: it has one
// unit 0, GL_REPLACE
vec4 texture_unit ()
{
	vec4 c = kp_FixedTexture (s_tex0, v_t0);
	if (v_colour_alpha >= 0.0)
		c.a = v_colour_alpha;
	return c;
}
// unit 1's texture environment: the page alone in the program WL_PAGE_ONLY builds, else the texture times the page
#ifdef WL_PAGE_ONLY
vec4 page_env (vec4 c, vec4 page)
{
	c.rgb = page.rgb;	// GL_REPLACE: the page has no alpha channel, so the alpha stays
	return c;
}
#else
vec4 page_env (vec4 c, vec4 page)
{
	return c * page;	// GL_MODULATE
}
#endif
// unit 1 on unit 0's colour c, by u_page_mode
vec4 page_unit (vec4 c)
{
	vec4 page = kp_FixedTexture (s_tex1, v_t1);
	if (u_page_mode == 0)
		return page_env (c, page);
	if (u_page_mode == 1)
		return vec4 (min (c.rgb + page.rgb, 1.0), c.a * page.a);	// GL_ADD
	return c;
}
void main ()
{
	vec4 c = page_unit (texture_unit ());
	kp_AlphaTest (c.a);
	kp_FragColor = kp_FixedFog (c, v_fogz);
}
