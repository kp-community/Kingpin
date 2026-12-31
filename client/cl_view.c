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
// cl_view.c -- player rendering positioning

#define KPLOG_AREA	LA_CLIENT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"

/* Kingpin's view globals */
cvar_t	*cl_rearviewmirror;
dlight_t	lightflare_dl[64];
lightpaint_t	r_lightpaints[32];
int	num_lightflares;
particle_t	r_weather_particles[6000];

//=============
//
// development tools for weapons
//
int			gun_frame;
struct model_s	*gun_model;

//=============

cvar_t		*crosshair;
cvar_t		*cl_testparticles;
cvar_t		*cl_testentities;
cvar_t		*cl_testlights;
cvar_t		*cl_testblend;

cvar_t		*cl_stats;


int			r_numdlights;
dlight_t	r_dlights[MAX_DLIGHTS];

int			r_numentities;
entity_t	r_entities[MAX_ENTITIES];
int			r_entity_keys[MAX_ENTITIES];

// where each entry of r_entities came from, in the same order (the members of kpsceneentity_t that describe an entry;
// its size and hidden mark do not belong in the record)
typedef struct
{
	int		number, kind, part, owner;
} sceneentrysource_t;
static sceneentrysource_t	r_entity_sources[MAX_ENTITIES];
static qboolean	r_recording;	// this scene records the sources: a module has a call in SceneAssembling or SceneAssembled
static byte	r_entity_hidden[MAX_ENTITIES];	// KP_SceneEntityHide's marks, valid while r_numhidden is above 0
static int	r_numhidden;		// the entries marked hidden in the scene being built

int			r_numparticles;
particle_t	r_particles[MAX_PARTICLES];

int			r_numlightpaints;			/* V_AddLightPaint's count (cap 32, r_lightpaints) */
int			r_numweatherparticles;	/* V_AddParticle2's count (cap 6000, r_weather_particles) */
static qboolean	lightpaints_held;		/* a stopped demo shows its frame again: no more light paint (V_ClearScene) */

lightstyle_t	r_lightstyles[MAX_LIGHTSTYLES];

char cl_weaponmodels[MAX_CLIENTWEAPONMODELS][MAX_QPATH];
int num_cl_weaponmodels;

/*
====================
V_ClearScene

Specifies the model that will be used as the world
====================
*/
void V_ClearScene (void)
{
	static int	demo_frames;

	CL_AnimBeginScene ();
	KP_ScenePosesClear ();
	CL_LightsClear ();
	lightpaints_held = CL_DemoSpeed () == 0 && CL_DemoFrames () == demo_frames;
	demo_frames = CL_DemoFrames ();
	r_numdlights = 0;
	r_numentities = 0;
	r_numhidden = 0;
	r_recording = KP_FrameEventsModulesInScene ();
	r_numparticles = 0;
	r_numlightpaints = 0;
	r_numweatherparticles = 0;
}


/*
=====================
V_AddEntity

=====================
*/
static void V_RecordSource (int kind, int number, int part, int owner)
{
	sceneentrysource_t	*src = &r_entity_sources[r_numentities];

	if (!r_recording)
		return;
	src->number = number;
	src->kind = kind;
	src->part = part;
	src->owner = owner;
}

// the key (rlights.h) of a scene entry of kind and number: a server entity's number + 1, the client's own
// entity's for the view weapon, else 0
static int V_EntityKey (int kind, int number)
{
	if (kind == KP_SCENE_SERVER)
		return number + 1;
	if (kind == KP_SCENE_VIEWWEAPON)
		return cl.playernum + 2;
	return 0;
}

void V_AddEntity (entity_t *ent, int kind, int number, int part)
{
	if (r_numentities >= MAX_ENTITIES)
		return;
	V_RecordSource (kind, number, part, 0);
	r_entity_keys[r_numentities] = V_EntityKey (kind, number);
	r_entities[r_numentities++] = *ent;
}

// upstream's registrants (the casings) add the client's own entries, a module's are its own
int KP_SceneAddEntity (const entity_t *ent)
{
	int		upstream;
	int		handle = KP_FrameEventsCalling (&upstream);

	if (!ent || !KP_FrameEventsInScene () || r_numentities >= MAX_ENTITIES)
		return 0;
	if (upstream)
		V_RecordSource (KP_SCENE_LOCAL, 0, KP_SCENE_PART_WHOLE, 0);
	else
		V_RecordSource (KP_SCENE_MODULE, 0, KP_SCENE_PART_WHOLE, handle);
	r_entities[r_numentities] = *ent;
	r_entities[r_numentities].anim = 0;
	r_entities[r_numentities].drawn = 0;
	r_entity_keys[r_numentities] = 0;
	r_numentities++;
	return 1;
}

int KP_SceneEntityCount (void)
{
	return KP_FrameEventsInScene () ? r_numentities : 0;
}

entity_t *KP_SceneEntity (int index, kpsceneentity_t *info)
{
	if (!KP_FrameEventsInScene () || index < 0 || index >= r_numentities)
		return NULL;
	if (info && info->size <= (int)sizeof (*info))
	{
		// a scene that records no sources says 0 for them
		const sceneentrysource_t	none = { 0 }, *src = r_recording ? &r_entity_sources[index] : &none;

		if (info->size >= (int)KP_MEMBER_END (kpsceneentity_t, number))
			info->number = src->number;
		if (info->size >= (int)KP_MEMBER_END (kpsceneentity_t, kind))
			info->kind = src->kind;
		if (info->size >= (int)KP_MEMBER_END (kpsceneentity_t, part))
			info->part = src->part;
		if (info->size >= (int)KP_MEMBER_END (kpsceneentity_t, owner))
			info->owner = src->owner;
		if (info->size >= (int)KP_MEMBER_END (kpsceneentity_t, hidden))
			info->hidden = r_numhidden && r_entity_hidden[index];
	}
	return &r_entities[index];
}

void KP_SceneEntityHide (int index)
{
	if (!KP_FrameEventsInScene () || index < 0 || index >= r_numentities)
		return;
	if (!r_numhidden)
		memset (r_entity_hidden, 0, sizeof (r_entity_hidden));	// the marks of an earlier scene
	else if (r_entity_hidden[index])
		return;
	r_entity_hidden[index] = 1;
	r_numhidden++;
}

// takes the hidden entries out of the list, its keys and its sources (when recorded), keeping the order of the rest
static void V_DropHidden (void)
{
	int		i, n;

	if (!r_numhidden)
		return;
	for (i = n = 0; i < r_numentities; i++)
	{
		if (r_entity_hidden[i])
			continue;
		r_entities[n] = r_entities[i];
		r_entity_keys[n] = r_entity_keys[i];
		if (r_recording)
			r_entity_sources[n] = r_entity_sources[i];
		n++;
	}
	r_numentities = n;
	r_numhidden = 0;
}

static int	v_eye;		// the eye of the scene being built (stereo: 1 for the second)

static void V_SceneValues (kpframe_t *f)
{
	CL_FrameValues (f);
	f->eye = v_eye;
	f->lerpfrac = cl.lerpfrac;
	f->gravity = cl.frame.playerstate.pmove.gravity;
	f->playernum = cl.playernum + 1;
}

