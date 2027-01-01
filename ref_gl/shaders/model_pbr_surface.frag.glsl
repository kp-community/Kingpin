// The pbr surface: base colour, alpha, metal and roughness from the material's factors and textures.
uniform sampler2D s_tex0;
uniform sampler2D s_tex2;
uniform vec4 u_base_factor;
uniform vec3 u_pbr_factors;	// x metal, y roughness (here), z normal scale (model_pbr_normal_map)

vec3 pbr_diffuse_color, pbr_f0;
float pbr_alpha, pbr_roughness, pbr_a2;

void pbr_surface_begin (vec2 st)
{
	vec4 bc = texture2D (s_tex0, base_texcoord (st)) * u_base_factor;
	vec4 mrt = texture2D (s_tex2, metal_texcoord (st));
	float metal = clamp (mrt.b * u_pbr_factors.x, 0.0, 1.0);
	vec3 c = bc.rgb;
	pbr_roughness = clamp (mrt.g * u_pbr_factors.y, 0.045, 1.0);
	pbr_alpha = bc.a;
	pbr_diffuse_color = c * (1.0 - metal);
	pbr_f0 = mix (vec3 (0.04), c, metal);
	pbr_a2 = pbr_roughness * pbr_roughness;
	pbr_a2 *= pbr_a2;
}
