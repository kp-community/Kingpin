// Pixel 0: each block member and kp_Model compared with the same value sent as a plain uniform. Pixels 1 and 2: kp_Fog
// and kp_FixedFog of one colour.
uniform mat4 t_projection, t_view, t_view_projection, t_model;
uniform vec4 t_fog_color, t_misc, t_viewport;
vec4 block_matches ()
{
	bool matrices = kp_Projection == t_projection && kp_View == t_view && kp_ViewProjection == t_view_projection;
	bool values = kp_FogColor == t_fog_color && vec4 (kp_FogDensity, kp_FogOn, kp_Time, kp_FogExp2) == t_misc
		&& kp_Viewport == t_viewport;
	return vec4 (matrices ? 1.0 : 0.0, values ? 1.0 : 0.0, kp_Model == t_model ? 1.0 : 0.0, 1.0);
}
void main ()
{
	if (gl_FragCoord.x < 1.0)
		kp_FragColor = block_matches ();
	else if (gl_FragCoord.x < 2.0)
		kp_FragColor = kp_Fog (vec4 (1.0, 0.5, 0.25, 1.0), 2.0);
	else
		kp_FragColor = kp_FixedFog (vec4 (1.0, 0.5, 0.25, 1.0), 2.0);
}
