// The highlight's vertex outputs: the model-space position and normal, and with the environment the eye-space ones.
varying vec3 v_model_normal;
varying vec3 v_model_position;
#ifdef ENVIRONMENT
varying vec3 v_eye_normal;
varying vec3 v_eye_position;
#endif

void highlight_varyings (vec3 pos, vec3 n)
{
	v_model_normal = n;
	v_model_position = pos;
#ifdef ENVIRONMENT
	v_eye_normal = gl_NormalMatrix * n;
	v_eye_position = (gl_ModelViewMatrix * vec4 (pos, 1.0)).xyz;
#endif
}
