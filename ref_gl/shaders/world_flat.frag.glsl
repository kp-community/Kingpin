// A face in one colour, untextured: a brush entity's sky face.
uniform vec4 u_colour;	// the face's colour, each part 0..1
in float v_fogz;
void main ()
{
	kp_AlphaTest (u_colour.a);
	kp_FragColor = kp_FixedFog (u_colour, v_fogz);
}
