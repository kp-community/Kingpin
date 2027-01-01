// Texture coordinates: the skin's own; the reflection strength does not apply.
vec2 texcoords (vec3 pos)
{
	return kp_TexCoord0;
}

vec4 reflection_color (vec4 c)
{
	return c;
}
