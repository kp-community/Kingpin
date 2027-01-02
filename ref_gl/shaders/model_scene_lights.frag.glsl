// The scene lights read from a model's programs.

// a world direction in the model's axes; the model matrix turns and scales evenly, so the caller normalises
vec3 to_model_axes (vec3 v)
{
	return transpose (mat3 (kp_Model)) * v;
}
