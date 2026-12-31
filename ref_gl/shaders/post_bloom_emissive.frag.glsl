varying float v_fogz;
uniform float u_fogon;
uniform vec3 u_col;
void main ()
{
	float g = mix (1.0, clamp (exp (-gl_Fog.density * v_fogz), 0.0, 1.0), u_fogon);
	gl_FragColor = vec4 (u_col * g, 0.0);
}
