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
// cl_ents.c -- entity parsing and management

#define KPLOG_AREA	LA_CLIENT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <limits.h>
#include "client.h"
#include "../qcommon/movelevel.h"
#include "cl_animcore.h"
#include "cl_lightcore.h"

/* Data of this file */
vec3_t	flame2_muzzle_mins = {-2, -2, -4};
vec3_t	flame2_muzzle_maxs = {2, 2, 4};
vec3_t	flame2_junc_mins = {-2, -2, 0};
vec3_t	flame2_junc_maxs = {2, 2, 4};
vec3_t	flame_muzzle_mins = {-2, -2, -4};
vec3_t	flame_muzzle_maxs = {2, 2, 4};
vec3_t	flame_junc_mins = {-16, -16, -16};
vec3_t	flame_junc_maxs = {16, 16, 16};
// cl.lerpfrac for what moves: with cl_async it runs a little past the two snapshots, up to CL_CLOCK_EXTRAP ms either way
// (CL_AddEntities); otherwise it is cl.lerpfrac
#define CL_CLOCK_EXTRAP	20.0f
float	cl_lerp_move;
centdir_t	cl_entdirs[MAX_EDICTS];
byte		cl_entlayouts[MAX_EDICTS];
byte		cl_entlights[MAX_EDICTS];
static int	cl_parsed_msec = 100;	// cls.frame_msec at the last frame parsed (CL_ParseFrame)

int		wobble_kick_time = -999;
int		bfg_lightramp[6] = {300, 400, 600, 300, 150, 75};
vec3_t	cam_hull_mins = {-8, -8, -8};
vec3_t	cam_hull_maxs = {8, 8, 8};
float	cam_last_dist = 16;
int		cam_last_time = -1;
float	wobble_old_viewangles[3] = {0, 0, 0};
int		last_burnmark_time = 0;
float	cam_offset[3] = {0, 0, 0};
int		view_flame_active = 0;
float	wobble_angles[3] = {0, 0, 0};
float	wobble_velocity[3] = {0, 0, 0};
float	wobble_target[3] = {0, 0, 0};


//PGM
int	vidref_val;
entity_t	*cl_player_entity_ptr;
flamejunc_t	*flame_heads[MAX_EDICTS];
flamejunc_t	*flame_juncs2[MAX_EDICTS];
static int	flame_call_time[MAX_EDICTS];	// cl.time of the last flame call (either flame) per entity number
char	cl_decals[4096];	/* unused */
byte	view_flame_was_broken_flag;
int	view_flame_last_time;
int	view_flame_prev_last_time;
entity_state_t	*view_flame_ent;
float	view_dir[3];
model_lighting_t	view_lighting;
float	view_weapon_angles[3];

//PGM

/* Releases a chain of flame junctions and empties its head. */
static void CL_FlameChainFree (flamejunc_t **head)
{
	flamejunc_t	*junc, *next;

	for (junc = *head ; junc ; junc = next)
	{
		next = junc->next;
		free (junc);
	}
	*head = NULL;
}

/* Releases the flame chains of one entity number, so a later entity with that number does not inherit them. */
static void CL_FlameFree (int num)
{
	CL_FlameChainFree (&flame_heads[num]);
	CL_FlameChainFree (&flame_juncs2[num]);
}

#define FLAME_STALE_MSEC	500		// a weapon flame chain not advanced for this long is released

/* Records a flame call for the entity: its last_time becomes the time of the previous call for this entity number, so
   the flame advances by the time since then. */
static void CL_FlameStampCall (entity_state_t *s1)
{
	s1->last_time = flame_call_time[s1->number];
	flame_call_time[s1->number] = cl.time;
}

/* Releases every flame chain (a new level, a disconnect). */
void CL_FlamesClear (void)
{
	int		i;

	for (i = 0 ; i < MAX_EDICTS ; i++)
		CL_FlameFree (i);
	memset (flame_call_time, 0, sizeof(flame_call_time));
}

/*
=========================================================================

FRAME PARSING

=========================================================================
*/

#if 0

typedef struct
{
	int		modelindex;
	int		num; // entity number
	int		effects;
	vec3_t	origin;
	vec3_t	oldorigin;
	vec3_t	angles;
	qboolean present;
} projectile_t;

#define	MAX_PROJECTILES	64
projectile_t	cl_projectiles[MAX_PROJECTILES];

void CL_ClearProjectiles (void)
{
	int i;

	for (i = 0; i < MAX_PROJECTILES; i++) {
//		if (cl_projectiles[i].present)
//			Com_DPrintf("PROJ: %d CLEARED\n", cl_projectiles[i].num);
		cl_projectiles[i].present = false;
	}
}

/*
=====================
CL_ParseProjectiles

Flechettes are passed as efficient temporary entities
=====================
*/
void CL_ParseProjectiles (void)
{
	int		i, c, j;
	byte	bits[8];
	byte	b;
	projectile_t	pr;
	int lastempty = -1;
	qboolean old = false;

	c = MSG_ReadByte (&net_message);
	for (i=0 ; i<c ; i++)
	{
		bits[0] = MSG_ReadByte (&net_message);
		bits[1] = MSG_ReadByte (&net_message);
		bits[2] = MSG_ReadByte (&net_message);
		bits[3] = MSG_ReadByte (&net_message);
		bits[4] = MSG_ReadByte (&net_message);
		pr.origin[0] = ( ( bits[0] + ((bits[1]&15)<<8) ) <<1) - 4096;
		pr.origin[1] = ( ( (bits[1]>>4) + (bits[2]<<4) ) <<1) - 4096;
		pr.origin[2] = ( ( bits[3] + ((bits[4]&15)<<8) ) <<1) - 4096;
		VectorCopy(pr.origin, pr.oldorigin);

		if (bits[4] & 64)
			pr.effects = EF_BLASTER;
		else
			pr.effects = 0;

		if (bits[4] & 128) {
			old = true;
			bits[0] = MSG_ReadByte (&net_message);
			bits[1] = MSG_ReadByte (&net_message);
			bits[2] = MSG_ReadByte (&net_message);
			bits[3] = MSG_ReadByte (&net_message);
			bits[4] = MSG_ReadByte (&net_message);
			pr.oldorigin[0] = ( ( bits[0] + ((bits[1]&15)<<8) ) <<1) - 4096;
			pr.oldorigin[1] = ( ( (bits[1]>>4) + (bits[2]<<4) ) <<1) - 4096;
			pr.oldorigin[2] = ( ( bits[3] + ((bits[4]&15)<<8) ) <<1) - 4096;
		}

		bits[0] = MSG_ReadByte (&net_message);
		bits[1] = MSG_ReadByte (&net_message);
		bits[2] = MSG_ReadByte (&net_message);

		pr.angles[0] = 360*bits[0]/256;
		pr.angles[1] = 360*bits[1]/256;
		pr.modelindex = bits[2];

		b = MSG_ReadByte (&net_message);
		pr.num = (b & 0x7f);
		if (b & 128) // extra entity number byte
			pr.num |= (MSG_ReadByte (&net_message) << 7);

		pr.present = true;

		// find if this projectile already exists from previous frame 
		for (j = 0; j < MAX_PROJECTILES; j++) {
			if (cl_projectiles[j].modelindex) {
				if (cl_projectiles[j].num == pr.num) {
					// already present, set up oldorigin for interpolation
					if (!old)
						VectorCopy(cl_projectiles[j].origin, pr.oldorigin);
					cl_projectiles[j] = pr;
					break;
				}
			} else
				lastempty = j;
		}

		// not present previous frame, add it
		if (j == MAX_PROJECTILES) {
			if (lastempty != -1) {
				cl_projectiles[lastempty] = pr;
			}
		}
	}
}

/*
=============
CL_LinkProjectiles

=============
*/
void CL_AddProjectiles (void)
{
	int		i, j;
	projectile_t	*pr;
	entity_t		ent;

	memset (&ent, 0, sizeof(ent));

	for (i=0, pr=cl_projectiles ; i < MAX_PROJECTILES ; i++, pr++)
	{
		// grab an entity to fill in
		if (pr->modelindex < 1)
			continue;
		if (!pr->present) {
			pr->modelindex = 0;
			continue; // not present this frame (it was in the previous frame)
		}

		ent.model = pr->modelindex < cl.num_models ? cl.model_draw[pr->modelindex] : NULL;

		// interpolate origin
		for (j=0 ; j<3 ; j++)
		{
			ent.origin[j] = ent.oldorigin[j] = pr->oldorigin[j] + cl_lerp_move * 
				(pr->origin[j] - pr->oldorigin[j]);

		}

		if (pr->effects & EF_BLASTER)
			CL_BlasterTrail (pr->oldorigin, ent.origin);
		V_AddLight (pr->origin, 200, 1, 1, 0);

		VectorCopy (pr->angles, ent.angles);
		V_AddEntity (&ent, KP_SCENE_LOCAL, 0, KP_SCENE_PART_WHOLE);
	}
}
#endif

/*
=================
CL_ParseEntityBits

Returns the entity number and the header bits
=================
*/
int	bitcounts[32];	/// just for protocol profiling
int CL_ParseEntityBits (unsigned *bits)
{
	unsigned	b, total;
	int			i;
	int			number;

	total = MSG_ReadByte (&net_message);
	if (total & U_MOREBITS1)
	{
		b = MSG_ReadByte (&net_message);
		total |= b<<8;
	}
	if (total & U_MOREBITS2)
	{
		b = MSG_ReadByte (&net_message);
		total |= b<<16;
	}
	if (total & U_MOREBITS3)
	{
		b = MSG_ReadByte (&net_message);
		total |= b<<24;
	}

	// count the bits for net profiling
	for (i=0 ; i<32 ; i++)
		if (total&(1u<<i))
			bitcounts[i]++;

	if (total & U_NUMBER16)
		number = MSG_ReadShort (&net_message);
	else
		number = MSG_ReadByte (&net_message);

	if (number < 0 || number >= MAX_EDICTS)
		Com_Error (ERR_DROP,"CL_ParseEntityBits: bad number:%i", number);

	*bits = total;

	return number;
}

/*
==================
CL_SetModelLighting

An entity's lights from their bits on the wire (MSG_ModelLightingBits), from
the junior light table
==================
*/
void CL_SetModelLighting (entity_state_t *s, unsigned lightbits)
{
	int		i, shift, idx;

	s->model_lighting.num_dir_lights = 0;
	for (i=0, shift=0 ; shift<30 ; i++, shift+=10)
	{
		idx = (int)((0x3ff << shift) & lightbits) >> shift;
		if (!idx)
			return;
		idx--;
		if (idx >= MAX_JUNIOR_STRINGS)
			return;		// no such light: the list ends here

		s->model_lighting.light_indexes[i] = idx;
		VectorCopy (cl_junior_pool[idx].org, s->model_lighting.light_orgs[i]);
		VectorCopy (cl_junior_pool[idx].color, s->model_lighting.light_colors[i]);
		s->model_lighting.light_intensities[i] = cl_junior_pool[idx].intensity;
		s->model_lighting.light_styles[i] = cl_junior_pool[idx].style;
		s->model_lighting.num_dir_lights++;
	}
}

/*
==================
CL_ParseDelta

Can go from either a baseline or a previous packet_entity
==================
*/
void CL_ParseDelta (entity_state_t *from, entity_state_t *to, int number, int bits)
{
	// set everything to the state we are delta'ing from
	*to = *from;

	VectorCopy (from->origin, to->old_origin);
	to->number = number;

	if (bits & U_MODEL)
		to->modelindex = MSG_ReadByte (&net_message);
	if (bits & U_NUMPARTS)
		to->num_parts = MSG_ReadByte (&net_message);
	if (bits & U_MODELPARTS)
		MSG_ReadModelParts (&net_message, to->model_parts, false);

	if (bits & U_MODEL3)
		to->model_parts[3].modelindex = MSG_ReadByte (&net_message);
		
	if (bits & U_FRAME8)
		to->frame = MSG_ReadByte (&net_message);
	if (bits & U_FRAME16)
		to->frame = MSG_ReadShort (&net_message);

	if ((bits & U_SKIN8) && (bits & U_SKIN16))		//used for laser colors
		to->skinnum = MSG_ReadLong(&net_message);
	else if (bits & U_SKIN8)
		to->skinnum = MSG_ReadByte(&net_message);
	else if (bits & U_SKIN16)
		to->skinnum = MSG_ReadShort(&net_message);

	if ( (bits & (U_EFFECTS8|U_EFFECTS16)) == (U_EFFECTS8|U_EFFECTS16) )
		to->effects = MSG_ReadLong(&net_message);
	else if (bits & U_EFFECTS8)
		to->effects = MSG_ReadByte(&net_message);
	else if (bits & U_EFFECTS16)
		to->effects = MSG_ReadShort(&net_message);

	if ( (bits & (U_RENDERFX8|U_RENDERFX16)) == (U_RENDERFX8|U_RENDERFX16) )
		to->renderfx = MSG_ReadLong(&net_message);
	else if (bits & U_RENDERFX8)
		to->renderfx = MSG_ReadByte(&net_message);
	else if (bits & U_RENDERFX16)
		to->renderfx = MSG_ReadShort(&net_message);

	// Kingpin: renderfx2 is read with the same bits as renderfx
	if ( (bits & (U_RENDERFX8|U_RENDERFX16)) == (U_RENDERFX8|U_RENDERFX16) )
		to->renderfx2 = MSG_ReadLong (&net_message);
	else if (bits & U_RENDERFX8)
		to->renderfx2 = MSG_ReadByte (&net_message);
	else if (bits & U_RENDERFX16)
		to->renderfx2 = MSG_ReadShort (&net_message);

	if (bits & U_ORIGIN_BYTE)
	{	// byte deltas against the old origin
		if (bits & U_ORIGIN1)
			to->origin[0] = from->origin[0] + ((MSG_ReadByte (&net_message) - 128) * 0.25);
		if (bits & U_ORIGIN2)
			to->origin[1] = from->origin[1] + ((MSG_ReadByte (&net_message) - 128) * 0.25);
		if (bits & U_ORIGIN3)
			to->origin[2] = from->origin[2] + ((MSG_ReadByte (&net_message) - 128) * 0.25);
	}
	else
	{
		if (bits & U_ORIGIN1)
		to->origin[0] = MSG_ReadCoord (&net_message);
	if (bits & U_ORIGIN2)
		to->origin[1] = MSG_ReadCoord (&net_message);
	if (bits & U_ORIGIN3)
		to->origin[2] = MSG_ReadCoord (&net_message);
	}

	if (bits & U_ANGLE1)
		to->angles[0] = MSG_ReadAngle(&net_message);
	if (bits & U_ANGLE2)
		to->angles[1] = MSG_ReadAngle(&net_message);
	if (bits & U_ANGLE3)
		to->angles[2] = MSG_ReadAngle(&net_message);

	if (bits & U_OLDORIGIN)
		MSG_ReadPos (&net_message, to->old_origin);

	if (bits & U_SOUND)
		to->sound = MSG_ReadByte (&net_message);

	if (bits & U_SOUND16)
		to->sound = MSG_ReadShort (&net_message);
	if (to->sound < 0 || to->sound >= cl.num_sounds)
		to->sound = 0;		// no such sound: the entity plays none

	if (bits & U_EVENT)
		to->event = MSG_ReadByte (&net_message);
	else
		to->event = 0;

	if (bits & U_SOLID)
		to->solid = MSG_ReadShort (&net_message);

	if (bits & U_SCALE)
		to->scale = MSG_ReadByte (&net_message) / 127.0 - 1.0;

	if (bits & U_MODELLIGHTING)
		CL_SetModelLighting (to, MSG_ReadLong (&net_message));
}

