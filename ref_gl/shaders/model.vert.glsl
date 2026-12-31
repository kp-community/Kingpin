attribute vec4 a_position;
attribute vec4 a_position_old;
attribute vec4 a_normal;
attribute vec4 a_normal_old;
attribute vec2 a_texcoord0;
attribute float a_misc;

uniform vec3 u_frontv;
uniform vec3 u_backv;
uniform vec3 u_move;
uniform vec3 u_shade;
#ifdef MATX
uniform vec3 u_shadeb;
#endif
uniform vec3 u_ldir;
uniform float u_alpha;
uniform vec4 u_dots[64];
uniform vec3 u_lvec[12];
uniform vec3 u_lcol[12];
uniform vec4 u_pfloor;
uniform vec3 u_pdl;
uniform vec4 u_popt;
uniform float u_frac;
uniform vec3 u_rot[3];
uniform vec3 u_trans;
uniform vec3 u_vieworg;
uniform vec3 u_los;
uniform vec3 u_shadevec;
uniform float u_lheight;
uniform float u_height;

#ifdef PROPS
uniform vec4 u_props[2];
#ifdef DLIGHTS
uniform vec4 u_dlpos[8];
uniform vec4 u_dlcol[8];
#endif
#endif

#ifdef BLEND3
attribute vec4 a_position_3;
attribute vec4 a_normal_3;
uniform vec3 u_thirdv;
uniform vec3 u_nw;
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

varying vec4 v_color;
varying vec2 v_st;
#ifdef MATX
varying vec4 v_color2;
#endif
#ifdef SPEC
varying vec3 v_nrm;
varying vec3 v_mpos;
#ifdef ENV
varying vec3 v_enrm;
varying vec3 v_epos;
#endif
#endif

invariant gl_Position;

vec3 postlight (vec3 c, float nz)
{
	if (u_pfloor.w > 0.0)
		c = max (c, u_pfloor.xyz * (u_pfloor.w * (1.0 + max (nz, 0.0)) + 0.1));
	c = min (c, vec3 (1.0)) + u_pdl;
	float m = max (c.r, max (c.g, c.b));
	if (u_popt.x > 0.0 && m > 1.0)
		c *= 1.0 / m;
	c = min (c, vec3 (1.0));
	if (u_popt.y > 0.0)
		c = max (c + u_popt.z, c * u_popt.w);
	return c;
}

vec3 safenorm (vec3 v)
{
	float l = length (v);
	return l > 0.0 ? v / l : v;
}

vec3 rotate (vec3 v)
{
	return vec3 (dot (u_rot[0], v), dot (u_rot[1], v), dot (u_rot[2], v));
}

float shadedot (float idx)
{
	float q = floor (idx * 0.25);
	float r = idx - q * 4.0;
	vec4 sel = max (vec4 (1.0) - abs (vec4 (0.0, 1.0, 2.0, 3.0) - r), vec4 (0.0));
	return dot (u_dots[int (q)], sel);
}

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
	vec3 snrm = safenorm (vec3 (dot (sk0.xyz, a_normal.xyz), dot (sk1.xyz, a_normal.xyz), dot (sk2.xyz, a_normal.xyz)));
#elif defined(BLEND3)
	vec3 pos = a_position.xyz * u_frontv + a_position_old.xyz * u_backv + a_position_3.xyz * u_thirdv + u_move;
#else
	vec3 pos = a_position.xyz * u_frontv + a_position_old.xyz * u_backv + u_move;
#endif
#ifdef SHELL
#ifdef PROPS
#ifdef SKIN
	pos += snrm * u_props[1].x;
#else
	pos += a_normal.xyz * u_props[1].x;
#endif
#else
#ifdef SKIN
	pos += snrm * 4.0;
#else
	pos += a_normal.xyz * 4.0;
#endif
#endif
#endif
	vec3 outpos = pos;

#if defined(SHADOW_MD2)
	outpos.xy -= u_shadevec.xy * (pos.z + u_lheight);
	outpos.z = u_height;
#elif defined(SHADOW_MDX)
	outpos.xy -= u_shadevec.xy * (pos.z + u_lheight);
	outpos.z = a_misc * 0.01 + u_height;
#elif defined(SHADOW_MDX_DIR)
	outpos = rotate (pos);
	outpos.xy += (outpos.z + u_lheight) * u_shadevec.xy;
	outpos.z = a_misc * 0.01 + u_height;
	outpos += u_trans;
#else
	v_st = a_texcoord0;
#if defined(LIGHT_DIR) || defined(LIGHT_SMOOTH) || defined(SPEC) || defined(DLIGHTS) || defined(MATX)
#ifdef SKIN
	vec3 nlerp = snrm;
