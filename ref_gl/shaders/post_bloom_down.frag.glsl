// level i -> i + 1: the 13-tap filter of Jimenez 2014 (Call of Duty: Advanced Warfare)
uniform sampler2D u_src;
uniform float u_inv[2];	// 1 / source size
varying vec2 v_uv;
vec3 T (float x, float y)
{
	return texture2D (u_src, v_uv + vec2 (x, y) * vec2 (u_inv[0], u_inv[1])).rgb;
}
void main ()
{
	vec3 c = T (0.0, 0.0) * 0.125;
	c += (T (-2.0, 2.0) + T (2.0, 2.0) + T (-2.0, -2.0) + T (2.0, -2.0)) * 0.03125;
	c += (T (0.0, 2.0) + T (-2.0, 0.0) + T (2.0, 0.0) + T (0.0, -2.0)) * 0.0625;
	c += (T (-1.0, 1.0) + T (1.0, 1.0) + T (-1.0, -1.0) + T (1.0, -1.0)) * 0.125;
	gl_FragColor = vec4 (c, 0.0);
}
