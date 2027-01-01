// A planar shadow: black with the shadow's alpha.
uniform float u_alpha;

void main ()
{
	gl_FragColor = fog_apply (vec4 (0.0, 0.0, 0.0, u_alpha));
}
