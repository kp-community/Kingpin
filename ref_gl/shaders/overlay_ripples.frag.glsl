varying vec2 v_st, v_lm;
varying vec3 v_pos;
uniform sampler2D u_tex, u_lm, u_nrm;
uniform vec4 u_color;	// lighting rgb, opacity
uniform vec4 u_flow;	// s offset (tiles), time (seconds)
uniform vec4 u_warp;
uniform vec4 u_ripple;	// layer 1 offset (s, t), layer 2 offset (s, t)
uniform vec4 u_rtile;	// layer 1 tiling, layer 2 tiling, normalTexture.scale, alpha^2
uniform vec3 u_spec, u_eye, u_tan, u_bit, u_nrmg;
uniform vec4 u_lpos[8];	// position, range (0 none)
uniform vec4 u_lcol[8];	// intensity / 683 x colour, kind (0 none, 1 point, 2 spot, 3 directional)
uniform vec4 u_ldir[8];	// the direction the light shines, spot scale
uniform float u_loff[8];	// spot offset
const float F0 = 0.02;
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
void main ()
{
	vec2 st = v_st + u_warp.xy * sin (vec2 (v_st.t * u_warp.w, v_st.s * u_warp.z) + u_flow.y);
	st.s += u_flow.x;
	vec4 t = texture2D (u_tex, st);
	vec3 base = t.rgb * texture2D (u_lm, v_lm).rgb * u_color.rgb;
	// the ripple normal and its variance
	vec4 n1 = texture2D (u_nrm, v_st * u_rtile.x + u_ripple.xy);
	vec4 n2 = texture2D (u_nrm, v_st * u_rtile.y + u_ripple.zw);
	vec3 d1 = n1.xyz * 2.0 - 1.0, d2 = n2.xyz * 2.0 - 1.0;
	vec2 sl = 0.5 * u_rtile.z * (d1.xy / max (d1.z, 0.05) + d2.xy / max (d2.z, 0.05));
	vec3 N = normalize (u_nrmg + sl.x * u_tan + sl.y * u_bit);
	float l1 = max (n1.a, 0.05), l2 = max (n2.a, 0.05);
	float vtex = 0.25 * u_rtile.z * u_rtile.z * ((1.0 - l1) / l1 + (1.0 - l2) / l2);
	float a2 = clamp (u_rtile.w + vtex, 1e-4, 1.0);
	// the highlights
	vec3 V = normalize (u_eye - v_pos);
	float NV = max (dot (N, V), 1e-4);
	vec3 x = vec3 (0.0);
	for (int j = 0; j < 8; j++)
	{
		float kind = u_lcol[j].w;
		if (kind < 0.5)
			continue;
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
		float NL = dot (N, L);
		if (NL <= 0.0 || dot (u_nrmg, L) <= 0.0)
			continue;
		vec3 H = normalize (L + V);
		float NH = clamp (dot (N, H), 0.0, 1.0);
		float F = F0 + (1.0 - F0) * pow (1.0 - clamp (dot (V, H), 0.0, 1.0), 5.0);
		float q = NH * NH * (a2 - 1.0) + 1.0;
		float D = a2 / (PI * q * q);
		float vv = NL * sqrt (NV * NV * (1.0 - a2) + a2) + NV * sqrt (NL * NL * (1.0 - a2) + a2);
		x += u_lcol[j].rgb * (F * D * (0.5 / vv) * NL * att);
	}
	x *= u_spec;
	// the sum in the encode (Reinhard), the opacity, fog
	vec3 b0 = min (base, vec3 (0.996));
	vec3 bl = dec (b0);
	vec3 xd = bl / (1.0 - bl) + x;
	vec3 w2 = enc (xd / (1.0 + xd));
	float Fg = F0 + (1.0 - F0) * pow (1.0 - clamp (dot (u_nrmg, V), 0.0, 1.0), 5.0);
	float a = mix (t.a * u_color.a, 1.0, Fg);
	vec3 wf = fog_apply (vec4 (base, 1.0)).rgb;
	vec3 add = fog_apply (vec4 (w2, 1.0)).rgb - fog_apply (vec4 (b0, 1.0)).rgb;
	gl_FragColor = vec4 (a * wf + max (add, 0.0), a);
}