// the view as last rendered: the point of view, its axes and fields of view, and its rectangle in pixels
static void V_ViewValues (kpframe_t *f)
{
	VectorCopy (cl.refdef.vieworg, f->vieworg);
	VectorCopy (cl.v_forward, f->forward);
	VectorCopy (cl.v_right, f->right);
	VectorCopy (cl.v_up, f->up);
	f->fov_x = cl.refdef.fov_x;
	f->fov_y = cl.refdef.fov_y;
	f->gun_fov_y = cl.refdef.gun_fov_y;
	f->x = cl.refdef.x;
	f->y = cl.refdef.y;
	f->width = cl.refdef.width;
	f->height = cl.refdef.height;
}

void V_SceneAssembling (void)
{
	kpframe_t	f;

	if (!KP_FrameEventsHas (KP_SCENEASSEMBLING))
		return;
	V_SceneValues (&f);
	KP_FrameEventsFire (KP_SCENEASSEMBLING, &f, NULL);
}

static void V_SceneAssembled (void)
{
	kpframe_t	f;
	int			i;

	if (KP_FrameEventsHas (KP_SCENEASSEMBLED))
	{
		V_SceneValues (&f);
		V_ViewValues (&f);
		for (i = 0; i < r_numentities; i++)
			if (r_entities[i].flags & RF_WEAPONMODEL)
				f.flags |= KPF_VIEWWEAPON;
		KP_FrameEventsFire (KP_SCENEASSEMBLED, &f, NULL);
	}
	V_DropHidden ();		// also what SceneAssembling hid
}

// the frame's area bits, with their length: 0 makes the renderer read the original 32 bytes
static void V_AreaBits (void)
{
	cl.refdef.areabits = cl.frame.areabits;
	cl.refdef.areabytes = cl.frame.areabytes;
}

// the values of HudDrawing: the scene's, with the view just drawn (the last scene's when it was shown again)
void V_HudValues (kpframe_t *f)
{
	V_SceneValues (f);
	V_ViewValues (f);
}


/*
=====================
V_AddParticle

=====================
*/
void V_AddParticle (vec3_t org, int color, float alpha, int type, int param5)
{
	particle_t	*p;

	if (r_numparticles >= MAX_PARTICLES)
		return;
	p = &r_particles[r_numparticles++];
	VectorCopy (org, p->origin);
	p->color = color;
	p->alpha = alpha;
	p->kp_type = type;
	p->kp_extra = param5;
}

/*
=====================
V_AddParticle2

Kingpin: second (weather) particle list
=====================
*/
void V_AddParticle2 (vec3_t org, int color, float alpha, int type, int param5)
{
	particle_t	*p;

	if (r_numweatherparticles >= 6000)
		return;
	p = &r_weather_particles[r_numweatherparticles++];
	VectorCopy (org, p->origin);
	p->color = color;
	p->alpha = alpha;
	p->kp_type = type;
	p->kp_extra = param5;
}

/*
=====================
V_AddLight

=====================
*/
/* declared in client.h (5 arguments in Kingpin) */
void V_AddLight (vec3_t org, float intensity, float r, float g, float b)
{
	dlight_t	*dl;

	if (r_numdlights >= MAX_DLIGHTS)
		return;
	dl = &r_dlights[r_numdlights++];
	VectorCopy (org, dl->origin);
	dl->intensity = intensity;
	dl->color[0] = r;
	dl->color[1] = g;
	dl->color[2] = b;
	dl->kp_ext[0] = 0;
}

/*
=====================
V_AddLightPaint

Kingpin: lightpaint sources for ref_gl
=====================
*/
void V_AddLightPaint (vec3_t org, float radius, float p3, float p4, float p5, float p6)
{
	lightpaint_t	*lp;

	if (r_numlightpaints >= 32 || lightpaints_held)
		return;
	lp = &r_lightpaints[r_numlightpaints++];
	VectorCopy (org, lp->origin);
	lp->kp_param[0] = p3;
	lp->radius = radius;
	lp->kp_param[1] = p4;
	lp->kp_param[2] = p5;
	lp->kp_param[3] = p6;
}


/*
=====================
V_AddLightStyle

=====================
*/
void V_AddLightStyle (int style, float r, float g, float b)
{
	lightstyle_t	*ls;

	if (style < 0 || style > MAX_LIGHTSTYLES)
		Com_Error (ERR_DROP, "Bad light style %i", style);
	ls = &r_lightstyles[style];

	ls->white = r+g+b;
	ls->rgb[0] = r;
	ls->rgb[1] = g;
	ls->rgb[2] = b;
}

/*
================
V_TestParticles

If cl_testparticles is set, create 4096 particles in the view
================
*/
void V_TestParticles (void)
{
	particle_t	*p;
	int			i, j;
	float		d, r, u;

	r_numparticles = MAX_PARTICLES;
	for (i=0 ; i<r_numparticles ; i++)
	{
		d = i*0.25;
		r = 4*((i&7)-3.5);
		u = 4*(((i>>3)&7)-3.5);
		p = &r_particles[i];

		for (j=0 ; j<3 ; j++)
			p->origin[j] = cl.refdef.vieworg[j] + cl.v_forward[j]*d +
			cl.v_right[j]*r + cl.v_up[j]*u;

		p->color = 8;
		p->alpha = cl_testparticles->value;
	}
}

/*
================
V_TestEntities

If cl_testentities is set, create 32 player models
================
*/
/* Kingpin gutted V_TestEntities: it does nothing */
void V_TestEntities (void)
{
}

/*
================
V_TestLights

If cl_testlights is set, create 32 lights models
================
*/
void V_TestLights (void)
{
	int			i, j;
	float		f, r;
	dlight_t	*dl;

	r_numdlights = 32;
	memset (r_dlights, 0, sizeof(r_dlights));

	for (i=0 ; i<r_numdlights ; i++)
	{
		dl = &r_dlights[i];

		r = 64 * ( (i%4) - 1.5 );
		f = 64 * (i/4) + 128;

		for (j=0 ; j<3 ; j++)
			dl->origin[j] = cl.refdef.vieworg[j] + cl.v_forward[j]*f +
			cl.v_right[j]*r;
		dl->color[0] = ((i%6)+1) & 1;
		dl->color[1] = (((i%6)+1) & 2)>>1;
		dl->color[2] = (((i%6)+1) & 4)>>2;
		dl->intensity = 200;
	}
}

//===================================================================

/*
=================
CL_PrefetchViewParts

A view weapon's parts besides the gun (Kingpin's hands, lhand.mdx and rhand.mdx) are named by the game only when the weapon is
first selected, so they were loaded at that moment, in the middle of play. That cost nothing for the 1999 models; a glTF
replacement with its 4096 x 4096 maps took over a second (the pickup of the Tommy). So for every view weapon folder of the map's
models (models/weapons/v_NAME/) that holds glTF replacements (X.glb) or MD3 ones (X.md3), the X.mdx of each is
registered here, at map load. Folders without a .glb or .md3 (stock content) are left alone.
=================
*/
// the folders of the map's view weapon models (at most 16), and how many
static int CL_ViewWeaponDirs (char dirs[16][MAX_QPATH])
{
	char	name[MAX_QPATH], *slash;
	int		ndirs = 0, i, j;

	for (i=1 ; i<cl.num_models ; i++)
	{
		const char	*m = CL_TableName (RT_MODELS, i);

		if (!RT_WalkOn (RT_MODELS, i, m))
			break;
		if (Q_strncasecmp ((char *)m, "models/weapons/v_", 17) || strlen (m) >= MAX_QPATH)
			continue;
		strcpy (name, m);
		slash = strrchr (name, '/');
		*slash = 0;
		for (j = 0; j < ndirs; j++)
			if (!Q_strcasecmp (dirs[j], name))
				break;
		if (j == ndirs && ndirs < 16)
			strcpy (dirs[ndirs++], name);
	}
	return ndirs;
}

