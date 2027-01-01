// A shell: its constant colour.
varying vec4 v_color;

void main ()
{
	gl_FragColor = fog_apply (v_color);
}
