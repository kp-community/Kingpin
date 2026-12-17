/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// cl_tent.c -- client side temporary entities

#define KPLOG_AREA	LA_CLIENT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"

/* Data of this file */
struct model_s	*cl_mod_gib[5];
struct model_s	*cl_mod_money;
struct sfx_s	*cl_sfx_arc;
struct sfx_s	*cl_sfx_expl1;
struct sfx_s	*cl_sfx_expl1b_big;
struct sfx_s	*cl_sfx_boom2;
struct sfx_s	*cl_sfx_fall1;
struct sfx_s	*cl_sfx_fall2;
struct sfx_s	*cl_sfx_jibs;
struct sfx_s	*cl_sfx_falls[9];
struct sfx_s	*cl_sfx_electrica;
struct sfx_s	*cl_sfx_footsteps[9][4];
/* cl_sustain_list[] element: CL_SustainParse and CL_TEntEffect's light-paint effect use it (was a function-local type) */
typedef struct
{
	int		id;
	vec3_t	org;
	float	arg[5];
} kp_lightpaint_t;
kp_lightpaint_t	cl_sustain_list[MAX_SUSTAINS];
static float	last_gib_sound;		// cls.frametime of the last thud; only CL_AddExplosions uses it

typedef enum
{
	ex_free, ex_explosion, ex_misc, ex_flash, ex_mflash, ex_poly, ex_poly2,
	ex_gib		// Kingpin: a gib with velocity, spin and gravity (CL_AddExplosions case 7)
} exptype_t;

/*
Kingpin's explosion_t: Quake II's, with Kingpin's larger entity_t and the gib and lightpaint fields at the end.
*/
typedef struct
{
	exptype_t	type;
	entity_t	ent;
	int			frames;
	float		light;
	vec3_t		lightcolor;
	float		start;
	int			baseframe;
	vec3_t		velocity;		// ex_gib: origin += velocity*dt, z -= 400*dt
	vec3_t		avelocity;		// ex_gib: angles += avelocity*dt
	int			lightpaint_frame;	// frame at which a lightpaint is added once (-1 = done / recycled slot)
	float		lightpaint_arg1;	// V_AddLightPaint's radius
	float		lightpaint_arg2;	// V_AddLightPaint's third argument, passed negated
	int			lasttime;		// cl.time of the last ex_gib update
} explosion_t;

#define	MAX_EXPLOSIONS	48
explosion_t	cl_explosions[MAX_EXPLOSIONS];


#define	MAX_BEAMS	32
/* Kingpin's beam_t: Quake II's without dest_entity */
typedef struct
{
	int		entity;
	struct model_s	*model;
	int		endtime;
	vec3_t	offset;
	vec3_t	start, end;
} beam_t;
beam_t		cl_beams[MAX_BEAMS];


// (Quake II's cl_playerbeams / CL_AddPlayerBeams do not exist in Kingpin)
#define	MAX_LASERS	32
typedef struct
{
	entity_t	ent;
	int			endtime;
} laser_t;
laser_t		cl_lasers[MAX_LASERS];

/*
The railgun's trail (as in MonkeyHarris's community patch): each shot is kept for RAIL_LIFE milliseconds and shown as a
beam, a flare where it hit and a light there, all of them fading with its age.
*/
#define	MAX_RAILS		32
#define	RAIL_LIFE		800		// ms
#define	RAIL_BEAM_LIFE	300		// ms: the beam is gone after this
#define	RAIL_LIGHT_LIFE	280		// ms: the light is gone after this
typedef struct
{
	int			time;			// cl.time of the shot, 0 = free
	vec3_t		color;
	vec3_t		start, end;
	vec3_t		normal;			// of the surface at the end, all 0 when there is none
} rail_t;
static rail_t	cl_rails[MAX_RAILS];
static int		cl_rail_next;

int				cl_rail_color = 922;	// red

//ROGUE
cl_sustain_t	cl_sustains[MAX_SUSTAINS];
//ROGUE

struct sfx_s	*cl_sfx_ric1;
struct sfx_s	*cl_sfx_ric2;
struct sfx_s	*cl_sfx_ric3;
struct sfx_s	*cl_sfx_lashit;
struct sfx_s	*cl_sfx_spark5;
struct sfx_s	*cl_sfx_spark6;
struct sfx_s	*cl_sfx_spark7;
struct sfx_s	*cl_sfx_railg;
struct sfx_s	*cl_sfx_rockexp;
struct sfx_s	*cl_sfx_grenexp;
struct sfx_s	*cl_sfx_watrexp;
// RAFAEL
struct sfx_s	*cl_sfx_plasexp;
// (Quake II's cl_sfx_footsteps[4] is the [9][4] array above)

struct model_s	*cl_mod_explode;
struct model_s	*cl_mod_smoke;
struct model_s	*cl_mod_flash;
struct model_s	*cl_mod_parasite_segment;
struct model_s	*cl_mod_grapple_cable;
struct model_s	*cl_mod_parasite_tip;
struct model_s	*cl_mod_explo4;
struct model_s	*cl_mod_bfg_explo;
struct model_s	*cl_mod_powerscreen;
// RAFAEL
struct model_s	*cl_mod_plasmaexplo;

//ROGUE
struct sfx_s	*cl_sfx_lightning;
struct sfx_s	*cl_sfx_disrexp;
struct model_s	*cl_mod_lightning;
struct model_s	*cl_mod_heatbeam;
struct model_s	*cl_mod_monster_heatbeam;
struct model_s	*cl_mod_explo4_big;

//ROGUE




// ROGUE
//rogue

//ROGUE
/*
=================
CL_RegisterTEntSounds
=================
*/
void CL_RegisterTEntSounds (void)
{
	int		i, j;
	char	name[MAX_QPATH];
	char	*surface[9] = {"step pavement", "step rug", "step gravel", "step metal heavy",
		"step metal light", "step tin", "step marble", "step wood", "step water"};

	// PMM - version stuff
//	Com_Printf ("%s\n", ROGUE_VERSION_STRING);
	// PMM
	cl_sfx_ric1 = S_RegisterSound ("weapons/ric1.wav");
	cl_sfx_ric2 = S_RegisterSound ("weapons/ric2.wav");
	cl_sfx_ric3 = S_RegisterSound ("weapons/ric3.wav");
	cl_sfx_arc = S_RegisterSound ("world/arc.wav");
	cl_sfx_electrica = S_RegisterSound ("world/shock.wav");
	cl_sfx_expl1 = S_RegisterSound ("world/explosion1.wav");
	cl_sfx_expl1b_big = S_RegisterSound ("world/explosion1.wav");
	cl_sfx_boom2 = S_RegisterSound ("world/explosion2.wav");
	cl_sfx_fall2 = S_RegisterSound ("actors/player/male/fall2.wav");
	cl_sfx_fall1 = S_RegisterSound ("actors/player/male/fall1.wav");
	cl_sfx_jibs = S_RegisterSound ("actors/player/bodyfalls/jibs.wav");

	for (i=0 ; i<9 ; i++)
	{
		Com_sprintf (name, sizeof(name), "actors/player/%s/land1.wav", surface[i]);
		cl_sfx_falls[i] = S_RegisterSound (name);
		for (j=0 ; j<4 ; j++)
		{
			Com_sprintf (name, sizeof(name), "actors/player/%s/step%i.wav", surface[i], j+1);
			cl_sfx_footsteps[i][j] = S_RegisterSound (name);
		}
	}
}	

/*
=================
CL_RegisterTEntModels
=================
*/
void CL_RegisterTEntModels (void)
{
	cl_mod_gib[0] = re.RegisterModel ("models/props/gibs/gib1.mdx");
	cl_mod_gib[1] = re.RegisterModel ("models/props/gibs/gib2.mdx");
	cl_mod_gib[2] = re.RegisterModel ("models/props/gibs/gib3.mdx");
	cl_mod_gib[3] = re.RegisterModel ("models/props/gibs/gib4.mdx");
	cl_mod_gib[4] = re.RegisterModel ("models/props/gibs/gib5.mdx");
	cl_mod_money = re.RegisterModel ("models/pu_icon/money/money_lg.md2");
//ROGUE
}	

/*
=================
CL_ClearTEnts
=================
*/
void CL_ClearTEnts (void)
{
	memset (cl_beams, 0, sizeof(cl_beams));
	memset (cl_explosions, 0, sizeof(cl_explosions));
	memset (cl_lasers, 0, sizeof(cl_lasers));
	memset (cl_rails, 0, sizeof(cl_rails));
}

