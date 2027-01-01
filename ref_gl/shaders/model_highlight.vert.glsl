// The highlight's vertex outputs: the model-space position and normal, and with the environment the eye-space ones.
out vec3 v_model_normal;
out vec3 v_model_position;
#ifdef ENVIRONMENT
out vec3 v_eye_normal;
out vec3 v_eye_position;
#endif

void highlight_varyings (vec3 pos, vec3 n)
{
	v_model_normal = n;
	v_model_position = pos;
#ifdef ENVIRONMENT
	v_eye_normal = kp_EyeNormal (n);
	v_eye_position = kp_EyePoint (pos).xyz;
#endif
}
