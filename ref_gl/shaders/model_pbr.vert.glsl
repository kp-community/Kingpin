attribute vec4 a_position;
attribute vec4 a_position_old;
attribute vec4 a_normal;
attribute vec4 a_normal_old;
attribute vec2 a_texcoord0;
uniform vec3 u_frontv;
uniform vec3 u_backv;
uniform vec3 u_move;
uniform float u_frac;
#ifdef NMAP
attribute vec4 a_tangent;
attribute vec4 a_tangent_old;
varying vec4 v_tan;
#endif
#ifdef BLEND3
attribute vec4 a_position_3;
attribute vec4 a_normal_3;
uniform vec3 u_thirdv;
uniform vec3 u_nw;
#ifdef NMAP
attribute vec4 a_tangent_3;
#endif
#endif
#ifdef SKIN
attribute vec4 a_joints;
attribute vec4 a_weights;
uniform vec4 u_bones[3 * PAL];
vec4 sk0, sk1, sk2;
void skin_add (float j, float w)
{
	int b = int (j + 0.5) * 3;
	sk0 += u_bones[b] * w;
	sk1 += u_bones[b + 1] * w;
	sk2 += u_bones[b + 2] * w;
}
#endif
varying vec3 v_pos;
varying vec3 v_nrm;
varying vec2 v_st;
invariant gl_Position;
void main ()
{
#ifdef SKIN
	sk0 = sk1 = sk2 = vec4 (0.0);
	skin_add (a_joints.x, a_weights.x);
	skin_add (a_joints.y, a_weights.y);
	skin_add (a_joints.z, a_weights.z);
	skin_add (a_joints.w, a_weights.w);
	vec4 bp = vec4 (a_position.xyz, 1.0);
	vec3 pos = vec3 (dot (sk0, bp), dot (sk1, bp), dot (sk2, bp)) + u_move;
	vec3 n = vec3 (dot (sk0.xyz, a_normal.xyz), dot (sk1.xyz, a_normal.xyz), dot (sk2.xyz, a_normal.xyz));
#ifdef NMAP
	// the tangent's xyz goes through the blended matrix of the normal; w (the handedness) does not change
	vec4 t = vec4 (dot (sk0.xyz, a_tangent.xyz), dot (sk1.xyz, a_tangent.xyz), dot (sk2.xyz, a_tangent.xyz), a_tangent.w);
#endif
#elif defined(BLEND3)
	vec3 pos = a_position.xyz * u_frontv + a_position_old.xyz * u_backv + a_position_3.xyz * u_thirdv + u_move;
	vec3 n = a_normal.xyz * u_nw.x + a_normal_old.xyz * u_nw.y + a_normal_3.xyz * u_nw.z;
#ifdef NMAP
	vec4 t = vec4 (a_tangent.xyz * u_nw.x + a_tangent_old.xyz * u_nw.y + a_tangent_3.xyz * u_nw.z, a_tangent.w);
#endif
#else
	vec3 pos = a_position.xyz * u_frontv + a_position_old.xyz * u_backv + u_move;
	vec3 n = a_normal.xyz * (1.0 - u_frac) + a_normal_old.xyz * u_frac;
#ifdef NMAP
	vec4 t = vec4 (a_tangent.xyz * (1.0 - u_frac) + a_tangent_old.xyz * u_frac, a_tangent.w);
#endif
#endif
#ifdef NMAP
	// a morph model without tangent deltas keeps the base tangent: made perpendicular to this frame's normal (Gram-Schmidt) and given the
	// normal's length again (the MikkTSpace frame is interpolated unnormalised, with T and N of one length per vertex)
	float nn = dot (n, n);
	if (nn > 0.0)
	{
		vec3 g = t.xyz - n * (dot (n, t.xyz) / nn);
		float gg = dot (g, g);
		if (gg > 0.0)
			t.xyz = g * sqrt (nn / gg);
	}
	v_tan = t;
#endif
	v_pos = pos;
	v_nrm = n;
	v_st = a_texcoord0;
	gl_Position = gl_ModelViewProjectionMatrix * vec4 (pos, 1.0);
	fog_vertex (gl_ModelViewMatrix * vec4 (pos, 1.0));
}
