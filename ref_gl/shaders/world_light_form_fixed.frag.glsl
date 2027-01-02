// The page variants' light programs, fragment side: the fog as the page draw fades the face, and the colour the light
// is multiplied by (the texture; gl_lightmap 1 shows the page alone, so its light has no texture to take). A page
// variant has no highlight.
in float v_fogz;
float light_fog_fraction ()
{
	return kp_FixedFogFraction (v_fogz);
}
#ifdef WL_PAGE_ONLY
vec3 light_albedo ()
{
	return vec3 (1.0);
}
#else
vec3 light_albedo ()
{
	return texture_unit ().rgb;
}
#endif
vec3 light_highlight (vec3 to_light, vec3 color, vec3 n, vec3 to_eye)
{
	return vec3 (0.0);
}
