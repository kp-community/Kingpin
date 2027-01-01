// Metal and roughness: one value for the material.
uniform vec4 u_material;	// x metal, y shininess (here), z highlight strength (model_highlight), w environment mix (here)

void metal_begin (vec2 st)
{
}

float metal ()
{
	return u_material.x;
}

float shininess ()
{
	return u_material.y;
}

float environment_weight (vec3 fresnel)
{
	return u_material.w * fresnel.g;
}
