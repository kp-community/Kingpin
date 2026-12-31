// The start of every GLSL 3.30 program in both profiles, after the version line and the stage's define (gl_program.c):
// the frame block, kp_Model, the vertex inputs and the fragment's fog. prelude_core.glsl or prelude_compat.glsl follows,
// by the context's profile. A program whose position carries more than xyz (a model's packed normal index) reads
// kp_Vertex; the others read kp_Position. A program that replaces fixed-function draws uses the kp_Fixed functions:
// fused products, a projective lookup and exp2 fog, the forms that keep those draws' pictures on llvmpipe. A program
// converted from a GLSL 1.20 one keeps kp_Transform and kp_Fog. A pass drawn over a face at equal depth calls the
// position function of the draw under it.
layout(std140) uniform KpFrame {
	mat4 kp_Projection;
	mat4 kp_View;
	mat4 kp_ViewProjection;
	vec4 kp_FogColor;
	float kp_FogDensity;
	float kp_FogOn;
	float kp_Time;
	float kp_FogExp2;
	vec4 kp_Viewport;
};
uniform mat4 kp_Model;
#ifdef KP_VERTEX
invariant gl_Position;
layout(location = 4) in vec2 kp_TexCoord0;
layout(location = 5) in vec2 kp_TexCoord1;
layout(location = 6) in vec4 kp_Color;
#endif
#ifdef KP_FRAGMENT
layout(location = 0) out vec4 kp_FragColor;
// fixed function's lookup: c is a coordinate read as a vec4 attribute (two floats sent, GL fills 0 and 1) and
// passed on unchanged
vec4 kp_FixedTexture (sampler2D s, vec4 c) { return textureProj (s, c); }
vec4 kp_Fog (vec4 c, float fogdepth)
{
	float f = clamp (exp (-kp_FogDensity * fogdepth), 0.0, 1.0);
	return vec4 (mix (c.rgb, mix (kp_FogColor.rgb, c.rgb, f), kp_FogOn), c.a);
}
// kp_FixedFogBlend: the fixed function's blend of c and the fog colour, fused where the driver has fma (KP_FMA)
#ifdef KP_FMA
vec3 kp_FixedFogBlend (vec3 c, float f) { return fma (c, vec3 (f), kp_FogColor.rgb * (1.0 - f)); }
#else
vec3 kp_FixedFogBlend (vec3 c, float f) { return c * f + kp_FogColor.rgb * (1.0 - f); }
#endif
vec4 kp_FixedFog (vec4 c, float fogdepth)
{
	if (kp_FogOn != 0.0)
		c.rgb = kp_FixedFogBlend (c.rgb, clamp (exp2 (-(fogdepth * kp_FogExp2)), 0.0, 1.0));
	return c;
}
#endif
