// Metal and roughness: per pixel, from the metallic-roughness texture, sampled once by metal_begin.
uniform sampler2D s_tex2;
uniform float u_roughness_factor;
uniform vec4 u_material;	// x metal factor, y shininess (model_metal_constant), z highlight strength (model_highlight), w environment mix (here)

float metal_value, shininess_value;

void metal_begin (vec2 st)
{
	vec4 mrt = texture2D (s_tex2, metal_texcoord (st));
	float rgh = max (mrt.g * u_roughness_factor, 0.05);
	metal_value = mrt.b * u_material.x;
	shininess_value = clamp (2.0 / (rgh * rgh * rgh * rgh) - 2.0, 2.0, 1024.0);
}

float metal ()
{
	return metal_value;
}

float shininess ()
{
	return shininess_value;
}

float environment_weight (vec3 fresnel)
{
	return u_material.w * metal_value * fresnel.g;
}
