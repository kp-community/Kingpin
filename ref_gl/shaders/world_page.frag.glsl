// The page variants' fragment stage: a face as fixed function's two texture units drew it.
uniform sampler2D s_tex0, s_tex1;	// the texture and the lightmap page
uniform vec4 u_colour;	// the face's colour, each part 0..1
uniform int u_page_mode;	// rwpagemode_t: 0 unit 1's texture environment, 1 GL_ADD, 2 GL_ADD on an intensity page, 3 unit 1 off
in vec4 v_t0, v_t1;
in float v_fogz;
// unit 0, GL_MODULATE: the texture times the colour
vec4 texture_unit ()
{
	return kp_FixedTexture (s_tex0, v_t0) * u_colour;
}
// unit 1's texture environment: the texture times the page; in the page-only variant the page instead, with the
// page's alpha when its format has one
#ifdef WL_PAGE_ONLY
uniform int u_page_has_alpha;	// 1: the page format has an alpha channel (gl_monolightmap A, C, I)
vec4 page_env (vec4 c, vec4 page)
{
	c.rgb = page.rgb;
	if (u_page_has_alpha != 0)
		c.a = page.a;
	return c;
}
#else
vec4 page_env (vec4 c, vec4 page)
{
	return c * page;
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
	if (u_page_mode == 2)
		return min (c + page, 1.0);	// GL_ADD on an intensity page: the alpha is added too
	return c;
}
void main ()
{
	vec4 c = page_unit (texture_unit ());
	kp_AlphaTest (c.a);
	kp_FragColor = kp_FixedFog (c, v_fogz);
}
