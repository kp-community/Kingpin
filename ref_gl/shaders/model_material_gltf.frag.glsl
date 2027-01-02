// Material: glTF. Its texture transforms, which side of a face is its front, and its emission.
uniform sampler2D s_tex3;
uniform vec3 u_base_transform[2];
uniform vec3 u_metal_transform[2];
uniform vec3 u_emission_transform[2];
uniform vec3 u_emission;
uniform float u_use_emission_map;
uniform float u_front_face;

// the model's front face is GL's front face when u_front_face is 1 (the engine culls GL_FRONT for models, so normally 0);
// 2: a single-sided run, whatever is drawn is a front face
bool material_front ()
{
	return u_front_face > 1.5 || gl_FrontFacing == (u_front_face > 0.5);
}

vec2 base_texcoord (vec2 st)
{
	return texture_transform (u_base_transform, st);
}

vec2 metal_texcoord (vec2 st)
{
	return texture_transform (u_metal_transform, st);
}

vec3 material_normal (vec3 n, bool front)
{
	return dot (n, n) > 0.0 ? normalize (n) * (front ? 1.0 : -1.0) : vec3 (0.0);
}

// emission (glTF 2.0 3.9.3, KHR_materials_emissive_strength): added after the lighting, before the fog
vec3 material_emission (vec3 c, vec2 st)
{
	vec3 emc = u_emission;
	if (u_use_emission_map > 0.5)
		emc *= texture (s_tex3, texture_transform (u_emission_transform, st)).rgb;
	return c + emc;
}
