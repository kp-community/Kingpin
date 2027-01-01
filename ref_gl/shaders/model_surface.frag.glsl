// A lit model and its reflection pass.
in float v_fog_depth;

void main ()
{
	vec4 texel;
	vec3 f0;
	vec4 c = surface_color (material_front (), texel, f0);
	kp_AlphaTest (c.a);
	kp_FragColor = kp_Fog (c, v_fog_depth);
}
