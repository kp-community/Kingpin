varying vec2 v_st, v_lm;
uniform sampler2D u_tex, u_lm;
uniform vec4 u_color;	// lighting rgb, opacity
uniform vec4 u_flow;	// s offset (tiles), time (seconds), 0, 0
uniform vec4 u_warp;	// amplitude s, t (tiles), frequency (radians per tile) for t, s; 0 = no warp
void main ()
{
	vec2 st = v_st + u_warp.xy * sin (vec2 (v_st.t * u_warp.w, v_st.s * u_warp.z) + u_flow.y);
	st.s += u_flow.x;
	vec4 t = texture2D (u_tex, st);
	vec3 l = texture2D (u_lm, v_lm).rgb;
	gl_FragColor = fog_apply (vec4 (t.rgb * l * u_color.rgb, t.a * u_color.a));
}
