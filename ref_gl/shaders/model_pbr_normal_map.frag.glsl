// The pbr normal: the normal map's, in the vertex's tangent frame.
uniform sampler2D s_tex4;
uniform vec3 u_normal_transform[2];
varying vec4 v_tangent;

// MikkTSpace: the interpolated, unnormalised N and T, B = w cross (N, T), the mapped normal normalised (glTF 2.0 3.9.3, +Y up)
vec3 pbr_normal (vec3 n, bool front, vec2 st)
{
	vec3 N = n;
	vec3 T = v_tangent.xyz;
	vec3 B = v_tangent.w * cross (N, T);
	if (!front)
	{
		N = -N;
		T = -T;
		B = -B;
	}
	vec3 tn = texture2D (s_tex4, texture_transform (u_normal_transform, st)).xyz * 2.0 - 1.0;
	tn.xy *= u_pbr_factors.z;
	return normalize (tn.x * T + tn.y * B + tn.z * N);
}
