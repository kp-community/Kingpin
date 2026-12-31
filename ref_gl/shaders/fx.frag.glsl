varying vec2 v_st;
varying vec4 v_col;
uniform sampler2D u_tex;
uniform vec4 u_tint;
#ifdef SOFT
uniform sampler2D u_depth;
uniform vec4 u_vp;	// the copied viewport: x, y, 1 / w, 1 / h
uniform float u_soft;
uniform float u_far;	// the view's far plane (r_farplane)
float eyez (float d)	// window depth (range 0..1) -> eye distance, near R_ZNEAR, far u_far (MYgluPerspective in R_SetupGL)
{
	const float n = 4.0;	// R_ZNEAR (gl_local.h)
	return n * u_far / (u_far - d * (u_far - n));
}
#endif
void main ()
{
	vec4 c = v_col;
#ifdef TEX
	c *= texture2D (u_tex, v_st);
#endif
	c *= u_tint;
#ifdef SOFT
	float scene = texture2D (u_depth, (gl_FragCoord.xy - u_vp.xy) * u_vp.zw).r;
	c.a *= clamp ((eyez (scene) - eyez (gl_FragCoord.z)) / u_soft, 0.0, 1.0);
#endif
	gl_FragColor = fog_apply (c);
}