/*
==================
CL_LiftGrenadeFromSolid

A grenade that moved and is now inside solid is raised half a unit
so that it is drawn above the floor
==================
*/
void CL_LiftGrenadeFromSolid (entity_state_t *from, entity_state_t *to)
{
	if ((to->effects & EF_GRENADE)
		&& !VectorCompare (to->origin, from->origin)
		&& (CM_PointContents (to->origin, 0) & CONTENTS_SOLID))
		to->origin[2] += 0.5f;
}

/*
==================
CL_ModelPartsDiffer

Compares the fields of the model parts that the server sends
==================
*/
static qboolean CL_ModelPartsDiffer (const model_part_t *a, const model_part_t *b)
{
	int		i;

	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
	{
		if (MSG_ModelPartChanges (&a[i], &b[i]))
			return true;
	}
	return false;
}

/*
==================
CL_FrameChange, CL_FrameReset, CL_FrameBlend

A change of a model's frame is blended over CLA_StepMsec (cl_animcore.h), from where the snapshot that brings it starts
to be shown.
==================
*/
static void CL_FrameChange (frameblend_t *b, int from)
{
	b->msec = CLA_StepMsec (cl.frame.servertime - b->time, cls.frame_msec);
	b->from = from;
	b->time = cl.frame.servertime;
}

// nothing to blend (a new entity, a jump, a new weapon); the time to the next change counts from here
static void CL_FrameReset (frameblend_t *b)
{
	b->msec = 0;
	b->time = cl.frame.servertime;
}

// the frame to draw as oldframe and, in *frac, how far the model is from it towards its frame: the change being blended, or
// else the frame of the snapshot before (last) at cl.lerpfrac
static int CL_FrameBlend (const frameblend_t *b, int last, float *frac)
{
	if (b->msec)
	{
		*frac = CLA_StepFrac (cl.frame.servertime - b->time, cl.lerpfrac, cls.frame_msec, b->msec);
		if (*frac < 1)
			return b->from;
	}
	*frac = cl.lerpfrac;
	return last;
}

/*
==================
CL_FrameState

The next entity state of a frame, in the ring of parsed entities, with shape (NULL: none) beside it. A frame
with more states than the ring holds is refused
==================
*/
static entity_state_t *CL_FrameState (frame_t *frame, const cmentshape_t *shape)
{
	static const cmentshape_t	none;
	entity_state_t	*state;

	if (frame->num_entities >= MAX_PARSE_ENTITIES)
		Com_Error (ERR_DROP, "CL_FrameState: more than %i entity states in a frame", MAX_PARSE_ENTITIES);
	state = &cl_parse_entities[cl.parse_entities & (MAX_PARSE_ENTITIES-1)];
	cl_parse_shapes[cl.parse_entities & (MAX_PARSE_ENTITIES-1)] = shape ? *shape : none;
	cl.parse_entities++;
	frame->num_entities++;
	return state;
}

// whether the entity's new state cannot be lerped to from the one it has: another model, a jump, a teleport
static qboolean CL_LerpBroken (const centity_t *ent, const entity_state_t *state)
{
	return state->modelindex != ent->current.modelindex
		|| (state->num_parts > 0 && CL_ModelPartsDiffer (state->model_parts, ent->current.model_parts))
		|| abs((int)(state->origin[0] - ent->current.origin[0])) > 512
		|| abs((int)(state->origin[1] - ent->current.origin[1])) > 512
		|| abs((int)(state->origin[2] - ent->current.origin[2])) > 512
		|| state->event == EV_PLAYER_TELEPORT
		|| state->event == EV_OTHER_TELEPORT;
}

/*
==================
CL_EntityLink

Makes an entity's state of the current frame its current state, and the direction, the part
layout number and the light number of extras (NULL: none) its current ones. continued: lerp
from the state it had, even across dropped frames
==================
*/
static void CL_EntityLink (int number, const entity_state_t *state, const entextras_t *extras, qboolean continued)
{
	static const entextras_t	none;
	centity_t	*ent;
	centdir_t	*dirs = &cl_entdirs[number];

	ent = &cl_entities[number];
	if (!extras)
		extras = &none;

	if (continued)
		ent->serverframe = cl.frame.serverframe - 1;
	if (CL_LerpBroken (ent, state))
		ent->serverframe = -99;

	if (ent->serverframe != cl.frame.serverframe - 1)
	{	// wasn't in last update, so initialize some things
		ent->trailcount = 1024;		// for diminishing rocket / grenade trails
		// duplicate the current state so lerping doesn't hurt anything
		ent->prev = *state;
		dirs->prev = extras->dir;
		CL_FrameReset (&ent->blend);
		if (state->event == EV_OTHER_TELEPORT)
		{
			VectorCopy (state->origin, ent->prev.origin);
			VectorCopy (state->origin, ent->lerp_origin);
		}
		else
		{
			VectorCopy (state->old_origin, ent->prev.origin);
			VectorCopy (state->old_origin, ent->lerp_origin);
		}
	}
	else
	{	// shuffle the last state to previous
		ent->prev = ent->current;
		dirs->prev = dirs->current;
		if (state->frame != ent->current.frame)
			CL_FrameChange (&ent->blend, ent->current.frame);
	}

	ent->serverframe = cl.frame.serverframe;
	ent->current = *state;
	dirs->current = extras->dir;
	cl_entlayouts[number] = (byte)extras->layout;
	cl_entlights[number] = (byte)extras->light;
}

/*
==================
CL_DeltaEntity

Parses deltas from the given base and adds the resulting entity
to the current frame
==================
*/
void CL_DeltaEntity (frame_t *frame, int newnum, entity_state_t *old, int bits)
{
	entity_state_t	*state;

	state = CL_FrameState (frame, NULL);
	CL_ParseDelta (old, state, newnum, bits);
	CL_LiftGrenadeFromSolid (old, state);

	// not delta'd from the baseline: lerp from the current state
	CL_EntityLink (newnum, state, NULL, old != &cl_entities[newnum].baseline);
}

/*
==================
CL_FrameEntity

Adds an entity's whole state to a frame
==================
*/
void CL_FrameEntity (frame_t *frame, const entity_state_t *s, const entextras_t *extras, qboolean continued)
{
	entity_state_t	*state;

	state = CL_FrameState (frame, extras ? &extras->shape : NULL);
	*state = *s;
	CL_EntityLink (s->number, state, extras, continued);
}

/*
==================
CL_ParsePacketEntities

An svc_packetentities has just been parsed, deal with the
rest of the data stream.
==================
*/
void CL_ParsePacketEntities (frame_t *oldframe, frame_t *newframe)
{
	int			newnum;
	int			bits;
	entity_state_t	*oldstate;
	int			oldindex, oldnum;

	newframe->parse_entities = cl.parse_entities;
	newframe->num_entities = 0;

	// delta from the entities present in oldframe
	oldindex = 0;
	if (!oldframe)
		oldnum = 99999;
	else
	{
		if (oldindex >= oldframe->num_entities)
			oldnum = 99999;
		else
		{
			oldstate = &cl_parse_entities[(oldframe->parse_entities+oldindex) & (MAX_PARSE_ENTITIES-1)];
			oldnum = oldstate->number;
		}
	}

	while (1)
	{
		newnum = CL_ParseEntityBits ((unsigned *)&bits);

		if (net_message.readcount > net_message.cursize)
			Com_Error (ERR_DROP,"CL_ParsePacketEntities: end of message");

		if (!newnum)
			break;

		while (oldnum < newnum)
		{	// one or more entities from the old packet are unchanged
			if (cl_shownet->value == 3)
				Com_Printf ("   unchanged: %i\n", oldnum);
			CL_DeltaEntity (newframe, oldnum, oldstate, 0);
			
			oldindex++;

			if (oldindex >= oldframe->num_entities)
				oldnum = 99999;
			else
			{
				oldstate = &cl_parse_entities[(oldframe->parse_entities+oldindex) & (MAX_PARSE_ENTITIES-1)];
				oldnum = oldstate->number;
			}
		}

		if (bits & U_REMOVE)
		{	// the entity present in oldframe is not in the current frame
			if (cl_shownet->value == 3)
				Com_Printf ("   remove: %i\n", newnum);
			if (oldnum != newnum)
				Com_Printf ("U_REMOVE: oldnum != newnum\n");
			CL_FlameFree (newnum);

			oldindex++;

			if (!oldframe || oldindex >= oldframe->num_entities)
				oldnum = 99999;
			else
			{
				oldstate = &cl_parse_entities[(oldframe->parse_entities+oldindex) & (MAX_PARSE_ENTITIES-1)];
				oldnum = oldstate->number;
			}
			continue;
		}

		if (oldnum == newnum)
		{	// delta from previous state
			if (cl_shownet->value == 3)
				Com_Printf ("   delta: %i\n", newnum);
			CL_DeltaEntity (newframe, newnum, oldstate, bits);

			oldindex++;

			if (oldindex >= oldframe->num_entities)
				oldnum = 99999;
			else
			{
				oldstate = &cl_parse_entities[(oldframe->parse_entities+oldindex) & (MAX_PARSE_ENTITIES-1)];
				oldnum = oldstate->number;
			}
			continue;
		}

		if (oldnum > newnum)
		{	// delta from baseline
			if (cl_shownet->value == 3)
				Com_Printf ("   baseline: %i\n", newnum);
			CL_DeltaEntity (newframe, newnum, &cl_entities[newnum].baseline, bits);
			continue;
		}

	}

	// any remaining entities in the old frame are copied over
	while (oldnum != 99999)
	{	// one or more entities from the old packet are unchanged
		if (cl_shownet->value == 3)
			Com_Printf ("   unchanged: %i\n", oldnum);
		CL_DeltaEntity (newframe, oldnum, oldstate, 0);
		
		oldindex++;

		if (oldindex >= oldframe->num_entities)
			oldnum = 99999;
		else
		{
			oldstate = &cl_parse_entities[(oldframe->parse_entities+oldindex) & (MAX_PARSE_ENTITIES-1)];
			oldnum = oldstate->number;
		}
	}
}



/*
===================
CL_ParsePlayerstate
===================
*/
void CL_ParsePlayerstate (frame_t *oldframe, frame_t *newframe)
{
	int			flags;
	player_state_t	*state;
	int			i;
	int			statbits;

	state = &newframe->playerstate;

	// clear to old value before delta parsing
	if (oldframe)
		*state = oldframe->playerstate;
	else
		memset (state, 0, sizeof(*state));

	flags = MSG_ReadShort (&net_message);

	//
	// parse the pmove_state_t
	//
	if (flags & PS_M_TYPE)
		state->pmove.pm_type = MSG_ReadByte (&net_message);

	if (flags & PS_M_ORIGIN)
	{
		state->pmove.origin[0] = MSG_ReadShort (&net_message);
		state->pmove.origin[1] = MSG_ReadShort (&net_message);
		state->pmove.origin[2] = MSG_ReadShort (&net_message);
	}

	if (flags & PS_M_VELOCITY)
	{
		state->pmove.velocity[0] = MSG_ReadShort (&net_message);
		state->pmove.velocity[1] = MSG_ReadShort (&net_message);
		state->pmove.velocity[2] = MSG_ReadShort (&net_message);
	}

	if (flags & PS_M_TIME)
		state->pmove.pm_time = MSG_ReadByte (&net_message);

	if (flags & PS_M_FLAGS)
		state->pmove.pm_flags = MSG_ReadByte (&net_message);

	if (flags & PS_M_GRAVITY)
		state->pmove.gravity = MSG_ReadShort (&net_message);

	if (flags & PS_M_DELTA_ANGLES)
	{
		state->pmove.delta_angles[0] = MSG_ReadShort (&net_message);
		state->pmove.delta_angles[1] = MSG_ReadShort (&net_message);
		state->pmove.delta_angles[2] = MSG_ReadShort (&net_message);
	}

	if (cl.attractloop)
		state->pmove.pm_flags |= PMF_NO_PREDICTION;		// demo playback

	//
	// parse the rest of the player_state_t
	//
	if (flags & PS_VIEWOFFSET)
	{
		state->viewoffset[0] = MSG_ReadChar (&net_message) * 0.25;
		state->viewoffset[1] = MSG_ReadChar (&net_message) * 0.25;
		state->viewoffset[2] = MSG_ReadAngle16 (&net_message);
	}

	if (flags & PS_VIEWANGLES)
	{
		state->viewangles[0] = MSG_ReadAngle16 (&net_message);
		state->viewangles[1] = MSG_ReadAngle16 (&net_message);
		state->viewangles[2] = MSG_ReadAngle16 (&net_message);
	}

	if (flags & PS_KICKANGLES)
	{
		state->kick_angles[0] = MSG_ReadChar (&net_message) * 0.25;
		state->kick_angles[1] = MSG_ReadChar (&net_message) * 0.25;
		state->kick_angles[2] = MSG_ReadChar (&net_message) * 0.25;
	}

	if (flags & PS_WEAPONINDEX)
	{
		int		partbits, subbits, objbits, j;

		state->gunindex = MSG_ReadByte (&net_message);

		// Kingpin: the weapon's model_part_t list follows
		partbits = MSG_ReadByte (&net_message);
		for (i=0 ; i<MAX_MODEL_PARTS ; i++)
		{
			if (!(partbits & (1<<i)))
				continue;
			subbits = MSG_ReadByte (&net_message);
			if (subbits & 1)
				state->model_parts[i].modelindex = MSG_ReadByte (&net_message);
			if (subbits & 2)
				state->model_parts[i].invisible_objects = MSG_ReadByte (&net_message);
			if (subbits & 4)
			{
				objbits = MSG_ReadByte (&net_message);
				for (j=0 ; j<MAX_MODELPART_OBJECTS ; j++)
					if (objbits & (1<<j))
						state->model_parts[i].skinnum[j] = MSG_ReadByte (&net_message);
			}
		}
	}

	if (flags & PS_WEAPONFRAME)
	{
		state->gunframe = MSG_ReadByte (&net_message);
		state->gunoffset[0] = MSG_ReadChar (&net_message)*0.25;
		state->gunoffset[1] = MSG_ReadChar (&net_message)*0.25;
		state->gunoffset[2] = MSG_ReadChar (&net_message)*0.25;
		state->gunangles[0] = MSG_ReadChar (&net_message)*0.25;
		state->gunangles[1] = MSG_ReadChar (&net_message)*0.25;
		state->gunangles[2] = MSG_ReadChar (&net_message)*0.25;
	}

	if (flags & PS_BLEND)
	{
		state->blend[0] = MSG_ReadByte (&net_message)/255.0;
		state->blend[1] = MSG_ReadByte (&net_message)/255.0;
		state->blend[2] = MSG_ReadByte (&net_message)/255.0;
		state->blend[3] = MSG_ReadByte (&net_message)/255.0;
	}

	if (flags & PS_FOV)
		state->fov = MSG_ReadByte (&net_message);

	if (flags & PS_RDFLAGS)
		state->rdflags = MSG_ReadByte (&net_message);

	// parse stats
	statbits = MSG_ReadLong (&net_message);
	for (i=0 ; i<MAX_STATS ; i++)
		if (statbits & (1u<<i) )
			state->stats[i] = MSG_ReadShort(&net_message);
}


/*
==================
CL_FireEntityEvents

==================
*/
void CL_FireEntityEvents (frame_t *frame)
{
	entity_state_t		*s1;
	int					pnum, num;

	for (pnum = 0 ; pnum<frame->num_entities ; pnum++)
	{
		num = (frame->parse_entities + pnum)&(MAX_PARSE_ENTITIES-1);
		s1 = &cl_parse_entities[num];
		if (s1->event)
			CL_EntityEvent (s1);

		// EF_TELEPORTER acts like an event, but is not cleared each frame
		if (s1->effects & EF_TELEPORTER)
			CL_TeleporterParticles (s1);
	}
}


