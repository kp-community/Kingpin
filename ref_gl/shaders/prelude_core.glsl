// A core context: the vertex transforms use the frame block's matrices and kp_Model, and kp_AlphaTest discards by
// kp_AlphaFunc.
#define KP_CORE 1
#ifdef KP_VERTEX
layout(location = 0) in vec3 kp_Position;
vec4 kp_Transform () { return kp_ViewProjection * (kp_Model * vec4 (kp_Position, 1.0)); }
vec4 kp_TransformPoint (vec3 p) { return kp_ViewProjection * (kp_Model * vec4 (p, 1.0)); }
float kp_FogDepth (vec3 p) { return abs ((kp_View * (kp_Model * vec4 (p, 1.0))).z); }
vec4 kp_FixedTransform () { return kp_Transform (); }
float kp_FixedFogDepth () { return kp_FogDepth (kp_Position); }
#endif
#ifdef KP_FRAGMENT
uniform vec4 kp_AlphaFunc;	// x: 0 no test, 1 GL_GREATER, 2 GL_GEQUAL; y: the reference
void kp_AlphaTest (float a)
{
	if ((kp_AlphaFunc.x == 1.0 && !(a > kp_AlphaFunc.y)) || (kp_AlphaFunc.x == 2.0 && !(a >= kp_AlphaFunc.y)))
		discard;
}
#endif
