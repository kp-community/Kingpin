// The pbr BRDF: the split-sum fit for the environment, and one light's terms.
const float PI = 3.14159265358979;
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
vec2 environment_brdf (float rough, float nv)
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

// the summed irradiance, diffuse and specular of the lights
vec3 light_sum, diffuse_sum, specular_sum;

// one light of radiance R from the unit direction L: glTF 2.0 appendix B (Schlick Fresnel on |V.H|, Trowbridge-Reitz D, height-correlated
// Smith V; mix (fresnel_mix (0.04, Lambert, specular), F(base) specular, metallic)), times pi N.L R; its irradiance into light_sum (the ceiling)
void pbr_add_light (vec3 N, vec3 V, float NV, vec3 L, vec3 R)
{
	float NL = dot (N, L);
	if (NL <= 0.0)
		return;
	vec3 H = normalize (L + V);
	float NH = clamp (dot (N, H), 0.0, 1.0);
	float VH = abs (dot (V, H));
	float s5 = pow (1.0 - VH, 5.0);
	vec3 F = pbr_f0 + (1.0 - pbr_f0) * s5;
	float Fd = 0.04 + 0.96 * s5;
	float dd = NH * NH * (pbr_a2 - 1.0) + 1.0;
	float D = pbr_a2 / (PI * dd * dd);
	float vv = NL * sqrt (NV * NV * (1.0 - pbr_a2) + pbr_a2) + NV * sqrt (NL * NL * (1.0 - pbr_a2) + pbr_a2);
	float Vis = vv > 0.0 ? 0.5 / vv : 0.0;
	light_sum += R * NL;
	diffuse_sum += pbr_diffuse_color * (1.0 - Fd) * R * NL;
	specular_sum += F * (Vis * D * PI * NL) * R;
}
