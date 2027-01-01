// The style variants' place: the position, and what the fragment stage's light needs. Their light programs call the
// same place_color, so a light lands at the depth the style draw gave the face.
layout(location = 9) in vec4 a_tex_st;	// GLA_RW_TEX_ST and GLA_RW_PAGE_ST: (s, t, 0, 1)
layout(location = 10) in vec4 a_page_st;
out float v_fogz;
layout(location = 7) in vec4 a_styles;	// GLA_LM_STYLES: the surface's four style numbers (255 none, 254 fullbright, no data)
layout(location = 8) in vec4 a_lights;	// GLA_LM_LIGHTS: up to four dynamic light indices (255 none)
layout(location = 2) in vec3 a_axis_s;	// GLA_LM_AXIS_S and GLA_LM_AXIS_T: the lightmap's axes (R_LightmapVecs)
layout(location = 12) in vec3 a_axis_t;
uniform vec3 u_ls[256];	// lightstyle rgb * gl_modulate
out vec2 v_st, v_lm;
out vec3 v_pos, v_s0, v_s1, v_s2, v_s3, v_axis_s, v_axis_t;
out vec4 v_lights;
vec3 style (float s)
{
	int i = int (s + 0.5);
	return i >= 255 ? vec3 (0.0) : u_ls[i];
}
// what the fragment stage's light needs: the four styles' colours, the dynamic lights and the lightmap's axes
void pass_light ()
{
	v_lm = a_page_st.xy;
	v_pos = kp_Position;
	v_s0 = style (a_styles.x);
	v_s1 = style (a_styles.y);
	v_s2 = style (a_styles.z);
	v_s3 = style (a_styles.w);
	v_lights = a_lights;
	v_axis_s = a_axis_s;
	v_axis_t = a_axis_t;
}
// the position, the texture's coordinates, the light and the fog depth
void place_color ()
{
	gl_Position = kp_Transform ();
	v_st = a_tex_st.xy;
	pass_light ();
	v_fogz = kp_FogDepth (kp_Position);
}
