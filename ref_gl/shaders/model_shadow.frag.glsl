// A planar shadow: black with the shadow's alpha.
uniform float u_alpha;
in float v_fog_depth;

void main ()
{
	vec4 c = vec4 (0.0, 0.0, 0.0, u_alpha);
	kp_AlphaTest (c.a);
	kp_FragColor = kp_Fog (c, v_fog_depth);
}