/*
===============
CL_OldPlayerState

The player state the view is interpolated from: the previous frame's, or the current one when the previous frame was
dropped or the player was teleported. *teleported (if not NULL) tells the teleport (or camera switch) apart; *oldw (if not
NULL) gets the same frame's position and velocity
===============
*/
static player_state_t *CL_OldPlayerState (qboolean *teleported, const pmwide_t **oldw)
{
	const pmwide_t	*w = &cl.frame.pmw;
	frame_t		*oldframe;
	qboolean	jumped;

	oldframe = &cl.frames[(cl.frame.serverframe - 1) & UPDATE_MASK];
	if (oldframe->serverframe != cl.frame.serverframe-1 || !oldframe->valid)
		oldframe = &cl.frame;		// previous frame was dropped or invalid

	// see if the player entity was teleported this frame (in double, which holds the difference of any two positions)
	jumped = fabs ((double)oldframe->pmw.origin[0] - w->origin[0]) > 256*8
		|| fabs ((double)oldframe->pmw.origin[1] - w->origin[1]) > 256*8
		|| fabs ((double)oldframe->pmw.origin[2] - w->origin[2]) > 256*8
		|| cl.frame.playerstate.stats[STAT_SWITCH_CAMERA];
	if (jumped)
		oldframe = &cl.frame;		// don't interpolate
	if (teleported)
		*teleported = jumped;
	if (oldw)
		*oldw = &oldframe->pmw;

	return &oldframe->playerstate;
}

/*
===============
CL_GunFrameObserve

A valid frame: a change of the view weapon's frame starts a blend (CL_FrameBlend). None starts on a teleport, a new
weapon, at frame 0 or with RDF_NOLERP; across a dropped frame the blend under way runs on.
===============
*/
static void CL_GunFrameObserve (void)
{
	const player_state_t	*ps = &cl.frame.playerstate;
	const player_state_t	*ops;
	qboolean				teleported;

	ops = CL_OldPlayerState (&teleported, NULL);
	if (teleported || ps->gunframe == 0 || (ps->rdflags & RDF_NOLERP))
	{
		CL_FrameReset (&cl.gunblend);
		return;
	}
	if (ops == ps)
		return;		// a dropped frame
	if (ps->gunindex != ops->gunindex || ps->model_parts[0].modelindex != ops->model_parts[0].modelindex)
		CL_FrameReset (&cl.gunblend);
	else if (ps->gunframe != ops->gunframe)
		CL_FrameChange (&cl.gunblend, ops->gunframe);
}

/*
================
CL_ParseAreaBits

The frame's area bits, into the one buffer the newest frame's are kept in
================
*/
static void CL_ParseAreaBits (frame_t *frame)
{
	static byte	areabits[MAX_FRAME_AREABYTES];
	int			len;

	len = MSG_ReadByte (&net_message);
	if (len < 0 || len > (int)sizeof(areabits))
		Com_Error (ERR_DROP, "CL_ParseFrame: areabits length %i", len);
	memset (areabits, 0, sizeof(areabits));
	MSG_ReadData (&net_message, areabits, len);
	frame->areabits = areabits;
	frame->areabytes = len;
}

/*
================
CL_ParseFrame
================
*/
void CL_ParseFrame (void)
{
	int			cmd;
	frame_t		*old;

	memset (&cl.frame, 0, sizeof(cl.frame));

#if 0
	CL_ClearProjectiles(); // clear projectiles for new frame
#endif

	cl.frame.serverframe = MSG_ReadLong (&net_message);
	cl.frame.deltaframe = MSG_ReadLong (&net_message);
	if (cl.frame.serverframe < 0 || (cls.frame_msec > 0 && cl.frame.serverframe > INT_MAX / cls.frame_msec))
		Com_Error (ERR_DROP, "CL_ParseFrame: server frame %i", cl.frame.serverframe);
	Movelevel_ClientLocalRecords (cl.frame.movevalues, cl.frame.movestate);

	// BIG HACK to let old demos continue to work
	if (cls.serverProtocol != 26)
		cl.surpressCount = MSG_ReadByte (&net_message);

	if (cl_shownet->value == 3)
		Com_Printf ("   frame:%i  delta:%i\n", cl.frame.serverframe,
		cl.frame.deltaframe);

	// If the frame is delta compressed from data that we
	// no longer have available, we must suck up the rest of
	// the frame, but not use it, then ask for a non-compressed
	// message 
	if (cl.frame.deltaframe <= 0)
	{
		cl.frame.valid = true;		// uncompressed frame
		old = NULL;
		cls.demowaiting = false;	// we can start recording now
	}
	else
	{
		old = &cl.frames[cl.frame.deltaframe & UPDATE_MASK];
		if (!old->valid)
		{	// should never happen
			Com_Printf ("Delta from invalid frame (not supposed to happen!).\n");
		}
		if (old->serverframe != cl.frame.deltaframe)
		{	// The frame that the server did the delta from
			// is too old, so we can't reconstruct it properly.
			Com_Printf ("Delta frame too old.\n");
		}
		else if (cl.parse_entities - old->parse_entities > MAX_PARSE_ENTITIES-128)
		{
			Com_Printf ("Delta parse_entities too old.\n");
		}
		else
			cl.frame.valid = true;	// valid delta parse
	}

	CL_FrameClock ();

	CL_ParseAreaBits (&cl.frame);

	// read playerinfo
	cmd = MSG_ReadByte (&net_message);
	if (cmd != svc_playerinfo)
		Com_Error (ERR_DROP, "CL_ParseFrame: not playerinfo");
	SHOWNET(svc_strings[cmd]);
	CL_ParsePlayerstate (old, &cl.frame);
	PM_WidenState (&cl.frame.playerstate.pmove, &cl.frame.pmw);

	// read packet entities
	cmd = MSG_ReadByte (&net_message);
	if (cmd != svc_packetentities)
		Com_Error (ERR_DROP, "CL_ParseFrame: not packetentities");
	SHOWNET(svc_strings[cmd]);
	CL_ParsePacketEntities (old, &cl.frame);

#if 0
	if (cmd == svc_packetentities2)
		CL_ParseProjectiles();
#endif

	CL_FrameArrived ();
}

/*
================
CL_FrameClock

The current frame's server time from its number, and the client's clock kept
within one frame of it
================
*/
void CL_FrameClock (void)
{
	cl.frame.servertime = cl.frame.serverframe*cls.frame_msec;	// a kpded2 server counts this client's frames at its update rate

	// clamp time 
	if (cl_parsed_msec != cls.frame_msec)
	{	// the update rate changed (kpded2's "\x7Fp upd"): frame numbers count on another scale from here
		cl_parsed_msec = cls.frame_msec;
		cl.time = cl.frame.servertime - cls.frame_msec;
		cl_time_frac = 0;
		cl_clock_err = 0;
		cl_clock_new = 0;
	}
	else if (cl_clock_smooth && cls.state == ca_active)
	{	// cl_async: the clock is not set to the snapshot, the distance is measured and taken out slowly (cl_main.c). The
		// frame trace still says where the clock would have been clamped here
		cl_clock_err = (cl.time - (cl.frame.servertime - cls.frame_msec)) + cl_time_frac;
		cl_clock_new = 1;
		if (cl_clock_err > cls.frame_msec)
			cl_lag_clamp = 1;
		else if (cl_clock_err < 0)
			cl_lag_clamp = -1;
	}
	else if (cl.time > cl.frame.servertime)
	{
		cl.time = cl.frame.servertime;
		cl_time_frac = 0;
	}
	else if (cl.time < cl.frame.servertime - cls.frame_msec)
	{
		cl.time = cl.frame.servertime - cls.frame_msec;
		cl_time_frac = 0;
	}
}

/*
================
CL_FrameArrived

The current frame is read whole: it is saved for later deltas and, when
valid, ends the connection process, fires its events and checks the
prediction
================
*/
void CL_FrameArrived (void)
{
	// save the frame off in the backup array for later delta comparisons
	cl.frames[cl.frame.serverframe & UPDATE_MASK] = cl.frame;

	if (cl.frame.valid)
	{
		cls.frames_received++;

		// getting a valid frame message ends the connection process
		if (cls.state != ca_active)
		{
			cls.state = ca_active;
			cl.force_refdef = true;
			cl.pred.origin[0] = cl.frame.pmw.origin[0]*0.125;
			cl.pred.origin[1] = cl.frame.pmw.origin[1]*0.125;
			cl.pred.origin[2] = cl.frame.pmw.origin[2]*0.125;
			VectorCopy (cl.frame.playerstate.viewangles, cl.pred.angles);
			if (cls.disable_servercount != cl.servercount
				&& cl.refresh_prepped)
				SCR_EndLoadingPlaque ();	// get rid of loading plaque
		}
		cl.sound_prepped = true;	// can start mixing ambient sounds
	
		// fire entity events
		CL_FireEntityEvents (&cl.frame);
		CL_GunFrameObserve ();
		CL_AnimObserveFrame ();
		CL_CheckPredictionError ();
		CL_NetStats_ServerFrame (cl.frame.serverframe);	// net.window ack delay (cl_netstats.c)
	}
}

/*
==========================================================================

INTERPOLATE BETWEEN FRAMES TO GET RENDERING PARMS

==========================================================================
*/

/* The flamethrower (client side): one flamejunc_t list per entity (the heads are in a table indexed by entity number
   rather than in entity_state_t.flamejunc_head), grown at the muzzle while the shooter flag is set, advanced and clipped
   against the world each frame, then drawn as SFX sprites along the chain.  Arguments: entity_t *, entity_state_t *,
   muzzle origin. */

/*
===============
S_RegisterSexedModel

Quake II 3.19's, unused (as in Quake II). Kingpin's version has no "weapon.md2" fallbacks: Quake II's body with only its
fallback calls dropped. The linker drops it as uncalled.
===============
*/
struct model_s *S_RegisterSexedModel (entity_state_t *ent, char *base)
{
	int				n;
	char			*p;
	struct model_s	*mdl;
	char			model[MAX_QPATH];
	char			buffer[MAX_QPATH];

	// determine what model the client is using
	model[0] = 0;
	n = CS_PLAYERSKINS + ent->number - 1;
	if (cl.configstrings[n][0])
	{
		p = strchr(cl.configstrings[n], '\\');
		if (p)
		{
			p += 1;
			strcpy(model, p);
			p = strchr(model, '/');
			if (p)
				*p = 0;
		}
	}

	// if we can't figure it out, they're male
	if (!model[0])
		strcpy(model, "male");

	Com_sprintf (buffer, sizeof(buffer), "players/%s/%s", model, base+1);
	mdl = re.RegisterModel(buffer);

	return mdl;
}

#define FLAME_TRACE_MASK	(MASK_SOLID | MASK_WATER)	// the flame stops at solid, window and liquid; player clip and monsters do not stop it

/* The second flamethrower (flame_juncs2 table): the same chain of flame junctions as CL_FlameThrowerEffects below, but for the
   weapon itself: viewmodel == 0 is the third person model (muzzle from ent->origin, ent->angles), viewmodel != 0 the
   first person gun (muzzle from the refdef, local flame state in view_flame_last_time / view_flame_prev_last_time /
   view_flame_was_broken_flag, burn marks on the wall, a ring of fire sprites at the muzzle). Its traces leave the
   player out and stop at solid and liquid only (CL_TraceThroughAlpha). */

/* How far above its origin the third person flame's gun is: 15 units for a player who ducks, 25 otherwise. A ducked player's
   box is 24 units above its origin, which entity_state_t.solid holds as (24 + 32) / 8 from bit 10 up. */
static int CL_FlameGunHeight (int solid)
{
	if ((solid & ~0x3ff) == (((24 + 32) / 8) << 10))
		return 15;
	return 25;
}

/* A flame junction that hit a wall slides along it (bounce is the overbounce, less on a ceiling). The first hit slows it to
   half speed and caps its end size; in a liquid it ends half as big and nearly stops. */
static void CL_FlameJuncHitWall (flamejunc_t *junc, trace_t *trace, float bounce)
{
	float	backoff, change;
	int		i;

	if (trace->plane.normal[2] < -0.25)
		bounce = 1.0 - (trace->plane.normal[2] + 0.25);
	backoff = DotProduct (junc->vel, trace->plane.normal) * bounce;
	for (i=0 ; i<3 ; i++)
	{
		change = trace->plane.normal[i] * backoff;
		junc->vel[i] = junc->vel[i] - change;
		if (junc->vel[i] > -0.1 && junc->vel[i] < 0.1)
			junc->vel[i] = 0;
	}
	VectorCopy (trace->endpos, junc->org);
	VectorMA (junc->org, 4, trace->plane.normal, junc->org);
	VectorNormalize2 (junc->vel, junc->unitvel);

	if (!junc->hit_wall)
	{
		if (junc->width < junc->end_width)
			junc->end_width = junc->end_width * 0.75;
		else
			junc->end_width = junc->width;
		if (junc->height < junc->end_height)
			junc->end_height = junc->end_height * 0.75;
		else
			junc->end_height = junc->height;
		if (trace->contents & (CONTENTS_LAVA|CONTENTS_SLIME|CONTENTS_WATER))
		{
			junc->end_width = junc->end_width * 0.5;
			junc->end_height = junc->end_height * 0.5;
			VectorScale (junc->vel, 0.05, junc->vel);
		}
		else
			VectorScale (junc->vel, 0.5, junc->vel);
	}
	junc->hit_wall = 1;
}

