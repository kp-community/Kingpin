uniform sampler2D u_tex;
uniform float u_usetex;
uniform float u_alpha;
varying vec4 v_color;
varying vec2 v_st;
#ifdef MATX
varying vec4 v_color2;
uniform vec3 u_bxf[2];
uniform vec3 u_mxf[2];
uniform vec3 u_exf[2];
uniform vec3 u_emis;
uniform float u_emuse;
uniform float u_ffront;
uniform sampler2D u_emtex;
vec2 xf (vec3 r[2], vec2 st)
{
	vec3 h = vec3 (st, 1.0);
	return vec2 (dot (r[0], h), dot (r[1], h));
}
#endif
#ifdef SPEC
uniform vec3 u_sdir;
uniform vec3 u_scol;
uniform vec3 u_eye;
uniform vec4 u_mat;
#ifdef MR
uniform sampler2D u_mr;
uniform float u_rf;
#endif
varying vec3 v_nrm;
varying vec3 v_mpos;
#ifdef ENV
uniform sampler2D u_env;
#ifdef PROPS
uniform float u_penv;
#endif
varying vec3 v_enrm;
varying vec3 v_epos;
#endif
#endif

void main ()
{
#if defined(SHADOW_MD2) || defined(SHADOW_MDX) || defined(SHADOW_MDX_DIR)
	gl_FragColor = fog_apply (vec4 (0.0, 0.0, 0.0, u_alpha));
#elif defined(SHELL)
	gl_FragColor = fog_apply (v_color);
#else
#ifdef MATX
	// glTF materials: the model's front face is GL's front face when u_ffront is 1 (the engine culls GL_FRONT for models, so normally 0);
	// 2: a single-sided run, whatever is drawn is a front face
	bool mfront = u_ffront > 1.5 || gl_FrontFacing == (u_ffront > 0.5);
	vec4 c = mfront ? v_color : v_color2;
	vec2 stb = xf (u_bxf, v_st);
#else
	vec4 c = v_color;
	vec2 stb = v_st;
#endif
	vec4 tx = vec4 (1.0);
	if (u_usetex > 0.5)
		tx = texture2D (u_tex, stb);
	c *= tx;
#ifdef SPEC
#ifdef MATX
	vec3 sn = normalize (v_nrm) * (mfront ? 1.0 : -1.0);
#else
	vec3 sn = normalize (v_nrm);
#endif
	vec3 sv = normalize (u_eye - v_mpos);
	vec3 sh = normalize (u_sdir + sv);
#ifdef MR
#ifdef MATX
	vec4 mrt = texture2D (u_mr, xf (u_mxf, v_st));
#else
	vec4 mrt = texture2D (u_mr, v_st);
#endif
	float rgh = max (mrt.g * u_rf, 0.05);
	float mtl = mrt.b * u_mat.x;
	float shn = clamp (2.0 / (rgh * rgh * rgh * rgh) - 2.0, 2.0, 1024.0);
#else
	float mtl = u_mat.x;
	float shn = u_mat.y;
#endif
	float sp = pow (max (dot (sn, sh), 0.0), shn) * step (0.0, dot (sn, u_sdir));
	vec3 f0 = mix (vec3 (0.04), tx.rgb, mtl);
	vec3 fr = f0 + (vec3 (1.0) - f0) * pow (1.0 - max (dot (sv, sh), 0.0), 5.0);
	c.rgb += fr * u_scol * (sp * u_mat.z);
#ifdef ENV
	vec3 er = reflect (normalize (v_epos), normalize (v_enrm));
	float em = 2.0 * sqrt (er.x * er.x + er.y * er.y + (er.z + 1.0) * (er.z + 1.0));
	vec3 env = texture2D (u_env, er.xy / em + 0.5).rgb;
#ifdef MR
#ifdef PROPS
	c.rgb = mix (c.rgb, f0 * env * u_penv, u_mat.w * mtl * fr.g);
#else
	c.rgb = mix (c.rgb, f0 * env * 1.4, u_mat.w * mtl * fr.g);
#endif
#else
#ifdef PROPS
	c.rgb = mix (c.rgb, f0 * env * u_penv, u_mat.w * fr.g);
#else
	c.rgb = mix (c.rgb, f0 * env * 1.4, u_mat.w * fr.g);
#endif
#endif
#endif
#endif
#ifdef MATX
	// emission (glTF 2.0 3.9.3, KHR_materials_emissive_strength): added after the lighting, before the fog
	vec3 emc = u_emis;
	if (u_emuse > 0.5)
		emc *= texture2D (u_emtex, xf (u_exf, v_st)).rgb;
	c.rgb += emc;
#endif
	gl_FragColor = fog_apply (c);
#endif
}
