// the composite into the window: the scene texel at this pixel (nearest, 1:1), with the bloom added (BLOOM), or the
// bloom alone (ADD)
uniform sampler2D u_scene;
uniform float u_inv[2];	// 1 / scene size
#if defined (BLOOM) || defined (ADD)
uniform sampler2D u_bloom;
uniform vec4 u_view;	// the view rectangle: x, y, 1 / width, 1 / height (window pixels)
uniform float u_str;	// strength / the sum of the level weights
#endif
void main ()
{
#ifdef ADD
	gl_FragColor = vec4 (texture2D (u_bloom, (gl_FragCoord.xy - u_view.xy) * u_view.zw).rgb * u_str, 0.0);
#else
	vec4 c = texture2D (u_scene, gl_FragCoord.xy * vec2 (u_inv[0], u_inv[1]));
#ifdef BLOOM
	c.rgb += texture2D (u_bloom, (gl_FragCoord.xy - u_view.xy) * u_view.zw).rgb * u_str;
#endif
	gl_FragColor = c;
#endif
}
