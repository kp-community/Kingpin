// A lit model's colour: the vertex colour on the skin, with the highlight, the environment and the emission.
uniform sampler2D s_tex0;
uniform float u_use_texture;
uniform vec3 u_highlight_direction;
uniform vec3 u_highlight_color;
in vec4 v_color;
in vec2 v_st;
#ifdef GLTF_MATERIAL
in vec4 v_back_color;
#endif

// the colour with its alpha; texel is the skin's, f0 the reflectance head-on
vec4 surface_color (bool front, out vec4 texel, out vec3 f0)
{
	vec4 c = v_color;
#ifdef GLTF_MATERIAL
	if (!front)
		c = v_back_color;
#endif
	texel = vec4 (1.0);
	if (u_use_texture > 0.5)
		texel = texture (s_tex0, base_texcoord (v_st));
	c *= texel;
	f0 = vec3 (0.04);
#ifdef HIGHLIGHT
	metal_begin (v_st);
	f0 = mix (vec3 (0.04), texel.rgb, metal ());	// the reflectance head-on: 4 % for a dielectric, the base colour for a metal
	vec3 fresnel = highlight_add (c.rgb, f0, front, u_highlight_direction, u_highlight_color);
	c.rgb = environment_add (c.rgb, f0, fresnel);
#endif
	c.rgb = material_emission (c.rgb, v_st);
	return c;
}
