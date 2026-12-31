layout(location = 9) in vec4 a_tex_st;	// GLA_RW_TEX_ST: (s, t, 0, 1)
uniform float u_strength;
out vec4 v_st;
out vec4 v_colour;
out float v_fogz;
// the position the draw under this one used, so the depths are equal: OVER_STYLES when that was the styles program
#ifdef OVER_STYLES
vec4 position_under () { return kp_Transform (); }
#else
vec4 position_under () { return kp_FixedTransform (); }
#endif
void main ()
{
	gl_Position = position_under ();
	v_st = a_tex_st;
	v_colour = vec4 (1.0, 1.0, 1.0, clamp (u_strength, 0.0, 1.0));	// clamped as fixed function clamps a vertex colour
	v_fogz = kp_FixedFogDepth ();
}