static void CL_PrefetchViewParts (void)
{
	char	dirs[16][MAX_QPATH], findname[MAX_OSPATH], name[MAX_QPATH], *path, *base, **list;
	int		ndirs = CL_ViewWeaponDirs (dirs), j, k, nfiles, e;
	static const char *const exts[2] = { "glb", "md3" };

	for (j = 0; j < ndirs; j++)
	{
		path = NULL;
		while ((path = FS_NextPath (path)) != NULL)
		for (e = 0; e < 2; e++)
		{
			Com_sprintf (findname, sizeof(findname), "%s/%s/*.%s", path, dirs[j], exts[e]);
			list = FS_ListFiles (findname, &nfiles, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM);
			if (!list)
				continue;
			for (k = 0; k < nfiles - 1; k++)
			{
				if (!list[k])
					continue;
				base = strrchr (list[k], '/');
				base = base ? base + 1 : list[k];
				if (strlen (dirs[j]) + 1 + strlen (base) < MAX_QPATH)
				{
					Com_sprintf (name, sizeof(name), "%s/%s", dirs[j], base);
					strcpy (name + strlen (name) - 4, ".mdx");
					Com_DPrintf ("CL_PrefetchViewParts: %s\n", name);
					re.RegisterModel (name);
				}
				free (list[k]);
			}
			free (list);
		}
	}
}

/*
=================
CL_PrepRefresh

Call before entering a new level, or after changing dlls
=================
*/
#define LOAD_MS(since)	((int)((KPLog_Time () - (since)) * 1000.0 + 0.5))	// CL_PrepRefresh's phase times

// the map's file before the world is registered: a demo's collision map is loaded here (its server loads none); after
// a change of the asset sources the file is checked against the server's checksum, or the connection ends. Each call
// gives cl.prep_serial a value it never had, so that what the client read from the map (its lights) is read again;
// the count is kept here because CL_ClearState clears cl
static void CL_PrepMap (void)
{
	static int	preparations;
	unsigned	map_checksum;

	cl.prep_serial = ++preparations;

	if (cl.attractloop)
		CM_LoadMap (cl.configstrings[CS_MODELS+1], true, &map_checksum);
	else if (cl.map_check)
		CL_CheckMapFile ();
	cl.map_check = false;
}

// the map.load event's handshake (hs: server data, then the configstrings and baselines, one round trip per batch; over
// KPNP the LEVEL to READY, with no batches) and the client's sound registration just before the load (snd)
static void CL_HandshakeText (qboolean hs, qboolean snd, char *out, int size)
{
	char	trips[32] = "";

	out[0] = 0;
	if (hs && cl_soundload.trips >= 0)
		Com_sprintf (trips, sizeof(trips), " handshake_trips=%d", cl_soundload.trips);
	if (hs)
		Com_sprintf (out, size, " handshake_ms=%d%s sounds=%d sounds_ms=%d",
			(int)((cl_soundload.t0 - cl_soundload.t_serverdata) * 1000.0 + 0.5), trips, cl_soundload.count, cl_soundload.ms);
	else if (snd)
		Com_sprintf (out, size, " sounds=%d sounds_ms=%d", cl_soundload.count, cl_soundload.ms);
}

int CL_VideoSetLights (const rlights_t *lights)
{
	return re.SetLights ? re.SetLights (lights) : 0;
}

// a name of MAX_QPATH characters or more is refused; the renderer finds a picture by its name in the game folders when
// the name starts with '/'
struct image_s *CL_RegisterLightImage (const char *name)
{
	char	path[MAX_QPATH + 1];

	if (strlen (name) >= MAX_QPATH || FS_NameLeavesGame (name))
		return NULL;
	Com_sprintf (path, sizeof(path), "/%s", name);
	return re.RegisterPic (path);
}

// registers a skin of a model with the renderer, and its two picture variants ("p1", "p2")
void CL_RegisterModelSkin (struct model_s *model, const char *skin)
{
	char	buf[MAX_QPATH + 3];

	Com_sprintf (buf, sizeof(buf), "%s", skin);		// (the renderer's call takes a writable name)
	re.RegisterModelSkin (model, buf);
	Com_sprintf (buf, sizeof(buf), "%sp1", skin);
	re.RegisterModelSkin (model, buf);
	Com_sprintf (buf, sizeof(buf), "%sp2", skin);
	re.RegisterModelSkin (model, buf);
}

// every skin of model index's list, which holds them three characters each
void CL_RegisterModelSkins (int index)
{
	const char	*s = CL_TableName (RT_MODELSKINS, index);
	char		skin[4];
	int			i, n = (int)strlen (s) / 3;

	if (index < 0 || index >= cl.num_models)
		return;
	for (i = 0; i < n; i++)
	{
		memcpy (skin, s + i * 3, 3);
		skin[3] = 0;
		CL_RegisterModelSkin (cl.model_draw[index], skin);
	}
}

// registers the level's models with the renderer (the world's collision models too) and notes the weapon model names;
// the count of the models that are files
static int CL_PrepModels (void)
{
	char		name[MAX_QPATH];
	char		*m;
	int			i, count = 0;

	for (i=1 ; i<cl.num_models ; i++)
	{
		m = CL_TableSlot (RT_MODELS, i);
		if (!RT_WalkOn (RT_MODELS, i, m))
			break;
		if (!m[0])
			continue;	// the reserved index
		strcpy (name, m);
		name[37] = 0;	// never go beyond one line
		if (name[0] != '*')
		{
			Con_SetStatus (name);
			count++;
		}
		if (developer->value)
			SCR_UpdateScreen ();
		Sys_SendKeyEvents ();	// pump message loop
		if (name[0] == '#')
		{
			// special player weapon model
			if (num_cl_weaponmodels < MAX_CLIENTWEAPONMODELS)
			{
				strncpy(cl_weaponmodels[num_cl_weaponmodels], m+1,
					sizeof(cl_weaponmodels[num_cl_weaponmodels]) - 1);
				num_cl_weaponmodels++;
			}
		}
		else
			CL_RegisterModelEntry (i, m);
	}
	return count;
}

void CL_RegisterModelEntry (int index, char *name)
{
	cl.model_draw[index] = re.RegisterModel (name);
	cl.model_missing[index] = (cl.model_draw[index] == NULL);
	cl.model_clip[index] = name[0] == '*' ? CM_InlineModel (name) : NULL;
}

// registers the level's images; the count of those registered
static int CL_PrepImages (void)
{
	int		i, count = 0;

	for (i=1 ; i<cl.num_images ; i++)
	{
		cl.image_precache[i] = CL_RegisterConfigImage (CL_TableSlot (RT_IMAGES, i));
		Sys_SendKeyEvents ();	// pump message loop
		if (cl.image_precache[i])
			count++;
	}
	return count;
}

// registers the skins of every model that has a list
static void CL_PrepModelSkins (void)
{
	int		i;

	for (i=1 ; i<cl.num_models ; i++)
	{
		char	*m = CL_TableSlot (RT_MODELS, i);

		if (!RT_WalkOn (RT_MODELS, i, m))
			break;
		if (!m[0] || !CL_TableName (RT_MODELSKINS, i)[0])
			continue;
		if (!cl.model_draw[i])
			cl.model_draw[i] = re.RegisterModel (m);
		CL_RegisterModelSkins (i);
	}
}

