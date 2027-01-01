// Placement: a shell, the posed position pushed out along the normal.
vec3 place (vec3 pos)
{
	PRECISE vec3 placed = pos + pose_shell_normal () * props_shell_offset ();
	return placed;
}
