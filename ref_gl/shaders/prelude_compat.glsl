// The vertex transforms of a compatibility context: the driver's own matrices, so a GLSL 3.30 draw lands on the same
// pixels as the fixed-function draws beside it. The alpha test stays the driver's, so kp_AlphaTest does nothing.
#ifdef KP_VERTEX
#define kp_Position (gl_Vertex.xyz)
vec4 kp_Transform () { return ftransform (); }
// kp_FixedTransform and kp_FixedFogDepth: the fixed function's products, fused where GL_ARB_gpu_shader5 gives fma
#ifdef GL_ARB_gpu_shader5
vec4 kp_FixedTransform ()
{
	return fma (gl_ModelViewProjectionMatrix[3], vec4 (gl_Vertex.w), fma (gl_ModelViewProjectionMatrix[2], vec4 (gl_Vertex.z), fma (gl_ModelViewProjectionMatrix[1], vec4 (gl_Vertex.y), gl_ModelViewProjectionMatrix[0] * gl_Vertex.x)));
}
float kp_FixedFogDepth ()
{
	return abs (fma (vec4 (gl_Vertex.w), gl_ModelViewMatrix[3], fma (vec4 (gl_Vertex.z), gl_ModelViewMatrix[2], fma (vec4 (gl_Vertex.y), gl_ModelViewMatrix[1], gl_Vertex.x * gl_ModelViewMatrix[0]))).z);
}
#else
vec4 kp_FixedTransform () { return ftransform (); }
float kp_FixedFogDepth () { return abs ((gl_ModelViewMatrix * gl_Vertex).z); }
#endif
vec4 kp_TransformPoint (vec3 p) { return gl_ModelViewProjectionMatrix * vec4 (p, 1.0); }
float kp_FogDepth (vec3 p) { return abs ((gl_ModelViewMatrix * vec4 (p, 1.0)).z); }
#endif
#ifdef KP_FRAGMENT
void kp_AlphaTest (float a) {}
#endif
