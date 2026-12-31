in float v_fogz;
uniform vec3 u_col;
// how much of a glow the fog lets through at this depth: all of it with the fog off
float fog_transmittance (float fogdepth)
{
	return mix (1.0, clamp (exp (-kp_FogDensity * fogdepth), 0.0, 1.0), kp_FogOn);
}
void main ()
{
	kp_FragColor = vec4 (u_col * fog_transmittance (v_fogz), 0.0);
}