/* finds a sustain slot (in cl_sustain_list) whose id is not cl.time, stamps it with cl.time and
   returns it; NULL when all 32 are stamped.  CL_ProcessSustain tests the same id as "id > 0".  Returns void * because the
   entry type is local to the functions that use it. */
void *CL_AllocSustain (void)
{
	int			i;

	for (i=0 ; i< 32 ; i++)
	{
		if (cl_sustain_list[i].id != cl.time)
		{
			cl_sustain_list[i].id = cl.time;
			return &cl_sustain_list[i];
		}
	}
	return NULL;
}

/*
=================
CL_AllocExplosion
=================
*/
explosion_t *CL_AllocExplosion (void)
{
	int		i;
	int		time;
	int		index;
	
	for (i=0 ; i<MAX_EXPLOSIONS ; i++)
	{
		if (cl_explosions[i].type == ex_free)
		{
			memset (&cl_explosions[i], 0, sizeof (cl_explosions[i]));
			return &cl_explosions[i];
		}
	}
// find the oldest explosion
	time = cl.time;
	index = 0;

	for (i=0 ; i<MAX_EXPLOSIONS ; i++)
		if (cl_explosions[i].start < time)
		{
			time = cl_explosions[i].start;
			index = i;
		}
	memset (&cl_explosions[index], 0, sizeof (cl_explosions[index]));
	cl_explosions[index].lightpaint_frame = -1;
	return &cl_explosions[index];
}

// one temporary entity as the server sent it: the message's own values, nothing worked out from them
typedef struct
{
	int		type;			// temp_event_t
	vec3_t	pos[3];			// its positions, in message order
	vec3_t	dir;			// its direction (from the normal table)
	float	angles[2];		// TE_SURFACE_SPRITE_ENTITY's pitch and yaw
	int		arg[5];			// its bytes and shorts, in message order
} tent_t;

/*
=================
CL_AddBeam
=================
*/
static int CL_AddBeam (const tent_t *te, struct model_s *model)
{
	int		ent;
	vec3_t	start, end;
	beam_t	*b;
	int		i;
	
	ent = te->arg[0];
	
	VectorCopy (te->pos[0], start);
	VectorCopy (te->pos[1], end);

// override any beam with the same entity
	for (i=0, b=cl_beams ; i< MAX_BEAMS ; i++, b++)
		if (b->entity == ent)
		{
			b->entity = ent;
			b->model = model;
			b->endtime = cl.time + 200;
			VectorCopy (start, b->start);
			VectorCopy (end, b->end);
			VectorClear (b->offset);
			return ent;
		}

// find a free beam
	for (i=0, b=cl_beams ; i< MAX_BEAMS ; i++, b++)
	{
		if (!b->model || b->endtime < cl.time)
		{
			b->entity = ent;
			b->model = model;
			b->endtime = cl.time + 200;
			VectorCopy (start, b->start);
			VectorCopy (end, b->end);
			VectorClear (b->offset);
			return ent;
		}
	}
	Com_Printf ("beam list overflow!\n");	
	return ent;
}

/*
=================
CL_AddBeam2
=================
*/
static int CL_AddBeam2 (const tent_t *te, struct model_s *model)
{
	int		ent;
	vec3_t	start, end, offset;
	beam_t	*b;
	int		i;
	
	ent = te->arg[0];
	
	VectorCopy (te->pos[0], start);
	VectorCopy (te->pos[1], end);
	VectorCopy (te->pos[2], offset);

//	Com_Printf ("end- %f %f %f\n", end[0], end[1], end[2]);

// override any beam with the same entity

	for (i=0, b=cl_beams ; i< MAX_BEAMS ; i++, b++)
		if (b->entity == ent)
		{
			b->entity = ent;
			b->model = model;
			b->endtime = cl.time + 200;
			VectorCopy (start, b->start);
			VectorCopy (end, b->end);
			VectorCopy (offset, b->offset);
			return ent;
		}

// find a free beam
	for (i=0, b=cl_beams ; i< MAX_BEAMS ; i++, b++)
	{
		if (!b->model || b->endtime < cl.time)
		{
			b->entity = ent;
			b->model = model;
			b->endtime = cl.time + 200;	
			VectorCopy (start, b->start);
			VectorCopy (end, b->end);
			VectorCopy (offset, b->offset);
			return ent;
		}
	}
	Com_Printf ("beam list overflow!\n");	
	return ent;
}

/*
=================
CL_AddLaser
=================
*/
static void CL_AddLaser (const tent_t *te, int colors)
{
	vec3_t	start;
	vec3_t	end;
	laser_t	*l;
	int		i;

	VectorCopy (te->pos[0], start);
	VectorCopy (te->pos[1], end);

	for (i=0, l=cl_lasers ; i< MAX_LASERS ; i++, l++)
	{
		if (l->endtime < cl.time)
		{
			l->ent.flags = RF_TRANSLUCENT | RF_BEAM;
			VectorCopy (start, l->ent.origin);
			VectorCopy (end, l->ent.oldorigin);
			l->ent.alpha = 0.30;
			l->ent.skinnum = (colors >> ((Q_rand() % 4)*8)) & 0xff;
			l->ent.model = NULL;
			l->ent.frame = 4;
			l->endtime = cl.time + 100;
			return;
		}
	}
}

//=============
//ROGUE

//ROGUE
//=============


/*
=================
CL_RailColor
=================
*/
void CL_RailColor (vec3_t color)
{
	color[0] = (cl_rail_color / 100 % 10) / 9.0f;
	color[1] = (cl_rail_color / 10 % 10) / 9.0f;
	color[2] = (cl_rail_color % 10) / 9.0f;
}

/*
=================
CL_AddRail

Keeps a shot of the railgun from start to end, in the colour of the moment. The surface it hit is found by a trace of 1
unit from the end, back along dir, against the world and the solid entities, past see-through brushes and up to 8 entities drawn with alpha surfaces.
=================
*/
static void CL_AddRail (vec3_t start, vec3_t end, vec3_t dir)
{
	rail_t		*r = &cl_rails[cl_rail_next];
	vec3_t		back;
	trace_t		tr;

	VectorSubtract (end, dir, back);
	tr = CL_TraceThroughAlpha (end, vec3_origin, vec3_origin, back, MASK_SOLID, 0);

	r->time = cl.time;
	CL_RailColor (r->color);
	VectorCopy (start, r->start);
	VectorCopy (end, r->end);
	VectorCopy (tr.plane.normal, r->normal);
	cl_rail_next = (cl_rail_next + 1) % MAX_RAILS;
}

// what each temporary entity carries after its type, in message order: p a position, d a direction, b a byte, s a short,
// a an angle. No row: not one this client takes
static const char *const te_layout[] =
{
	[TE_GUNSHOT] = "pd", [TE_GUNSHOT_VISIBLE] = "pd", [TE_BLOOD] = "pb", [TE_BLASTER] = "pd",
	[TE_RAILTRAIL] = "ppd", [TE_SHOTGUN] = "pd", [TE_EXPLOSION1] = "pdbb", [TE_EXPLOSION2] = "p",
	[TE_ROCKET_EXPLOSION] = "p", [TE_GRENADE_EXPLOSION] = "p", [TE_METAL_SPARKS] = "pd", [TE_SPARKS] = "pd",
	[TE_SPLASH] = "bpdb", [TE_BUBBLETRAIL] = "pp", [TE_SCREEN_SPARKS] = "pd", [TE_SHIELD_SPARKS] = "pd",
	[TE_BULLET_SPARKS] = "pd", [TE_LASER_SPARKS] = "bpdb", [TE_PARASITE_ATTACK] = "spp",
	[TE_ROCKET_EXPLOSION_WATER] = "p", [TE_GRENADE_EXPLOSION_WATER] = "p", [TE_MEDIC_CABLE_ATTACK] = "spp",
	[TE_BFG_EXPLOSION] = "p", [TE_BFG_BIGEXPLOSION] = "p", [TE_BOSSTPORT] = "p", [TE_BFG_LASER] = "pp",
	[TE_GRAPPLE_CABLE] = "sppp", [TE_WELDING_SPARKS] = "bpdb", [TE_GREENBLOOD] = "pd",
	[TE_BLUEHYPERBLASTER] = "pd", [TE_PLASMA_EXPLOSION] = "p", [TE_TUNNEL_SPARKS] = "bpdb",
	[TE_SFXFIRE] = "pbb", [TE_SFXSMOKE] = "pbb", [TE_SFXFIREGO] = "pb", [TE_SNOW] = "pssss",
	[TE_RAIN] = "psssss", [TE_BLOOD_DRIP] = "", [TE_BLOOD_SPLAT] = "", [TE_BLOOD_POOL] = "pd",
	[TE_SURFACE_SPRITE_ENTITY] = "bbbpaa", [TE_BURN_TO_A_CRISP] = "p", [TE_CONCUSSION_EXPLOSION] = "pdb",
	[TE_CONCUSSION_EXPLOSION_WATER] = "pdb", [TE_EXPLOSION1B] = "pdbb", [TE_IMPACT] = "pd",
	[TE_EXPLOSION1C] = "pdbb", [TE_SFXSTEAM] = "pdbbbbb", [TE_SFXSMOKE2] = "ppbbbb",
	[TE_IMPACT_CONCUSSION] = "pd", [TE_ART_BURN] = "psbbbb", [TE_FOG_BRUSH] = "pp", [TE_GIBS] = "pdbbbb",
	[TE_CONCUSSION_EXPLOSION_BIG] = "pdb", [TE_SFXFIRET] = "pbb"
};

