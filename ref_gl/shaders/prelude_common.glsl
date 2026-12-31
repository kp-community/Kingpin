// The start of every GLSL 3.30 program in both profiles, after the version line and the stage's define (gl_program.c):
// the frame block, kp_Model, the vertex inputs and the fragment's fog. prelude_core.glsl or prelude_compat.glsl follows,
// by the context's profile.
layout(std140) uniform KpFrame {
	mat4 kp_Projection;
	mat4 kp_View;
	mat4 kp_ViewProjection;
	vec4 kp_FogColor;
	float kp_FogDensity;
	float kp_FogOn;
	float kp_Time;
	float kp_Pad0;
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
vec4 kp_Fog (vec4 c, float fogdepth)
{
	float f = clamp (exp (-kp_FogDensity * fogdepth), 0.0, 1.0);
	return vec4 (mix (c.rgb, mix (kp_FogColor.rgb, c.rgb, f), kp_FogOn), c.a);
}
#endif
