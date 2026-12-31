// A core context: the vertex transforms use the frame block's matrices and kp_Model, and kp_AlphaTest discards by
// kp_AlphaFunc.
#ifdef KP_VERTEX
layout(location = 0) in vec4 kp_Vertex;		// a vec3 stream reads w as 1; a model's packed position keeps its normal index there
#define kp_Position (kp_Vertex.xyz)
vec4 kp_Transform () { return kp_ViewProjection * (kp_Model * vec4 (kp_Position, 1.0)); }
vec4 kp_TransformPoint (vec3 p) { return kp_ViewProjection * (kp_Model * vec4 (p, 1.0)); }
float kp_FogDepth (vec3 p) { return abs ((kp_View * (kp_Model * vec4 (p, 1.0))).z); }
vec4 kp_EyePoint (vec3 p) { return kp_View * (kp_Model * vec4 (p, 1.0)); }
// n turned into eye space. Its length changes with the model's scale, so the caller normalises
vec3 kp_EyeNormal (vec3 n) { return mat3 (kp_View) * (mat3 (kp_Model) * n); }
vec4 kp_FixedTransform () { return kp_Transform (); }
float kp_FixedFogDepth () { return kp_FogDepth (kp_Position); }
#endif
#ifdef KP_FRAGMENT
uniform vec4 kp_AlphaFunc;	// x: the function (gl_core.h's GLE_ALPHA_ numbers); y: the reference
void kp_AlphaTest (float a)
{
	if ((kp_AlphaFunc.x == 1.0 && !(a > kp_AlphaFunc.y)) || (kp_AlphaFunc.x == 2.0 && !(a >= kp_AlphaFunc.y)))
		discard;
}
#endif
