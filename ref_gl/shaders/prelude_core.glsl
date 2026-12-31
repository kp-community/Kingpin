// The vertex transforms of a core context: the frame block's matrices and kp_Model.
#ifdef KP_VERTEX
layout(location = 0) in vec3 kp_Position;
vec4 kp_Transform () { return kp_ViewProjection * (kp_Model * vec4 (kp_Position, 1.0)); }
vec4 kp_TransformPoint (vec3 p) { return kp_ViewProjection * (kp_Model * vec4 (p, 1.0)); }
float kp_FogDepth (vec3 p) { return abs ((kp_View * (kp_Model * vec4 (p, 1.0))).z); }
#endif