void CL_PrepRefresh (void)
{
	char		mapname[32];
	int			i;
	vec3_t		fogval = {0, 0, 0}, fogval2 = {0, 0, 0};	// a map without fog leaves the configstrings empty
	float		density, density2;
	double		t0, tp;
	int			world_ms, models_ms, images_ms, clients_ms, finish_ms;
	unsigned	warn0, err0;
	int			nmodels, nimages, nclients;

	if (!cl.configstrings[CS_MODELS+1][0])
		return;		// no map loaded

	CL_PrepMap ();

	SCR_AddDirtyPoint (0, 0);
	SCR_AddDirtyPoint (viddef.width-1, viddef.height-1);

	// let the render dll load the map
	strcpy (mapname, cl.configstrings[CS_MODELS+1] + 5);	// skip "maps/"
	mapname[strlen(mapname)-4] = 0;		// cut off ".bsp"

	// register models, pics, and skins
	// the progress is a console status line (it was printed with \r over the last console line, which
	// made a log of it one long line); one record at the end says what was loaded
	t0 = tp = KPLog_Time ();
	warn0 = KPLog_Count (LL_WARN);
	err0 = KPLog_Count (LL_ERROR);
	nmodels = nimages = nclients = 0;
	Con_SetStatus (va ("Map: %s", mapname));
	SCR_UpdateScreen ();
	cl.map_registering = true;
	re.BeginRegistration (mapname);
	// the load is one wide info event at its end (map.load, below). Each phase is a debug progress marker
	// when it ends: the ring (and so a crash report) shows how far a load that hung or crashed got
	world_ms = LOAD_MS (tp);
	KPLOG (LA_MAP, LL_DEBUG, "map.world", "map=%s ms=%d", mapname, world_ms);
	tp = KPLog_Time ();

	// precache status bar pics
	Con_SetStatus ("pics");
	SCR_UpdateScreen ();
	SCR_TouchPics ();

	CL_RegisterTEntModels ();

	num_cl_weaponmodels = 1;
	strcpy(cl_weaponmodels[0], "w_tommygun.mdx");

	nmodels = CL_PrepModels ();

	CL_PrefetchViewParts ();		// the parts of the view weapons, now rather than at their first use
	models_ms = LOAD_MS (tp);
	KPLOG (LA_MAP, LL_DEBUG, "map.models", "count=%d ms=%d", nmodels, models_ms);
	tp = KPLog_Time ();

	Con_SetStatus ("images");
	SCR_UpdateScreen ();
	nimages = CL_PrepImages ();
	images_ms = LOAD_MS (tp);
	KPLOG (LA_MAP, LL_DEBUG, "map.images", "count=%d ms=%d", nimages, images_ms);
	tp = KPLog_Time ();

	for (i=0 ; i<MAX_CLIENTS ; i++)
	{
		if (!cl.configstrings[CS_PLAYERSKINS+i][0])
			continue;
		Con_SetStatus (va ("client %i", i));
		SCR_UpdateScreen ();
		Sys_SendKeyEvents ();	// pump message loop
		CL_ParseClientinfo (i);
		nclients++;
	}

	CL_PrepModelSkins ();

	clients_ms = LOAD_MS (tp);		// players and their skins
	KPLOG (LA_MAP, LL_DEBUG, "map.clients", "count=%d ms=%d", nclients, clients_ms);
	tp = KPLog_Time ();

	CL_LoadClientinfo (&cl.baseclientinfo, "unnamed\\male_thug/001 001 001");

	// set sky textures and speed
	Con_SetStatus ("sky");
	SCR_UpdateScreen ();
	re.SetSky (cl.configstrings[CS_SKY]);

	sscanf (cl.configstrings[CS_FOGVAL], "%f %f %f",
		&fogval[0], &fogval[1], &fogval[2]);
	density = atof (cl.configstrings[CS_DENSITY]);
	sscanf (cl.configstrings[CS_FOGVAL2], "%f %f %f",
		&fogval2[0], &fogval2[1], &fogval2[2]);
	density2 = atof (cl.configstrings[CS_DENSITY2]);
	re.SetEnvironmentMap (density, fogval, density2, fogval2);

	CL_CasingsLoad ();		// the X.eject files of the map's weapons, with the map
	KP_ModulesMapRegistering ();	// the downstream modules register again what they keep

	// the renderer can now free unneeded stuff
	re.EndRegistration ();
	cl.map_registering = false;

	Con_SetStatus (NULL);
	finish_ms = LOAD_MS (tp);		// sky, fog, casing files, freeing what the map does not use
	if (KPLOG_ON (LA_MAP, LL_INFO))
	{
		char		server[256], sounds[128], render[1024];
		qboolean	spawned = sv_loadinfo.valid && Com_ServerState () && !Q_stricmp (sv_loadinfo.map, mapname);
		qboolean	snd = cl_soundload.valid && cl_soundload.t0 <= t0;
		qboolean	hs = snd && cl_soundload.t_serverdata > 0 && cl_soundload.t_serverdata <= cl_soundload.t0;
		double		start = spawned ? sv_loadinfo.t_begin : hs ? cl_soundload.t_serverdata : snd ? cl_soundload.t0 : t0;

		// the server half, when this process's server spawned this map for this load (not a vid_restart's reload);
		// connect_ms: from the server being ready to its server data reaching the client (to the sound registration when the
		// handshake was not seen)
		server[0] = 0;
		if (spawned)
		{
			Com_sprintf (server, sizeof(server), " kind=%s%s server_ms=%d collision_ms=%d entities_ms=%d brush_models=%d edicts=%d connect_ms=%d",
				sv_loadinfo.kind, sv_loadinfo.savegame ? " savegame=1" : "", (int)((sv_loadinfo.t_end - sv_loadinfo.t_begin) * 1000.0 + 0.5),
				sv_loadinfo.collision_ms, sv_loadinfo.entities_ms, sv_loadinfo.brush_models, sv_loadinfo.edicts,
				(int)(((hs ? cl_soundload.t_serverdata : snd ? cl_soundload.t0 : t0) - sv_loadinfo.t_end) * 1000.0 + 0.5));
			warn0 = sv_loadinfo.warn0;
			err0 = sv_loadinfo.err0;
		}
		CL_HandshakeText (hs, snd, sounds, sizeof(sounds));
		// the renderer's own numbers (refexport slot 37)
		render[0] = 0;
		if (re.LogFields)
		{
			render[0] = ' ';
			re.LogFields (1, render + 1, sizeof(render) - 1);
		}
		KPLOG (LA_MAP, LL_INFO, "map.load", "map=%s spawned=%d ms=%d%s%s client_ms=%d world_ms=%d models=%d models_ms=%d images=%d images_ms=%d"
			" clients=%d clients_ms=%d finish_ms=%d warnings=%u errors=%u%s",
			mapname, spawned ? 1 : 0, LOAD_MS (start), server, sounds, LOAD_MS (t0), world_ms, nmodels, models_ms, nimages, images_ms,
			nclients, clients_ms, finish_ms, KPLog_Count (LL_WARN) - warn0, KPLog_Count (LL_ERROR) - err0, render);
	}
	sv_loadinfo.valid = 0;		// each half is used by one load only (a vid_restart reloads without a server spawn)
	cl_soundload.valid = 0;
	cl_soundload.t_serverdata = 0;
	Perf_Reset ();
	CL_NetStats_Reset ();		// net.window starts after the load too (cl_netstats.c)		// the perf window starts after the load (its frames would be one long hitch; kpperf.c)

	// clear any lines of console text (chat stays)
	Con_ClearNotifyKeepChat ();

	SCR_UpdateScreen ();
	cl.refresh_prepped = true;
	cl.force_refdef = true;	// make sure we have a valid refdef

	// start the cd track
	CDAudio_Play (atoi(cl.configstrings[CS_CDTRACK]), true);
}

