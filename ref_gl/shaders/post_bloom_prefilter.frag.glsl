// scene -> level 1: the mean of each 2 x 2 block of scene texels, each thresholded first (soft knee) on its largest channel
uniform sampler2D s_tex2;
uniform vec2 u_inv;	// 1 / scene size
uniform vec2 u_org;	// the view's bottom-left texel in the scene
uniform vec2 u_thr;	// threshold, knee
// what of a colour is above the threshold: nothing below threshold - knee, a smooth start up to threshold + knee
vec3 threshold (vec3 c)
{
	float b = max (c.r, max (c.g, c.b));
	float s = clamp (b - u_thr.x + u_thr.y, 0.0, 2.0 * u_thr.y);
	s = s * s / (4.0 * u_thr.y + 1e-5);
	return c * (max (s, b - u_thr.x) / max (b, 1e-5));
}
// the scene texel t, thresholded
vec3 pick (vec2 t)
{
	return threshold (texture (s_tex2, (t + 0.5) * u_inv).rgb);
}
// the mean of the 2 x 2 block whose bottom-left texel is p
vec3 block_mean (vec2 p)
{
	return 0.25 * (pick (p) + pick (p + vec2 (1.0, 0.0)) + pick (p + vec2 (0.0, 1.0)) + pick (p + vec2 (1.0, 1.0)));
}
void main ()
{
	vec2 p = floor (gl_FragCoord.xy) * 2.0 + u_org;
	kp_FragColor = vec4 (block_mean (p), 0.0);
}
