// Fog for the GLSL 1.20 programs, fragment part: it goes in front of a program's fragment source, which passes its
// colour through fog_apply. This is the fixed-function GL_EXP fog (gl_Fog), worked out per fragment as the driver does;
// a factor interpolated from the vertices would differ across long polygons. u_fogon (0 or 1) stands for
// glEnable (GL_FOG): the code that draws with the program sets it from glIsEnabled.
varying float v_fogz;
uniform float u_fogon;
vec4 fog_apply (vec4 c)
{
	float f = clamp (exp (-gl_Fog.density * v_fogz), 0.0, 1.0);
	return vec4 (mix (c.rgb, mix (gl_Fog.color.rgb, c.rgb, f), u_fogon), c.a);
}
