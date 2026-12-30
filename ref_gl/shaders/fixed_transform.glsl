// The fixed function's position, fused where the driver has fma (KP_FMA), for the GLSL 1.20 programs and the
// compatibility profile's vertex stage: a pass drawn over a face the page program drew uses it to get the same depth.
#ifdef KP_FMA
vec4 kp_FixedTransform ()
{
	return fma (gl_ModelViewProjectionMatrix[3], vec4 (gl_Vertex.w), fma (gl_ModelViewProjectionMatrix[2], vec4 (gl_Vertex.z), fma (gl_ModelViewProjectionMatrix[1], vec4 (gl_Vertex.y), gl_ModelViewProjectionMatrix[0] * gl_Vertex.x)));
}
#else
vec4 kp_FixedTransform () { return ftransform (); }
#endif
