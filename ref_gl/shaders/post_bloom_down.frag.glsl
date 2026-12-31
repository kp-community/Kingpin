// level i -> i + 1: the 13-tap filter of Jimenez 2014 (Call of Duty: Advanced Warfare)
uniform sampler2D s_tex2;
uniform vec2 u_inv;	// 1 / source size
in vec2 v_uv;
// the source, x and y source texels from this pixel
vec3 tap (float x, float y)
{
	return texture (s_tex2, v_uv + vec2 (x, y) * u_inv).rgb;
}
vec3 downsample ()
{
	vec3 sum = tap (0.0, 0.0) * 0.125;
	sum += (tap (-2.0, 2.0) + tap (2.0, 2.0) + tap (-2.0, -2.0) + tap (2.0, -2.0)) * 0.03125;
	sum += (tap (0.0, 2.0) + tap (-2.0, 0.0) + tap (2.0, 0.0) + tap (0.0, -2.0)) * 0.0625;
	sum += (tap (-1.0, 1.0) + tap (1.0, 1.0) + tap (-1.0, -1.0) + tap (1.0, -1.0)) * 0.125;
	return sum;
}
void main ()
{
	kp_FragColor = vec4 (downsample (), 0.0);
}
