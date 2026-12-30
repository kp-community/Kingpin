in float v_fogz;
uniform vec3 u_col;
void main ()
{
	float g = mix (1.0, clamp (exp (-kp_FogDensity * v_fogz), 0.0, 1.0), kp_FogOn);
	kp_FragColor = vec4 (u_col * g, 0.0);
}
