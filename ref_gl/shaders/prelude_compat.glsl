// The vertex transforms of a compatibility context: the driver's own matrices, so a GLSL 3.30 draw lands on the same
// pixels as the fixed-function draws beside it. The alpha test stays the driver's, so kp_AlphaTest does nothing.
#ifdef KP_VERTEX
#define kp_Vertex gl_Vertex
#define kp_Position (gl_Vertex.xyz)
vec4 kp_Transform () { return ftransform (); }
// kp_FixedFogDepth: the fixed function's eye depth, fused where the driver has fma (KP_FMA)
#ifdef KP_FMA
float kp_FixedFogDepth ()
{
	return abs (fma (vec4 (gl_Vertex.w), gl_ModelViewMatrix[3], fma (vec4 (gl_Vertex.z), gl_ModelViewMatrix[2], fma (vec4 (gl_Vertex.y), gl_ModelViewMatrix[1], gl_Vertex.x * gl_ModelViewMatrix[0]))).z);
}
#else
float kp_FixedFogDepth () { return abs ((gl_ModelViewMatrix * gl_Vertex).z); }
#endif
vec4 kp_TransformPoint (vec3 p) { return gl_ModelViewProjectionMatrix * vec4 (p, 1.0); }
float kp_FogDepth (vec3 p) { return abs ((gl_ModelViewMatrix * vec4 (p, 1.0)).z); }
vec4 kp_EyePoint (vec3 p) { return gl_ModelViewMatrix * vec4 (p, 1.0); }
vec3 kp_EyeNormal (vec3 n) { return gl_NormalMatrix * n; }
#endif
#ifdef KP_FRAGMENT
void kp_AlphaTest (float a) {}
#endif
