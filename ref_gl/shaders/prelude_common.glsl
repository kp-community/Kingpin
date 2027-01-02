// The start of every GLSL 3.30 program in both profiles, after the version line and the stage's define (gl_program.c):
// the frame block, kp_Model, the vertex inputs and the fragment's fog. prelude_core.glsl or prelude_compat.glsl follows,
// by the context's profile. Which names a program uses:
// - the position: kp_Position (xyz), or kp_Vertex when its stream carries a fourth value (a model's normal index);
// - in place of a fixed-function draw: the kp_Fixed functions, which keep that draw's pixels on llvmpipe;
// - converted from a GLSL 1.20 program: kp_Transform or kp_TransformPoint, and kp_Fog;
// - a pass drawn over another draw at equal depth: the position function that draw uses.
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
// the share of a colour the fog leaves at fogdepth (1 with the fog off): a pass that only adds light multiplies its
// light by it, so the light fades as the fog fades the face
float kp_FogFraction (float fogdepth)
{
	return kp_FogOn != 0.0 ? clamp (exp (-kp_FogDensity * fogdepth), 0.0, 1.0) : 1.0;
}
vec4 kp_Fog (vec4 c, float fogdepth)
{
	float f = kp_FogFraction (fogdepth);
	return vec4 (mix (c.rgb, mix (kp_FogColor.rgb, c.rgb, f), kp_FogOn), c.a);
}
// kp_FixedFogBlend: the fixed function's blend of c and the fog colour, fused where the driver has fma (KP_FMA)
#ifdef KP_FMA
vec3 kp_FixedFogBlend (vec3 c, float f) { return fma (c, vec3 (f), kp_FogColor.rgb * (1.0 - f)); }
#else
vec3 kp_FixedFogBlend (vec3 c, float f) { return c * f + kp_FogColor.rgb * (1.0 - f); }
#endif
// kp_FogFraction as the fixed function computes it
float kp_FixedFogFraction (float fogdepth)
{
	return kp_FogOn != 0.0 ? clamp (exp2 (-(fogdepth * kp_FogExp2)), 0.0, 1.0) : 1.0;
}
vec4 kp_FixedFog (vec4 c, float fogdepth)
{
	if (kp_FogOn != 0.0)
		c.rgb = kp_FixedFogBlend (c.rgb, kp_FixedFogFraction (fogdepth));
	return c;
}
#endif
