// scene -> level 1: the mean of each 2 x 2 block of scene texels, each thresholded first (soft knee) on its largest channel
uniform sampler2D u_src;
uniform float u_inv[2];	// 1 / scene size
uniform float u_org[2];	// the view's bottom-left texel in the scene
uniform float u_thr[2];	// threshold, knee
vec3 pick (vec2 t)
{
	vec3 c = texture2D (u_src, (t + 0.5) * vec2 (u_inv[0], u_inv[1])).rgb;
	float b = max (c.r, max (c.g, c.b));
	float s = clamp (b - u_thr[0] + u_thr[1], 0.0, 2.0 * u_thr[1]);
	s = s * s / (4.0 * u_thr[1] + 1e-5);
	return c * (max (s, b - u_thr[0]) / max (b, 1e-5));
}
void main ()
{
	vec2 p = floor (gl_FragCoord.xy) * 2.0 + vec2 (u_org[0], u_org[1]);
	gl_FragColor = vec4 (0.25 * (pick (p) + pick (p + vec2 (1.0, 0.0)) + pick (p + vec2 (0.0, 1.0)) + pick (p + vec2 (1.0, 1.0))), 0.0);
}