// reads one temporary entity, from its type byte on. false: the type is not one this client takes, and only the type byte was read
static qboolean MSG_ReadTEnt (sizebuf_t *msg, tent_t *te)
{
	const char	*f;
	int			npos = 0, nang = 0, narg = 0;

	memset (te, 0, sizeof(*te));
	te->type = MSG_ReadByte (msg);
	if (te->type < 0 || te->type >= (int)(sizeof(te_layout) / sizeof(te_layout[0])) || !te_layout[te->type])
		return false;
	for (f = te_layout[te->type]; *f; f++)
	{
		switch (*f)
		{
		case 'p':	MSG_ReadPos (msg, te->pos[npos++]);	break;
		case 'd':	MSG_ReadDir (msg, te->dir);			break;
		case 'a':	te->angles[nang++] = MSG_ReadAngle (msg);	break;
		case 'b':	te->arg[narg++] = MSG_ReadByte (msg);	break;
		case 's':	te->arg[narg++] = MSG_ReadShort (msg);	break;
		}
	}
	return true;
}

static byte splash_color[] = {0x00, 0xe0, 0xb0, 0x50, 0xd0, 0xe0, 0xe8};

/* Kingpin's CL_TEntEffect: Quake II's switch with Kingpin's own TE_ events (temp_event_t, game/q_shared.h). Effects go through
   re.SFXSpritesNew (13 stack arguments).
   Notes: TE_BLOOD and TE_SFXFIRE/TE_SFXFIRET use `dir` without reading it (as the original game does); TE_SFXFIRE and TE_SFXFIRET
   are two copies that differ only in the sprite id (as in the original game). */
