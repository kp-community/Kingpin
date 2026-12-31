attribute vec4 a_styles;	// WL_A_STYLES: the four style numbers of the surface (255 = none, 254 = fullbright, no data)
attribute vec4 a_dli;	// WL_A_DLI: up to four dlight indices (255 = none)
attribute vec3 a_vec0;	// WL_A_VEC0: the lightmap's axes (R_LightmapVecs), [0].xyz
attribute vec3 a_vec1;	// WL_A_VEC1: the lightmap's axes (R_LightmapVecs), [1].xyz
uniform vec3 u_ls[256];	// lightstyle rgb * gl_modulate
varying vec2 v_st, v_lm;
varying vec3 v_pos, v_s0, v_s1, v_s2, v_s3, v_vec0, v_vec1;
varying vec4 v_dli;
vec3 style (float s)
{
	int i = int (s + 0.5);
	return i >= 255 ? vec3 (0.0) : u_ls[i];
}
void main ()
{
	gl_Position = ftransform ();
	v_st = gl_MultiTexCoord0.xy;
	v_lm = gl_MultiTexCoord1.xy;
	v_pos = gl_Vertex.xyz;
	v_s0 = style (a_styles.x);
	v_s1 = style (a_styles.y);
	v_s2 = style (a_styles.z);
	v_s3 = style (a_styles.w);
	v_dli = a_dli;
	v_vec0 = a_vec0;
	v_vec1 = a_vec1;
	fog_vertex (gl_ModelViewMatrix * gl_Vertex);
}
