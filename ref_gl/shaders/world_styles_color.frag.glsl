// The style variants' colour: a face lit from its four style pages and the dynamic lights, before the alpha test and the
// fog; WL_PROPS adds a texture's .props.
uniform sampler2D s_tex0, s_tex1, s_tex2, s_tex3, s_tex4;	// the texture, then the four style pages
uniform vec4 u_dl[MAX_DLIGHTS];	// xyz origin, w intensity (radius)
uniform vec4 u_dc[MAX_DLIGHTS];	// rgb colour, w = 1 when the light is negative (any channel < 0)
in vec2 v_st, v_lm;
in vec3 v_pos, v_s0, v_s1, v_s2, v_s3, v_axis_s, v_axis_t;
in vec4 v_lights;
vec3 face_normal ()
{
	return normalize (cross (dFdx (v_pos), dFdy (v_pos)));
}
// the style pages' light, 0 .. 255 a channel
vec3 style_light ()
{
	vec3 bl = texture (s_tex1, v_lm).rgb * v_s0 + texture (s_tex2, v_lm).rgb * v_s1
		+ texture (s_tex3, v_lm).rgb * v_s2 + texture (s_tex4, v_lm).rgb * v_s3;
	bl *= 255.0;
	return bl;
}
// as R_AddDynamicLights: in world units, but under one luxel (16 units on the axis) never longer
float axis_dist (vec3 dp, vec3 axis)
{
	float d = abs (dot (dp, axis)), k = inversesqrt (dot (axis, axis));
	return floor (d >= 16.0 || k < 1.0 ? d * k : d);
}
// bl with the face's dynamic lights added, or taken away by a negative light
vec3 add_dynamic_lights (vec3 bl)
{
	if (v_lights.x < 254.0)
	{
		vec3 n = face_normal ();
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
// light brighter than 255 in a channel is scaled down to 255, which keeps its colour
vec3 light_in_range (vec3 bl)
{
	bl = max (bl, 0.0);
	float m = max (max (bl.r, bl.g), bl.b);
	if (m > 255.0)
		bl *= 255.0 / m;
	return bl;
}
#ifdef WL_PROPS
uniform sampler2D s_tex5;	// the environment image
uniform vec3 u_prgb;	// the .props' rgb
uniform vec4 u_penv;	// x: the environment's strength (0 none); y: above 0 for highlights; z: their exponent
uniform vec3 u_eye;	// the eye's position, in v_pos's space
// the face's normal, turned to the side the eye is on; to_eye is the unit vector to the eye
vec3 normal_to_eye (vec3 to_eye)
{
	vec3 n = face_normal ();
	if (dot (n, to_eye) < 0.0)
		n = -n;
	return n;
}
// lit with the environment image's reflection mixed in
vec3 add_environment (vec3 lit, vec3 bl, vec3 n, vec3 to_eye)
{
	if (u_penv.x > 0.0)
	{
		vec3 er = reflect (-to_eye, n);
		float em = 2.0 * sqrt (er.x * er.x + er.y * er.y + (er.z + 1.0) * (er.z + 1.0));
		vec3 env = texture (s_tex5, er.xy / em + 0.5).rgb;
		lit = mix (lit, env * (bl / 255.0) * u_prgb * 2.0, u_penv.x);
	}
	return lit;
}
// the highlight of one light on a face with normal n: to_light goes from the face to the light and to_eye is the
// unit vector to the eye, all three in one space
vec3 props_highlight (vec3 to_light, float light_range, vec3 light_color, vec3 n, vec3 to_eye)
{
	float dist = max (length (to_light), 1.0);
	float att = clamp ((light_range - dist) / light_range, 0.0, 1.0);
	vec3 hh = normalize (to_light / dist + to_eye);
	return light_color * (att * att * pow (max (dot (n, hh), 0.0), u_penv.z) * step (0.0, dot (n, to_light)));
}
// lit with the highlights of the face's dynamic lights added; a negative light gives none
vec3 add_highlights (vec3 lit, vec3 n, vec3 to_eye)
{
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
			lit += props_highlight (u_dl[k].xyz - v_pos, u_dl[k].w, u_dc[k].rgb, n, to_eye);
		}
	}
	return lit;
}
// the lit texture as the texture's .props asks: its rgb, an environment reflection and highlights
vec3 lit_colour (vec3 base, vec3 bl)
{
	vec3 lit = base * (bl / 255.0) * u_prgb;
	vec3 to_eye = normalize (u_eye - v_pos);
	vec3 n = normal_to_eye (to_eye);
	lit = add_environment (lit, bl, n, to_eye);
	return add_highlights (lit, n, to_eye);
}
#else
vec3 lit_colour (vec3 base, vec3 bl)
{
	return base * (bl / 255.0);
}
#endif
// the face's colour
vec4 world_color ()
{
	vec4 base = texture (s_tex0, v_st);
	vec3 bl = light_in_range (add_dynamic_lights (style_light ()));
	return vec4 (lit_colour (base.rgb, bl), base.a);
}
