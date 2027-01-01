// The pbr ambient terms and the ceiling on the diffuse light.
uniform sampler2D s_tex1;
uniform vec4 u_env_params;	// x environment strength, y 1 / its mean luminance (0: none), z its mip levels - 1 (here), w occlusion strength (model_pbr_occlusion_map)
uniform vec3 u_terminator_ambient;
uniform vec3 u_rotation[3];

// the ambient terms, with the occlusion (glTF 2.0 3.9.4: the ambient light only); the ambient specular term: the split-sum fit
// on the ambient level at the terminator, shaped by the environment (env = engine / PATH: the image divided by its mean linear luminance,
// along the world-space reflection vector by the mapping of the reflection pass, blurred by a LOD bias that grows with roughness; env = none: uniform)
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
		envshape = texture2D (s_tex1, vec2 (rw.y * 0.5 + 0.5, 0.5 - rw.z * 0.5), pbr_roughness * u_env_params.z).rgb * u_env_params.y;
	}
	specular_sum += (pbr_f0 * ab.x + ab.y) * u_terminator_ambient * envshape * occlusion * u_env_params.x;
}

// the 1999 ceiling: the summed diffuse irradiance is limited to 1 per channel (the vertex colour clamp of the retail path)
void pbr_ceiling ()
{
	if (u_light_mode.y < 0.5)
		diffuse_sum *= min (light_sum, vec3 (1.0)) / max (light_sum, vec3 (1e-6));
}
