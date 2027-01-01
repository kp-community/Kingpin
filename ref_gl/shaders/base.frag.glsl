in vec2 v_st;
in vec4 v_color;
#ifdef GLE_FOG
in float v_fog_depth;
#endif
uniform sampler2D s_tex0;
// unit 0's texture environment on the colour c: no texture, GL_REPLACE or GL_MODULATE
#ifndef GLE_TEXTURE
vec4 texture_env (vec4 c) { return c; }
#elif defined (GLE_REPLACE)
vec4 texture_env (vec4 c) { return texture (s_tex0, v_st); }
#else
vec4 texture_env (vec4 c) { return c * texture (s_tex0, v_st); }
#endif
void main ()
{
	vec4 c = texture_env (v_color);
	kp_AlphaTest (c.a);
#ifdef GLE_FOG
	c = kp_FixedFog (c, v_fog_depth);
#endif
	kp_FragColor = c;
}
