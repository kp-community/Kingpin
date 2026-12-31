// Fog for the GLSL 1.20 programs, vertex part: it goes in front of a program's vertex source, which calls fog_vertex
// with the eye-space position. fog_fragment.glsl is the fragment part.
varying float v_fogz;
void fog_vertex (vec4 eye)
{
	v_fogz = abs (eye.z);
}
