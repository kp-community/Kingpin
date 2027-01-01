out vec2 v_st;
out vec4 v_color;
#ifdef GLE_FOG
out float v_fog_depth;
#endif
void main ()
{
#ifdef GLE_FOG
	gl_Position = kp_FixedTransform ();
	v_fog_depth = kp_FixedFogDepth ();
#else
	gl_Position = kp_Transform ();
#endif
	v_st = kp_TexCoord0;
	v_color = clamp (kp_Color, 0.0, 1.0);
}