void CL_FlameThrowerEffects2 (entity_t *ent, entity_state_t *s1, int viewmodel)
{
	flamejunc_t	**head;
	flamejunc_t	*junc, *next;
	trace_t		tr;
	vec3_t		forward, right, vup;
	vec3_t		org, angles, start, end, dir, vec, tmp;
	int			*last_time, *prev_last_time;
	byte		*broken_flag;
	float		scale, fscale, h, dt, f, dot, dist, size, t, a, half;
	double		gw;
	float		frac, gun_height;
	double		range;
	int			i, first_person;

	head = &flame_juncs2[s1->number];

	// a chain not advanced for more than half a second is a stale one (its entity was out of the frame)
	if ((unsigned)(cl.time - flame_call_time[s1->number]) > FLAME_STALE_MSEC && *head)
		CL_FlameChainFree (head);
	CL_FlameStampCall (s1);

	// the view is the player's own eyes, not the chase camera
	first_person = viewmodel && !(cl.frame.playerstate.pmove.pm_flags & PMF_CHASECAM);

	if (viewmodel)
	{
		AngleVectors (cl.refdef.viewangles, forward, right, vup);
		if ((int)hand->value == 1)
			VectorInverse (right);
	}
	else
		AngleVectors (ent->angles, forward, right, vup);

	if (viewmodel)
	{
		VectorCopy (cl.refdef.vieworg, org);
		org[2] -= 32;
		VectorCopy (cl.refdef.viewangles, angles);
		last_time = &view_flame_last_time;
		prev_last_time = &view_flame_prev_last_time;
		broken_flag = &view_flame_was_broken_flag;
	}
	else
	{
		VectorCopy (ent->origin, org);
		VectorCopy (ent->angles, angles);
		last_time = &s1->last_time;
		prev_last_time = &s1->prev_last_time;
		broken_flag = &s1->broken_flag;
	}

	VectorMA (org, 24, forward, org);
	VectorMA (org, 7, right, org);
	org[2] += 30.5;
	if (viewmodel)
		VectorMA (org, -5.5, vup, org);
	else
	{	// the third person gun rides lower when the player ducks, moving between the two frames' heights
		gun_height = CL_FlameGunHeight (cl_entities[s1->number].prev.solid);
		gun_height += (CL_FlameGunHeight (s1->solid) - gun_height) * cl.lerpfrac;
		org[2] -= 32.5;
		VectorMA (org, gun_height, vup, org);
	}
	VectorCopy (org, start);
	VectorMA (start, 8, vup, start);
	VectorMA (start, 500, forward, end);

	// the muzzle trace starts at the eye (first person) or over the player's origin, 7 units to the right, and leaves
	// the player out
	if (viewmodel)
	{
		VectorCopy (cl.refdef.vieworg, start);
		start[2] -= 2;
		end[2] -= 2;
	}
	else
	{
		start[0] = ent->origin[0];
		start[1] = ent->origin[1];
	}
	VectorMA (start, 7, right, start);
	tr = CL_TraceThroughAlpha (start, flame2_muzzle_mins, flame2_muzzle_maxs, end, FLAME_TRACE_MASK, s1->number);

	// the reach (range below: the ring of fire, and a muzzle at a liquid's surface) is full in the player's own view, a
	// little shorter in the other views
	if (first_person)
		tr.fraction = 1;
	else if (tr.fraction > 0.025f)
		tr.fraction -= 0.025f;
	else
		tr.fraction = 0;

	if (viewmodel)
	{
		VectorMA (org, -8, forward, org);
		if (tr.fraction > 0.2)
		{
			tr.fraction += 0.12;
			if (tr.fraction > 1.0)
				tr.fraction = 1;
		}
	}
	frac = tr.fraction;
	tr.fraction = 1;

	if (*last_time != cl.time)
	{
		*prev_last_time = *last_time;
		*last_time = cl.time;
		if (*last_time - *prev_last_time > 200)
			*prev_last_time = *last_time - 100;
	}

	range = frac * 720.0;
	if (range > 48.0 || !(tr.contents & (CONTENTS_LAVA|CONTENTS_SLIME|CONTENTS_WATER)))
	{
		if (s1->renderfx2 & RF2_FLAMETHROWER)
		{
			vec3_t	ang, ang2;
			float	w;

			if (*broken_flag)
			{
				CL_FlameChainFree (head);
				*broken_flag = 0;
			}

			fscale = tr.fraction;
			next = *head;
			*head = malloc (sizeof(flamejunc_t));
			(*head)->next = next;

			VectorMA (org, 0, forward, tmp);
			VectorMA (tmp, 0, vup, tmp);
			VectorCopy (tmp, (*head)->org);
			VectorScale (forward, 900, (*head)->vel);
			VectorCopy (forward, (*head)->unitvel);

			scale = 1.3 - (Q_rand() * (1.0 / Q_RAND_MAX)) * 0.6;
			gw = (fscale + 1.0) * 0.5;
			w = gw * 8.0;
			(*head)->start_width = w;
			(*head)->start_width = (*head)->start_width * (scale + 1.0) * 0.5;
			(*head)->end_width = (fscale * 0.7 + 0.3) * 300;
			(*head)->end_width = scale * (*head)->end_width;
			(*head)->start_height = w;
			(*head)->start_height = (*head)->start_height * (scale + 1.0) * 0.5;
			(*head)->end_height = (fscale * 0.7 + 0.3) * 223;
			(*head)->end_height = scale * (*head)->end_height;
			(*head)->lifetime = gw * 0.8;
			(*head)->hit_wall = 0;
			(*head)->fadein_time = 0.11666667f;
			(*head)->start_alpha = 1.5f;
			(*head)->end_alpha = 0;
			(*head)->aged = 0;
			(*head)->alpha = 0;
			(*head)->width = (*head)->start_width;
			(*head)->height = (*head)->start_height;

			// a ring of fire sprites around the muzzle
			if ((*head)->next && (*head)->next->next && range > 96.0)
			{
				int	flags;

				flags = 0;
				if (first_person)
					flags = SFX_FLAG_DEPTHHACK;
				VectorCopy (angles, ang);
				ang[2] += 23 - Q_rand() % 6;
				fscale = fscale * 0.7 + 0.3;
				VectorMA (org, (*head)->fadein_time * 900 * 0.4, forward, tmp);
				tmp[2] -= -0.5;
				VectorMA (tmp, -0.5 - fscale * 3.0, vup, tmp);
				VectorMA (tmp, -1, right, tmp);
				w = (*head)->fadein_time * 900 * 0.75;
				h = (fscale * 14 + 4) * 1.25;
				for (i=0 ; i<8 ; i++)
				{
					a = -90 + i * 22.5f;
					VectorCopy (ang, ang2);
					ang2[2] += a;
					re.SFXSpritesNew (122, flags | SFX_FLAG_ADDITIVE_BLEND | SFX_FLAG_VEL_IS_ANGLES | SFX_FLAG_NO_FLIP | SFX_FLAG_SURFACE_EFFECT, tmp, ang2, 0, 0.01f, 0.25f, 0.25f, 0, w, w, h, h);
				}
			}
		}
		else
		{
			if (*head)
				*broken_flag = 1;
		}
	}
	else
		*broken_flag = 1;

	// advance every junction
	junc = *head;
	if (junc)
	{
		trace_t	trace;
		vec3_t	oldorg;
		for (next = junc->next ; junc ; junc = next, next = junc->next)
		{
			dt = (*last_time - *prev_last_time) * 0.001;
			VectorCopy (junc->org, oldorg);

			if (junc->aged < junc->fadein_time)
			{
				junc->aged = junc->fadein_time;
				if (!viewmodel)
					VectorMA (junc->org, junc->fadein_time * 0.5, junc->vel, junc->org);
				else
					VectorMA (junc->org, junc->fadein_time, junc->vel, junc->org);

				// the first stretch is traced from the eye (first person) or from over the player's origin, 7 units to the right
				if (viewmodel)
				{	// to a point on the way to where the muzzle trace ended, at most 70 units on and short of it, 8 units down
					VectorCopy (cl.refdef.vieworg, oldorg);
					VectorMA (oldorg, 7, right, oldorg);
					VectorSubtract (tr.endpos, oldorg, dir);
					dist = VectorNormalize (dir) - 1;
					if (dist > 70)
						dist = 70;
					VectorMA (oldorg, dist, dir, oldorg);
					VectorCopy (oldorg, tmp);
					tmp[2] -= 8;
				}
				else
				{	// to the junction, 2 units higher
					oldorg[0] = ent->origin[0];
					oldorg[1] = ent->origin[1];
					VectorMA (oldorg, 7, right, oldorg);
					junc->org[2] += 2;
					VectorCopy (junc->org, tmp);
				}
				trace = CL_TraceThroughAlpha (oldorg, flame2_junc_mins, flame2_junc_maxs, tmp, FLAME_TRACE_MASK, s1->number);
				VectorCopy (trace.endpos, junc->org);
				junc->alpha = 0;
			}
			else if (junc->alpha)
			{
				VectorMA (junc->org, dt, junc->vel, junc->org);
				junc->aged += dt;
				trace = CL_TraceThroughAlpha (oldorg, flame2_junc_mins, flame2_junc_maxs, junc->org, FLAME_TRACE_MASK, s1->number);

				if (trace.fraction < 1)
					CL_FlameJuncHitWall (junc, &trace, 1.2f);
			}
			// leave a burn mark where the first person flame hits the wall (only while the player's flame is on, or when
			// the clock has gone back)
			if (viewmodel && (((s1->renderfx2 & RF2_FLAMETHROWER) && last_burnmark_time < cl.time - 100) || last_burnmark_time > cl.time))
			{
				vec3_t	lp;

				VectorMA (tr.endpos, 8, tr.plane.normal, lp);
				if (strstr (tr.surface->name, "wood"))
					V_AddLightPaint (lp, 48, -0.2f, 1, 1, 1);
				else
					V_AddLightPaint (lp, 48, -0.05f, 1, 1, 1);
				last_burnmark_time = cl.time;
			}

			if (junc->aged < junc->lifetime)
				junc->alpha = (junc->end_alpha - junc->start_alpha) * (junc->aged / junc->lifetime) + junc->start_alpha;
			else
				junc->alpha = 0;

			if (junc->aged < junc->lifetime * 0.15)
			{
				junc->width = junc->start_width;
				junc->height = junc->start_height;
			}
			else if (junc->aged > junc->lifetime - junc->lifetime * 0.3)
			{
				half = junc->lifetime * 0.5f;
				// (aged - half) is multiplied as a double
				junc->height = junc->height - (junc->end_height - junc->start_height) * (double)(junc->aged - half) * (dt * 0.7) / half;
				junc->width = junc->width - (junc->end_width - junc->start_width) * (double)(junc->aged - half) * (dt * 0.7) / half;
				if (junc->width < 1.0)
					junc->width = 1;
			}
			else
			{
				f = (junc->aged - junc->lifetime * 0.15) / (junc->lifetime - junc->lifetime * 0.3);
				junc->width = (junc->end_width - junc->start_width) * f + junc->start_width;
				junc->height = (junc->end_height - junc->start_height) * f + junc->start_height;
			}

			if (next)
			{
				if (junc->aged < junc->lifetime || next->aged < next->lifetime)
					continue;

				// everything behind the first of two dead junctions is released
				CL_FlameChainFree (&junc->next);
				break;
			}
			else
			{
				// the last junction has burnt out: drop the whole (single) chain
				if (junc == *head && junc->aged >= junc->lifetime)
				{
					free (junc);
					*head = NULL;
					return;
				}
				break;
			}
		}
	}

	// draw the chain
	junc = *head;
	if (junc)
	{
		for (next = junc->next ; next ; next = next->next)
		{
			float	w, h;
			if (next->alpha > 0 && next->next)
			{
				vec3_t	pos;

				VectorSubtract (next->org, junc->org, dir);
				dist = VectorNormalize (dir);
				if (dist > 128 || DotProduct (next->unitvel, junc->unitvel) <= 0.2)
					dist = 1;

				VectorSubtract (junc->org, cl.refdef.vieworg, vec);
				VectorNormalize (vec);
				VectorAdd (vec, forward, vec);
				VectorNormalize (vec);
				dot = DotProduct (dir, vec);
				if (dot < 0)
					dot = -dot;

				size = (dot * dot * dot * 0.7f + 0.3f) * ((next->width - junc->width) * (junc->aged / junc->lifetime) + junc->width) * 1.2;
				if (viewmodel)
				{
					if (junc->width < 64)
						size = ((junc->width * 0.015625f + 1.0) * 0.5) * size;
				}
				else
					size = size * 0.5;
				if (size / junc->width < 0.1)
					size = junc->width * 0.1;
				if (dist / size > 20.0)
					size = dist * 0.05;

				for (t = 0 ; t < dist ; t += size)
				{
					VectorMA (junc->org, t, dir, pos);
					pos[2] = (junc->aged * 64) / junc->lifetime + pos[2];
					if (!viewmodel)
						pos[2] = pos[2] - 8;
					w = (next->width - junc->width) * (t / dist) + junc->width;
					h = ((next->height - junc->height) * (t / dist) + junc->height) * 1.4;
					re.SFXSpritesNew (110, SFX_FLAG_NO_FLIP | SFX_FLAG_ALPHA_IS_FRAME, pos, vec3_origin, 0, 0.01f, junc->aged / junc->lifetime, junc->aged / junc->lifetime, 0, w, w, h, h);
				}
			}
			junc = next;
		}
	}
}

void CL_FlameThrowerEffects (entity_t *ent, entity_state_t *s1, vec3_t origin)
{
	flamejunc_t	**head;
	flamejunc_t	*junc, *next;
	trace_t		trace;
	cl_world_t	view;
	cl_clip_t	clip = {MASK_PLAYERSOLID|MASK_WATER, MASK_PLAYERSOLID, cl.playernum+1};
	vec3_t		forward, right, vup;
	vec3_t		start, start2, end, oldorg, dir, vec, trailpos, pos;
	float		scale, dt, f, dot, fx, len, dist, size, t, a, w, h, half;

	head = &flame_heads[s1->number];
	CL_FlameStampCall (s1);
	AngleVectors (ent->angles, forward, right, vup);

	VectorCopy (origin, start2);
	VectorCopy (start2, start);

	VectorMA (start, 30, forward, end);
	CL_WorldView (&view);
	trace = CL_WorldTrace (&view, start, flame_muzzle_mins, flame_muzzle_maxs, end, &clip);

	if (s1->last_time != cl.time)
	{
		s1->prev_last_time = s1->last_time;
		s1->last_time = cl.time;
		if (s1->last_time - s1->prev_last_time > 200)
			s1->prev_last_time = s1->last_time - 100;
	}

	if (trace.fraction * 30.0 > 48.0 || !(trace.contents & (CONTENTS_LAVA|CONTENTS_SLIME|CONTENTS_WATER)))
	{
		if (!(s1->renderfx2 & RF2_FLAMESHOOTER) || (s1->renderfx2 & RF2_PASSLIGHT))
		{
			if (*head)
				s1->broken_flag = 1;
		}
		else
		{
			vec3_t	tmp;

			if (s1->broken_flag)
			{
				CL_FlameChainFree (head);
				s1->broken_flag = 0;
			}

			next = *head;
			*head = malloc (sizeof(flamejunc_t));
			(*head)->next = next;

			VectorMA (start2, 0, forward, tmp);
			VectorCopy (tmp, (*head)->org);
			VectorScale (forward, 900, (*head)->vel);
			VectorCopy (forward, (*head)->unitvel);

			scale = 1.3 - (Q_rand() * (1.0 / Q_RAND_MAX)) * 0.6;
			(*head)->start_width = 32;
			(*head)->start_width = (*head)->start_width * (scale + 1.0) * 0.5;
			(*head)->end_width = 150;
			(*head)->end_width = scale * (*head)->end_width;
			(*head)->start_height = 32;
			(*head)->start_height = (*head)->start_height * (scale + 1.0) * 0.5;
			(*head)->end_height = 111.5;
			(*head)->end_height = scale * (*head)->end_height;
			(*head)->lifetime = 0.3f;
			(*head)->hit_wall = 0;
			(*head)->fadein_time = 0;
			(*head)->start_alpha = 1.5f;
			(*head)->end_alpha = 0;
			(*head)->aged = 0;
			(*head)->alpha = 0;
			(*head)->width = (*head)->start_width;
			(*head)->height = (*head)->start_height;
		}
	}
	else
		s1->broken_flag = 1;

	// advance every junction
	junc = *head;
	if (junc)
	{
		for (next = junc->next ; junc ; junc = next, next = junc->next)
		{
			dt = (s1->last_time - s1->prev_last_time) * 0.001;
			VectorCopy (junc->org, oldorg);

			if (junc->aged < junc->fadein_time)
			{
				junc->aged = junc->fadein_time;
				VectorMA (junc->org, junc->fadein_time, junc->vel, junc->org);
				trace = CM_BoxTrace (oldorg, junc->org, flame_junc_mins, flame_junc_maxs, 0, MASK_PLAYERSOLID|MASK_WATER);
				VectorCopy (trace.endpos, junc->org);
				junc->alpha = 0;
			}
			else if (junc->alpha)
			{
				VectorMA (junc->org, dt, junc->vel, junc->org);
				junc->aged += dt;
				trace = CM_BoxTrace (oldorg, junc->org, flame_junc_mins, flame_junc_maxs, 0, MASK_PLAYERSOLID|MASK_WATER);

				if (trace.fraction < 1)
				{
					if (trace.contents & CONTENTS_ALPHA)
					{
						// passed through an alpha surface: step through it in 4 unit pieces
						if (trace.startsolid)
							fx = VectorLength (junc->vel) * dt;
						else
							fx = VectorLength (junc->vel) * (1 - trace.fraction) * dt;
						VectorCopy (trace.endpos, trailpos);
						f = 4;
						VectorMA (trailpos, 4, junc->unitvel, trailpos);
						trace.startsolid = 1;
						while (f < fx)
						{
							if (!trace.startsolid || !(trace.contents & CONTENTS_ALPHA))
								break;
							trace = CM_BoxTrace (trailpos, junc->org, flame_junc_mins, flame_junc_maxs, 0, MASK_PLAYERSOLID);
							f += 4;
							VectorMA (trailpos, 4, junc->unitvel, trailpos);
						}
						if (!(f < fx) || trace.fraction == 1)
						{
							trace.fraction = 1;
							goto aged;
						}
					}

					CL_FlameJuncHitWall (junc, &trace, 1);
				}
			}
aged:
			if (junc->aged < junc->lifetime)
				junc->alpha = (junc->end_alpha - junc->start_alpha) * (junc->aged / junc->lifetime) + junc->start_alpha;
			else
				junc->alpha = 0;

			if (junc->aged < junc->lifetime * 0.15)
			{
				junc->width = junc->start_width;
				junc->height = junc->start_height;
			}
			else if (junc->aged > junc->lifetime - junc->lifetime * 0.3)
			{
				half = junc->lifetime * 0.5f;
				junc->height = junc->height - (junc->end_height - junc->start_height) * (junc->aged - half) * (dt * 0.7) / half;
				junc->width = junc->width - (junc->end_width - junc->start_width) * (junc->aged - half) * (dt * 0.7) / half;
				if (junc->width < 1.0)
					junc->width = 1;
			}
			else
			{
				f = (junc->aged - junc->lifetime * 0.15) / (junc->lifetime - junc->lifetime * 0.3);
				junc->width = (junc->end_width - junc->start_width) * f + junc->start_width;
				junc->height = (junc->end_height - junc->start_height) * f + junc->start_height;
			}

			if (next)
			{
				if (junc->aged < junc->lifetime || next->aged < next->lifetime)
					continue;

				// everything behind the first of two dead junctions is released
				CL_FlameChainFree (&junc->next);
				break;
			}
			else
			{
				// the last junction has burnt out: drop the whole (single) chain
				if (junc == *head && junc->aged >= junc->lifetime)
				{
					free (junc);
					*head = NULL;
					return;
				}
				break;
			}
		}
	}

	// draw the chain
	junc = *head;
	if (junc)
	{
		for (next = junc->next ; next ; next = next->next)
		{
			if (next->alpha > 0 && next->next)
			{
				VectorSubtract (next->org, junc->org, dir);
				dist = len = VectorNormalize (dir);
				if (len > 128)
					dist = 1;
				else if (DotProduct (next->unitvel, junc->unitvel) <= 0.2)
					dist = 1;

				VectorSubtract (junc->org, cl.refdef.vieworg, vec);
				VectorNormalize (vec);
				VectorAdd (vec, forward, vec);
				VectorNormalize (vec);
				dot = DotProduct (dir, vec);
				if (dot < 0)
					dot = -dot;

				size = (dot * dot * dot * 0.7f + 0.3f) * ((next->width - junc->width) * (junc->aged / junc->lifetime) + junc->width) * 1.2 * 0.5;
				if (size / junc->width < 0.1)
					size = junc->width * 0.1;
				if (dist / size > 20.0)
					size = dist * 0.05;

				for (t = 0 ; t < dist ; t += size)
				{
					VectorMA (junc->org, t, dir, pos);
					pos[2] = (junc->aged * 64) / junc->lifetime + pos[2];
					w = (next->width - junc->width) * (t / dist) + junc->width;
					h = ((next->height - junc->height) * (t / dist) + junc->height) * 1.4;
					a = junc->aged / junc->lifetime;
					re.SFXSpritesNew (110, SFX_FLAG_NO_FLIP | SFX_FLAG_ALPHA_IS_FRAME, pos, vec3_origin, 0, 0.01f, a, a, 0, w, w, h, h);
				}
			}
			junc = next;
		}
	}
}

