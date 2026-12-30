// The vertex transforms of a compatibility context: the driver's own matrices, so a GLSL 3.30 draw lands on the same
// pixels as the fixed-function draws beside it. The alpha test stays the driver's, so kp_AlphaTest does nothing.
#ifdef KP_VERTEX
#define kp_Position (gl_Vertex.xyz)
vec4 kp_Transform () { return ftransform (); }
vec4 kp_TransformPoint (vec3 p) { return gl_ModelViewProjectionMatrix * vec4 (p, 1.0); }
float kp_FogDepth (vec3 p) { return abs ((gl_ModelViewMatrix * vec4 (p, 1.0)).z); }
#endif
#ifdef KP_FRAGMENT
void kp_AlphaTest (float a) {}
#endif
