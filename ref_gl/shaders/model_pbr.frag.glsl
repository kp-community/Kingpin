uniform sampler2D u_tex;
uniform sampler2D u_mr;
uniform sampler2D u_nrm;
uniform sampler2D u_emtex;
uniform vec4 u_basef;
uniform vec3 u_mrf;
uniform vec3 u_emis;
uniform float u_emuse;
uniform vec3 u_bxf[2];
uniform vec3 u_mxf[2];
uniform vec3 u_nxf[2];
uniform vec3 u_exf[2];
uniform float u_alpha;
uniform float u_ffront;
uniform vec3 u_eye;
uniform vec4 u_lmode;
uniform vec3 u_peak;
uniform vec3 u_amb;
uniform vec3 u_ldir0;
uniform vec3 u_ld[12];
uniform vec3 u_lr[12];
uniform vec4 u_dlpos[8];
uniform vec4 u_dlcol[8];
uniform float u_dldiv;
uniform sampler2D u_env;
uniform vec4 u_envp;
uniform vec3 u_aside;
uniform vec3 u_rot[3];
#ifdef OCC
uniform sampler2D u_occ;
uniform vec3 u_oxf[2];
#endif
varying vec3 v_pos;
varying vec3 v_nrm;
varying vec2 v_st;
#ifdef NMAP
varying vec4 v_tan;
#endif
const float PI = 3.14159265358979;
vec2 xf (vec3 r[2], vec2 st)
{
	vec3 h = vec3 (st, 1.0);
	return vec2 (dot (r[0], h), dot (r[1], h));
}
// the sRGB decode (IEC 61966-2-1), continued above 1 by its power segment
vec3 lin (vec3 x)
{
	vec3 lo = x / 12.92;
	vec3 hi = pow ((max (x, vec3 (0.0)) + 0.055) / 1.055, vec3 (2.4));
	return mix (lo, hi, step (vec3 (0.04045), x));
}
vec3 enc (vec3 x)
{
	x = clamp (x, 0.0, 1.0);
	vec3 lo = x * 12.92;
	vec3 hi = 1.055 * pow (x, vec3 (1.0 / 2.4)) - 0.055;
	return mix (lo, hi, step (vec3 (0.0031308), x));
}
vec3 E, dif, spe;
// the split-sum scale (of F0) and bias of appendix B's specular BRDF for a uniform environment (EnvBRDFApprox's role), as a
// Chebyshev fit T_i (roughness) T_j (sqrt N.V), i, j = 0..5, to its hemisphere integrals (tools/models/pbr_dfgfit.py: within 2.2 % for a metal,
// 4.6 % for a dielectric's specular; Karis 2014's coefficients, fitted to another BRDF, were off by up to 51 % and 79 %)
const float DFGA[36] = float[36] (
	0.70433653, 0.081904194, -0.024523457, -0.015756065, 0.010826082, -0.0011995771,
	-0.05186135, -0.4030163, 0.089752218, 0.021991247, -0.020059215, 0.0035798192,
	-0.097944593, 0.018409471, -0.051277571, 0.0073229699, 0.0067792791, -0.0028920784,
	0.0012566997, 0.013016337, 0.0087552422, -0.01624058, 0.0043954008, 0.00040559939,
	0.015137312, -0.0058331504, 0.011401406, 0.0057078761, -0.0074014624, 0.0023616546,
	-0.003921719, 0.0053626107, -0.0064954989, 0.0043760627, 0.0011790466, -0.0015576244);
const float DFGB[36] = float[36] (
	0.12575074, -0.17621231, 0.045253945, 0.015358548, -0.011906289, 0.0015419626,
	-0.15648048, 0.22415848, -0.062610787, -0.019866097, 0.018206459, -0.0031261959,
	0.050555061, -0.080136025, 0.033951881, 0.001134438, -0.0082727544, 0.0029126916,
	-0.002163963, 0.0090853376, -0.013426981, 0.007434834, 0.00021852683, -0.0014869005,
	-0.0060138469, 0.0065973651, 0.0032733774, -0.0065668298, 0.0029744373, -4.6324334e-05,
	0.0025994796, -0.0035799792, -8.2757881e-05, 0.0025262776, -0.0019534938, 0.00044540342);