void CL_SetEntityModel (entity_t *ent, int modelindex)
{
	char	*name;

	if (modelindex < 0 || modelindex >= cl.num_models)
	{
		ent->model = NULL;
		return;
	}
	name = CL_TableSlot (RT_MODELS, modelindex);
	if (!cl.model_draw[modelindex] && !cl.model_missing[modelindex] && name[0])
	{
		cl.model_draw[modelindex] = re.RegisterModel (name);
		cl.model_missing[modelindex] = (cl.model_draw[modelindex] == NULL);
		if (cl.model_draw[modelindex])
			CL_RegisterModelSkins (modelindex);
	}
	ent->model = cl.model_draw[modelindex];
}

// whether the client predicts the local player's movement with a module this frame (CL_ModulePredicts); CL_AddEntities
// sets it before the entities and the view are built
static qboolean	module_predicted;

// whether the client predicts the local player's movement type with a movement module (never in a demo or with
// PMF_NO_PREDICTION); the chase camera and the player's own model are then drawn from the prediction
static qboolean CL_ModulePredicts (void)
{
	const player_state_t	*ps = &cl.frame.playerstate;

	return !cl.attractloop && !(ps->pmove.pm_flags & PMF_NO_PREDICTION)
		&& Movelevel_ClientRuns (cl_predict->value != 0, ps->pmove.pm_type);
}

// the predicted origin, with the last prediction miss eased out within the snapshot interval
static void CL_PredictedOrigin (vec3_t origin)
{
	float	backlerp = 1.0 - cl.lerpfrac;
	int		i;

	for (i=0 ; i<3 ; i++)
		origin[i] = cl.pred.origin[i] - backlerp * cl.pred.error[i];
}

// puts the local player's model at the predicted origin, turned to the predicted view's yaw: how the chase camera
// shows it while a module predicts the movement
static void CL_PlacePredictedModel (entity_t *ent)
{
	CL_PredictedOrigin (ent->origin);
	VectorCopy (ent->origin, ent->oldorigin);
	ent->angles[YAW] = cl.pred.angles[YAW];
}

#define WOBBLE_TURN_RATE	35.0	/* degrees a second: a slower turn does not tilt a vehicle */

#define PART_SITE_OWN		0	// a model the client draws for the entity: its model, its parts, a player's own models
#define PART_SITE_SERVER	1	// a server model in a part of a custom player (model index 255)

// how the models of the entity being drawn are laid out (CL_PartDrawBegin)
static struct
{
	const partgroup_t	*groups;				// the entity's part layout: count groups, 0 none
	int					count;
	grouppose_t			poses[PL_MAX_GROUPS];	// each group's pose
	qboolean			custom;					// a custom player: its own models that no group holds are drawn at own
	grouppose_t			own;					// the client's own turn of a custom player's own models
	int					shell_part;				// the scene part of the last model CL_AddLaidOut submitted
	qboolean			empty;					// nothing is laid out: every model at the entity's pose
} cl_partdraw;

// the client's own turn of a custom player's own models: to its direction, by CL_DIR_PITCH_SHARE of its pitch
static const partgroup_t	cl_ownturn = {PL_PART_ALL, PL_TURN_DIRECTION, 1, CL_DIR_PITCH_SHARE, -180, 180, -90, 90,
	{0, 0, 0}, {0, 0, 0}, PL_FRAME_ENTITY, 0};

// the group of the entity's part layout that holds scene part part, -1 for none. A custom player's weapon is model
// part 3
static int CL_PartGroup (int part)
{
	unsigned	bit;
	int			i;

	if (part >= 0 && part < MAX_MODEL_PARTS)
		bit = 1u << part;
	else if (part == KP_SCENE_PART_WEAPON)
		bit = 1u << 3;
	else if (part == KP_SCENE_PART_WHOLE)
		bit = PL_PART_MODEL;
	else if (part == KP_SCENE_PART_ATTACHED)
		bit = PL_PART_ATTACHED;
	else
		return -1;
	for (i=0 ; i<cl_partdraw.count ; i++)
		if (cl_partdraw.groups[i].parts & bit)
			return i;
	return -1;
}

/*
===============
CL_PartPose

out is ent laid out as scene part part (CL_PartDrawBegin): moved and turned to its group's pose, with the group's frame
rule unless it is an attached model. A part no group holds keeps the entity's pose, or takes the client's own turn on a
custom player; a server model in a custom player's part (site PART_SITE_SERVER) is drawn at its first frame.
===============
*/
static void CL_PartPose (const entity_t *ent, int part, int site, entity_t *out)
{
	const grouppose_t	*pose = NULL;
	int					g;

	*out = *ent;
	if (part == KP_SCENE_PART_SHELL)
		part = cl_partdraw.shell_part;	// the shell is laid out as the model it covers
	g = CL_PartGroup (part);
	if (g >= 0)
	{
		pose = &cl_partdraw.poses[g];
		if (part != KP_SCENE_PART_ATTACHED && cl_partdraw.groups[g].frame_rule == PL_FRAME_FIXED)
		{
			out->frame = out->oldframe = (int)cl_partdraw.groups[g].frame;
			out->backlerp = 0;
			out->anim = 0;
		}
	}
	else if (site == PART_SITE_SERVER)
	{	// the entity's frame numbers are its player model's, which a server model need not have
		out->frame = out->oldframe = 0;
		out->backlerp = 0;
	}
	else if (cl_partdraw.custom)
		pose = &cl_partdraw.own;
	if (!pose)
		return;
	if (pose->shift[0] != 0 || pose->shift[1] != 0 || pose->shift[2] != 0)
	{
		VectorAdd (out->origin, pose->shift, out->origin);
		VectorAdd (out->oldorigin, pose->shift, out->oldorigin);
	}
	VectorCopy (pose->angles, out->angles);
}

// submits model ent of entity number as scene part part, laid out (CL_PartPose); the shell covers the last model so
// submitted
static void CL_AddLaidOut (entity_t *ent, int number, int part)
{
	entity_t	posed;

	if (part != KP_SCENE_PART_SHELL && part != KP_SCENE_PART_ATTACHED)
		cl_partdraw.shell_part = part;
	if (!cl_partdraw.empty)
	{
		CL_PartPose (ent, part, PART_SITE_OWN, &posed);
		ent = &posed;
	}
	V_AddEntity (ent, KP_SCENE_SERVER, number, part);
}

// a model of an animated entity: the entity's request (anim_handle), if the model's own table agrees
// (CL_AnimPartHandle), else the plain frames
static void CL_AddAnimEntity (entity_t *ent, int anim_handle, int number, int part)
{
	ent->anim = anim_handle ? (unsigned short)CL_AnimPartHandle (anim_handle, ent->model) : 0;
	CL_AddLaidOut (ent, number, part);
}

/*
===============
CL_AddPlayerModel

A custom player's own models (modelindex 255): the models and skins of its client's player model, with the hidden
objects of its model parts (none under cl_parental_lock), then its weapon when model part 3 holds 255. Returns the
parts drawn, a bit each; ent is left as the last of them left it.
===============
*/
static unsigned CL_AddPlayerModel (entity_t *ent, const entity_state_t *s1, int anim_handle)
{
	clientinfo_t	*ci = &cl.clientinfo[s1->skinnum & 0xff];
	unsigned		drawn = 0;
	int				i, j;

	j = 0;
	while (ci->model[j])
	{
		ent->skinnum = 0;
		ent->skin = ci->skin[j];
		ent->model = ci->model[j];
		if (((j <= 2) && !ent->skin) || !ent->model)
		{
			if (j >= 3)
				continue;
			ent->skin = cl.baseclientinfo.skin[j];
			ent->model = cl.baseclientinfo.model[j];
		}
		if (!cl_parental_lock->value)
			ent->invisible_objects = s1->model_parts[j].invisible_objects;
		else
			ent->invisible_objects = 0;
		CL_AddAnimEntity (ent, anim_handle, s1->number, j);
		drawn |= 1u << j;
		j++;
		if (j >= 3 && s1->model_parts[3].modelindex != 255 && s1->model_parts[0].invisible_objects)
			break;
	}
	ent->skin = NULL;
	ent->invisible_objects = 0;

	// the weapon is model part 3
	if (s1->model_parts[3].modelindex == 255)
	{
		i = s1->skinnum >> 8;
		if (!cl_vwep->value)
			i = 0;
		else if (i > 15) i = 0;
		ent->model = ci->weaponmodel[i];
		if (!ent->model)
		{
			if (i)
				ent->model = ci->weaponmodel[0];
			if (!ent->model)
				ent->model = cl.baseclientinfo.weaponmodel[0];
		}
		CL_AddAnimEntity (ent, anim_handle, s1->number, KP_SCENE_PART_WEAPON);
	}
	return drawn;
}

/*
===============
CL_AddMoneyBag

RAFAEL: the money bag some players carry on their back (RF2_MONEYBAG): ent laid out as an attached model (CL_PartPose),
at its first frame, pitched 30 degrees more and set back by an offset. The offset turns with the pose's angles when the
direction turned them, else with the entity's. ent is left with the entity's frame and skin number.
===============
*/
static void CL_AddMoneyBag (entity_t *ent, const entity_state_t *s1)
{
	entity_t	bag;
	const float	*offset_angles = s1->angles;
	vec3_t		turn, f, rt, u, v;
	int			g = CL_PartGroup (KP_SCENE_PART_ATTACHED);

	CL_PartPose (ent, KP_SCENE_PART_ATTACHED, PART_SITE_OWN, &bag);
	if (g >= 0 ? cl_partdraw.poses[g].turned : cl_partdraw.custom && cl_partdraw.own.turned)
		offset_angles = bag.angles;
	VectorCopy (offset_angles, turn);
	bag.model = cl_mod_money;
	bag.skinnum = 0;
	bag.frame = 0;
	bag.oldframe = 0;
	bag.anim = 0;
	AngleVectors (turn, f, rt, u);
	VectorScale (f, -18, v);
	VectorMA (v, 14, u, v);
	VectorMA (v, -4, rt, v);
	VectorAdd (bag.origin, v, bag.origin);
	VectorAdd (bag.oldorigin, v, bag.oldorigin);
	bag.angles[0] += 30;
	V_AddEntity (&bag, KP_SCENE_SERVER, s1->number, KP_SCENE_PART_ATTACHED);
	ent->frame = s1->frame;
	ent->skinnum = s1->skinnum;
	if (cl_partdraw.empty)
	{	// nothing is laid out: ent's origin and pitch take the bag's offset and its 30 degrees added and subtracted
		// again, as the original game draws the bag, so the models drawn after it are placed with the same rounding
		VectorSubtract (bag.origin, v, ent->origin);
		VectorSubtract (bag.oldorigin, v, ent->oldorigin);
		ent->angles[0] = bag.angles[0] - 30;
	}
}

/*
===============
CL_AddPlayerServerParts

On a KPNP connection, draws the parts of a custom player (modelindex 255) that hold a server model and that its own
models and weapon did not draw (drawn has a bit for each part they drew). Each is player laid out as that part
(CL_PartPose), with the part's skins and hidden objects and no animation request.
===============
*/
static void CL_AddPlayerServerParts (const entity_t *player, const entity_state_t *s1, unsigned drawn)
{
	entity_t	ent = *player, posed;
	int			j;

	if (!CL_KpnpActive ())
		return;		// over protocol 32 a custom player is drawn by its own models alone
	ent.skin = NULL;
	ent.skinnum = 0;
	ent.anim = 0;
	for (j=0 ; j<s1->num_parts && j<MAX_MODEL_PARTS ; j++)
	{
		const model_part_t	*part = &s1->model_parts[j];

		if ((drawn & (1u << j)) || part->modelindex <= 0 || part->modelindex == 255 || part->modelindex >= cl.num_models)
			continue;
		CL_SetEntityModel (&ent, part->modelindex);
		memcpy (ent.skinnum_parts, part->skinnum, sizeof(ent.skinnum_parts));
		ent.has_parts = 1;
		ent.invisible_objects = cl_parental_lock->value ? 0 : part->invisible_objects;
		CL_PartPose (&ent, j, PART_SITE_SERVER, &posed);
		V_AddEntity (&posed, KP_SCENE_SERVER, s1->number, j);
	}
}