static void CL_TEntEffect (const tent_t *te)
{
	int		type;
	/* scratch locals shared by several Kingpin cases: shf0 = ART_BURN radius + SFXFIREGO life, shf1 = `life` of the SFX
	   fire/smoke/steam cases (+ EXPLOSION1 h2), shf2 = `w` of SFXFIRE/SFXFIRET, shi0 = SFXFIREGO k + SNOW ny, shi1 = `size` of
	   SFXFIRE/SFXFIRET/SFXSMOKE/SFXSMOKE2. */
	float	shf0, shf1, shf2;
	int		shi0, shi1, shi2;
	vec3_t	pos, pos2, dir;
	explosion_t	*ex;
	int		cnt, r;

	type = te->type;

	switch (type)
	{
	case TE_FOG_BRUSH:
		{
			vec3_t		ang, tmp;
			double		d;

			VectorCopy (te->pos[0], tmp);
			VectorCopy (te->pos[1], ang);
			// the density goes through a double on its way to the renderer
			if (re.AddFogBrush)		// ref-ex: NULL for the 1.21 renderer (its slot 32 is stack garbage)
				re.AddFogBrush (tmp, (d = ang[0]));
		}
		break;

	case TE_ART_BURN:			// used to mark surfaces by artists
		{
			kp_lightpaint_t	*s;
			vec3_t		vel;
			float		b;

			VectorCopy (te->pos[0], pos);
			shf0 = (float)te->arg[0];
			vel[0] = te->arg[1] * 0.00392156862745098;
			vel[1] = te->arg[2] * 0.00392156862745098;
			vel[2] = te->arg[3] * 0.00392156862745098;
			b = (te->arg[4] - 127.0) * 0.007874015748031496;
			s = CL_AllocSustain ();
			VectorCopy (pos, s->org);
			s->arg[2] = vel[0];
			s->arg[3] = vel[1];
			s->arg[4] = vel[2];
			s->arg[0] = shf0;
			s->arg[1] = b;
		}
		break;

	case TE_SFXFIREGO:
		{
			float		a;
			vec3_t		vel;
			int			r1, r2, r3;

			VectorCopy (te->pos[0], pos);
			shf0 = te->arg[0] * 0.1;
			shi0 = Q_rand () % 10 + 20;
			vel[0] = vel[1] = 0;
			vel[2] = 0;
			a = (float)shi0;
			r3 = Q_rand () % 25;
			r2 = Q_rand () % 20;
			r1 = Q_rand () % 2;
			re.SFXSpritesNew (0x6e + r1, 0, pos, vel, 0, shf0, 1.0f, 0, shf0 * 0.25, a, (float)r2 + ((shi0 >> 2) + shi0),
				(shi0 >> 1) + a, (float)r3 + shi0 * 2);
		}
		break;

	case TE_SNOW:
		{
			vec3_t		ang, p, tmp, vel;
			int		i, k, nx, nz;
			trace_t		tr;

			VectorCopy (te->pos[0], tmp);
			cnt = te->arg[0];
			nx = te->arg[1];
			shi0 = te->arg[2];
			nz = te->arg[3];
			for (i=0 ; i<cnt ; i++)
			{
				VectorCopy (tmp, p);
				p[0] += Q_rand () % nx - (nx >> 1);
				p[1] += Q_rand () % shi0 - (shi0 >> 1);
				p[2] += (nz >> 1) + 1;
				VectorCopy (p, ang);
				ang[2] -= 8192.0f;
				tr = CL_PMTrace (p, vec3_origin, vec3_origin, ang);
				if (tr.fraction < 1.0)
				{
					VectorCopy (p, vel);
					k = abs ((int)(p[2] - tr.endpos[2]));
					if (k == 0)
						k = 1;
					vel[2] -= (float)(Q_rand () % k);
					CL_AddSnowParticle (vel, p[2], tr.endpos[2]);
				}
			}
		}
		break;

	case TE_RAIN:
		{
			vec3_t		ang, p, tmp, vel;
			int		i, k, nx, ny, nz, rainarg;
			trace_t		tr;

			VectorCopy (te->pos[0], ang);
			cnt = te->arg[0];
			nx = te->arg[1];
			ny = te->arg[2];
			nz = te->arg[3];
			rainarg = te->arg[4];
			for (i=0 ; i<cnt ; i++)
			{
				VectorCopy (ang, p);
				p[0] += Q_rand () % nx - (nx >> 1);
				p[1] += Q_rand () % ny - (ny >> 1);
				p[2] += (nz >> 1) + 1;
				VectorCopy (p, tmp);
				tmp[2] -= 8192.0f;
				tr = CL_PMTrace (p, vec3_origin, vec3_origin, tmp);
				if (tr.fraction < 1.0)
				{
					VectorCopy (p, vel);
					k = abs ((int)(p[2] - tr.endpos[2]));
					if (k == 0)
						vel[2] = p[2] - 1.0f;
					else
						vel[2] -= (float)(Q_rand () % k + 1);
					CL_AddRainParticle (vel, p[2], tr.endpos[2], rainarg);
				}
			}
		}
		break;

	case TE_SFXFIRE:
		{
			float		a, f;
			vec3_t		ang, vel;
			int		tt, r1, r2;

			VectorCopy (te->pos[0], pos);
			shi1 = te->arg[0];
			tt = te->arg[1];
			if (tt)
				shf1 = tt * 0.1f;
			else
				shf1 = 0.5f;
			VectorMA (pos, 4, dir, ang);	// `dir` is used unread, as in the original game
			vel[0] = vel[1] = 0;
			vel[2] = 10.0f;
			f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
			vel[2] = (f + f - 1.0) * 4.0 + vel[2];
			shf2 = (float)((shi1 >> 2) + shi1);
			a = (float)shi1;
			r2 = Q_rand ();
			r1 = Q_rand ();
			re.SFXSpritesNew (9, SFX_FLAG_UPRIGHT, pos, vel, 0, 0.7f, shf1, 0, 0.3f, a, ((float)r1 * (1.0f / Q_RAND_MAX) * 2.0 - 0.5) * 10.0 + shf2,
				(shi1 >> 1) + a, ((float)r2 * (1.0f / Q_RAND_MAX) * 2.0 - 0.5) * 15.0 + shf2);
		}
		break;

	case TE_SFXFIRET:
		{
			float		a, f;
			vec3_t		ang, vel;
			int		tt, r1, r2;

			VectorCopy (te->pos[0], pos);
			shi1 = te->arg[0];
			tt = te->arg[1];
			if (tt)
				shf1 = tt * 0.1f;
			else
				shf1 = 0.5f;
			VectorMA (pos, 4, dir, ang);	// `dir` is used unread, as in the original game
			vel[0] = vel[1] = 0;
			vel[2] = 10.0f;
			f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
			vel[2] = (f + f - 1.0) * 4.0 + vel[2];
			shf2 = (float)((shi1 >> 2) + shi1);
			a = (float)shi1;
			r2 = Q_rand ();
			r1 = Q_rand ();
			re.SFXSpritesNew (0x80, SFX_FLAG_UPRIGHT, pos, vel, 0, 0.7f, shf1, 0, 0.3f, a, ((float)r1 * (1.0f / Q_RAND_MAX) * 2.0 - 0.5) * 10.0 + shf2,
				(shi1 >> 1) + a, ((float)r2 * (1.0f / Q_RAND_MAX) * 2.0 - 0.5) * 15.0 + shf2);
		}
		break;

	case TE_SFXSMOKE:
		{
			vec3_t	vel;
			float	f;
			int		tt, r1, r2;

			VectorCopy (te->pos[0], pos);
			shi1 = te->arg[0];
			tt = te->arg[1];
			if (tt)
				shf1 = tt * 0.1f;
			else
				shf1 = 0.4f;
			f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
			vel[0] = (f + f - 1.0) * (shi1 >> 3);
			f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
			vel[1] = (f + f - 1.0) * (shi1 >> 3);
			f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
			vel[2] = (f + f + 1.0) * (shi1 >> 2);
			shi2 = shi1 - shi1 / 5;
			r2 = Q_rand ();
			r1 = Q_rand ();
			re.SFXSpritesNew (8, 0, pos, vel, 0, 4.5f, shf1, 0, 1.8f, shi1, ((float)r1 * (1.0f / Q_RAND_MAX) * 2.0 - 1.0) * 16.0 + shi1 * 4,
				shi2, ((float)r2 * (1.0f / Q_RAND_MAX) * 2.0 - 1.0) * 16.0 + shi2 * 6);
		}
		break;

	case TE_SFXSMOKE2:
		{
			vec3_t	vel;
			float	a, f;
			int		tt, n, r1, r2;

			VectorCopy (te->pos[0], pos);
			VectorCopy (te->pos[1], dir);
			shi1 = te->arg[0];
			a = (float)te->arg[1];
			n = (int)(float)te->arg[2];
			tt = te->arg[3];
			if (tt)
				shf1 = tt * 0.1f;
			else
				shf1 = 0.4f;
			if (dir[0] == 0 && dir[1] == 0 && dir[2] == 0)
			{
				f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
				vel[0] = (f + f - 1.0) * (shi1 >> 3);
				f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
				vel[1] = (f + f - 1.0) * (shi1 >> 3);
				f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
				vel[2] = (f + f) * n;
			}
			else
			{
				VectorCopy (dir, vel);
			}
			shi2 = shi1 - shi1 / 5;
			r2 = Q_rand ();
			r1 = Q_rand ();
			re.SFXSpritesNew (8, 0, pos, vel, 0, a, shf1, 0, 1.8f, shi1, ((float)r1 * (1.0f / Q_RAND_MAX) * 2.0 - 1.0) * 16.0 + shi1 * 4,
				shi2, ((float)r2 * (1.0f / Q_RAND_MAX) * 2.0 - 1.0) * 16.0 + shi2 * 6);
		}
		break;

	case TE_SFXSTEAM:
		{
			float		a, b;
			vec3_t		ang;
			double		d;
			int		i, j, k, n, tt, r1, r2, r3, r4, r5;

			VectorCopy (te->pos[0], pos);
			VectorCopy (te->dir, dir);
			n = te->arg[0];
			k = te->arg[1];
			a = (float)te->arg[2];
			b = (float)te->arg[3];
			tt = te->arg[4];
			if (tt)
				shf1 = tt * 0.1f;
			else
				shf1 = 0.2f;
			i = 0;
			if (n > 0)
			{
				do
				{
					for (j=0 ; j<k ; j++)
					{
						ang[0] = dir[0] * 25 + (float)((Q_rand () & 3) - 2);
						ang[1] = dir[1] * 25 + (float)((Q_rand () & 3) - 2);
						ang[2] = dir[2] * 25 + (float)((Q_rand () & 3) - 2) + (double)i;	// i converted as a double
						r5 = Q_rand () & 8;
						r4 = Q_rand () & 8;
						r3 = Q_rand () & 8;
						r2 = Q_rand () & 8;
						r1 = Q_rand () & 7;
						re.SFXSpritesNew (10, 0, pos, ang, 0, (float)r1 * 0.25 + 1.0, shf1, shf1, 0.2f,
							(float)(r2 - 4) + i * a, (float)(r3 - 4) + i * a,
							((float)(r4 - 4) + b) + i * a, ((float)(r5 - 4) + b) + i * a);
					}
					d = i * 0.1;
					i++;
					pos[0] = (dir[0] * 8.0) * d + pos[0];
					pos[1] = (dir[1] * 8.0) * d + pos[1];
					pos[2] = (dir[2] * 8.0) * d + pos[2];
				} while (i < n);
			}
		}
		break;

	case TE_SURFACE_SPRITE_ENTITY:
		{
			vec3_t		ang;
			float		h, w;
			int		id;

			id = te->arg[0];
			w = (float)te->arg[1];
			h = (float)te->arg[2];
			VectorCopy (te->pos[0], pos);
			ang[0] = te->angles[0];
			ang[1] = te->angles[1];
			ang[2] = 0;
			AngleVectors (ang, dir, NULL, NULL);
			if (id == 1)
				re.SFXSpritesNew (id, 2, pos, dir, 0, 1000000.0f, 1.0f, 0, 9.0f, w, w, h, h);
			else if (id == 5)
			{
				if (cl_parental_lock->value && !cl_parental_override->value)
					break;
				re.SFXSpritesNew (5, 2, pos, dir, 0, cl_bloodtime->value * 40.0, 1.0f, 0, 9.0f, w, w, h, h);
			}
			else if (id == 0)
			{
				if (cl_parental_lock->value && !cl_parental_override->value)
					break;
				re.SFXSpritesNew (0, 2, pos, dir, 0, cl_bloodtime->value * 40.0, 1.0f, 0, 9.0f, w, w, h, h);
			}
			else if (id != 2)
				re.SFXSpritesNew (id, 2, pos, dir, 0, 10.0f, 1.0f, 0, 9.0f, w, w, h, h);
			else
			{
				float	c;

				c = (float)Q_rand () * (1.0f / Q_RAND_MAX) * 2.0 - 1.0;
				re.SFXSpritesNew (2, 6, pos, dir, 0, 0.6f, 1.0f, 0, 0.2f, 0, (c * w) * 0.5f + w, 0, (c * h) * 0.5f + h);
			}
		}
		break;

	case TE_BLOOD_POOL:			// bullet hitting flesh
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		CL_BloodImpact (pos, dir, 5, 1);
		break;

	case TE_BLOOD:
		VectorCopy (te->pos[0], pos);
		cnt = te->arg[0];
		CL_BloodImpact (pos, dir, 7, cnt);	// `dir` is passed unread, as in the original game
		break;

	case TE_METAL_SPARKS:
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		CL_MetalSparks (pos, dir, Q_rand () % 6 + 1);
		cnt = Q_rand () & 8;
		if (cnt == 0)
			S_StartSound (pos, 0, 0, cl_sfx_ric1, 1, ATTN_NORM, 0);
		else if (cnt == 1)
			S_StartSound (pos, 0, 0, cl_sfx_ric2, 1, ATTN_NORM, 0);
		else if (cnt == 2)
			S_StartSound (pos, 0, 0, cl_sfx_ric3, 1, ATTN_NORM, 0);
		break;

	case TE_GUNSHOT:			// bullet hitting wall
	case TE_GUNSHOT_VISIBLE:
	case TE_SPARKS:
	case TE_BULLET_SPARKS:
	case TE_IMPACT:
	case TE_IMPACT_CONCUSSION:
		{
			vec3_t		ang, p, tmp;
			float		f, g, life;
			int		i;

			VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		if (type == TE_GUNSHOT || type == TE_IMPACT || type == TE_GUNSHOT_VISIBLE || type == TE_IMPACT_CONCUSSION)
			{
				if (type == TE_IMPACT)
					life = 0.05f;
				else
					life = 0.2f;
				VectorMA (pos, 4, dir, tmp);
				VectorScale (dir, 12, p);

		if (p[2] <= 1.0f)
				{
					f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
					g = f + f - 1.0 + 1.0;
					p[2] += g + g;
				}
				if (type == TE_GUNSHOT_VISIBLE)
				{
					for (cnt = Q_rand () % 6 + 3; cnt > 0; cnt--)
					{
						for (i=0 ; i<3 ; i++)
							ang[i] = (frand () * 300 + 200) * dir[i] * 0.5;
						CL_SpawnSpark (pos, ang, (frand () + 1.0) * 0.2, 0.05f);
					}
				}
				re.SFXSpritesNew (8, 0, pos, p, 0, 0.4f, life, 0, 0.2f, 1.0f, 96.0f, 1.0f, 96.0f);
				VectorScale (dir, 8, p);
				if (p[2] <= 1.0f)
				{
					f = (float)Q_rand () * (1.0f / Q_RAND_MAX);
					p[2] += (f + f - 1.0 + 1.0) * 6.0;
				}
				re.SFXSpritesNew (8, 0, pos, p, 0, 0.5f, life + life, 0, 0.2f, 1.0f, 80.0f, 1.0f, 80.0f);
			}
			if (type == TE_SPARKS || type == TE_IMPACT_CONCUSSION)
				break;
			
			// impact sound
			cnt = Q_rand()&15;
			if (cnt == 1)
				S_StartSound (pos, 0, 0, cl_sfx_ric1, 1, ATTN_NORM, 0);
			else if (cnt == 2)
				S_StartSound (pos, 0, 0, cl_sfx_ric2, 1, ATTN_NORM, 0);
			else if (cnt == 3)
				S_StartSound (pos, 0, 0, cl_sfx_ric3, 1, ATTN_NORM, 0);
		}

		break;
		
	case TE_SCREEN_SPARKS:
	case TE_SHIELD_SPARKS:
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		if (type == TE_SCREEN_SPARKS)
			CL_ParticleEffect (pos, dir, 0xd0, 40);
		else
			CL_ParticleEffect (pos, dir, 0xb0, 40);
		break;
		
	case TE_SHOTGUN:			// bullet hitting wall
		break;

	case TE_SPLASH:			// bullet hitting water
		{
			int		i;
			cspark_t	*sp;
			vec3_t		vel;

			cnt = te->arg[0];
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		r = te->arg[1];
		if (r == SPLASH_SPARKS || r == SPLASH_SPARKS_P)
			{
				for (i=cnt ; i>0 ; i--)
				{
					vel[0] = (Q_rand() & 255) - 128;
					vel[1] = (Q_rand () & 255) - 128;
					vel[2] = dir[2];
					sp = CL_SpawnSpark (pos, vel, frand () * 0.6400000000000001, 0.1f);
					if (sp)
						sp->light = 32;
					vel[0] = (Q_rand () & 255) - 128;
					vel[1] = (Q_rand () & 255) - 128;
					CL_SpawnSpark (pos, vel, 0.2f, 0.05f);
				}
				if (r != SPLASH_SPARKS_P)
				S_StartSound (pos, 0, 0, cl_sfx_arc, 1, ATTN_STATIC, 0);
			}
			else if (r == SPLASH_BLOOD)
				CL_BloodImpact (pos, dir, 7, cnt);
			else
				CL_ParticleEffect (pos, dir, (r > 6) ? 0 : splash_color[r], cnt);
		}
		break;

	case TE_LASER_SPARKS:
		cnt = te->arg[0];
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		r = te->arg[1];
		CL_ParticleEffect2 (pos, dir, r, cnt);
		break;

	// RAFAEL
	case TE_BLUEHYPERBLASTER:
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		CL_BlasterParticles (pos, dir);
		break;

	case TE_GIBS:
		{
			int		i, k, n, z;
			float		w;

			VectorCopy (te->pos[0], pos);
			VectorCopy (te->dir, dir);
			cnt = te->arg[0];
			k = te->arg[1];
			r = te->arg[2];
			w = (float)te->arg[3];
			if (cl_parental_lock->value && !cl_parental_override->value)
				break;
			S_StartSound (pos, 0, 0, cl_sfx_jibs, 1, ATTN_NORM, 0);
			for (i=0 ; i<cnt ; i++)
			{
				ex = CL_AllocExplosion ();
				VectorCopy (pos, ex->ent.origin);
				if (r)
				{
					n = r + r;
					ex->ent.origin[0] += (float)(Q_rand () % n - r);
					ex->ent.origin[1] += (float)(Q_rand () % n - r);
					z = Q_rand () % n - r;
					ex->ent.origin[2] += frand () * 16.0 * (r == 16) + z;
				}
				ex->velocity[0] = crand () * w;
				ex->velocity[1] = crand () * w;
				ex->velocity[2] = frand () * w * 3 + 120.0f;
				VectorMA (ex->velocity, k, dir, ex->velocity);
				if (VectorLength (ex->velocity) > 500.0f)
				{
					VectorNormalize (ex->velocity);
					VectorScale (ex->velocity, 500.0f, ex->velocity);
				}
				VectorCopy (ex->ent.origin, ex->ent.oldorigin);
				ex->avelocity[0] = frand () * 600;
				ex->avelocity[1] = frand () * 600;
				ex->avelocity[2] = frand () * 600;
				ex->type = ex_gib;
				ex->baseframe = -1;
				ex->ent.renderfx2 = RF2_NOSHADOW;
				ex->ent.flags = RF_MINLIGHT;
				ex->start = (float)cl.time;
				ex->ent.model = cl_mod_gib[Q_rand () % 5];
				ex->frames = Q_rand () % 50 + 150;
				ex->lasttime = cl.time;
			}
		}
		break;

	case TE_BLASTER:			// blaster hitting wall
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		CL_BlasterParticles (pos, dir);

		ex = CL_AllocExplosion ();
		VectorCopy (pos, ex->ent.origin);
		ex->ent.angles[0] = acos(dir[2]) * 57.29577951308232;
		ex->ent.angles[2] = atan2(dir[1], dir[0]) * 57.29577951308232;

		ex->type = ex_misc;
		ex->ent.flags = RF_FULLBRIGHT|RF_TRANSLUCENT;
		ex->start = cl.frame.servertime - cls.frame_msec;
		ex->light = 150;
		ex->lightcolor[0] = 1;
		ex->lightcolor[1] = 1;
		ex->ent.model = cl_mod_explode;
		ex->frames = 4;
		break;
		
	case TE_RAILTRAIL:			// railgun effect
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->pos[1], pos2);
		VectorCopy (te->dir, dir);
		CL_AddRail (pos, pos2, dir);
		break;

	case TE_EXPLOSION2:
	case TE_GRENADE_EXPLOSION:
	case TE_GRENADE_EXPLOSION_WATER:
		VectorCopy (te->pos[0], pos);

		ex = CL_AllocExplosion ();
		VectorCopy (pos, ex->ent.origin);
		ex->type = ex_poly;
		ex->ent.flags = RF_FULLBRIGHT;
		ex->start = cl.frame.servertime - cls.frame_msec;
		ex->light = 350;
		ex->lightcolor[0] = 1.0;
		ex->lightcolor[1] = 0.5;
		ex->lightcolor[2] = 0.5;
		ex->ent.model = cl_mod_explo4;
		ex->frames = 19;
		ex->baseframe = 30;
		ex->ent.angles[1] = Q_rand() % 360;
		CL_ExplosionParticles (pos);
		if (type == TE_GRENADE_EXPLOSION_WATER)
			S_StartSound (pos, 0, 0, cl_sfx_expl1b_big, 1, ATTN_NORM, 0);
		else
			S_StartSound (pos, 0, 0, cl_sfx_expl1, 1, ATTN_NORM, 0);
		break;

	// RAFAEL
	case TE_PLASMA_EXPLOSION:
		VectorCopy (te->pos[0], pos);
		ex = CL_AllocExplosion ();
		VectorCopy (pos, ex->ent.origin);
		ex->type = ex_poly;
		ex->ent.flags = RF_FULLBRIGHT;
		ex->start = cl.frame.servertime - cls.frame_msec;
		ex->light = 350;
		ex->lightcolor[0] = 1.0; 
		ex->lightcolor[1] = 0.5;
		ex->lightcolor[2] = 0.5;
		ex->ent.angles[1] = Q_rand() % 360;
		ex->ent.model = cl_mod_explo4;
		if (frand() < 0.5)
			ex->baseframe = 15;
		ex->frames = 15;
		CL_ExplosionParticles (pos);
		break;

	case TE_BURN_TO_A_CRISP:
		{
			kp_lightpaint_t	*s;

			VectorCopy (te->pos[0], pos);
			s = CL_AllocSustain ();
			VectorCopy (pos, s->org);
			s->arg[2] = 1.0f;
			s->arg[3] = 1.0f;
			s->arg[4] = 1.0f;
			s->arg[1] = -1.0f;
			s->arg[0] = 96.0f;
		}
		break;

	case TE_ROCKET_EXPLOSION:
	case TE_ROCKET_EXPLOSION_WATER:						// PMM
		VectorCopy (te->pos[0], pos);

		ex = CL_AllocExplosion ();
		VectorCopy (pos, ex->ent.origin);
		ex->type = ex_poly;
		ex->ent.flags = RF_FULLBRIGHT;
		ex->start = cl.frame.servertime - cls.frame_msec;
		ex->light = 100;
		ex->lightcolor[0] = 1.0;
		ex->lightcolor[1] = 1.0;
		ex->lightcolor[2] = 0.6f;
		ex->ent.angles[1] = Q_rand() % 360;
		ex->frames = 4;
		ex->lightpaint_frame = 50;
		ex->lightpaint_arg1 = 96;
		ex->lightpaint_arg2 = 0.5f;									// PMM
		if (type == TE_ROCKET_EXPLOSION_WATER)
			S_StartSound (pos, 0, 0, cl_sfx_expl1b_big, 1, ATTN_NORM, 0);
		break;

	case TE_EXPLOSION1:
	case TE_EXPLOSION1B:
	case TE_EXPLOSION1C:
		{
			float		f, h1, sc, w1, w2;
			vec3_t		p;

			VectorCopy (te->pos[0], pos);
			VectorCopy (te->dir, dir);
			cnt = te->arg[0];
			r = te->arg[1];
			if (cnt > 30)
				cnt = 30;
			VectorClear (p);
			if (r == 0 || r > 100)
				sc = 1.0f;
			else
				sc = r * 0.1;
			VectorMA (pos, 5, dir, pos);
			if (type == TE_EXPLOSION1 || type == TE_EXPLOSION1C)
			{
				double	t;

				if (dir[2] > 0.0)
					t = dir[2];
				else
					t = 0.0;
				CL_ExplosionSparks (pos, dir, (int)cl_fireworks->value * cnt, ((t + 1.0) * 0.5) * (sc * 0.2) * 400.0, 1.5f, 1.0f,
					((dir[2] + 1.0) * 0.35 + 0.3) * (sc * 0.2) * 800.0, 0.0f);
				if (type == TE_EXPLOSION1C)
					break;
			}
			ex = CL_AllocExplosion ();
			VectorCopy (pos, ex->ent.origin);
			ex->type = ex_poly;
			ex->start = cl.frame.servertime - cls.frame_msec;
			ex->light = 300;
			ex->lightcolor[0] = 1;
			ex->lightcolor[1] = 0.8f;
			ex->lightcolor[2] = 0.5f;
			ex->ent.model = NULL;
			ex->frames = 6;
			ex->lightpaint_frame = 4;
			ex->lightpaint_arg1 = 64;
			ex->lightpaint_arg2 = 0.4f;
			VectorClear (p);
			VectorMA (pos, 40, dir, pos);
			VectorMA (p, (1.5 - dir[2]) * ((cnt / 30) + 1.0) * 12.8, dir, p);
			f = frand () + 1.5;
			w2 = f * 72 * ((cnt / 30) + 1.0);
			h1 = f * 48;
			w1 = f * 60 * ((cnt / 30) + 1.0);
			shf1 = f * 40;
			re.SFXSpritesNew (0x6f, 0, pos, p, 0, frand () * 0.25 + 0.7, 1.0f, 1.0f, 0, shf1, w1, h1, w2);
			re.SFXSpritesNew (0x6e, 0, pos, p, 0, frand () * 0.25 + 1.0, 1.0f, 1.0f, 0, shf1, w1, h1, w2);
			S_StartSound (pos, 0, 0, cl_sfx_expl1, 1, ATTN_NORM, 0);
		}
		break;

	case TE_CONCUSSION_EXPLOSION:
	case TE_CONCUSSION_EXPLOSION_WATER:
	case TE_CONCUSSION_EXPLOSION_BIG:
		{
			float		f, f1, w1, w2;
			vec3_t		p;
			trace_t		tr;

			VectorCopy (te->pos[0], pos);
			VectorCopy (te->dir, dir);
			cnt = te->arg[0];
			if (cnt > 30)
				cnt = 30;
			VectorClear (p);
			f = VectorDistance (pos, cl.refdef.vieworg);
			if (f < 1024.0f)
				f = f * 0.0009765625f * 0.8 + 0.2;
			else
				f = 1.0f;
			if (type == TE_CONCUSSION_EXPLOSION_BIG)
				f = f + f;
			{
				double	t;

				if (dir[2] > 0.0)
					t = dir[2];
				else
					t = 0.0;
				CL_ExplosionSparks (pos, dir, (int)((float)(int)cl_fireworks->value * (cnt / 3) * f), ((t + 1.0) * 0.5) * (f * 400.0f), 1.5f, 1.0f,
					((dir[2] + 1.0) * 0.35 + 0.3) * (f * 800.0f), 0.0f);
			}

			ex = CL_AllocExplosion ();
			VectorCopy (pos, ex->ent.origin);
			ex->type = ex_poly;
			ex->start = cl.frame.servertime - cls.frame_msec;
			ex->light = 300;
			ex->lightcolor[0] = 1;
			ex->lightcolor[1] = 0.8f;
			ex->lightcolor[2] = 0.5f;
			ex ->ent.model = NULL;
			ex->frames = 6;
			ex->lightpaint_frame = 4;
			ex->lightpaint_arg1 = 64;
			ex->lightpaint_arg2 = 0.4f;
			VectorClear (p);
			VectorMA (pos, 16, dir, pos);
			if (VectorDistance (cl.refdef.vieworg, pos) > 128.0f)
			{
				tr = CL_PMTrace (cl.refdef.vieworg, vec3_origin, vec3_origin, pos);
				if (tr.fraction == 1.0f && !tr.startsolid)
					re.SFXSpritesNew (0x14, 0x40c, pos, p, 0, 0.3f, 1.0f, 0, 0.05f, 200.0f, 500.0f, 200.0f, 500.0f);
			}
			VectorMA (p, (fabs (dir[2]) + 1.5) * ((cnt / 30) + 1.0) * 19.2, dir, p);
			f1 = frand () * 0.5 + 1.5;
			w2 = f1 * 72 * ((cnt / 30) + 1.0);
			w1 = f1 * 60 * ((cnt / 30) + 1.0);
			re.SFXSpritesNew (0x6f, 0, pos, p, 0, frand () * 0.25 + 0.7, 1.0f, 1.0f, 0, f1 * 20, w1, f1 * 24, w2);
			re.SFXSpritesNew (0x6e, SFX_FLAG_CLOSE_CULL, pos, p, 0, frand () * 0.25 + 1.0, 1.0f, 1.0f, 0, f1 * 40, w1, f1 * 48, w2);
			VectorMA (pos, 48, dir, pos);
			re.SFXSpritesNew (0x74, SFX_FLAG_CLOSE_CULL, pos, vec3_origin, 0, frand () * 0.25 + 2.0, 1.0f, 1.0f, -2.9f, f1 * 40, w1, f1 * 48, w2);
			if (type == TE_CONCUSSION_EXPLOSION_WATER)
				S_StartSound (pos, 0, 0, cl_sfx_expl1b_big, 1, ATTN_NORM, 0);
			else if (type == TE_CONCUSSION_EXPLOSION_BIG)
				S_StartSound (pos, 0, 0, cl_sfx_boom2, 1, ATTN_NORM, 0);
		else
			S_StartSound (pos, 0, 0, cl_sfx_expl1, 1, ATTN_NORM, 0);
		}
		break;

	case TE_BFG_EXPLOSION:
		VectorCopy (te->pos[0], pos);
		ex = CL_AllocExplosion ();
		VectorCopy (pos, ex->ent.origin);
		ex->type = ex_poly;
		ex->ent.flags = RF_FULLBRIGHT;
		ex->start = cl.frame.servertime - cls.frame_msec;
		ex->light = 350;
		ex->lightcolor[0] = 0.0;
		ex->lightcolor[1] = 1.0;
		ex->lightcolor[2] = 0.0;
		ex->ent.model = cl_mod_bfg_explo;
		ex->ent.flags |= RF_TRANSLUCENT;
		ex->ent.alpha = 0.30;
		ex->frames = 4;
		break;

	case TE_BFG_BIGEXPLOSION:
		VectorCopy (te->pos[0], pos);
		CL_BFGExplosionParticles (pos);
		break;

	case TE_BFG_LASER:
		CL_AddLaser (te, 0xd0d1d2d3);
		break;

	case TE_BUBBLETRAIL:
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->pos[1], pos2);
		CL_BubbleTrail (pos, pos2);
		break;

	case TE_PARASITE_ATTACK:
	case TE_MEDIC_CABLE_ATTACK:
		CL_AddBeam (te, cl_mod_parasite_segment);
		break;

	case TE_BOSSTPORT:			// boss teleporting to station
		VectorCopy (te->pos[0], pos);
		CL_BigTeleportParticles (pos);
		S_StartSound (pos, 0, 0, S_RegisterSound ("misc/bigtele.wav"), 1, ATTN_NONE, 0);
		break;

	case TE_GRAPPLE_CABLE:
		CL_AddBeam2 (te, cl_mod_grapple_cable);
		break;

	// RAFAEL
	case TE_WELDING_SPARKS:
		cnt = te->arg[0];
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		r = te->arg[1];
		CL_ParticleEffect2 (pos, dir, r, cnt);

		ex = CL_AllocExplosion ();
		VectorCopy (pos, ex->ent.origin);
		ex->type = ex_flash;
		// note to self
		// we need a better no draw flag
		ex->ent.flags = RF_BEAM;
		ex->start = cl.frame.servertime - 0.1;
		ex->light = 100 + (Q_rand()%75);
		ex->lightcolor[0] = 1.0;
		ex->lightcolor[1] = 1.0;
		ex->lightcolor[2] = 0.3;
		ex->ent.model = cl_mod_flash;
		ex->frames = 2;
		break;

	case TE_GREENBLOOD:
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		CL_ParticleEffect2 (pos, dir, 0xdf, 30);
		break;

	// RAFAEL
	case TE_TUNNEL_SPARKS:
		cnt = te->arg[0];
		VectorCopy (te->pos[0], pos);
		VectorCopy (te->dir, dir);
		r = te->arg[1];
		CL_ParticleEffect3 (pos, dir, r, cnt);
		break;

