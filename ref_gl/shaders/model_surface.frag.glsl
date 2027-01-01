// A lit model and its reflection pass.
uniform sampler2D s_tex0;
uniform float u_use_texture;
uniform vec3 u_highlight_direction;
uniform vec3 u_highlight_color;
in vec4 v_color;
in vec2 v_st;
in float v_fog_depth;
#ifdef GLTF_MATERIAL
in vec4 v_back_color;
#endif

void main ()
{
	bool front = material_front ();
	vec4 c = v_color;
#ifdef GLTF_MATERIAL
	if (!front)
		c = v_back_color;
#endif
	vec4 texel = vec4 (1.0);
	if (u_use_texture > 0.5)
		texel = texture (s_tex0, base_texcoord (v_st));
	c *= texel;
#ifdef HIGHLIGHT
	metal_begin (v_st);
	vec3 fresnel = highlight_add (c.rgb, texel.rgb, front, u_highlight_direction, u_highlight_color);
	c.rgb = environment_add (c.rgb, texel.rgb, fresnel);
#endif
	c.rgb = material_emission (c.rgb, v_st);
	kp_AlphaTest (c.a);
	kp_FragColor = kp_Fog (c, v_fog_depth);
}
