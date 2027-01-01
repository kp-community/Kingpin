// A planar shadow; a shell entity's shadow is its shell's.
invariant gl_Position;

void main ()
{
	pose_begin ();
	vec3 outpos = shadow_place (place (pose_position ()));
	gl_Position = gl_ModelViewProjectionMatrix * vec4 (outpos, 1.0);
	fog_vertex (gl_ModelViewMatrix * vec4 (outpos, 1.0));
}