// the view takes the predicted angles (CL_CalcViewValues): the player is alive or in a movement module's mode, and no
// demo plays
static qboolean CL_ViewAnglesPredicted (const player_state_t *ps)
{
	return (ps->pmove.pm_type < PM_DEAD || ps->pmove.pm_type >= PM_MODE_FIRST) && !cl.attractloop;
}

// the direction entity number is drawn with this frame, false for none: cl_entdirs lerped by cl_lerp_move. The client's
// own entity, while the view takes the predicted angles, follows the view instead (cl.pred.angles)
static qboolean CL_DrawnDirection (int number, float angles[2])
{
	const centdir_t	*d = &cl_entdirs[number];

	if (!d->current.set)
		return false;
	if (number == cl.playernum + 1 && CL_ViewAnglesPredicted (&cl.frame.playerstate))
	{
		angles[PITCH] = DirAngleReduced (cl.pred.angles[PITCH]);
		angles[YAW] = cl.pred.angles[YAW];
		return true;
	}
	return CL_DirLerp (&d->prev, &d->current, cl_lerp_move, angles);
}

/*
===============
CL_PartDrawBegin

Lays out the models of entity s1, drawn as ent (its final angles and scale), before any of them is submitted: the
pose of each group of its part layout (cl_entlayouts) and, for a custom player, the client's own turn of its own
models, both by the direction CL_DrawnDirection gives. Nothing for a beam.
===============
*/
static void CL_PartDrawBegin (const entity_state_t *s1, const entity_t *ent)
{
	float		dir[2];
	const float	*drawn;
	int			i;

	cl_partdraw.count = 0;
	cl_partdraw.custom = false;
	cl_partdraw.empty = true;
	cl_partdraw.shell_part = KP_SCENE_PART_WHOLE;
	if (s1->renderfx & RF_BEAM)
		return;
	cl_partdraw.groups = CL_PartLayout (cl_entlayouts[s1->number], &cl_partdraw.count);
	cl_partdraw.custom = s1->modelindex == 255;
	if (!cl_partdraw.count && !cl_partdraw.custom)
		return;
	drawn = CL_DrawnDirection (s1->number, dir) ? dir : NULL;
	for (i=0 ; i<cl_partdraw.count ; i++)
		CL_DirGroupPose (ent->angles, ent->scale, drawn, &cl_partdraw.groups[i], &cl_partdraw.poses[i]);
	if (cl_partdraw.custom)
		CL_DirGroupPose (ent->angles, 0, drawn, &cl_ownturn, &cl_partdraw.own);
	cl_partdraw.empty = !cl_partdraw.count && !(cl_partdraw.custom && cl_partdraw.own.turned);
}

// the flames of an entity other than the client's own (RF2_FLAMETHROWER, RF2_FLAMESHOOTER), from ent laid out as model
// part 3 (CL_PartPose). A flame shooter is then drawn, and shoots, pitched 10 degrees down: ent is pitched and laid out
// again after the thrower's flame, which is aimed without that pitch
static void CL_AddEntityFlames (entity_t *ent, entity_state_t *s1)
{
	entity_t	posed;
	vec3_t		start;
	qboolean	pitched = (s1->renderfx2 & RF2_FLAMESHOOTER) && !(s1->renderfx2 & RF2_PASSLIGHT);
	qboolean	thrower = (s1->renderfx2 & RF2_FLAMETHROWER) || flame_juncs2[s1->number];
	qboolean	shooter = pitched || flame_heads[s1->number];

	if (thrower)
	{
		CL_PartPose (ent, 3, PART_SITE_OWN, &posed);
		CL_FlameThrowerEffects2 (&posed, s1, 0);
	}
	if (pitched)
	{
		ent->angles[0] += 10;
		CL_PartDrawBegin (s1, ent);
	}
	if (shooter)
	{
		CL_PartPose (ent, 3, PART_SITE_OWN, &posed);
		if (!(s1->renderfx2 & RF2_FLAMESHOOTER_MOD))
		{
			VectorCopy (posed.origin, start);
			start[2] += 20;
			CL_FlameThrowerEffects (&posed, s1, start);
		}
		else
			CL_FlameThrowerEffects (&posed, s1, posed.origin);
	}
}

// where light part part (0 to 7 a model part, 8 the entity's own model, 9 the attached models) of the entity
// CL_PartDrawBegin began, drawn as ent, is placed: the origin and angles CL_PartPose lays that part out with
static void CL_PartFrame (const entity_t *ent, int part, vec3_t origin, vec3_t angles)
{
	static const int	scene_part[KL_MAX_PART + 1] =
		{0, 1, 2, 3, 4, 5, 6, 7, KP_SCENE_PART_WHOLE, KP_SCENE_PART_ATTACHED};
	entity_t			posed;

	CL_PartPose (ent, scene_part[part], PART_SITE_OWN, &posed);
	VectorCopy (posed.origin, origin);
	VectorCopy (posed.angles, angles);
}

// the frame the lights of entity s1, drawn as ent (CL_PartDrawBegin has begun it), hang from. view: the view's origin
// and angles when it is from the entity's eye, else NULL. dir holds the direction frame->direction points at
static void CL_EntityLightFrame (const entity_state_t *s1, const entity_t *ent, const float *view, float dir[2],
	cllightframe_t *frame)
{
	int		part;

	memset (frame, 0, sizeof(*frame));
	VectorCopy (ent->origin, frame->origin);
	VectorCopy (ent->angles, frame->angles);
	frame->scale = ent->scale;
	frame->direction = CL_DrawnDirection (s1->number, dir) ? dir : NULL;
	for (part = 0; part <= (int)KL_MAX_PART; part++)
		CL_PartFrame (ent, part, frame->part_origin[part], frame->part_angles[part]);
	frame->view = view;
	frame->left_handed = (int)hand->value == 1;
}

// the lights entity s1 carries (cl_entlights), drawn as ent; view as CL_EntityLightFrame's
static void CL_EntityLightsAdd (const entity_state_t *s1, const entity_t *ent, const float *view)
{
	cllightframe_t	frame;
	float			dir[2];

	CL_EntityLightFrame (s1, ent, view, dir, &frame);
	CL_AddEntityLights (s1->number, cl_entlights[s1->number], &frame);
}

// begins drawing entity s1 as ent: lays out its models, adds the flames of an entity other than the client's own, and
// adds the lights it carries
static void CL_EntityDrawBegin (entity_state_t *s1, entity_t *ent)
{
	CL_PartDrawBegin (s1, ent);
	if (s1->number != cl.playernum+1)
		CL_AddEntityFlames (ent, s1);
	if (cl_entlights[s1->number])
		CL_EntityLightsAdd (s1, ent, NULL);
}

// the client's own entity in first person, whose lights wait for this scene's view (s1 NULL: none)
static struct
{
	const entity_state_t	*s1;
	entity_t				ent;
} cl_ownlights;

// the client's own entity s1, drawn as ent and not shown in first person: kept when it carries lights, which
// CL_AddViewLights adds once the view is known
static void CL_OwnLightsKeep (const entity_state_t *s1, const entity_t *ent)
{
	if (!cl_entlights[s1->number])
		return;
	cl_ownlights.s1 = s1;
	cl_ownlights.ent = *ent;
}

// the lights that need this scene's view (CL_CalcViewValues has set it): those of the client's own entity kept by
// CL_OwnLightsKeep, then the map's, which the view's PVS culls
static void CL_AddViewLights (void)
{
	float	view[6], *angles = view + 3;

	if (cl_ownlights.s1)
	{
		VectorCopy (cl.refdef.vieworg, view);
		VectorCopy (cl.refdef.viewangles, angles);
		CL_PartDrawBegin (cl_ownlights.s1, &cl_ownlights.ent);
		CL_EntityLightsAdd (cl_ownlights.s1, &cl_ownlights.ent, view);
		cl_ownlights.s1 = NULL;
	}
	CL_AddMapLights ();
}

