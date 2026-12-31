// the emissive source: an overlay's emissive surfaces drawn into level 1 with the scene's depth, their glow times the fog's transmittance
out float v_fogz;
void main ()
{
	gl_Position = kp_Transform ();
	v_fogz = kp_FogDepth (kp_Position);
}