/*
====================
CalcFov
====================
*/
float CalcFov (float fov_x, float width, float height)
{
	float	a;
	float	x;

	if (fov_x < 1 || fov_x > 179)
		Com_Error (ERR_DROP, "Bad fov: %f", fov_x);

	x = width/tan(fov_x/360*M_PI);

	a = atan (height/x);

	a = a*360/M_PI;

	return a;
}

/*
====================
V_AdjustFov

"fov" is the horizontal fov of a 4:3 screen. At any other aspect ratio the vertical fov
stays what it is at 4:3 and the horizontal fov follows (Hor+), so a widescreen shows more to the sides instead
of less above and below. With cl_gunanyfov the view weapon gets its own fixed projection: the vertical fov of
cl_gunfov (default 90) at 4:3, whatever the player's fov, so it looks as approved at fov 90 (73.74 deg vertical)
at any fov and aspect (the viewmodel_fov idea). cl_gunanyfov 0 draws it with the world's projection as in 1999.
====================
*/
static cvar_t	*fov_auto;
cvar_t			*cl_gunanyfov;
static cvar_t	*cl_gunfov;
static cvar_t	*cl_demofov;
static cvar_t	*cl_demofov_base;

static void V_CheckFovCvar (cvar_t *var, qboolean zero_ok, float *good)
{
	char	*end;
	double	v;
	char	buf[32];

	if (!var->modified)
		return;
	var->modified = false;
	v = strtod (var->string, &end);
	if (end == var->string || *end || !((zero_ok && v == 0) || (v >= 1 && v <= 179)))
	{
		Com_Printf ("%s \"%s\" rejected: %s; keeping %g\n", var->name, var->string,
			zero_ok ? "0 (play demos at the recorded fov) or a fov from 1 to 179" : "a fov from 1 to 179", *good);
		Com_sprintf (buf, sizeof(buf), "%g", *good);
		Cvar_Set (var->name, buf);
		var->modified = false;
		return;
	}
	*good = (float)v;
}


static void V_AdjustFov (void)
{
	float	aspect, fov43, fovy43;
	qboolean is43;

	cl.refdef.gun_fov_y = 0;
	if (cl.refdef.width < 1 || cl.refdef.height < 1)
		return;

	aspect = (float)cl.refdef.width / cl.refdef.height;
	is43 = fabs (aspect - 4.0f/3.0f) < 0.002f;
	fov43 = cl.refdef.fov_x;

	if (fov_auto->value && !is43)
	{
		// vertical fov of fov_x at 4:3, then the horizontal fov that gives it at this aspect
		fovy43 = CalcFov (fov43, 4, 3);
		cl.refdef.fov_y = fovy43;
		cl.refdef.fov_x = 2 * atan (tan (fovy43 * M_PI / 360) * aspect) * 180 / M_PI;
	}

	if (cl_gunanyfov->value)
	{
		static float	gunfov = 90;

		V_CheckFovCvar (cl_gunfov, false, &gunfov);
		cl.refdef.gun_fov_y = CalcFov (gunfov, 4, 3);	// the weapon's own projection, whatever the player's fov (cl_gunfov)
	}
}

/*
====================
V_DemoFov

cl_demofov renders demo playback at another fov. A demo carries the recorded player's fov in
every player state (cl_ents.c CL_CalcViewValues), so a recording made at fov 90 always plays at 90. With
cl_demofov > 0 the recorded fov is mapped in tangent space: a recorded fov equal to cl_demofov_base (the
recording player's own fov, 90 by default as in 1999) becomes cl_demofov, and any other recorded fov (zoom,
vehicle, cut-scene camera) keeps its ratio to it:  tan (out/2) = tan (rec/2) * tan (demofov/2) / tan (base/2).
The result is still the 4:3 angle, so Hor+ (V_AdjustFov) applies after it. Live play and the server never see it.
Values outside 0 and 1..179 (cl_demofov) or 1..179 (cl_demofov_base) are refused with a console line, and the
last accepted value is kept.
====================
*/
float V_DemoFov (float recorded)
{
	static float	demofov = 0, base = 90;
	double			t;

	V_CheckFovCvar (cl_demofov, true, &demofov);
	V_CheckFovCvar (cl_demofov_base, false, &base);
	if (!cl.attractloop || demofov <= 0 || recorded < 1 || recorded > 179)
		return recorded;
	t = tan (recorded * M_PI / 360) * tan (demofov * M_PI / 360) / tan (base * M_PI / 360);
	return (float)(atan (t) * 360 / M_PI);
}

//============================================================================

// gun frame debugging functions
void V_Gun_Next_f (void)
{
	gun_frame++;
	Com_Printf ("frame %i\n", gun_frame);
}

void V_Gun_Prev_f (void)
{
	gun_frame--;
	if (gun_frame < 0)
		gun_frame = 0;
	Com_Printf ("frame %i\n", gun_frame);
}

void V_Gun_Model_f (void)
{
	char	name[MAX_QPATH];

	if (Cmd_Argc() != 2)
	{
		gun_model = NULL;
		return;
	}
	Com_sprintf (name, sizeof(name), "models/%s/tris.md2", Cmd_Argv(1));
	gun_model = re.RegisterModel (name);
}

//============================================================================


static cvar_t	*crosshaircolor;
static cvar_t	*crosshairalpha;

/*
=================
SCR_CrosshairDigits

Reads three decimal digits (a colour's r, g, b, 0 to 9 each); false if one is not a digit
=================
*/
static qboolean SCR_CrosshairDigits (const char *s, int digits[3])
{
	int		i;

	for (i = 0 ; i < 3 ; i++)
	{
		if (s[i] < '0' || s[i] > '9')
			return false;
		digits[i] = s[i] - '0';
	}
	return true;
}

/*
=================
SCR_CrosshairColor

crosshaircolor (as the community patch's "crosshair color"), in one of these forms:
  "rgb"     three digits, 0 to 9 each: a fixed colour (999 white, 900 red, 090 green, ...)
  "rgb-RGB" two such colours, blended by the player's health: the first alone at 100, the second alone at 0, both in full
            at 50 (the first's weight is min(health, 50) / 50, the second's min(100 - health, 50) / 50, added).
            While a menu is open the health is replaced by a value that sweeps from 100 to 1 every four seconds
  0 to 6    the earlier whole numbers: 0 = the picture as it is (the default), 1 white, 2 green, 3 blue, 4 yellow, 5 magenta, 6 cyan
Anything else, and an empty string, leaves the picture as it is. crosshairalpha is the opacity.
Fills rgba (the colour re.DrawPicColor recolours the picture with; rgba[3] is the opacity, always set) and returns
true when the picture is to be tinted.
=================
*/
static qboolean SCR_CrosshairColor (float rgba[4])
{
	static const float	numbers[7][3] =
	{
		{ 1, 1, 1 },		// original (not used)
		{ 1, 1, 1 },		// white
		{ 0, 1, 0 },		// green
		{ 0, 0, 1 },		// blue
		{ 1, 1, 0 },		// yellow
		{ 1, 0, 1 },		// magenta
		{ 0, 1, 1 },		// cyan
	};
	const char	*s;
	int		i, first[3], second[3];

	rgba[3] = crosshairalpha->value;
	if (rgba[3] < 0)
		rgba[3] = 0;
	if (rgba[3] > 1)
		rgba[3] = 1;

	s = crosshaircolor->string;
	if (SCR_CrosshairDigits (s, first))
	{
		if (!s[3])
		{
			for (i = 0 ; i < 3 ; i++)
				rgba[i] = first[i] * 0.11f;
			return true;
		}
		if (s[3] == '-' && SCR_CrosshairDigits (s + 4, second) && !s[7])
		{
			int		health;
			float	w1, w2, c;

			if (M_MenuShown ())
				health = 100 - (Sys_Milliseconds () % 4000) / 40;
			else
				health = cl.frame.playerstate.stats[STAT_HEALTH];
			if (health < 0)
				health = 0;
			if (health > 100)
				health = 100;
			w1 = (health < 50 ? health : 50) * 0.02f;
			w2 = (100 - health < 50 ? 100 - health : 50) * 0.02f;
			for (i = 0 ; i < 3 ; i++)
			{
				c = (first[i] * w1 + second[i] * w2) * 0.11f;
				rgba[i] = c > 1 ? 1 : c;
			}
			return true;
		}
	}

	i = (int)crosshaircolor->value;
	if (i <= 0 || i > 6)
		return false;
	rgba[0] = numbers[i][0];
	rgba[1] = numbers[i][1];
	rgba[2] = numbers[i][2];
	return true;
}