//=============
//PGM
	case TE_BLOOD_DRIP:
	case TE_BLOOD_SPLAT:
		break;
//PGM
//==============
	}
}

/*
=================
CL_ParseTEnt
=================
*/
void CL_ParseTEnt (void)
{
	tent_t	te;

	if (!MSG_ReadTEnt (&net_message, &te))
		Com_Error (ERR_DROP, "CL_ParseTEnt: bad type");
	CL_TEntEffect (&te);
}

/*
=================
CL_AddBeams
=================
*/
/*
//				Com_Printf ("Endpoint:  %f %f %f\n", b->end[0], b->end[1], b->end[2]);
//				Com_Printf ("Pred View Angles:  %f %f %f\n", cl.predicted_angles[0], cl.predicted_angles[1], cl.predicted_angles[2]);
//				Com_Printf ("Act View Angles: %f %f %f\n", cl.refdef.viewangles[0], cl.refdef.viewangles[1], cl.refdef.viewangles[2]);
//				VectorCopy (cl.predicted_origin, b->start);
//				b->start[2] += 22;	// adjust for view height
//				if (fabs(cl.refdef.vieworg[2] - b->start[2]) >= 10) {
//					b->start[2] = cl.refdef.vieworg[2];
//				}

//				Com_Printf ("Time:  %d %d %f\n", cl.time, cls.realtime, cls.frametime);
*/
void CL_AddBeams (void)
{
	int			i,j;
	beam_t		*b;
	vec3_t		dist, org;
	float		d;
	entity_t	ent;
	float		yaw, pitch;
	float		forward;
	
// update beams
	for (i=0, b=cl_beams ; i< MAX_BEAMS ; i++, b++)
	{
		if (!b->model || b->endtime < cl.time)
			continue;

		// if coming from the player, update the start position
		if (b->entity == cl.playernum+1)	// entity 0 is the world
		{
			VectorCopy (cl.refdef.vieworg, b->start);
			b->start[2] -= 22;	// adjust for view height
		}
		VectorAdd (b->start, b->offset, org);

	// calculate pitch and yaw
		VectorSubtract (b->end, org, dist);

		if (dist[1] == 0 && dist[0] == 0)
		{
			yaw = 0;
			if (dist[2] > 0)
				pitch = 90;
			else
				pitch = 270;
		}
		else
		{
			yaw = (int) (atan2(dist[1], dist[0]) * 180 / M_PI);
			if (yaw < 0)
				yaw += 360;
	
			forward = sqrt (dist[0]*dist[0] + dist[1]*dist[1]);
			pitch = (int) (atan2(dist[2], forward) * -180 / M_PI);
			if (pitch < 0)
				pitch += 360;
		}

	// add new entities for the beams
		d = VectorNormalize(dist);

		memset (&ent, 0, sizeof(ent));
		while (d > 0)
		{
//			Com_Printf ("special case\n");
			VectorCopy (org, ent.origin);
			// offset to push beam outside of tesla model (negative because dist is from end to start
			// for this beam)
//			for (j=0 ; j<3 ; j++)
//				ent.origin[j] -= dist[j]*10.0;
			ent.model = b->model;
			ent.angles[0] = pitch;
			ent.angles[1] = yaw;
			ent.angles[2] = Q_rand()%360;
			V_AddEntity (&ent);

			for (j=0 ; j<3 ; j++)
				org[j] += dist[j]*30;
			d -= 30;
		}
	}
}