vec2 envbrdf (float rough, float nv)
{
	float x = (2.0 * clamp (rough, 0.045, 1.0) - 1.045) / 0.955;
	float y = (2.0 * clamp (sqrt (max (nv, 0.0)), 0.14142136, 1.0) - 1.14142136) / 0.85857864;
	float tx[6], ty[6];
	tx[0] = 1.0; tx[1] = x; ty[0] = 1.0; ty[1] = y;
	for (int k = 2; k < 6; k++)
	{
		tx[k] = 2.0 * x * tx[k - 1] - tx[k - 2];
		ty[k] = 2.0 * y * ty[k - 1] - ty[k - 2];
	}
	vec2 r = vec2 (0.0);
	for (int i = 0; i < 6; i++)
		for (int j = 0; j < 6; j++)
			r += vec2 (DFGA[i * 6 + j], DFGB[i * 6 + j]) * (tx[i] * ty[j]);
	return r;
}
// one light of radiance R from the unit direction L: glTF 2.0 appendix B (Schlick Fresnel on |V.H|, Trowbridge-Reitz D, height-correlated
// Smith V; mix (fresnel_mix (0.04, Lambert, specular), F(base) specular, metallic)), times pi N.L R; its irradiance into E (the ceiling)
void addlight (vec3 N, vec3 V, float NV, vec3 L, vec3 R, vec3 cdiff, vec3 f0, float a2)
{
	float NL = dot (N, L);
	if (NL <= 0.0)
		return;
	vec3 H = normalize (L + V);
	float NH = clamp (dot (N, H), 0.0, 1.0);
	float VH = abs (dot (V, H));
	float s5 = pow (1.0 - VH, 5.0);
	vec3 F = f0 + (1.0 - f0) * s5;
	float Fd = 0.04 + 0.96 * s5;
	float dd = NH * NH * (a2 - 1.0) + 1.0;
	float D = a2 / (PI * dd * dd);
	float vv = NL * sqrt (NV * NV * (1.0 - a2) + a2) + NV * sqrt (NL * NL * (1.0 - a2) + a2);
	float Vis = vv > 0.0 ? 0.5 / vv : 0.0;
	E += R * NL;
	dif += cdiff * (1.0 - Fd) * R * NL;
	spe += F * (Vis * D * PI * NL) * R;
}
void main ()
{
	bool front = u_ffront > 1.5 || gl_FrontFacing == (u_ffront > 0.5);
	vec4 bc = texture2D (u_tex, xf (u_bxf, v_st)) * u_basef;
	vec4 mrt = texture2D (u_mr, xf (u_mxf, v_st));
	float rough = clamp (mrt.g * u_mrf.y, 0.045, 1.0);
	float metal = clamp (mrt.b * u_mrf.x, 0.0, 1.0);
	vec3 N = v_nrm;
#ifdef NMAP
	// MikkTSpace: the interpolated, unnormalised N and T, B = w cross (N, T), the mapped normal normalised (glTF 2.0 3.9.3, +Y up)
	vec3 T = v_tan.xyz;
	vec3 B = v_tan.w * cross (N, T);
	if (!front)
	{
		N = -N;
		T = -T;
		B = -B;
	}
	vec3 tn = texture2D (u_nrm, xf (u_nxf, v_st)).xyz * 2.0 - 1.0;
	tn.xy *= u_mrf.z;
	N = normalize (tn.x * T + tn.y * B + tn.z * N);
#else
	N = normalize (front ? N : -N);
#endif
	vec3 V = normalize (u_eye - v_pos);
	float NV = clamp (dot (N, V), 0.0, 1.0);
	vec3 c = bc.rgb;
	vec3 cdiff = c * (1.0 - metal);
	vec3 f0 = mix (vec3 (0.04), c, metal);
	float a2 = rough * rough;
	a2 *= a2;
	// ---- the light mapping (RM_PbrLights): the ambient A (N) and up to 12 lights in linear light ----
	vec3 A = u_amb;
	if (u_lmode.x > 0.5)
		A = lin (0.5 * u_peak * (1.0 + 0.3 * min (dot (N, u_ldir0), 0.0)));
	E = A;
	dif = vec3 (0.0);
	spe = vec3 (0.0);
	for (int j = 0; j < 12; j++)
		addlight (N, V, NV, u_ld[j], u_lr[j], cdiff, f0, a2);
	// the dynamic lights, per pixel: direction and distance from the pixel, the falloff of `dlight response`, radiance
	// lin (a colour gl_modulate lighting rgb); not in the light point, not among the 12
	vec3 ng = normalize (front ? v_nrm : -v_nrm);
	for (int j = 0; j < 8; j++)
	{
		vec3 dd = u_dlpos[j].xyz - v_pos;
		float a = 0.0;
		if (u_dlcol[j].w > 1.5)
		{
			// world: the world's formula, the distance in the surface's tangent plane against the intensity left after the distance to it
			float fdist = dot (dd, ng);
			float frad = u_dlpos[j].w - abs (fdist);
			float fd = length (dd - ng * fdist);
			if (frad > 0.0 && fd < frad)
			{
				a = (frad - fd) / frad;
				a *= a;
			}
		}
		else
			a = max ((u_dlpos[j].w - length (dd)) / u_dldiv, 0.0);
		if (a > 0.0)
			addlight (N, V, NV, normalize (dd), lin (a * u_dlcol[j].rgb), cdiff, f0, a2);
	}
	// the ambient terms, with the occlusion texture (glTF 2.0 3.9.4: R, 1 + strength (R - 1); the ambient light only)
	float ao = 1.0;
#ifdef OCC
	ao = 1.0 + u_envp.w * (texture2D (u_occ, xf (u_oxf, v_st)).r - 1.0);
#endif
	vec2 ab = envbrdf (rough, NV);
	dif += cdiff * (1.0 - (0.04 * ab.x + ab.y)) * A * ao;
	// the ambient specular term: the split-sum fit on the ambient level at the terminator, shaped by the environment (env = engine / PATH: the
	// image divided by its mean linear luminance, along the world-space reflection vector by the mapping of the reflection pass, blurred by a
	// LOD bias that grows with roughness; env = none: uniform)
	vec3 envshape = vec3 (1.0);
	if (u_envp.y > 0.0)
	{
		vec3 r = reflect (-V, N);
		vec3 rw = vec3 (dot (u_rot[0], r), dot (u_rot[1], r), dot (u_rot[2], r));
		envshape = texture2D (u_env, vec2 (rw.y * 0.5 + 0.5, 0.5 - rw.z * 0.5), rough * u_envp.z).rgb * u_envp.y;
	}
	spe += (f0 * ab.x + ab.y) * u_aside * envshape * ao * u_envp.x;
	// the 1999 ceiling: the summed diffuse irradiance is limited to 1 per channel (the vertex colour clamp of the retail path)
	if (u_lmode.y < 0.5)
		dif *= min (E, vec3 (1.0)) / max (E, vec3 (1e-6));
	// ---- end of the light mapping ----
	vec3 col = dif + spe;
	vec3 emc = u_emis;
	if (u_emuse > 0.5)
		emc *= texture2D (u_emtex, xf (u_exf, v_st)).rgb;
	col += emc;
	gl_FragColor = fog_apply (vec4 (enc (col), bc.a * u_alpha));
}
