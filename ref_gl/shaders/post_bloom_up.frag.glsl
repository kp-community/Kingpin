// level i + 1 -> added onto level i: a 3 x 3 tent, times the level's weight
uniform sampler2D s_tex2;
uniform vec2 u_inv;	// 1 / source size
uniform float u_gain;
in vec2 v_uv;
// the source, x and y source texels from this pixel
vec3 tap (float x, float y)
{
	return texture (s_tex2, v_uv + vec2 (x, y) * u_inv).rgb;
}
// the tent's weighted sum: its weights add up to 16
vec3 tent ()
{
	vec3 sum = tap (0.0, 0.0) * 4.0;
	sum += (tap (-1.0, 0.0) + tap (1.0, 0.0) + tap (0.0, -1.0) + tap (0.0, 1.0)) * 2.0;
	sum += tap (-1.0, -1.0) + tap (1.0, -1.0) + tap (-1.0, 1.0) + tap (1.0, 1.0);
	return sum;
}
void main ()
{
	kp_FragColor = vec4 (tent () * (u_gain / 16.0), 0.0);
}
