// The style variants' light programs, fragment side: the fog as the style draw fades the face, the colour the light
// is multiplied by (the texture, times the .props' rgb where there is one), and the .props' highlight.
in float v_fogz;
float light_fog_fraction ()
{
	return kp_FogFraction (v_fogz);
}
#ifdef WL_PROPS
const float light_no_fall_off = 1.0e8;	// a range so long that props_highlight adds no fall-off of its own: the light arrives already faded
vec3 light_albedo ()
{
	return texture (s_tex0, v_st).rgb * u_prgb;
}
// the highlight of a light arriving with color, where the texture's .props asks for one
vec3 light_highlight (vec3 to_light, vec3 color, vec3 n, vec3 to_eye)
{
	if (u_penv.y <= 0.0)
		return vec3 (0.0);
	return props_highlight (to_light, light_no_fall_off, color, n, to_eye);
}
#else
vec3 light_albedo ()
{
	return texture (s_tex0, v_st).rgb;
}
vec3 light_highlight (vec3 to_light, vec3 color, vec3 n, vec3 to_eye)
{
	return vec3 (0.0);
}
#endif