/*
===============
CL_AddPacketEntities

Kingpin: custom player models are lists of MDX model parts, the weapon is a model part, flamethrowers add chains of
flame junctions, hovercar / bike wobble of the local player, parental lock and the alpha-in-effects trick.
===============
*/
void CL_AddPacketEntities (frame_t *frame)
{
	entity_t			ent;
	entity_state_t		*s1;
	float				autorotate;
	int					spin;
	int					i;
	int					pnum;
	centity_t			*cent;
	int					autoanim;
	unsigned int		effects, renderfx, renderfx2;
	int					j, pm_type, ramp;
	float				amp, sp, lim, acc, diff, nv, r, frac;
	vec3_t				vel;
	int pt1;
	int					anim_handle;

	// bonus items rotate at a fixed rate
	spin = cl.time/10;
	autorotate = anglemod(spin);

	// brush models can auto animate their frames
	autoanim = cl.time/500;

	memset (&ent, 0, sizeof(ent));

	AngleVectors (cl.refdef.viewangles, view_dir, NULL, NULL);

	view_flame_active = 0;		// set below when the local player's entity is in the frame, so view_flame_ent is not stale

	for (pnum = 0 ; pnum<frame->num_entities ; pnum++)
	{
		s1 = &cl_parse_entities[(frame->parse_entities+pnum)&(MAX_PARSE_ENTITIES-1)];

		cent = &cl_entities[s1->number];

		effects = s1->effects;
		renderfx = s1->renderfx;
		renderfx2 = s1->renderfx2;

		// entities that only parentally locked clients see
		if ((renderfx2 & RF2_ONLY_PARENTAL_LOCKED) && !(cl_parental_lock->value && !cl_parental_override->value))
			continue;

		// the game's own shell, while the view weapon's ejector says `hide model`
		if (ej_hide_active && CL_CasingHidden (s1->modelindex))
			continue;

		// alpha is carried in the effects word (RF2_PASSALPHA)
		if (renderfx2 & RF2_PASSALPHA)
		{
			if (effects)
			{
				pt1 = effects - 1;
				ent.alpha = 1.0 - (float)(pt1) * (1.0/254);
				s1->alpha = ent.alpha;
			}
			else
				ent.alpha = s1->alpha;
			effects = 0;
			s1->effects = 0;
		}
		else
			ent.alpha = 0;

		memset (ent.skinnum_parts, 0, 8);
		ent.has_parts = 0;

		// set frame
		if (effects & EF_ANIM01)
			ent.frame = autoanim & 1;
		else if (effects & EF_ANIM23)
			ent.frame = 2 + (autoanim & 1);
		else if (effects & EF_ANIM_ALL)
			ent.frame = autoanim;
		else if ((EF_ANIM_ALLFAST|EF_ANIM_ALLFAST_NEW) & effects)
			ent.frame = cl.time / 100;
		else
			ent.frame = s1->frame;

		// quad and pent can do different things on client
		if (effects & EF_PENT)
		{
			effects &= ~EF_PENT;
			effects |= EF_COLOR_SHELL;
			renderfx |= RF_SHELL_RED;
		}

		if (effects & EF_QUAD)
		{
			effects &= ~EF_QUAD;
			effects |= EF_COLOR_SHELL;
			renderfx |= RF_SHELL_BLUE;
		}
// pmm
//======
		ent.oldframe = CL_FrameBlend (&cent->blend, cent->prev.frame, &frac);
		ent.backlerp = 1.0 - frac;
		ent.scale = s1->scale;

		if (renderfx & (RF_FRAMELERP|RF_BEAM))
		{	// step origin discretely, because the frames
			// do the animation properly
			VectorCopy (cent->current.origin, ent.origin);
			VectorCopy (cent->current.old_origin, ent.oldorigin);
		}
		else
		{	// interpolate origin
			for (i=0 ; i<3 ; i++)
			{
				ent.origin[i] = ent.oldorigin[i] = cent->prev.origin[i] + cl_lerp_move * 
					(cent->current.origin[i] - cent->prev.origin[i]);
			}
		}

		ent.model_lighting = s1->model_lighting;

		// only used for black hole model right now, FIXME: do better
		if (renderfx == RF_TRANSLUCENT)
			ent.alpha = 0.70;

		// render effects (fullbright, translucent, etc)
		if ((effects & EF_COLOR_SHELL))
			ent.flags = 0;	// renderfx go on color shell entity
		else
			ent.flags = renderfx;
		ent.renderfx2 = renderfx2 & ~(RF2_TRAIL_BEAM | RF2_TRAIL_FLARE);	// the trail values are the client's own (CL_AddRails)

		// calculate angles
		if (effects & EF_ROTATE)
		{	// some bonus items auto-rotate
			ent.angles[0] = 0;
			ent.angles[1] = autorotate;
			ent.angles[2] = 0;
		}
		// RAFAEL
		else if (effects & EF_SPINNINGLIGHTS)
		{
			ent.angles[0] = 0;
			spin = cl.time/2;
			ent.angles[1] = anglemod(spin) + s1->angles[1];
			ent.angles[2] = 180;
			{
				vec3_t forward;
				vec3_t start;

				AngleVectors (ent.angles, forward, NULL, NULL);
				VectorMA (ent.origin, 64, forward, start);
				V_AddLight (start, 100, 1, 0, 0);
			}
		}
		else if (effects & EF_FLASHLIGHT)
		{
			V_AddLight (ent.origin, 300, 0.8, 0.6, 0.6);
			V_AddLight (ent.origin, 100, 1, 1, 1);
		}
		else
		{	// interpolate angles
			float	a1, a2;

			for (i=0 ; i<3 ; i++)
			{
				a1 = cent->current.angles[i];
				a2 = cent->prev.angles[i];
				ent.angles[i] = LerpAngle (a2, a1, cl_lerp_move);
			}
		}

		if (s1->number == cl.playernum+1)
		{
			if ((cl.frame.playerstate.pmove.pm_flags & PMF_CHASECAM) && module_predicted)
				CL_PlacePredictedModel (&ent);

			if (!(s1->renderfx2 & RF2_FLAMETHROWER) && !flame_juncs2[s1->number])
				view_flame_active = 0;
			else
			{
				static entity_t	player_ent;		// ent is this function's local: CL_CalcViewValues reads the pointer later

				view_flame_ent = s1;
				player_ent = ent;
				cl_player_entity_ptr = &player_ent;
				view_flame_active = 1;
			}
			view_lighting = s1->model_lighting;

			pm_type = cl.frame.playerstate.pmove.pm_type;
			if (pm_type == PM_HOVERCAR || pm_type == PM_HOVERCAR_GROUND || pm_type == PM_BIKE)
			{
				// the vehicle wobbles the player model. The view angles and the bike's lean come from the
				// player's own input (the bike turns with the move left / right keys); in a demo they come from
				// the recorded view angles as the view shows them, and the bike leans while they turn
				float		*va = cl.viewangles;
				vec3_t		demo_angles;
				int			lean_left = in_moveleft_down, lean_right = in_moveright_down;

				if (cl.attractloop)
				{
					player_state_t	*ops = CL_OldPlayerState (NULL, NULL);

					for (i=0 ; i<3 ; i++)
						demo_angles[i] = LerpAngle (ops->viewangles[i], cl.frame.playerstate.viewangles[i], cl_lerp_move);
					va = demo_angles;
					diff = AngleDiff (va[1], wobble_old_viewangles[1]);
					lean_left = diff > cls.frametime * WOBBLE_TURN_RATE;
					lean_right = diff < -cls.frametime * WOBBLE_TURN_RATE;
				}
				ent.angles[0] = va[0];
				if (pm_type == PM_HOVERCAR_GROUND)
					amp = 3.5;
				else if (pm_type == PM_BIKE)
				{
					vel[0] = cl.frame.pmw.velocity[0] * 0.125;
					vel[1] = cl.frame.pmw.velocity[1] * 0.125;
					vel[2] = cl.frame.pmw.velocity[2] * 0.125;
					r = VectorLength (vel) * (1.0/600.0);
					if (r > 1.0)
						r = 1.0f;
					amp = r * 56.0;
				}
				else
					amp = 7.0;

				if (wobble_kick_time > -999)
				{
					if (cl.frame.playerstate.pmove.pm_type == PM_BIKE)
					{
						if (!lean_left && !lean_right)
						{
							wobble_target[2] = 0;
							wobble_kick_time = 0;
						}
						else if (lean_left)
						{
							if (!lean_right)
							{
								wobble_kick_time = 0;
								wobble_target[2] = amp;
							}
							else
							{
								wobble_target[2] = 0;
								wobble_kick_time = 0;
							}
						}
						else
						{
							wobble_target[2] = -amp;
							wobble_kick_time = 0;
						}
					}
					else
					{
						// the turning rate: the turn since the last frame by the frame's time. A frame in which no
						// millisecond went by (over 1000 frames a second) has no rate; its turn is left for the next
						// one (wobble_old_viewangles below)
						diff = AngleDiff (va[1], wobble_old_viewangles[1]);
						if (cls.frametime > 0 && fabs (diff) > cls.frametime * WOBBLE_TURN_RATE)
						{
							if (diff > 0)
							{
								wobble_target[2] = -amp * (fabs (diff) / (cls.frametime * 90.0));
								wobble_kick_time = 0;
							}
							else
							{
								wobble_target[2] = fabs (diff) / (cls.frametime * 90.0) * amp;
								wobble_kick_time = 0;
							}
						}
						else if (wobble_kick_time < cl.time - 500)
						{
							if (cl.frame.playerstate.pmove.pm_type == PM_BIKE)
							{
								VectorClear (wobble_target);
							}
							else
							{
								for (i=0 ; i<3 ; i++)
								{
									j = Q_rand();
									wobble_target[i] = ((float)j * (1.0f / Q_RAND_MAX) * 2.0 - 1.0f) * 1.5;
								}
							}
							wobble_kick_time = cl.time;
						}
					}
				}
				else
					wobble_kick_time = cl.time;
				pm_type = cl.frame.playerstate.pmove.pm_type;
				ramp = wobble_kick_time;
				for (i=0 ; i<3 ; i++)
				{
					nv = wobble_target[i] + cl.pred.vehicle_vec[i];
					wobble_target[i] = nv;
					diff = nv - wobble_angles[i];
					if (pm_type == PM_BIKE)
					{
						sp = fabs (diff) * 0.5 + 1.0;
						sp = sp + sp;
						if (sp > 60.0f)
							sp = 60.0f;
						if (i == 0)
							sp = sp + sp;
					}
					else if (ramp == 0 && i == 2)
						sp = amp;
					else
					{
						sp = fabs (wobble_angles[i] - cl.pred.vehicle_vec[i]);
						if (amp * 0.25 < sp)
							sp = (sp / amp) * 5.0;
						else if (sp < 3.0 && fabs (wobble_angles[i]) < 1.5)
							sp = 0.3f;
						else
							sp = 1.0f;
					}
					acc = (double)((nv < 0) + 1) * cls.frametime * sp * 7.5;

					if (diff > 0)
					{
						if (wobble_velocity[i] + wobble_velocity[i] < diff)
						{
							lim = (sp == 1.0f) ? 1.0 : (sp - 1.0) * 0.5 + 1.0;
							if ((wobble_velocity[i] = acc + wobble_velocity[i]) > lim * 10.0)
								wobble_velocity[i] = ((sp == 1.0f) ? 1.0 : (sp - 1.0) * 0.5 + 1.0) * 10.0;
							if (wobble_velocity[i] + wobble_velocity[i] < diff)
								wobble_velocity[i] = diff + diff;
						}
						else
							wobble_velocity[i] = diff + diff;
					}
					else if (diff < 0)
					{
						if (wobble_velocity[i] + wobble_velocity[i] > diff)
						{
							lim = (sp == 1.0f) ? 1.0 : (sp - 1.0) * 0.5 + 1.0;
							if ((wobble_velocity[i] = wobble_velocity[i] - acc) < lim * -10.0)
								wobble_velocity[i] = ((sp == 1.0f) ? 1.0 : (sp - 1.0) * 0.5 + 1.0) * -10.0;
							if (wobble_velocity[i] + wobble_velocity[i] > diff)
								wobble_velocity[i] = diff + diff;
						}
						else
							wobble_velocity[i] = diff + diff;
					}
					else
					{
						lim = wobble_velocity[i];
						wobble_velocity[i] = acc = wobble_velocity[i] - cls.frametime * wobble_velocity[i];
						if (lim / fabs (lim) != acc / fabs (acc))
							wobble_velocity[i] = 0;
					}

					if (pm_type == PM_BIKE && fabs (cls.frametime * wobble_velocity[i]) > fabs (diff))
						wobble_angles[i] = nv;
					else
						wobble_angles[i] = cls.frametime * wobble_velocity[i] + wobble_angles[i];
					ent.angles[i] = wobble_angles[i] + ent.angles[i];
					wobble_target[i] = nv - cl.pred.vehicle_vec[i];
				}
				if (cls.frametime > 0)
					VectorCopy (va, wobble_old_viewangles);
				VectorCopy (ent.angles, view_weapon_angles);
			}

			if (!(cl.frame.playerstate.pmove.pm_flags & PMF_CHASECAM))
			{
				ent.flags |= RF_VIEWERMODEL;	// only draw from mirrors
				// FIXME: still pass to refresh

				if (effects & EF_FLAG1)
					V_AddLight (ent.origin, 225, 1.0, 0.1, 0.1);
				else if (effects & EF_FLAG2)
					V_AddLight (ent.origin, 225, 0.1, 0.1, 1.0);
				CL_OwnLightsKeep (s1, &ent);
				continue;
			}
		}

		CL_EntityDrawBegin (s1, &ent);

		// the animation layer: this entity's request, if its first model declares a table; every model it submits below shares it
		ent.anim = 0;
		anim_handle = (!(renderfx & RF_BEAM) && re.SetEntityAnims) ? CL_AnimEntityHandle (s1) : 0;

		// create a new entity

		// tweak the color of beams
		if ( RF_BEAM & renderfx )
		{	// the four beam colors are encoded in 32 bits of skinnum (hack)
			ent.alpha = 0.30;
			ent.skinnum = (s1->skinnum >> ((Q_rand() % 4)*8)) & 0xff;
			ent.model = NULL;
		}
		else
		{
			// set skin
			if (s1->modelindex == 255)
			{	// use custom player skin
				unsigned	drawn = CL_AddPlayerModel (&ent, s1, anim_handle);

				if (s1->renderfx2 & RF2_MONEYBAG)
					CL_AddMoneyBag (&ent, s1);
				CL_AddPlayerServerParts (&ent, s1, drawn);
			}
			else
			{
				ent.skin = NULL;
				ent.skinnum = s1->skinnum;
				CL_SetEntityModel (&ent, s1->modelindex);
			}
		}

		if (s1->modelindex || s1->num_parts)
		{
			// RAFAEL
			if (effects & EF_BFG)
		{
			ent.flags |= RF_TRANSLUCENT;
			ent.alpha = 0.30;
		}

		// RAFAEL
		if (effects & EF_PLASMA)
		{
			ent.flags |= RF_TRANSLUCENT;
			ent.alpha = 0.60;
		}

		// add to refresh list
		if (s1->modelindex && s1->modelindex != 255)
//pmm

		// add to refresh list
		CL_AddAnimEntity (&ent, anim_handle, s1->number, KP_SCENE_PART_WHOLE);
			if (s1->num_parts && s1->modelindex != 255)
			{
				for (j=0 ; j<MAX_MODEL_PARTS ; j++)
				{
					if (s1->model_parts[j].modelindex)
					{
						ent.invisible_objects = s1->model_parts[j].invisible_objects;
						CL_SetEntityModel (&ent, s1->model_parts[j].modelindex);
						memcpy (ent.skinnum_parts, s1->model_parts[j].skinnum, 8);
						ent.has_parts = 1;
						CL_AddAnimEntity (&ent, anim_handle, s1->number, j);
					}
				}
			}

			// color shells generate a seperate entity for the main model
			if (effects & EF_COLOR_SHELL)
		{
			ent.flags = renderfx | RF_TRANSLUCENT;
			ent.alpha = 0.30;
			CL_AddLaidOut (&ent, s1->number, KP_SCENE_PART_SHELL);
		}

		ent.skin = NULL;		// never use a custom skin on others
		ent.skinnum = 0;
		ent.flags = 0;
		ent.alpha = 0;

			// duplicate for linked models
			if ( effects & EF_POWERSCREEN )
		{
			ent.model = cl_mod_powerscreen;
			ent.oldframe = 0;
			ent.frame = 0;
			ent.flags |= (RF_TRANSLUCENT | RF_SHELL_GREEN);
			ent.alpha = 0.30;
			ent.anim = 0;
			CL_AddLaidOut (&ent, s1->number, KP_SCENE_PART_ATTACHED);
		}

		// add automatic particle trails
		if ( (effects&~EF_ROTATE) )
		{
			if (effects & EF_ROCKET)
			{
				CL_RocketTrail (cent->lerp_origin, ent.origin, cent);
				}
			// PGM - Do not reorder EF_BLASTER and EF_HYPERBLASTER. 
			// EF_BLASTER | EF_TRACKER is a special case for EF_BLASTER2... Cheese!
			else if (effects & EF_BLASTER)
				{
					CL_BlasterTrail (cent->lerp_origin, ent.origin);
					V_AddLight (ent.origin, 200, 1, 1, 0);
				}
				else if (effects & EF_FLAMETHROWER)
				{
					CL_FlameThrowerTrail (cent, ent.origin);
//PGM
			}
			else if (effects & EF_HYPERBLASTER)
			{
					V_AddLight (ent.origin, 200, 1, 1, 0);
			}
			else if (effects & EF_GIB)
			{
				CL_DiminishingTrail (cent->lerp_origin, ent.origin, cent, effects);
			}
			else if (effects & EF_GRENADE)
			{
					CL_GrenadeTrailSprite (ent.origin);
					V_AddLight (ent.origin, 64, 0.9, 0.8, 0.8);
			}
			else if (effects & EF_FLIES)
			{
				CL_FlyEffect (cent, ent.origin);
			}
			else if (effects & EF_BFG)
			{
				if (effects & EF_ANIM_ALLFAST)
				{
					CL_BfgParticles (&ent);
					V_AddLight (ent.origin, 200, 0, 1, 0);
				}
				else if (s1->frame >= 0 && s1->frame < 6)
					V_AddLight (ent.origin, bfg_lightramp[s1->frame], 0, 1, 0);
			}
			// RAFAEL
			else if (effects & EF_TRAP)
			{
				ent.origin[2] += 32;
				CL_TrapParticles (&ent);
				i = (Q_rand()%100) + 100;
				V_AddLight (ent.origin, i, 1, 0.8, 0.1);
			}
			else if (effects & EF_FLAG1)
			{
				CL_FlagTrail (cent->lerp_origin, ent.origin, 242);
				V_AddLight (ent.origin, 225, 1, 0.1, 0.1);
			}
			else if (effects & EF_FLAG2)
			{
				CL_FlagTrail (cent->lerp_origin, ent.origin, 115);
				V_AddLight (ent.origin, 225, 0.1, 0.1, 1);
			}
//======
//ROGUE
			else if (effects & EF_IONRIPPER)
			{
				CL_IonripperTrail (cent->lerp_origin, ent.origin);
				V_AddLight (ent.origin, 100, 1, 0.5, 0.5);
			}
			// RAFAEL
			else if (effects & EF_BLUEHYPERBLASTER)
			{
				V_AddLight (ent.origin, 255, 0.5, 0.5, 0.5f);
			}
			// RAFAEL
			else if (effects & EF_PLASMA)
			{
				if (effects & EF_ANIM_ALLFAST)
				{
					CL_BlasterTrail (cent->lerp_origin, ent.origin);
				}
				V_AddLight (ent.origin, 130, 1, 0.5, 0.5);
			}
		}

		VectorCopy (ent.origin, cent->lerp_origin);
	}
}
}



/*
==============
CL_AddViewWeapon
==============
*/
void CL_AddViewWeapon (player_state_t *ps, player_state_t *ops, const pmwide_t *oldw)
{
	entity_t	gun;		// view model
	int			i, anim_handle;
	float		frac = cl.lerpfrac;

	// allow the gun to be completely removed
	if (!cl_gun->value)
		return;

	// don't draw gun if in wide angle view (the gun has its own projection, cl_gunanyfov)
	if (ps->fov > 90 && !cl_gunanyfov->value)
		return;

	memset (&gun, 0, sizeof(gun));

	if (gun_model)
		gun.model = gun_model;	// development tool
	else
		CL_SetEntityModel (&gun, ps->gunindex);
	if (!gun.model)
		return;

	gun.model_lighting = view_lighting;

	// set up gun position
	for (i=0 ; i<3 ; i++)
	{
		gun.origin[i] = cl.refdef.vieworg[i] + ops->gunoffset[i]
			+ cl_lerp_move * (ps->gunoffset[i] - ops->gunoffset[i]);
		gun.angles[i] = cl.refdef.viewangles[i] + LerpAngle (ops->gunangles[i],
			ps->gunangles[i], cl_lerp_move);
	}

	if (gun_frame)
	{
		gun.frame = gun_frame;	// development tool
		gun.oldframe = gun_frame;	// development tool
	}
	else
	{
		gun.frame = ps->gunframe;
		// frame 0: just changed weapons, don't lerp from old
		gun.oldframe = CL_FrameBlend (&cl.gunblend, gun.frame == 0 ? 0 : ops->gunframe, &frac);
	}

	gun.flags = RF_MINLIGHT | RF_DEPTHHACK | RF_WEAPONMODEL;
	if (cl_gunalpha->value < 1)
	{
		gun.flags |= RF_TRANSLUCENT;
		gun.alpha = cl_gunalpha->value;
	}
	gun.renderfx2 |= RF2_DIR_LIGHTS;
	if (ps->rdflags & RDF_NOLERP)
		gun.renderfx2 |= RF2_8;
	gun.backlerp = 1.0 - frac;
	VectorCopy (gun.origin, gun.oldorigin);	// don't lerp at all

	anim_handle = gun_frame ? 0 : CL_AnimViewWeaponHandle ();

	CL_CasingsGun (gun.origin, gun.angles, anim_handle, &cl.frame.pmw, oldw);

	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
	{
		if (ps->model_parts[i].modelindex)
		{
			gun.invisible_objects = ps->model_parts[i].invisible_objects;
			CL_SetEntityModel (&gun, ps->model_parts[i].modelindex);
			gun.anim = (unsigned short)CL_AnimPartHandle (anim_handle, gun.model);
			memcpy (gun.skinnum_parts, ps->model_parts[i].skinnum, MAX_MODELPART_OBJECTS);
			gun.has_parts = 1;
			if (cl_gunalpha->value > 0)		// 0 and below: the weapon is not drawn
				V_AddEntity (&gun, KP_SCENE_VIEWWEAPON, 0, i);
}
	}
}


/*
===============
CL_ViewEase

As the community patch, the view's kick angles and field of view do not follow the snapshots in straight lines:
when a snapshot brings a new value, the view eases from the old one to it in VIEW_EASE_MS, by the client's clock.
Render frames in the same server frame see the same curve, so a frame rate above the server's shows no steps. A
snapshot within VIEW_EASE_HOLD ms of the last change is not taken (servers that send faster than the easing runs),
unless retarget is above 0 and the value has grown past the target by that much (a new kick on top of one that is
still running). snap (the player was teleported or the camera switched) and the first value are taken at once
===============
*/
#define VIEW_EASE_MS	100		/* the easing of a change takes this long */
#define VIEW_EASE_HOLD	96		/* a snapshot this soon after a change is not taken as a new one */
#define VIEW_EASE_KICK	1.0f	/* degrees a kick angle must grow past its target to start again at once */