/*
=================
SCR_DrawCrosshairIn

Draws the crosshair picture centred in the rectangle x, y, width, height, at crosshairsize, with crosshaircolor and
crosshairalpha. scale2d is the 2D scale in force (1 in the game, the menu's in a menu), which a larger crosshair
scales further and puts back. Not drawn when there is no picture
=================
*/
void SCR_DrawCrosshairIn (int x, int y, int width, int height, float scale2d)
{
	float	s = SCR_CrosshairSize ();
	float	rgba[4];
	int		w, h;

	if (crosshair->modified)
	{
		crosshair->modified = false;
		SCR_TouchPics ();
	}

	if (!crosshair->value || !crosshair_pic[0])
		return;

	// crosshaircolor: tinted with the renderer's DrawPicColor (refexport slot 38; NULL with the original or an older renderer:
	// untinted, as below). Its picture is drawn at its own size, so a size above 1 scales the 2D projection for it (as
	// the HUD does); below 1 the 2D scale cannot shrink and the crosshair stays untinted.
	if (SCR_CrosshairColor (rgba) && re.DrawPicColor && (s == 1.0f || (s > 1.0f && re.Set2DScale)))
	{
		if (s == 1.0f)
			re.DrawPicColor (x + ((width - crosshair_width)>>1), y + ((height - crosshair_height)>>1), crosshair_pic, rgba);
		else
		{
			re.Set2DScale (scale2d * s);
			re.DrawPicColor ((int)((x + width * 0.5f) / s - crosshair_width * 0.5f)
				, (int)((y + height * 0.5f) / s - crosshair_height * 0.5f), crosshair_pic, rgba);
			re.Set2DScale (scale2d);
		}
		return;
	}

	w = (int)(crosshair_width * s);
	h = (int)(crosshair_height * s);
	x += (width - w)>>1;
	y += (height - h)>>1;
	if (rgba[3] < 1.0f)
	{
		if (s == 1.0f)
			re.DrawPicAlpha (x, y, crosshair_pic, rgba[3]);
		else
			re.DrawStretchPicAlpha (x, y, w, h, crosshair_pic, rgba[3]);
		return;
	}
	if (s == 1.0f)
		re.DrawPic (x, y, crosshair_pic);
	else
		re.DrawStretchPic (x, y, w, h, crosshair_pic);
}

/*
=================
SCR_DrawCrosshair
=================
*/
void SCR_DrawCrosshair (void)
{
	if (!crosshair->value || cl.frame.playerstate.stats[STAT_HIDE_HUD])
		return;

	SCR_DrawCrosshairIn (scr_vrect.x, scr_vrect.y, scr_vrect.width, scr_vrect.height, 1);
}

/*
=================
SCR_CrosshairSize

crosshairsize (as the community patch's "crosshair size"): the crosshair picture is drawn at this many times its own size
(1 = the original game, the default; 0.5 to 8)
=================
*/
static cvar_t	*crosshairsize;
float SCR_CrosshairSize (void)
{
	float	s;

	if (!crosshairsize)
		crosshairsize = Cvar_Get ("crosshairsize", "1", CVAR_ARCHIVE);
	s = crosshairsize->value;
	if (s < 0.5f)
		s = 0.5f;
	if (s > 8)
		s = 8;
	return s;
}

// the types of a light flare (kp_lightflare_t, client.h)
#define	FLARE_NORMAL	0
#define	FLARE_SUN		1		// pos is actually the direction vector
#define	FLARE_AMBER		2
#define	FLARE_RED		3
#define	FLARE_BLUE		4
#define	FLARE_GREEN		5

static vec3_t			flare_mins = {-8, -8, -8};
static vec3_t			flare_maxs = {8, 8, 8};

/*
==================
V_PrintStats

cl_stats: the counts of the frame just drawn, as the community patch prints them. The sprite count comes from the
renderer (LogFields 2), and is left out when the renderer cannot give it. A line the same as the last one is not
printed again, so a still scene does not flood the console. The lines also show in the notify area, as there.
==================
*/
static void V_PrintStats (void)
{
	static char	last[128];
	char		line[128], fields[64];
	char		*s;
	int			sprites = -1;

	if (re.LogFields && re.LogFields (2, fields, sizeof(fields)) && (s = strstr (fields, "sprites=")) != NULL)
		sprites = atoi (s + 8);
	if (sprites >= 0)
		Com_sprintf (line, sizeof(line), "ent:%i  lt:%i  part:%i  sprt:%i  fent:%i\n", r_numentities, r_numdlights,
			r_numparticles + r_numweatherparticles, sprites, cl.frame.num_entities);
	else
		Com_sprintf (line, sizeof(line), "ent:%i  lt:%i  part:%i  fent:%i\n", r_numentities, r_numdlights,
			r_numparticles + r_numweatherparticles, cl.frame.num_entities);
	if (!strcmp (line, last))
		return;
	Com_PrintfEx (LA_CLIENT, LL_INFO, LF_NOTIFY, "%s", line);
	strcpy (last, line);
}

// the order of entries a and b of the scene's list (indexes into r_entities), as entitycmpfnc orders the entries
static int V_EntryOrder (const void *a, const void *b)
{
	return entitycmpfnc (&r_entities[*(const int *)a], &r_entities[*(const int *)b]);
}

// sorts the scene's entities for better cache locality (entitycmpfnc: by model, then skin), and their keys with them
static void V_SortScene (void)
{
	static entity_t	sorted[MAX_ENTITIES];
	int				order[MAX_ENTITIES], keys[MAX_ENTITIES];
	int				i;

	for (i = 0; i < r_numentities; i++)
		order[i] = i;
	qsort (order, r_numentities, sizeof(order[0]), V_EntryOrder);
	for (i = 0; i < r_numentities; i++)
	{
		sorted[i] = r_entities[order[i]];
		keys[i] = r_entity_keys[order[i]];
	}
	memcpy (r_entities, sorted, r_numentities * sizeof(sorted[0]));
	memcpy (r_entity_keys, keys, r_numentities * sizeof(keys[0]));
}

// what goes to the renderer with the scene before each RenderFrame: the animation requests, the poses and the lights
static void V_SendSupplied (void)
{
	CL_AnimSend ();
	KP_ScenePosesSend ();
	CL_LightsSend ();
}

