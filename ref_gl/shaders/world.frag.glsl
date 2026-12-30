in float v_fogz;
#ifdef WL_STYLES
uniform sampler2D s_tex0, s_tex1, s_tex2, s_tex3, s_tex4;	// the texture, then the four style pages
uniform vec4 u_dl[MAX_DLIGHTS];	// xyz origin, w intensity (radius)
uniform vec4 u_dc[MAX_DLIGHTS];	// rgb colour, w = 1 when the light is negative (any channel < 0)
in vec2 v_st, v_lm;
in vec3 v_pos, v_s0, v_s1, v_s2, v_s3, v_axis_s, v_axis_t;
in vec4 v_lights;
#ifdef WL_PROPS
uniform sampler2D s_tex5;	// the environment image
uniform vec3 u_prgb;
uniform vec4 u_penv;
uniform vec3 u_eye;
#endif
float axis_dist (vec3 dp, vec3 axis)	// as R_AddDynamicLights: in world units, but under one luxel (16 units on the axis) never longer
{
	float d = abs (dot (dp, axis)), k = inversesqrt (dot (axis, axis));
	return floor (d >= 16.0 || k < 1.0 ? d * k : d);
}
vec3 world_light ()	// the style pages' light and the dynamic lights, 0 .. 255 a channel
{
	vec3 bl = texture (s_tex1, v_lm).rgb * v_s0 + texture (s_tex2, v_lm).rgb * v_s1
		+ texture (s_tex3, v_lm).rgb * v_s2 + texture (s_tex4, v_lm).rgb * v_s3;
	bl *= 255.0;
	if (v_lights.x < 254.0)
	{
		vec3 n = normalize (cross (dFdx (v_pos), dFdy (v_pos)));
		for (int i = 0; i < 4; i++)
		{
			float li = v_lights[i];
			if (li > 254.0)
				break;
			int k = int (li + 0.5);
			vec4 L = u_dl[k];
			vec4 C = u_dc[k];
			vec3 d = L.xyz - v_pos;
			float fdist = dot (d, n);
			float frad = L.w - abs (fdist);
			if (frad < 0.0)
				continue;
			vec3 dp = d - n * fdist;
			float sd = axis_dist (dp, v_axis_s), td = axis_dist (dp, v_axis_t);
			float fd = sd > td ? sd + floor (td * 0.5) : td + floor (sd * 0.5);
			if (fd >= frad)
				continue;
			float f = (frad - fd) / frad;
			f = f * f;
			if (C.w > 0.5)
				bl -= floor (max (-(C.rgb * bl * f), 0.0));
			else
				bl = min (C.rgb * (f * 255.0) + bl, vec3 (255.0));
		}
	}
	return bl;
}
#else
uniform sampler2D s_tex0, s_tex1;	// the texture and the lightmap page
uniform int u_page_mode;	// rwpagemode_t: 0 unit 1's texture environment, 1 GL_ADD, 2 unit 1 off
in vec4 v_t0, v_t1;
in float v_colour_alpha;	// the alpha GL_REPLACE keeps when the texture has no alpha channel; -1: it has one
#endif
void main ()
{
#ifdef WL_STYLES
	vec4 base = texture (s_tex0, v_st);
	vec3 bl = max (world_light (), 0.0);
	float m = max (max (bl.r, bl.g), bl.b);
	if (m > 255.0)
		bl *= 255.0 / m;
#ifdef WL_PROPS
	// lighting rgb, an environment reflection and highlights from the dynamic lights, as the texture's .props asks
	vec3 lit = base.rgb * (bl / 255.0) * u_prgb;
	vec3 nn = normalize (cross (dFdx (v_pos), dFdy (v_pos)));
	vec3 vv = normalize (u_eye - v_pos);
	if (dot (nn, vv) < 0.0)
		nn = -nn;
	if (u_penv.x > 0.0)
	{
		vec3 er = reflect (-vv, nn);
		float em = 2.0 * sqrt (er.x * er.x + er.y * er.y + (er.z + 1.0) * (er.z + 1.0));
		vec3 env = texture (s_tex5, er.xy / em + 0.5).rgb;
		lit = mix (lit, env * (bl / 255.0) * u_prgb * 2.0, u_penv.x);
	}
	if (u_penv.y > 0.0 && v_lights.x < 254.0)
	{
		for (int i = 0; i < 4; i++)
		{
			float li = v_lights[i];
			if (li > 254.0)
				break;
			int k = int (li + 0.5);
			if (u_dc[k].w > 0.5)
				continue;
			vec3 d = u_dl[k].xyz - v_pos;
			float dist = max (length (d), 1.0);
			float att = clamp ((u_dl[k].w - dist) / u_dl[k].w, 0.0, 1.0);
			vec3 hh = normalize (d / dist + vv);
			lit += u_dc[k].rgb * (att * att * pow (max (dot (nn, hh), 0.0), u_penv.z) * step (0.0, dot (nn, d)));
		}
	}
	vec4 c = vec4 (lit, base.a);
#else
	vec4 c = vec4 (base.rgb * (bl / 255.0), base.a);
#endif
	kp_AlphaTest (c.a);
	kp_FragColor = kp_Fog (c, v_fogz);
#else
	vec4 c = kp_FixedTexture (s_tex0, v_t0);	// unit 0, GL_REPLACE
	vec4 page = kp_FixedTexture (s_tex1, v_t1);
	if (v_colour_alpha >= 0.0)
		c.a = v_colour_alpha;
	if (u_page_mode == 0)
#ifdef WL_PAGE_ONLY
		c.rgb = page.rgb;	// unit 1, GL_REPLACE: the page has no alpha channel, so the alpha stays
#else
		c *= page;	// unit 1, GL_MODULATE
#endif
	else if (u_page_mode == 1)
		c = vec4 (min (c.rgb + page.rgb, 1.0), c.a * page.a);	// unit 1, GL_ADD
	kp_AlphaTest (c.a);
	kp_FragColor = kp_FixedFog (c, v_fogz);
#endif
}
