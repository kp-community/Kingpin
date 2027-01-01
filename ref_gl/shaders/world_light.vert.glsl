// The light programs' vertex stage: the variant's own position and colour inputs (place_color), and the point in the
// world, which the lights are measured from.
out vec3 v_world;
void main ()
{
	place_color ();
	v_world = (kp_Model * vec4 (kp_Position, 1.0)).xyz;
}