/*
==================
V_RenderView

==================
*/
qboolean V_RenderView( float stereo_separation, int eye )
{
	int			i;
	kp_lightflare_t	*fl;
	vec3_t p;

	if (cls.state != ca_active)
		return false;

	if (!cl.refresh_prepped)
		return false;		// still loading

	if (m_mainmenu_active)	// Kingpin: no refdef while the main menu covers the screen
		return false;

	if (cl_timedemo->value)
	{
		if (!cl.timedemo_start)
			cl.timedemo_start = Sys_Milliseconds ();
		cl.timedemo_frames++;
	}

	// Kingpin: light flares.  Visible ones become flare dlights (specular lighting in ref_gl) and
	// get glare sprites through re.SFXSpritesNew.
	num_lightflares = 0;

	if (!r_sfx_pause->value && !cl_paused->value && r_lightflares->value)
	{
		for (i=0, fl=cl_lightflare_pool ; i < cl_num_lightflares ; i++, fl++)
		{
			vec3_t		dir, dir2, org, fwd;
			float		dist, dot, alpha, size;
			int			occluded;
			int			spritetype = 10;		// (a type the switch below does not know draws as a normal flare)
			trace_t		tr;

			occluded = 0;

			if (fl->type == FLARE_SUN)
			{
				// pos is the direction vector
				VectorCopy (fl->pos, dir);
				dist = 9999;
				VectorMA (cl.refdef.vieworg, 9999, fl->pos, org);
			}
			else
			{
				VectorCopy (fl->pos, org);
				VectorSubtract (org, cl.refdef.vieworg, dir);
				dist = VectorNormalize (dir);
				if (dist < 0.1)
					dist = 0.1;
				else if (dist > 2000)
				{
					fl->flags = 1;
					continue;
				}

				// add a flare dlight for the renderer
				if (num_lightflares < 64)
				{
					if (PF_inPVS (cl.refdef.vieworg, org))
					{
						VectorCopy (org, lightflare_dl[num_lightflares].origin);
						lightflare_dl[num_lightflares].color[0] = 1;
						lightflare_dl[num_lightflares].color[1] = 1;
						lightflare_dl[num_lightflares].color[2] = 1;
						lightflare_dl[num_lightflares].intensity = 64;
						num_lightflares++;
					}
				}
			}

			AngleVectors (cl.refdef.viewangles, fwd, NULL, NULL);
			dot = DotProduct (fwd, dir);

			if (fl->type == FLARE_SUN)
			{
				if (dot < -0.2)
					continue;
			}
			else
			{
				if (dot < 0.1)
				{
					fl->flags = 1;
					continue;
				}
				if (!PF_inPVS (cl.refdef.vieworg, org))
				{
					fl->flags = 1;
					continue;
				}
			}

			VectorSubtract (org, cl.refdef.vieworg, dir2);
			VectorNormalize (dir2);

			if (fl->type == FLARE_SUN)
			{
				int		total = 0, hits = 0;
				vec3_t	c, d, right, up, tmp;
				vec3_t	fwd2;
				float	len;
				float	a, b;

				// is the sun behind glass / sky?
				tr = CL_PMTrace (cl.refdef.vieworg, flare_mins, flare_maxs, org);
				while (tr.contents & CONTENTS_ALPHA)
				{
					VectorMA (tr.endpos, 12, dir2, tmp);
					tr = CL_PMTrace (tmp, flare_mins, flare_maxs, org);
				}

				AngleVectors (cl.refdef.viewangles, fwd2, right, up);

				if (tr.fraction < 1 && !(tr.surface->flags & SURF_SKY))
				{
					// partially covered: sample a grid across the sun
					for (a = -8 ; a <= 8.0 ; a += 4.0)
					{
						for (b = -8 ; b <= 8.0 ; b += 4.0)
						{
							vec3_t	s, e;

							VectorMA (cl.refdef.vieworg, a, right, s);
							VectorMA (org, b, up, e);
							tr = CL_PMTrace (s, vec3_origin, vec3_origin, e);
							if (tr.fraction != 1 && (tr.surface->flags & SURF_SKY))
								hits++;
							total++;
						}
					}
				}

				alpha = ((0.7 - dot) - 0.5) + 1.0;
				if (alpha > 1.0f)
					alpha = 1.0;
				if (total)
					alpha = (float)hits / ((float)total * 1.0) * alpha;

				size = (float)((((1.0 - dot) + 1.0) * 0.5) * fl->size) * 10;

				VectorMA (cl.refdef.vieworg, 640, fl->pos, org);
				VectorMA (cl.refdef.vieworg, 320, fwd2, c);
				VectorSubtract (org, c, d);
				len = VectorNormalize (d);

				{
					float	s1;
					float	col[3];
					float	al;

					// the lens flare chain along the line from screen centre to the sun
					VectorMA (c, len * 0.5, d, p);
					col[0] = 0.3; col[1] = 1; col[2] = 0.6;
					s1 = size * 0.2;
					al = alpha * 0.3;
					re.SFXSpritesNew (15, 12, p, col, 0, 0.01, al, al, 0, s1, s1, s1, s1);

					VectorMA (c, len * 0.25, d, p);
					s1 = size * 0.2;
					col[0] = 0.6; col[1] = 0.8; col[2] = 1;
					al = alpha * 0.2;
					re.SFXSpritesNew (14, 12, p, col, 0, 0.01, al, al, 0, s1, s1, s1, s1);

					VectorMA (c, len * -0.25, d, p);
					col[0] = 0.8; col[1] = 1; col[2] = 0.5;
					s1 = size * 0.4;
					al = alpha * 0.1;
					re.SFXSpritesNew (13, 12, p, col, 0, 0.01, al, al, 0, s1, s1, s1, s1);

					VectorMA (c, len * -0.75, d, p);
					col[0] = 1; col[1] = 1; col[2] = 1;
					al = alpha + alpha;
					re.SFXSpritesNew (11, 12, p, col, 0, 0.01, al, al, 0, size, size, size, size);
				}

				if (dot < 0.3)
				{
					float	t = (0.3 - dot) * 3.3333333333333335;

					size = (t * t * alpha * 5.0 + 1.0) * size;
				}
			}
			else
			{
				vec3_t	tmp;

				// ordinary flare: hidden behind world / windows / solid entities?
				tr = CL_PMTrace (cl.refdef.vieworg, vec3_origin, vec3_origin, org);
				do
				{
					if (!(tr.contents & CONTENTS_ALPHA) && !(tr.contents & (CONTENTS_LADDER | CONTENTS_PLAYERCLIP)))
						break;
					VectorMA (tr.endpos, 6, dir2, tmp);
					tr = CL_PMTrace (tmp, vec3_origin, vec3_origin, org);
				} while (!(tr.contents & CONTENTS_SOLID));

				if (tr.fraction < 1 || tr.startsolid)
				{
					occluded = 1;
					if (fl->flags & 1)
						continue;
					fl->flags |= 1;
				}
				else
					fl->flags &= 0xfe;

				if (dist > 256.0)
					alpha = 1;
				else
					alpha = dist * (1.0/256);
				if (alpha > 0.0)
					alpha = alpha * alpha;
				if (alpha < 0)
					alpha = 0;
				else if (alpha > 0.8f)
					alpha = 0.8f;

				if (fl->flags & 2)
					size = fl->size;
				else
				{
					size = (((1.0 - dot) + 1.0) * 0.5) * fl->size;
					if (dist > 64.0)
						size = (dist * (1.0/384)) * size;
				}
			}

			switch (fl->type)
			{
			case FLARE_NORMAL:
			case FLARE_SUN:
				spritetype = 10;
				break;
			case FLARE_AMBER:
				spritetype = 0x11;
				break;
			case FLARE_RED:
				spritetype = 0x12;
				break;
			case FLARE_BLUE:
				spritetype = 0x14;
				break;
			case FLARE_GREEN:
				spritetype = 0x13;
				break;
			}

			if (occluded)
			{
				fl->flags |= 1;
				re.SFXSpritesNew (spritetype, 12, org, vec3_origin, 0, 0.1, alpha, 0, 0, size, size, size, size);
			}
			else
			{
				fl->flags &= 0xfe;
				re.SFXSpritesNew (spritetype, 12, org, vec3_origin, 0, 0.01, alpha, alpha, 0, size, size, size, size);
			}
		}
	}

	v_eye = eye;

	// an invalid frame will just use the exact previous refdef
	// we can't use the old frame if the video mode has changed, though...
	if ( cl.frame.valid && (cl.force_refdef || !cl_paused->value) )
	{
		cl.force_refdef = false;

		V_ClearScene ();

		// build a refresh entity list and calc cl.sim*
		// this also calls CL_CalcViewValues which loads
		// v_forward, etc.
		CL_AddEntities ();

		if (cl_testparticles->value)
			V_TestParticles ();
		if (cl_testentities->value)
			V_TestEntities ();
		if (cl_testlights->value)
			V_TestLights ();
		if (cl_testblend->value)
		{
			cl.refdef.blend[0] = 1;
			cl.refdef.blend[1] = 0.5;
			cl.refdef.blend[2] = 0.25;
			cl.refdef.blend[3] = 0.5;
		}

		// offset vieworg appropriately if we're doing stereo separation
		if ( stereo_separation != 0 )
		{
			VectorScale( cl.v_right, stereo_separation, p );
			VectorAdd( cl.refdef.vieworg, p, cl.refdef.vieworg );
		}

		// never let it sit exactly on a node line, because a water plane can
		// dissapear when viewed with the eye exactly on it.
		// the server protocol only specifies to 1/8 pixel, so add 1/16 in each axis
		cl.refdef.vieworg[0] += 1.0/16;
		cl.refdef.vieworg[1] += 1.0/16;
		cl.refdef.vieworg[2] += 1.0/16;

		cl.refdef.x = scr_vrect.x;
		cl.refdef.y = scr_vrect.y;
		cl.refdef.width = scr_vrect.width;
		cl.refdef.height = scr_vrect.height;
		cl.refdef.fov_y = CalcFov (cl.refdef.fov_x, cl.refdef.width, cl.refdef.height);
		V_AdjustFov ();
		V_SceneAssembled ();
		V_AreaBits ();
		cl.refdef.time = cl.time*0.001;
		if (cl_time_frac)
			cl.refdef.time = (cl.time + (double)cl_time_frac) * 0.001;

		if (!cl_add_entities->value)
			r_numentities = 0;
		if (!cl_add_particles->value)
			r_numparticles = 0;
		if (!cl_add_lights->value)
			r_numdlights = 0;
		if (!cl_add_blend->value)
		{
			VectorClear (cl.refdef.blend);
		}

		cl.refdef.num_weather_particles = r_numweatherparticles;
		cl.refdef.num_particles = r_numparticles;
		cl.refdef.num_dlights = r_numdlights;
		cl.refdef.num_flare_dlights = num_lightflares;
		cl.refdef.num_lightpaints = r_numlightpaints;
		cl.refdef.num_entities = r_numentities;
		cl.refdef.entities = r_entities;
		cl.refdef.weather_particles = r_weather_particles;
		cl.refdef.particles = r_particles;
		cl.refdef.dlights = r_dlights;
		cl.refdef.lightstyles = r_lightstyles;

		cl.refdef.flare_dlights = lightflare_dl;
		cl.refdef.lightpaints = r_lightpaints;

		cl.refdef.rdflags = cl.frame.playerstate.rdflags;
		if (cl_paused->value)
			cl.refdef.rdflags |= RDF_PAUSED;

		V_SortScene ();
	}

	V_SendSupplied ();
	re.RenderFrame (&cl.refdef);
	if (cl_stats->value)
		V_PrintStats ();
	if ( log_stats->value && ( log_stats_file != 0 ) )
		fprintf( log_stats_file, "%i,%i,%i,",r_numentities, r_numdlights, r_numparticles);


	SCR_AddDirtyPoint (scr_vrect.x, scr_vrect.y);
	SCR_AddDirtyPoint (scr_vrect.x+scr_vrect.width-1,
		scr_vrect.y+scr_vrect.height-1);

	SCR_DrawCrosshair ();
	return true;
}


