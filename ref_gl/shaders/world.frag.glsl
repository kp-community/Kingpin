uniform sampler2D u_tex, u_lm0, u_lm1, u_lm2, u_lm3;
uniform vec4 u_dl[MAX_DLIGHTS];	// xyz origin, w intensity (radius)
uniform vec4 u_dc[MAX_DLIGHTS];	// rgb colour, w = 1 when the light is negative (any channel < 0)
varying vec2 v_st, v_lm;
varying vec3 v_pos, v_s0, v_s1, v_s2, v_s3, v_vec0, v_vec1;
varying vec4 v_dli;
#ifdef PROPS
uniform vec3 u_prgb;
uniform vec4 u_penv;
uniform vec3 u_eye;
uniform sampler2D u_envtex;
#endif
float axis_dist (vec3 dp, vec3 axis)	// as R_AddDynamicLights: in world units, but under one luxel (16 units on the axis) never longer
{
	float d = abs (dot (dp, axis)), k = inversesqrt (dot (axis, axis));
	return floor (d >= 16.0 || k < 1.0 ? d * k : d);
}
void main ()
{
	vec4 base = texture2D (u_tex, v_st);
	vec3 bl = texture2D (u_lm0, v_lm).rgb * v_s0 + texture2D (u_lm1, v_lm).rgb * v_s1
		+ texture2D (u_lm2, v_lm).rgb * v_s2 + texture2D (u_lm3, v_lm).rgb * v_s3;
	bl *= 255.0;
	if (v_dli.x < 254.0)
	{
		vec3 n = normalize (cross (dFdx (v_pos), dFdy (v_pos)));
		for (int i = 0; i < 4; i++)
		{
			float li = v_dli[i];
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
			float sd = axis_dist (dp, v_vec0), td = axis_dist (dp, v_vec1);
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
	bl = max (bl, 0.0);
	float m = max (max (bl.r, bl.g), bl.b);
	if (m > 255.0)
		bl *= 255.0 / m;
#ifdef PROPS
	// a surface whose texture .props changed a value: lighting rgb, an environment reflection, highlights from its dynamic lights
	vec3 lit = base.rgb * (bl / 255.0) * u_prgb;
	vec3 nn = normalize (cross (dFdx (v_pos), dFdy (v_pos)));
	vec3 vv = normalize (u_eye - v_pos);
	if (dot (nn, vv) < 0.0)
		nn = -nn;
	if (u_penv.x > 0.0)
	{
		vec3 er = reflect (-vv, nn);
		float em = 2.0 * sqrt (er.x * er.x + er.y * er.y + (er.z + 1.0) * (er.z + 1.0));
		vec3 env = texture2D (u_envtex, er.xy / em + 0.5).rgb;
		lit = mix (lit, env * (bl / 255.0) * u_prgb * 2.0, u_penv.x);
	}
	if (u_penv.y > 0.0 && v_dli.x < 254.0)
	{
		for (int i = 0; i < 4; i++)
		{
			float li = v_dli[i];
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
	gl_FragColor = fog_apply (vec4 (lit, base.a));
#else
	gl_FragColor = fog_apply (vec4 (base.rgb * (bl / 255.0), base.a));
#endif
}