typedef struct
{
	int		time;		// cl.frame.servertime of the last change, 0 = none yet
	float	from, to;
} view_ease_t;

static view_ease_t	view_ease_kick[3];
static view_ease_t	view_ease_fov;

void CL_ViewEaseClear (void)
{
	memset (view_ease_kick, 0, sizeof(view_ease_kick));
	memset (&view_ease_fov, 0, sizeof(view_ease_fov));
}

static float CL_ViewEase (view_ease_t *e, float value, qboolean snap, float retarget)
{
	int		delta;
	float	age;

	delta = (e->time && !snap) ? cl.frame.servertime - e->time : -1;
	if (delta < 0)
	{
		e->from = e->to = value;
		e->time = cl.frame.servertime;
	}
	else if (delta > 0 && value != e->to)
	{
		qboolean	take = true;

		if (delta >= VIEW_EASE_HOLD)
			e->from = e->to;
		else if (retarget > 0 && fabs (value) >= fabs (e->to) + retarget)
			e->from += (e->to - e->from) * delta / VIEW_EASE_MS;		// from where the view is now
		else
			take = false;
		if (take)
		{
			e->to = value;
			e->time = cl.frame.servertime;
		}
	}

	age = cl.time - e->time + cls.frame_msec + cl_time_frac;
	if (age >= VIEW_EASE_MS)
		return e->to;
	if (age < 0)
		age = 0;
	return e->from + (e->to - e->from) * age / VIEW_EASE_MS;
}

/*
===============
CL_ViewDrag

As the community patch, while a demo plays the view can be turned by hand: pressing the left mouse button starts
it from the view that is on screen, and until the button is let go the view shows the angles the mouse turns
(cl.viewangles, pitch held to +-89) instead of the recorded ones, and the view weapon and the view's flame are not
drawn. Demos only, and only while the demo is stopped (cl_demoplay.c): Key_Event tells of the left button (K_MOUSE1) on every platform
===============
*/
static qboolean	view_drag;

void CL_ViewDrag (qboolean down)
{
	if (!down)
	{
		view_drag = false;
		return;
	}
	if (!cl.attractloop || cls.state != ca_active || CL_DemoSpeed () != 0)
		return;
	view_drag = true;
	cl.viewangles[PITCH] = cl.refdef.viewangles[PITCH];
	cl.viewangles[YAW] = cl.refdef.viewangles[YAW];
	cl.viewangles[ROLL] = 0;
}

qboolean CL_ViewDragging (void)
{
	return view_drag && cl.attractloop && CL_DemoSpeed () == 0;
}

// the view looks where the hand-turned angles say
static void CL_ViewDragAngles (void)
{
	cl.viewangles[PITCH] = PM_ClampPitch (cl.viewangles[PITCH]);
	VectorCopy (cl.viewangles, cl.refdef.viewangles);
}

/*
===============
CL_CalcViewValues

Sets cl.refdef view values
===============
*/
void CL_CalcViewValues (void)
{
	int			i;
	float		lerp;
	player_state_t	*ps, *ops;
	const pmwide_t	*oldw;
	qboolean	teleported;
	int			dt;
	vec3_t		fwd, up, angs, dir, diff, tmp, endpt, target;
	trace_t		trace;

	ps = &cl.frame.playerstate;
	ops = CL_OldPlayerState (&teleported, &oldw);

	lerp = cl_lerp_move;		// the view's movement between the snapshots (and a little past them, see CL_AddEntities)

	// calculate the origin. In the chase camera only a module's movement uses the predicted origin: the engine's own
	// movement keeps the interpolated one, as the original game does
	if (Movelevel_Client (cl_predict->value != 0) && !(ps->pmove.pm_flags & PMF_NO_PREDICTION)
		&& (!(ps->pmove.pm_flags & PMF_CHASECAM) || module_predicted))
	{	// use predicted values
		unsigned	delta;

		CL_PredictedOrigin (cl.refdef.vieworg);
		for (i=0 ; i<3 ; i++)
			cl.refdef.vieworg[i] += ops->viewoffset[i] + lerp * (ps->viewoffset[i] - ops->viewoffset[i]);

		// smooth out stair climbing
		delta = cls.realtime - cl.pred.step_time;
		if (delta < 100)
			cl.refdef.vieworg[2] -= cl.pred.step * (100 - delta) * 0.01;
	}
	else
	{	// just use interpolated values
		for (i=0 ; i<3 ; i++)
			cl.refdef.vieworg[i] = oldw->origin[i]*0.125 + ops->viewoffset[i]
				+ lerp * (cl.frame.pmw.origin[i]*0.125 + ps->viewoffset[i] - (oldw->origin[i]*0.125 + ops->viewoffset[i]));
	}

	// if not running a demo or on a locked frame, add the local angle movement
	if (CL_ViewAnglesPredicted (ps))
	{	// use predicted values
		for (i=0 ; i<3 ; i++)
			cl.refdef.viewangles[i] = cl.pred.angles[i];
	}
	else
	{	// just use interpolated values
		for (i=0 ; i<3 ; i++)
			cl.refdef.viewangles[i] = LerpAngle (ops->viewangles[i], ps->viewangles[i], lerp);
	}

	// cl_async: the kick angles ease from one snapshot's to the next (CL_ViewEase)
	if (!cl_clock_smooth)
		CL_ViewEaseClear ();
	for (i=0 ; i<3 ; i++)
	{
		if (cl_clock_smooth)
			cl.refdef.viewangles[i] += CL_ViewEase (&view_ease_kick[i], ps->kick_angles[i], teleported, VIEW_EASE_KICK);
		else
			cl.refdef.viewangles[i] += LerpAngle (ops->kick_angles[i], ps->kick_angles[i], lerp);
	}

	if (CL_ViewDragging ())
		CL_ViewDragAngles ();
	AngleVectors (cl.refdef.viewangles, cl.v_forward, cl.v_right, cl.v_up);

	// Kingpin: first person flamethrower effects for the local player (a dying player's flame goes on)
	if (view_flame_active && cl_player_entity_ptr)
	{
		if (CL_ViewDragging ())
		{	// the view is turned by hand: no new flame comes from it, and the chain is not marked broken for that, so
			// it carries on (is not started again) when the button is let go
			int		renderfx2 = view_flame_ent->renderfx2;

			view_flame_ent->renderfx2 &= ~RF2_FLAMETHROWER;
			CL_FlameThrowerEffects2 (cl_player_entity_ptr, view_flame_ent, 1);
			view_flame_ent->renderfx2 = renderfx2;
			view_flame_was_broken_flag = 0;
		}
		else
			CL_FlameThrowerEffects2 (cl_player_entity_ptr, view_flame_ent, 1);
	}

	if (ps->pmove.pm_flags & PMF_CHASECAM)
	{	// Kingpin: third person chase camera
		float	dist = cam_dist->value;

		if (ps->pmove.pm_type == PM_HOVERCAR_GROUND
			|| ps->pmove.pm_type == PM_BIKE)
		{
			VectorCopy (view_weapon_angles, angs);
			AngleVectors (angs, fwd, NULL, up);
		}
		else
		{
			VectorCopy (cl.v_forward, fwd);
			VectorCopy (cl.v_up, up);
		}

		if (cam_last_time == -1)
		{
			cam_last_time = cl.time;
			cam_offset[0] = -(fwd[0] * dist);
			cam_offset[1] = -(fwd[1] * dist);
			cam_offset[2] = -(fwd[2] * dist);
			VectorScale (fwd, -1, dir);
		}
		else
		{
			if (dist > 0)
				VectorScale (fwd, -dist, tmp);
			else
				VectorScale (fwd, dist, tmp);
			VectorSubtract (tmp, cam_offset, diff);
			if (cam_last_time > cl.time || (dt = cl.time - cam_last_time) > 1000)
			{
				cam_offset[0] = -(fwd[0] * dist);
				cam_offset[1] = -(fwd[1] * dist);
				cam_offset[2] = -(fwd[2] * dist);
				VectorScale (fwd, -1, dir);
			}
			else
			{
				VectorMA (cam_offset, (dt * 0.001) * cam_speed->value, diff, cam_offset);
				VectorNormalize2 (cam_offset, dir);
			}
		}

		if (ps->pmove.pm_type == PM_BIKE)
			cl.refdef.vieworg[2] += 8;

		VectorMA (cl.refdef.vieworg, dist, dir, endpt);
		endpt[2] += cam_zofs->value + -12.0;

		trace = CM_BoxTrace (cl.refdef.vieworg, endpt, cam_hull_mins, cam_hull_maxs, 0, MASK_PLAYERSOLID);

		VectorMA (cl.refdef.vieworg, 64, fwd, target);
		VectorMA (target, -12, up, target);
		VectorSubtract (target, trace.endpos, diff);
		VectorNormalize (diff);
		vectoangles (diff, cl.refdef.viewangles);
		if (cl.refdef.viewangles[PITCH] < -180)
			cl.refdef.viewangles[PITCH] += 360;
		if (CL_ViewDragging ())
			CL_ViewDragAngles ();
		AngleVectors (cl.refdef.viewangles, cl.v_forward, cl.v_right, cl.v_up);

		cam_last_dist = trace.fraction * dist;
		VectorCopy (trace.endpos, cl.refdef.vieworg);
		cam_last_time = cl.time;
	}
	else
	{
		if (ps->pmove.pm_type == PM_HOVERCAR_GROUND
			|| ps->pmove.pm_type == PM_BIKE)
		{	// vehicles tilt with the ground
			VectorCopy (view_weapon_angles, cl.refdef.viewangles);
			cl.refdef.viewangles[2] = -cl.refdef.viewangles[2];
			VectorAdd (ps->kick_angles, cl.refdef.viewangles, cl.refdef.viewangles);
			AngleVectors (cl.refdef.viewangles, cl.v_forward, cl.v_right, cl.v_up);
			cl.refdef.vieworg[2] -= ps->viewoffset[2];
			VectorMA (cl.refdef.vieworg, ps->viewoffset[2], cl.v_up, cl.refdef.vieworg);
		}
	}

	// interpolate field of view
	if (cl_clock_smooth)
		cl.refdef.fov_x = CL_ViewEase (&view_ease_fov, ps->fov, teleported, 0);
	else
		cl.refdef.fov_x = ops->fov + cl.lerpfrac * (ps->fov - ops->fov);
	cl.refdef.fov_x = V_DemoFov (cl.refdef.fov_x);	// cl_demofov (demo playback only)

	// don't interpolate blend color
	for (i=0 ; i<4 ; i++)
		cl.refdef.blend[i] = ps->blend[i];

	// add the weapon
	if (!(ps->pmove.pm_flags & PMF_CHASECAM) && !CL_ViewDragging ())
		CL_AddViewWeapon (ps, ops, oldw);
}

/*
===============
CL_AddEntities

Emits all entities, particles, and lights to the refresh
===============
*/
void CL_AddEntities (void)
{
	if (cls.state != ca_active)
		return;

	if (cl_clock_smooth)
	{
		// cl_async: the clock is not clamped to the last two snapshots (cl_main.c). Where it is outside them, by the
		// jitter of the snapshots' arrival, the movement is carried on in a straight line for up to CL_CLOCK_EXTRAP ms
		// (cl_lerp_move) instead of standing still; the blend between animation frames and whatever else must stay
		// between the two snapshots keeps cl.lerpfrac. The frame trace says where the clock would have been clamped
		int		fm = cls.frame_msec;
		float	extrap = CL_CLOCK_EXTRAP * fm / 100.0f;		// the same share of a longer or shorter interval
		float	ms = (cl.time - (cl.frame.servertime - fm)) + cl_time_frac;

		if (ms > fm)
		{
			if (cl_showclamp->value)
				Com_Printf ("past snapshot %.1f\n", ms - fm);
			cl_lag_clamp = 1;
		}
		else if (ms < 0)
		{
			if (cl_showclamp->value)
				Com_Printf ("before snapshot %.1f\n", -ms);
			cl_lag_clamp = -1;
		}
		if (ms > fm + extrap)
			ms = fm + extrap;
		else if (ms < -extrap)
			ms = -extrap;
		cl_lerp_move = ms * CL_FRAME_SCALE;
		cl.lerpfrac = cl_lerp_move > 1 ? 1 : cl_lerp_move < 0 ? 0 : cl_lerp_move;
	}
	else if (cl.time > cl.frame.servertime)
	{
		if (cl_showclamp->value)
			Com_Printf ("high clamp %i\n", cl.time - cl.frame.servertime);
		cl.time = cl.frame.servertime;
		cl.lerpfrac = 1.0;
		cl_time_frac = 0;
		cl_lag_clamp = 1;
	}
	else if (cl.time < cl.frame.servertime - cls.frame_msec)
	{
		if (cl_showclamp->value)
			Com_Printf ("low clamp %i\n", cl.frame.servertime-cls.frame_msec - cl.time);
		cl.time = cl.frame.servertime - cls.frame_msec;
		cl.lerpfrac = 0;
		cl_time_frac = 0;
		cl_lag_clamp = -1;
	}
	else if (cl_time_frac)
	{	// the exact time of the frame (cl_main.c)
		cl.lerpfrac = 1.0 - (cl.frame.servertime - cl.time - cl_time_frac) * CL_FRAME_SCALE;
		if (cl.lerpfrac > 1)
			cl.lerpfrac = 1;
		else if (cl.lerpfrac < 0)
			cl.lerpfrac = 0;
	}
	else
		cl.lerpfrac = 1.0 - (cl.frame.servertime - cl.time) * CL_FRAME_SCALE;

	if (cl_timedemo->value)
		cl.lerpfrac = 1.0;
	if (!cl_clock_smooth)
		cl_lerp_move = cl.lerpfrac;

//	CL_AddPacketEntities (&cl.frame);
//	CL_AddTEnts ();
//	CL_AddParticles ();
//	CL_AddDLights ();
//	CL_AddLightStyles ();

	module_predicted = CL_ModulePredicts ();
	V_SceneAssembling ();
	CL_AddPacketEntities (&cl.frame);
	CL_AddTEnts ();
	CL_AddParticles ();
	CL_AddParticles2 ();	/* second particle list */
	CL_AddDLights ();
	CL_AddLightStyles ();
	CL_CalcViewValues ();
	CL_AddViewLights ();
}



/*
===============
CL_GetEntitySoundOrigin

Called to get the sound spatialization origin
===============
*/
void CL_GetEntitySoundOrigin (int ent, vec3_t org)
{
	centity_t	*old;
	cmodel_t	*cmodel;
	int			i;

	if (ent < 0 || ent >= MAX_EDICTS)
		Com_Error (ERR_DROP, "CL_GetEntitySoundOrigin: bad ent");
	old = &cl_entities[ent];

	if (old->current.number == cl.playernum+1)
	{	// the listener's own sounds are heard at the listener
		VectorCopy (listener_origin, org);
		return;
	}

	VectorCopy (old->lerp_origin, org);

	if (old->current.solid == 31)
	{	// bmodel: the point of its box nearest the listener
		cmodel = (unsigned)old->current.modelindex < (unsigned)cl.num_models ? cl.model_clip[old->current.modelindex] : NULL;
		if (!cmodel)
			return;
		for (i=0 ; i<3 ; i++)
		{
			if (listener_origin[i] < org[i] + cmodel->mins[i])
				org[i] += cmodel->mins[i];
			else if (listener_origin[i] > org[i] + cmodel->maxs[i])
				org[i] += cmodel->maxs[i];
			else
				org[i] = listener_origin[i];
		}
	}
}
