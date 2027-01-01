// The pbr ambient terms and the ceiling on the diffuse light.
uniform sampler2D s_tex1;
// x environment strength, y 1 / its mean luminance (0: none), z its mip levels - 1 (here), w occlusion strength
// (model_pbr_occlusion_map)
uniform vec4 u_env_params;
uniform vec3 u_terminator_ambient;
uniform vec3 u_rotation[3];

// The ambient light's diffuse and specular terms, both scaled by the occlusion (glTF 2.0 3.9.4: occlusion dims the ambient light only).
// The specular term is the split-sum fit on the ambient level at the terminator. With an environment image it is shaped by the image:
// divided by its mean luminance, looked up along the world-space reflection as the reflection pass does, and blurred more as roughness grows.
void pbr_ambient_terms (vec3 n, vec3 v, float occlusion)
{
	float nv = clamp (dot (n, v), 0.0, 1.0);
	vec2 ab = environment_brdf (pbr_roughness, nv);
	diffuse_sum += pbr_diffuse_color * (1.0 - (0.04 * ab.x + ab.y)) * pbr_ambient * occlusion;
	vec3 envshape = vec3 (1.0);
	if (u_env_params.y > 0.0)
	{
		vec3 r = reflect (-v, n);
		vec3 rw = vec3 (dot (u_rotation[0], r), dot (u_rotation[1], r), dot (u_rotation[2], r));
		envshape = texture (s_tex1, vec2 (rw.y * 0.5 + 0.5, 0.5 - rw.z * 0.5), pbr_roughness * u_env_params.z).rgb * u_env_params.y;
	}
	specular_sum += (pbr_f0 * ab.x + ab.y) * u_terminator_ambient * envshape * occlusion * u_env_params.x;
}

// the diffuse light's limit in Kingpin 1.21: the summed diffuse light is at most 1 per channel, as its vertex colours were clamped
void pbr_ceiling ()
{
	if (u_light_mode.y < 0.5)
		diffuse_sum *= min (light_sum, vec3 (1.0)) / max (light_sum, vec3 (1e-6));
}