// the gib trace bounds
vec3_t	gib_mins = {-4, -4, -4};
vec3_t	gib_maxs = {4, 4, 4};

/*
=================
CL_AddExplosions
=================
*/
void CL_AddExplosions (void)
{
	/* Quake II's CL_AddExplosions with Kingpin's additions: ex_gib physics (velocity, gravity, trace, bounce, spin,
	   thud sound) and the one-shot lightpaint. */
	entity_t	*ent;
	int			i;
	explosion_t	*ex;
	float		frac;
	int			f;
	float		bounce, speed;
	trace_t		tr;
	int			j;

	for (i=0, ex=cl_explosions ; i< MAX_EXPLOSIONS ; i++, ex++)
	{
		if (ex->type == ex_free)
			continue;
		frac = (cl.time - ex->start)/100.0;
		f = floor(frac);

		ent = &ex->ent;

		switch (ex->type)
		{
		case ex_gib:
			if (f >= ex->frames-1)
			{
				ex->type = ex_free;
				break;
			}
			f = 0;
			frac = (cl.time - ex->lasttime) * 0.001;
			if (ex->velocity[0] || ex->velocity[1] || ex->velocity[2])
			{
				VectorMA (ent->origin, frac, ex->velocity, ent->origin);
				ex->velocity[2] -= frac * 400.0;
				tr = CL_PMTrace (ex->ent.oldorigin, gib_mins, gib_maxs, ent->origin);
				if (tr.fraction < 1.0f)
				{
					bounce = DotProduct (ex->velocity, tr.plane.normal) * 1.4;
					if (last_gib_sound < cls.frametime - 0.5 || last_gib_sound > cls.frametime)
					{
						speed = VectorLength (ex->velocity) * 0.0125;
						if (speed > 1.0f)
							speed = 1.0f;
						if (speed < 0.2)
							speed = 0;
						if (speed > 0.2)
						{
							S_StartSound (tr.endpos, 0, 0, cl_sfx_jibs, speed, 1.0, 0.85);
							last_gib_sound = cls.frametime;
						}
					}
					for (j=0 ; j<3 ; j++)
					{
						ex->velocity[j] -= bounce * tr.plane.normal[j];
						if (ex->velocity[j] > -0.1 && ex->velocity[j] < 0.1)
							ex->velocity[j] = 0;
					}
					VectorAdd (tr.endpos, tr.plane.normal, ent->origin);	// one unit off the surface
					if (tr.plane.normal[2] > 0.7 && fabs (ex->velocity[2]) < 120)
					{	// at rest: also clear the angles
						VectorClear (ex->velocity);
						VectorClear (ex->avelocity);
						VectorClear (ent->angles);
					}
					CL_BloodImpact (ex->ent.oldorigin, vec3_origin, 7, 10);
				}
				else if (tr.startsolid || tr.allsolid)
				{
					ex->type = ex_free;
					break;
				}
				CL_BloodImpact (ex->ent.oldorigin, vec3_origin, 7, 1);
				VectorMA (ent->angles, frac, ex->avelocity, ent->angles);
			}
			break;
		case ex_mflash:
			if (f >= ex->frames-1)
				ex->type = ex_free;
			break;
		case ex_misc:
			if (f >= ex->frames-1)
			{
				ex->type = ex_free;
				break;
			}
			ent->alpha = 1.0 - frac/(ex->frames-1);
			break;
		case ex_flash:
			if (f >= 1)
			{
				ex->type = ex_free;
				break;
			}
			ent->alpha = 1.0;
			break;
		case ex_poly:
			if (f >= ex->frames-1)
			{
				ex->type = ex_free;
				break;
			}

			ent->alpha = (16.0 - (float)f)/16.0;

			if (f < 10)
			{
				ent->skinnum = (f>>1);
				if (ent->skinnum < 0)
					ent->skinnum = 0;
			}
			else
			{
				ent->flags |= RF_TRANSLUCENT;
				ent->skinnum = (f < 13) ? 5 : 6;
			}
			break;
		case ex_poly2:
			if (f >= ex->frames-1)
			{
				ex->type = ex_free;
				break;
			}

			ent->alpha = (5.0 - (float)f)/5.0;
			ex->ent.skinnum = 0;
			ent->flags |= RF_TRANSLUCENT;
			break;
		default:
			break;
		}

		if (ex->type == ex_free)
			continue;
		if (ex->light)
		{
			float	fr = 1.0 - (cl.time - ex->start)/100.0/ex->frames;
			if (fr > 0)
				V_AddLight (ent->origin, fr*ex->light,
				ex->lightcolor[0], ex->lightcolor[1], ex->lightcolor[2]);
			if (ex->lightpaint_frame > 0 && ex->lightpaint_frame == f)
			{
				V_AddLightPaint (ent->origin, ex->lightpaint_arg1, -ex->lightpaint_arg2, 1, 1, 1);
				ex->lightpaint_frame = -1;
			}
		}

		if (ent->model)
		{
			VectorCopy (ent->origin, ex->ent.oldorigin);

		if (f < 0)
			f = 0;
		ent->frame = ex->baseframe + f + 1;
		ent->oldframe = ex->baseframe + f;
			if (ent->oldframe < 0)
				ent->oldframe = ent->frame;
			ex->lasttime = cl.time;
			ent->backlerp = 1.0 - cl.lerpfrac;

		V_AddEntity (ent);
	}
}
}


