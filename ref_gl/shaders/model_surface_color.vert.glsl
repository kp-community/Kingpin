// A lit model's colour at a vertex, for its surface, its shell, its reflection pass and the scene lights' pass over it.
uniform float u_alpha;
out vec4 v_color;
out vec2 v_st;
#ifdef GLTF_MATERIAL
out vec4 v_back_color;
#endif

// the colour, the skin's coordinate and the highlight's values of the vertex at pos with normal n
void surface_color_varyings (vec3 pos, vec3 n)
{
	vec3 c = dlights_add (light_front (n), pos, n);
	v_color = reflection_color (clamp (vec4 (c, u_alpha), 0.0, 1.0));
	v_st = texcoords (pos);
#ifdef GLTF_MATERIAL
	v_back_color = clamp (vec4 (dlights_add (light_back (n), pos, n), u_alpha), 0.0, 1.0);
#endif
#ifdef HIGHLIGHT
	highlight_varyings (pos, n);
#endif
}
