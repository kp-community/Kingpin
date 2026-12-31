// the composite into the window: the scene texel at this pixel (nearest, 1:1), with the bloom added (BLOOM), or the
// bloom alone (ADD)
uniform sampler2D s_tex2;	// the scene
uniform vec2 u_inv;	// 1 / scene size
vec4 scene ()
{
	return texture (s_tex2, gl_FragCoord.xy * u_inv);
}
#if defined (BLOOM) || defined (ADD)
uniform sampler2D s_tex3;	// the bloom
uniform vec4 u_view;	// the view rectangle: x, y, 1 / width, 1 / height (window pixels)
uniform float u_str;	// strength / the sum of the level weights
// the bloom at this pixel, before its strength
vec3 bloom ()
{
	return texture (s_tex3, (gl_FragCoord.xy - u_view.xy) * u_view.zw).rgb;
}
#endif
#if defined (ADD)
vec4 composite ()
{
	return vec4 (bloom () * u_str, 0.0);
}
#elif defined (BLOOM)
vec4 composite ()
{
	vec4 c = scene ();
	c.rgb += bloom () * u_str;
	return c;
}
#else
vec4 composite ()
{
	return scene ();
}
#endif
void main ()
{
	kp_FragColor = composite ();
}
