varying vec2 v_st, v_lm;
varying vec3 v_pos, v_nrm;
varying vec4 v_tan, v_l0, v_l1;
uniform sampler2D u_nrm;
uniform vec4 u_lpos[32];	// position, range (0 none)
uniform vec4 u_lcol[32];	// intensity / 683 x colour, kind (1 point, 2 spot, 3 directional)
uniform vec4 u_ldir[32];	// the direction the light shines, spot scale
uniform float u_loff[32];	// spot offset
uniform vec4 u_mean;	// n_bar, k
uniform float u_dbg;	// r_overlay_relief 2: the pass's surfaces at half brightness; 3: the lamps in its list (black 0 .. unchanged 8)
#ifdef DETAIL	// the detail tiles
uniform sampler2D u_dcol, u_dnrm;
uniform vec4 u_dmean;	// the colour tile's mean (its neutral value), colour strength
uniform vec4 u_dnmean;	// the detail normal map's mean vector, normal strength
uniform vec4 u_dtile;	// repeats per TEXCOORD_0 unit (s, t), fade start, fade end (game units from the eye)
uniform vec3 u_eye;
#endif
#ifdef SPEC
uniform sampler2D u_tex, u_lm;
uniform vec3 u_spec, u_eye;
uniform float u_rgh;	// alpha^2 of the material's roughness
const float PI = 3.14159265;
vec3 dec (vec3 c)
{
	return mix (c / 12.92, pow ((c + 0.055) / 1.055, vec3 (2.4)), step (vec3 (0.04045), c));
}
vec3 enc (vec3 x)
{
	x = clamp (x, 0.0, 1.0);
	return mix (x * 12.92, 1.055 * pow (x, vec3 (1.0 / 2.4)) - 0.055, step (vec3 (0.0031308), x));
}
#endif
void main ()
{
	vec3 n = texture2D (u_nrm, v_st).xyz * 2.0 - 1.0;
	vec3 N0 = normalize (v_nrm);
	vec3 T = normalize (v_tan.xyz - N0 * dot (N0, v_tan.xyz));
	vec3 B = cross (N0, T) * (v_tan.w < 0.0 ? -1.0 : 1.0);
	float g = mix (1.0, clamp (exp (-gl_Fog.density * v_fogz), 0.0, 1.0), u_fogon);
#ifdef SPEC
	float A = length (n);
	vec3 N = normalize (T * n.x + B * n.y + N0 * n.z);
	float a2 = clamp (u_rgh + (1.0 - A) / max (A, 0.05), 1e-4, 1.0);
	vec3 V = normalize (u_eye - v_pos);
	float NV = max (dot (N, V), 1e-4);
	vec3 x = vec3 (0.0);
#else
	vec3 dn = n - u_mean.xyz;
#ifdef DETAIL
	vec2 dst = v_st * u_dtile.xy;
	float fd = 1.0 - smoothstep (u_dtile.z, u_dtile.w, length (v_pos - u_eye));
	dn += (texture2D (u_dnrm, dst).xyz * 2.0 - 1.0 - u_dnmean.xyz) * (u_dnmean.w * fd);	// the deviations add (a linear blend)
	vec3 dc = vec3 (1.0) + (texture2D (u_dcol, dst).rgb / u_dmean.rgb - vec3 (1.0)) * (u_dmean.w * fd);
#endif
	vec3 D = T * dn.x + B * dn.y + N0 * dn.z;
	vec3 num = vec3 (0.0), den = vec3 (0.0);
#endif
	for (int i = 0; i < 8; i++)
	{
		float li = i < 4 ? v_l0[i] : v_l1[i - 4];
		if (li > 254.0)
			break;
		int j = int (li + 0.5);
		float kind = u_lcol[j].w;
		vec3 L = -u_ldir[j].xyz;
		float att = 1.0;
		if (kind < 2.5)
		{
			vec3 d = u_lpos[j].xyz - v_pos;
			float dd = max (dot (d, d), 1.0);
			L = d * inversesqrt (dd);
			att = 1.0 / dd;
			if (u_lpos[j].w > 0.0)
			{
				float r = dd / (u_lpos[j].w * u_lpos[j].w);
				att *= clamp (1.0 - r * r, 0.0, 1.0);
			}
			if (kind > 1.5)
			{
				float c = clamp (dot (u_ldir[j].xyz, -L) * u_ldir[j].w + u_loff[j], 0.0, 1.0);
				att *= c * c;
			}
		}
		float c0 = dot (N0, L);
		float w = smoothstep (0.0, 0.1, c0);
		if (w <= 0.0)
			continue;
		vec3 E = u_lcol[j].rgb * (att * w);
#ifdef SPEC
		float NL = dot (N, L);
		if (NL <= 0.0)
			continue;
		vec3 H = normalize (L + V);
		float NH = clamp (dot (N, H), 0.0, 1.0);
		float F = 0.04 + 0.96 * pow (1.0 - clamp (dot (V, H), 0.0, 1.0), 5.0);
		float q = NH * NH * (a2 - 1.0) + 1.0;
		float Dg = a2 / (PI * q * q);
		float vv = NL * sqrt (NV * NV * (1.0 - a2) + a2) + NV * sqrt (NL * NL * (1.0 - a2) + a2);
		x += E * (F * Dg * (0.5 / vv) * NL);
#else
		num += E * dot (D, L);
		den += E * max (c0, 0.25);
#endif
	}
#ifdef SPEC
	x *= u_spec;
	vec3 b0 = min (texture2D (u_tex, v_st).rgb * texture2D (u_lm, v_lm).rgb, vec3 (0.996));
	vec3 bl = dec (b0);
	vec3 xd = bl / (1.0 - bl) + x;
	vec3 w2 = enc (xd / (1.0 + xd));
	gl_FragColor = vec4 (max (w2 - b0, 0.0) * g, 0.0);
#else
	vec3 f = clamp (vec3 (1.0) + u_mean.w * num / max (den, vec3 (1e-30)), 0.0, 2.0);
#ifdef DETAIL
	f = clamp (f * dc, 0.0, 2.0);
#endif
	if (u_dbg > 2.5)
	{
		float nl = 0.0;
		for (int i = 0; i < 8; i++)
			nl += (i < 4 ? v_l0[i] : v_l1[i - 4]) < 254.0 ? 1.0 : 0.0;
		f = vec3 (nl / 8.0);
	}
	else if (u_dbg > 1.5)
		f = vec3 (0.5);
	f = vec3 (1.0) + g * (f - vec3 (1.0));
	float a = min (min (f.r, f.g), min (f.b, 1.0));
	gl_FragColor = vec4 (clamp (f - vec3 (a), 0.0, 1.0), a);
#endif
}