#elif defined(BLEND3)
	vec3 nlerp = safenorm (a_normal.xyz * u_nw.x + a_normal_old.xyz * u_nw.y + a_normal_3.xyz * u_nw.z);
#else
	vec3 nlerp = safenorm (a_normal.xyz * (1.0 - u_frac) + a_normal_old.xyz * u_frac);
#endif
#endif
#ifdef SPEC
	v_nrm = nlerp;
	v_mpos = pos;
#ifdef ENV
	v_enrm = gl_NormalMatrix * nlerp;
	v_epos = (gl_ModelViewMatrix * vec4 (pos, 1.0)).xyz;
#endif
#endif
#if defined(LIGHT_BASE)
	vec3 col = u_shade * shadedot (a_position.w);
#elif defined(LIGHT_CONST)
	vec3 col = u_shade;
#elif defined(LIGHT_SMOOTH)
	float t = dot (nlerp, u_ldir);
	vec3 col = u_shade * (t >= 0.0 ? 1.0 + t : 1.0 + 0.3 * t);
#else
#ifdef PROPS
	vec3 col = u_props[0].xyz;
#else
	vec3 col = vec3 (0.05);
#endif
	for (int j = 0; j < 12; j++)
	{
		float d = dot (u_lvec[j], nlerp);
		col += (d >= 0.0 ? min (d, 1.0) : 0.0) * u_lcol[j];
	}
	col = postlight (col, nlerp.z);
#endif
#ifdef MATX
	// glTF doubleSided: the back face is lit with the normal reversed (glTF 2.0 3.9.5); the fragment shader picks the colour by facing
#if defined(LIGHT_DIR)
#ifdef PROPS
	vec3 colb = u_props[0].xyz;
#else
	vec3 colb = vec3 (0.05);
#endif
	for (int j = 0; j < 12; j++)
	{
		float d = -dot (u_lvec[j], nlerp);
		colb += (d >= 0.0 ? min (d, 1.0) : 0.0) * u_lcol[j];
	}
	colb = postlight (colb, -nlerp.z);
#elif defined(LIGHT_CONST)
	vec3 colb = u_shadeb;
#else
	float tb = -dot (nlerp, u_ldir);
	vec3 colb = u_shade * (tb >= 0.0 ? 1.0 + tb : 1.0 + 0.3 * tb);
#endif
#endif
#if defined(PROPS) && defined(DLIGHTS)
	// dlight response = vertex: the model's own formula, (intensity - distance) / divisor, from every vertex; world: the world's
	// formula (the distance to the light in the vertex's tangent plane against the intensity left after the distance to that plane, squared)
	for (int j = 0; j < 8; j++)
	{
		vec3 dd = u_dlpos[j].xyz - pos;
		float a = 0.0;
		if (u_dlcol[j].w > 1.5)
		{
			float fdist = dot (dd, nlerp);
			float frad = u_dlpos[j].w - abs (fdist);
			float fd = length (dd - nlerp * fdist);
			if (frad > 0.0 && fd < frad)
			{
				a = (frad - fd) / frad;
				a *= a;
			}
		}
		else
			a = max ((u_dlpos[j].w - length (dd)) / u_props[1].z, 0.0);
		col += a * u_dlcol[j].rgb;
#ifdef MATX
		colb += a * u_dlcol[j].rgb;
#endif
	}
#endif
	v_color = clamp (vec4 (col, u_alpha), 0.0, 1.0);
#ifdef MATX
	v_color2 = clamp (vec4 (colb, u_alpha), 0.0, 1.0);
#endif
#if defined(PROPS) && defined(REFL)
	v_color.rgb *= u_props[1].y;
#endif
#ifdef REFL
	vec3 los = u_los;
#ifdef REFL_VLOS
	los = safenorm (rotate (pos) + u_trans - u_vieworg);
#endif
#ifdef SKIN
	vec3 rn = rotate (snrm);
#elif defined(BLEND3)
	vec3 rn = rotate (a_normal.xyz) * u_nw.x + rotate (a_normal_old.xyz) * u_nw.y + rotate (a_normal_3.xyz) * u_nw.z;
#else
	vec3 rn = rotate (a_normal.xyz) * (1.0 - u_frac) + rotate (a_normal_old.xyz) * u_frac;
#endif
	vec3 rr = safenorm (los - rn * (dot (los, rn) * 2.0));
	v_st = vec2 (rr.y * 0.5 + 0.5, 0.5 - rr.z * 0.5);
#endif
#endif
	gl_Position = gl_ModelViewProjectionMatrix * vec4 (outpos, 1.0);
	fog_vertex (gl_ModelViewMatrix * vec4 (outpos, 1.0));
}
