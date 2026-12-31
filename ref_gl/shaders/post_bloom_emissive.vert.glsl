// the emissive source: an overlay's emissive surfaces drawn into level 1 with the scene's depth, their glow times the fog's transmittance
varying float v_fogz;
void main ()
{
	gl_Position = ftransform ();
	v_fogz = abs ((gl_ModelViewMatrix * gl_Vertex).z);
}
