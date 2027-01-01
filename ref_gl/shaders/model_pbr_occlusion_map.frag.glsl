// Occlusion: the occlusion texture's red channel, scaled by the strength.
uniform sampler2D s_tex5;
uniform vec3 u_occlusion_transform[2];

float pbr_occlusion (vec2 st)
{
	return 1.0 + u_env_params.w * (texture2D (s_tex5, texture_transform (u_occlusion_transform, st)).r - 1.0);
}
