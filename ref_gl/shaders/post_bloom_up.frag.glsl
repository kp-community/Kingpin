// level i + 1 -> added onto level i: a 3 x 3 tent, times the level's weight
uniform sampler2D u_src;
uniform float u_inv[2];	// 1 / source size
uniform float u_gain;
varying vec2 v_uv;
vec3 T (float x, float y)
{
	return texture2D (u_src, v_uv + vec2 (x, y) * vec2 (u_inv[0], u_inv[1])).rgb;
}
void main ()
{
	vec3 c = T (0.0, 0.0) * 4.0;
	c += (T (-1.0, 0.0) + T (1.0, 0.0) + T (0.0, -1.0) + T (0.0, 1.0)) * 2.0;
	c += T (-1.0, -1.0) + T (1.0, -1.0) + T (-1.0, 1.0) + T (1.0, 1.0);
	gl_FragColor = vec4 (c * (u_gain / 16.0), 0.0);
}
