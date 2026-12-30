layout(location = 9) in vec4 a_tex_st;	// GLA_RW_TEX_ST: (s, t, 0, 1)
uniform float u_strength;
out vec4 v_st;
out vec4 v_colour;
out float v_fogz;
void main ()
{
#ifdef OVER_STYLES
	gl_Position = kp_Transform ();
#else
	gl_Position = kp_FixedTransform ();
#endif
	v_st = a_tex_st;
	v_colour = vec4 (1.0, 1.0, 1.0, clamp (u_strength, 0.0, 1.0));	// clamped as fixed function clamps a vertex colour
	v_fogz = kp_FixedFogDepth ();
}