/*
=============
V_Viewpos_f
=============
*/
void V_Viewpos_f (void)
{
	Com_Printf ("(%i %i %i) : %i\n", (int)cl.refdef.vieworg[0],
		(int)cl.refdef.vieworg[1], (int)cl.refdef.vieworg[2], 
		(int)cl.refdef.viewangles[YAW]);
}

void cam_pos_f (void)
{
	Com_Printf ("pos : (%i %i %i) : ang : (%i %i %i)\n", (int)cl.refdef.vieworg[0],
		(int)cl.refdef.vieworg[1], (int)cl.refdef.vieworg[2],
		(int)cl.refdef.viewangles[0], (int)cl.refdef.viewangles[1],
		(int)cl.refdef.viewangles[2]);
}

/*
=============
V_Init
=============
*/
void V_Init (void)
{
	Cmd_AddCommand ("gun_next", V_Gun_Next_f);
	Cmd_AddCommand ("gun_prev", V_Gun_Prev_f);
	Cmd_AddCommand ("gun_model", V_Gun_Model_f);

	Cmd_AddCommand ("viewpos", V_Viewpos_f);
	Cmd_AddCommand ("cam_pos", cam_pos_f);

	crosshair = Cvar_Get ("crosshair", "0", CVAR_ARCHIVE);
	SCR_CrosshairSize ();		// registers crosshairsize
	crosshaircolor = Cvar_Get ("crosshaircolor", "0", CVAR_ARCHIVE);
	crosshairalpha = Cvar_Get ("crosshairalpha", "1", CVAR_ARCHIVE);
	fov_auto = Cvar_Get ("cl_adjustfov", "1", CVAR_ARCHIVE);	// Hor+; community-patch name (was fov_auto; the patch's default is not published, ours stays 1)
	cl_gunanyfov = Cvar_Get ("cl_gunanyfov", "1", CVAR_ARCHIVE);
	cl_gunfov = Cvar_Get ("cl_gunfov", "90", CVAR_ARCHIVE);				// the view weapon's own fov (4:3 basis) with cl_gunanyfov
	cl_demofov = Cvar_Get ("cl_demofov", "0", CVAR_ARCHIVE);			// demo playback fov, 0 = as recorded (V_DemoFov)
	cl_demofov_base = Cvar_Get ("cl_demofov_base", "90", 0);		// the recording player's own fov

	cl_testblend = Cvar_Get ("cl_testblend", "0", 0);
	cl_testparticles = Cvar_Get ("cl_testparticles", "0", 0);
	cl_testentities = Cvar_Get ("cl_testentities", "0", 0);
	cl_testlights = Cvar_Get ("cl_testlights", "0", 0);

	cl_stats = Cvar_Get ("cl_stats", "0", 0);
	cl_rearviewmirror = Cvar_Get ("cl_rearviewmirror", "0", 0);
}