// a rail colour (0 to 1 each) times f as the renderer's 0x00BBGGRR
static int CL_TrailColor (vec3_t color, float f)
{
	int		c[3], i;

	for (i=0 ; i<3 ; i++)
		c[i] = (int)(color[i] * f * 255 + 0.5f);
	return c[0] | c[1] << 8 | c[2] << 16;
}

/*
=================
CL_AddRails

The shots of the railgun that are less than RAIL_LIFE old. A shot is a beam from start to end that fades out within
RAIL_BEAM_LIFE and widens as it does, and, where it hit a surface, a flare on it that grows, shrinks and darkens, and a light
for RAIL_LIGHT_LIFE. Their looks are the renderer's (RF2_TRAIL_BEAM, RF2_TRAIL_FLARE in ref_ex.h).
=================
*/
static void CL_AddRails (void)
{
	rail_t		*r;
	entity_t	ent;
	int			i, age, hit;
	float		t, v, f;

	for (i=0, r=cl_rails ; i<MAX_RAILS ; i++, r++)
	{
		age = cl.time - r->time;
		if (!r->time || age < 0 || age >= RAIL_LIFE)
			continue;
		t = age / (float)RAIL_LIFE;			// 0 to 1 over its life
		v = age / (float)RAIL_BEAM_LIFE;	// 0 to 1 over the beam's life
		hit = r->normal[0] != 0 || r->normal[1] != 0 || r->normal[2] != 0;

		memset (&ent, 0, sizeof(ent));
		ent.flags = RF_BEAM | RF_TRANSLUCENT;

		if (age < RAIL_BEAM_LIFE)
		{
			ent.renderfx2 = RF2_TRAIL_BEAM;
			VectorCopy (r->start, ent.origin);
			VectorCopy (r->end, ent.oldorigin);
			ent.skinnum = CL_TrailColor (r->color, 1);
			ent.alpha = v > 0.2f ? 1.2f * (1 - v) : 1;
			ent.scale = v > 0.7f ? 2.5f * (1 + 3 * (v - 0.7f)) : 2.5f;
			V_AddEntity (&ent);
		}

		if (!hit)
			continue;

		ent.renderfx2 = RF2_TRAIL_FLARE;
		VectorCopy (r->end, ent.origin);
		VectorCopy (r->normal, ent.oldorigin);
		f = 1;
		if (t >= 0.3f)		// darker from 0.3 of its life
			f = 1.625f - 2.5f * t > 0.25f ? 1.625f - 2.5f * t : 0.25f;
		ent.skinnum = CL_TrailColor (r->color, f);
		ent.alpha = t < 0.06f ? 1 : 1.05f - t;
		ent.scale = 2 * (t < 0.06f ? 1 + 30 * t : 2.8f - 2 * t);
		V_AddEntity (&ent);

		if (age < RAIL_LIGHT_LIFE)
			V_AddLight (r->end, v < 0.2f ? 80 : 80 * (1.225f - 1.125f * v), r->color[0], r->color[1], r->color[2]);
	}
}

/*
=================
CL_AddLasers
=================
*/
void CL_AddLasers (void)
{
	laser_t		*l;
	int			i;

	for (i=0, l=cl_lasers ; i< MAX_LASERS ; i++, l++)
	{
		if (l->endtime >= cl.time)
			V_AddEntity (&l->ent);
	}

	CL_AddRails ();
	cl_rail_color = 922;
}

/* PMM - CL_Sustains */
void CL_ProcessSustain (void)
{
	/* the sustains in cl_sustain_list are queued as lightpaint sources once */
	int				i;

	for (i=0 ; i< MAX_SUSTAINS; i++)
	{
		if (cl_sustain_list[i].id > 0)
		{
			V_AddLightPaint (cl_sustain_list[i].org, cl_sustain_list[i].arg[0], cl_sustain_list[i].arg[1], cl_sustain_list[i].arg[2], cl_sustain_list[i].arg[3], cl_sustain_list[i].arg[4]);
			cl_sustain_list[i].id = 0;
	}
}
}

/*
=================
CL_AddTEnts
=================
*/
void CL_AddTEnts (void)
{
	CL_AddBeams ();
	CL_AddExplosions ();
	CL_AddLasers ();
	// PMM - set up sustain
	CL_ProcessSustain();
}
