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

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "server.h"
#include <limits.h>

/*
=============================================================================

Encode a client frame onto the network channel

=============================================================================
*/

#if 0

// because there can be a lot of projectiles, there is a special
// network protocol for them
#define	MAX_PROJECTILES		64
edict_t	*projectiles[MAX_PROJECTILES];
int		numprojs;
cvar_t  *sv_projectiles;

qboolean SV_AddProjectileUpdate (edict_t *ent)
{
	if (!sv_projectiles)
		sv_projectiles = Cvar_Get("sv_projectiles", "1", 0);

	if (!sv_projectiles->value)
		return false;

	if (!(ent->svflags & SVF_PROJECTILE))
		return false;
	if (numprojs == MAX_PROJECTILES)
		return true;

	projectiles[numprojs++] = ent;
	return true;
}

void SV_EmitProjectileUpdate (sizebuf_t *msg)
{
	byte	bits[16];	// [modelindex] [48 bits] xyz p y 12 12 12 8 8 [entitynum] [e2]
	int		n, i;
	edict_t	*ent;
	int		x, y, z, p, yaw;
	int len;

	if (!numprojs)
		return;

	MSG_WriteByte (msg, numprojs);

	for (n=0 ; n<numprojs ; n++)
	{
		ent = projectiles[n];
		x = (int)(ent->s.origin[0]+4096)>>1;
		y = (int)(ent->s.origin[1]+4096)>>1;
		z = (int)(ent->s.origin[2]+4096)>>1;
		p = AngleToInt(256*ent->s.angles[0]/360)&255;
		yaw = AngleToInt(256*ent->s.angles[1]/360)&255;

		len = 0;
		bits[len++] = x;
		bits[len++] = (x>>8) | (y<<4);
		bits[len++] = (y>>4);
		bits[len++] = z;
		bits[len++] = (z>>8);
		if (ent->s.effects & EF_BLASTER)
			bits[len-1] |= 64;

		if (ent->s.old_origin[0] != ent->s.origin[0] ||
			ent->s.old_origin[1] != ent->s.origin[1] ||
			ent->s.old_origin[2] != ent->s.origin[2]) {
			bits[len-1] |= 128;
			x = (int)(ent->s.old_origin[0]+4096)>>1;
			y = (int)(ent->s.old_origin[1]+4096)>>1;
			z = (int)(ent->s.old_origin[2]+4096)>>1;
			bits[len++] = x;
			bits[len++] = (x>>8) | (y<<4);
			bits[len++] = (y>>4);
			bits[len++] = z;
			bits[len++] = (z>>8);
		}

		bits[len++] = p;
		bits[len++] = yaw;
		bits[len++] = ent->s.modelindex;

		bits[len++] = (ent->s.number & 0x7f);
		if (ent->s.number > 255) {
			bits[len-1] |= 128;
			bits[len++] = (ent->s.number >> 7);
		}

		for (i=0 ; i<len ; i++)
			MSG_WriteByte (msg, bits[i]);
	}
}
#endif

/*
=============
SV_EmitPacketEntities

Writes a delta update of an entity_state_t list to the message.
=============
*/
// Kingpin passes client->client_version as a 4th argument (the caller, SV_WriteFrameToClient, supplies it).
void SV_EmitPacketEntities (client_frame_t *from, client_frame_t *to, sizebuf_t *msg, int version)
{
	entity_state_t	*oldent = NULL;		// set whenever oldnum is not 9999
	int		from_num_entities;
	int		newindex;
	int		newnum;
	int		bits;
	entity_state_t	*newent = NULL;		// set whenever newnum is not 9999
	int		oldnum;
	int		oldindex;
	MSG_WriteByte (msg, svc_packetentities);

	if (!from)
		from_num_entities = 0;
	else
		from_num_entities = from->num_entities;

	newindex = 0;
	oldindex = 0;
	while (newindex < to->num_entities || oldindex < from_num_entities)
	{
		if (newindex >= to->num_entities)
			newnum = 9999;
		else
		{
			newent = &svs.client_entities[(to->first_entity+newindex)%svs.num_client_entities];
			newnum = newent->number;
		}

		if (oldindex >= from_num_entities)
			oldnum = 9999;
		else
		{
			oldent = &svs.client_entities[(from->first_entity+oldindex)%svs.num_client_entities];
			oldnum = oldent->number;
		}

		if (newnum == oldnum)
		{
			// Kingpin: closeorigin is set unless net_origin_offset is off or this is a periodic full update (each entity
			// every 2 s, in a frame on a 100 ms boundary, which every client is sent)
			int		closeorigin;
			if (net_origin_offset->value != 0
				&& (sv.time % SV_BASE_MSEC != 0 || (sv.time / SV_BASE_MSEC + newnum) % 20 != 0))
				closeorigin = 1;
			else
				closeorigin = 0;	// delta update from old position
			// because the force parm is false, this will not result
			// in any bytes being emited if the entity has not changed at all
			// note that players are always 'newentities', this updates their oldorigin always
			// and prevents warping
			MSG_WriteDeltaEntity (oldent, newent, msg, false, false, closeorigin, version);
			oldindex++;
			newindex++;
			continue;
		}

		if (newnum < oldnum)
		{	// this is a new entity, send it from the baseline
			MSG_WriteDeltaEntity (&sv.baselines[newnum], newent, msg, true, true, 0, version);
			newindex++;
			continue;
		}

		if (newnum > oldnum)
		{	// the old entity isn't present in the new message
			bits = U_REMOVE;
			if (oldnum >= 256)
				bits |= U_NUMBER16 | U_MOREBITS1;

			MSG_WriteByte (msg,	bits&255 );
			if (bits & 0x0000ff00)
				MSG_WriteByte (msg,	(bits>>8)&255 );

			if (bits & U_NUMBER16)
				MSG_WriteShort (msg, oldnum);
			else
				MSG_WriteByte (msg, oldnum);

			oldindex++;
			continue;
		}
	}

	MSG_WriteShort (msg, 0);	// end of packetentities
}



/*
=============
SV_WritePlayerstateToClient

=============
*/
void SV_WritePlayerstateToClient (client_frame_t *from, client_frame_t *to, sizebuf_t *msg)
{
	int				skinmask1;
	int				j;
	int				i;
	int				partmask;
	int				b;
	byte			partbits[MAX_MODEL_PARTS];
	player_state_t	*ops5;
	player_state_t	*ps7;
	int				k0;
	player_state_t	dummyn6;
	int				pflags0;
	int				statbits;

	ps7 = &to->ps;
	if (!from)
	{
		memset (&dummyn6, 0, sizeof(dummyn6));
		ops5 = &dummyn6;
	}
	else
		ops5 = &from->ps;

	//
	// determine what needs to be sent
	//
	pflags0 = 0;

	if (ps7->pmove.pm_type != ops5->pmove.pm_type)
		pflags0 |= PS_M_TYPE;

	if (ps7->pmove.origin[0] != ops5->pmove.origin[0]
		|| ps7->pmove.origin[1] != ops5->pmove.origin[1]
		|| ps7->pmove.origin[2] != ops5->pmove.origin[2] )
		pflags0 |= PS_M_ORIGIN;

	if (ps7->pmove.velocity[0] != ops5->pmove.velocity[0]
		|| ps7->pmove.velocity[1] != ops5->pmove.velocity[1]
		|| ps7->pmove.velocity[2] != ops5->pmove.velocity[2] )
		pflags0 |= PS_M_VELOCITY;

	if (ps7->pmove.pm_time != ops5->pmove.pm_time)
		pflags0 |= PS_M_TIME;

	if (ps7->pmove.pm_flags != ops5->pmove.pm_flags)
		pflags0 |= PS_M_FLAGS;

	if (ps7->pmove.gravity != ops5->pmove.gravity)
		pflags0 |= PS_M_GRAVITY;

	if (ps7->pmove.delta_angles[0] != ops5->pmove.delta_angles[0]
		|| ps7->pmove.delta_angles[1] != ops5->pmove.delta_angles[1]
		|| ps7->pmove.delta_angles[2] != ops5->pmove.delta_angles[2] )
		pflags0 |= PS_M_DELTA_ANGLES;


	if (ps7->viewoffset[0] != ops5->viewoffset[0]
		|| ps7->viewoffset[1] != ops5->viewoffset[1]
		|| ps7->viewoffset[2] != ops5->viewoffset[2] )
		pflags0 |= PS_VIEWOFFSET;

	if (ps7->viewangles[0] != ops5->viewangles[0]
		|| ps7->viewangles[1] != ops5->viewangles[1]
		|| ps7->viewangles[2] != ops5->viewangles[2] )
		pflags0 |= PS_VIEWANGLES;

	if (ps7->kick_angles[0] != ops5->kick_angles[0]
		|| ps7->kick_angles[1] != ops5->kick_angles[1]
		|| ps7->kick_angles[2] != ops5->kick_angles[2] )
		pflags0 |= PS_KICKANGLES;

	if (ps7->blend[0] != ops5->blend[0]
		|| ps7->blend[1] != ops5->blend[1]
		|| ps7->blend[2] != ops5->blend[2]
		|| ps7->blend[3] != ops5->blend[3] )
		pflags0 |= PS_BLEND;

	if (ps7->fov != ops5->fov)
		pflags0 |= PS_FOV;

	if (ps7->rdflags != ops5->rdflags)
		pflags0 |= PS_RDFLAGS;

	if (ps7->gunframe != ops5->gunframe)
		pflags0 |= PS_WEAPONFRAME;

	// Kingpin: the gun index and the weapon model parts are sent with every player state
	pflags0 |= PS_WEAPONINDEX;

	//
	// write it
	//
	MSG_WriteByte (msg, svc_playerinfo);
	MSG_WriteShort (msg, pflags0);

	//
	// write the pmove_state_t
	//
	if (pflags0 & PS_M_TYPE)
		MSG_WriteByte (msg, ps7->pmove.pm_type);

	if (pflags0 & PS_M_ORIGIN)
	{
		MSG_WriteShort (msg, ps7->pmove.origin[0]);
		MSG_WriteShort (msg, ps7->pmove.origin[1]);
		MSG_WriteShort (msg, ps7->pmove.origin[2]);
	}

	if (pflags0 & PS_M_VELOCITY)
	{
		MSG_WriteShort (msg, ps7->pmove.velocity[0]);
		MSG_WriteShort (msg, ps7->pmove.velocity[1]);
		MSG_WriteShort (msg, ps7->pmove.velocity[2]);
	}

	if (pflags0 & PS_M_TIME)
		MSG_WriteByte (msg, ps7->pmove.pm_time);

	if (pflags0 & PS_M_FLAGS)
		MSG_WriteByte (msg, ps7->pmove.pm_flags);

	if (pflags0 & PS_M_GRAVITY)
		MSG_WriteShort (msg, ps7->pmove.gravity);

	if (pflags0 & PS_M_DELTA_ANGLES)
	{
		MSG_WriteShort (msg, ps7->pmove.delta_angles[0]);
		MSG_WriteShort (msg, ps7->pmove.delta_angles[1]);
		MSG_WriteShort (msg, ps7->pmove.delta_angles[2]);
	}

	//
	// write the rest of the player_state_t
	//
	if (pflags0 & PS_VIEWOFFSET)
	{
		MSG_WriteChar (msg, ps7->viewoffset[0]*4);
		MSG_WriteChar (msg, ps7->viewoffset[1]*4);
		MSG_WriteAngle16 (msg, ps7->viewoffset[2]);	// Kingpin: the third component is a 16 bit angle
	}

	if (pflags0 & PS_VIEWANGLES)
	{
		MSG_WriteAngle16 (msg, ps7->viewangles[0]);
		MSG_WriteAngle16 (msg, ps7->viewangles[1]);
		MSG_WriteAngle16 (msg, ps7->viewangles[2]);
	}

	if (pflags0 & PS_KICKANGLES)
	{
		MSG_WriteChar (msg, ps7->kick_angles[0]*4);
		MSG_WriteChar (msg, ps7->kick_angles[1]*4);
		MSG_WriteChar (msg, ps7->kick_angles[2]*4);
	}

	if (pflags0 & PS_WEAPONINDEX)
	{
		MSG_WriteByte (msg, ps7->gunindex);

		// the weapon model parts: a mask of the parts with something to send, then per part what changed
		partmask = 0;
		for (i=0 ; i<MAX_MODEL_PARTS ; i++)
		{
			b = MSG_ModelPartChanges (&ops5->model_parts[i], &ps7->model_parts[i]);
			partbits[i] = b;
			if (b)
				partmask |= 1<<i;
		}
		MSG_WriteByte (msg, partmask);

		for (i=0 ; i<MAX_MODEL_PARTS ; i++)
		{
			if (!(partmask & (1<<i))) continue;
			b = partbits[i];
			MSG_WriteByte (msg, b);

			if (b & 1)
				MSG_WriteByte (msg, ps7->model_parts[i].modelindex);
			if (b & 2)
				MSG_WriteByte (msg, ps7->model_parts[i].invisible_objects);
			if (b & 4)
			{
				skinmask1 = 0;
				for (j=0 ; j<MAX_MODELPART_OBJECTS ; j++)
				{
					if (ps7->model_parts[i].skinnum[j] != ops5->model_parts[i].skinnum[j])
						skinmask1 |= 1<<j;
				}
				MSG_WriteByte (msg, skinmask1);
				for (j=0 ; j<MAX_MODELPART_OBJECTS ; j++)
				{
					if (skinmask1 & (1<<j))
						MSG_WriteByte (msg, ps7->model_parts[i].skinnum[j]);
				}
			}
		}
	}

	if (pflags0 & PS_WEAPONFRAME)
	{
		MSG_WriteByte (msg, ps7->gunframe);
		MSG_WriteChar (msg, ps7->gunoffset[0]*4);
		MSG_WriteChar (msg, ps7->gunoffset[1]*4);
		MSG_WriteChar (msg, ps7->gunoffset[2]*4);
		MSG_WriteChar (msg, ps7->gunangles[0]*4);
		MSG_WriteChar (msg, ps7->gunangles[1]*4);
		MSG_WriteChar (msg, ps7->gunangles[2]*4);
	}

	if (pflags0 & PS_BLEND)
	{
		MSG_WriteByte (msg, ps7->blend[0]*255);
		MSG_WriteByte (msg, ps7->blend[1]*255);
		MSG_WriteByte (msg, ps7->blend[2]*255);
		MSG_WriteByte (msg, ps7->blend[3]*255);
	}
	if (pflags0 & PS_FOV)
		MSG_WriteByte (msg, ps7->fov);
	if (pflags0 & PS_RDFLAGS)
		MSG_WriteByte (msg, ps7->rdflags);

	// send stats
	statbits = 0;
	for (k0=0 ; k0<MAX_STATS ; k0++)
		if (ps7->stats[k0] != ops5->stats[k0])
			statbits |= 1u<<k0;
	MSG_WriteLong (msg, statbits);
	for (k0=0 ; k0<MAX_STATS ; k0++)
		if (statbits & (1u<<k0) )
			MSG_WriteShort (msg, ps7->stats[k0]);
}


/*
=============================================================================

Build a client frame structure

=============================================================================
*/

static byte		*fatpvs;			// the merged visibility row: the first part of the block SV_SizeFrameBuffers makes
static byte		*frame_areabits;	// the frames' area bits: the rest of that block
static int		frame_pvslongs;		// the row's length in four-byte words, as the block was sized
static int		frame_areabytes;	// the area bits' length in bytes, as the block was sized

#define	SV_MAX_FRAMELEN			(MAX_MSGLEN - 8)	// a server packet's header is two sequence numbers
#define	SV_MIN_FRAME_ENTITIES	64					// an overflowing frame is trimmed down to this many entities

/*
==================
SV_WriteAreaBits

Writes the length byte and the area bits of a svc_frame: protocol 32 carries MAX_FRAME_AREABYTES at most
==================
*/
static void SV_WriteAreaBits (sizebuf_t *msg, const client_frame_t *frame)
{
	int		bytes;

	bytes = frame->areabytes > MAX_FRAME_AREABYTES ? MAX_FRAME_AREABYTES : frame->areabytes;
	MSG_WriteByte (msg, bytes);
	SZ_Write (msg, frame->areabits, bytes);
}

/*
==================
SV_DeltaBaseHeld

The shared ring still holds the entity states of the frame a client would be sent a delta from: no more states were put
in it since that frame began than it holds. The ring position wraps, so the states are counted (svs.entities_made).
When it does not, the console says so once a connection (a client can bring it about by acknowledging a frame it was
never sent).
==================
*/
static qboolean SV_DeltaBaseHeld (client_t *client, const client_frame_t *old)
{
	if (svs.entities_made - old->entities_made <= (unsigned)svs.num_client_entities)
		return true;
	if (!client->base_lost_told)
		Com_Printf ("delta base for %s was overwritten: a full frame instead\n", client->name);
	client->base_lost_told = true;
	return false;
}

/*
==================
SV_WriteFrameToClient
==================
*/
void SV_WriteFrameToClient (client_t *client, sizebuf_t *msg)
{
	client_frame_t		*frame, *oldframe;
	int					lastframe;
	int					framenum = SV_CLIENT_FRAME (client);	// counted at the client's update rate
	byte				head[MAX_MSGLEN];
	int					headsize;

//Com_Printf ("%i -> %i\n", client->lastframe, framenum);
	// this is the frame we are creating
	frame = &client->frames[framenum & UPDATE_MASK];

	if (client->lastframe <= 0)
	{	// client is asking for a retransmit
		oldframe = NULL;
		lastframe = -1;
	}
	else if ((unsigned)(framenum - client->lastframe) >= (UPDATE_BACKUP - 3)
		|| !SV_DeltaBaseHeld (client, &client->frames[client->lastframe & UPDATE_MASK]))
	{	// client hasn't gotten a good message through in a long time (or acknowledged a frame not sent yet),
		// or the ring no longer holds its delta base
//		Com_Printf ("%s: Delta request from out-of-date packet.\n", client->name);
		oldframe = NULL;
		lastframe = -1;
	}
	else
	{	// we have a valid message to delta from
		oldframe = &client->frames[client->lastframe & UPDATE_MASK];
		lastframe = client->lastframe;
	}

	MSG_WriteByte (msg, svc_frame);
	MSG_WriteLong (msg, framenum);
	MSG_WriteLong (msg, lastframe);	// what we are delta'ing from
	MSG_WriteByte (msg, client->surpressCount);	// rate dropped packets
	client->surpressCount = 0;

	SV_WriteAreaBits (msg, frame);

	// delta encode the playerstate
	SV_WritePlayerstateToClient (oldframe, frame, msg);

	headsize = msg->cursize;
	memcpy (head, msg->data, headsize);
	msg->maxsize = SV_MAX_FRAMELEN;

	// delta encode the entities, leaving out the last ones until they fit
	for (;;)
	{
		SV_EmitPacketEntities (oldframe, frame, msg, client->client_version);
		if (!msg->overflowed || frame->num_entities <= SV_MIN_FRAME_ENTITIES)
			break;

		// the message holds what was written past its end, about 12 bytes an entity
		frame->num_entities -= msg->cursize / 12 + 1;
		if (frame->num_entities < SV_MIN_FRAME_ENTITIES)
			frame->num_entities = SV_MIN_FRAME_ENTITIES;

		SZ_Clear (msg);
		SZ_Write (msg, head, headsize);
	}

	// the datagram is dropped, not the frame
	if (msg->cursize + client->datagram.cursize > msg->maxsize)
		client->datagram.overflowed = true;
}

// no frame keeps a slot of a block that is gone
static void SV_ClearFrameAreaBits (void)
{
	client_t	*cl;
	int			i;

	for (cl = svs.clients; cl < svs.clients + (int)maxclients->value; cl++)
		for (i = 0; i < UPDATE_BACKUP; i++)
		{
			cl->frames[i].areabits = NULL;
			cl->frames[i].areabytes = 0;
		}
}

/*
============
SV_FreeFrameBuffers

Frees the block SV_SizeFrameBuffers made; no frame keeps a slot of it
============
*/
void SV_FreeFrameBuffers (void)
{
	free (fatpvs);
	fatpvs = frame_areabits = NULL;
	frame_pvslongs = frame_areabytes = 0;
	SV_ClearFrameAreaBits ();
}

/*
============
SV_SizeFrameBuffers

Sizes the frames' area bits and the merged visibility row from the loaded map
============
*/
void SV_SizeFrameBuffers (void)
{
	byte		*block;
	uint64_t	total;
	int			words, bytes;

	SV_FreeFrameBuffers ();

	words = (CM_NumClusters () + 31) >> 5;
	bytes = (CM_NumAreas () + 7) >> 3;
	total = (uint64_t)words * 4 + (uint64_t)(int)maxclients->value * UPDATE_BACKUP * bytes;
	if (total > INT_MAX || !(block = malloc ((size_t)total)))
		Com_Error (ERR_DROP, "not enough memory for map %s", sv.name);

	fatpvs = block;
	frame_areabits = block + words * 4;
	frame_pvslongs = words;
	frame_areabytes = bytes;
	if (bytes > MAX_FRAME_AREABYTES)
		KPLOG (LA_MAP, LL_DEBUG, "map.areabits", "map=%s bytes=%d frame=%d", KPLog_Q (sv.name), bytes,
			MAX_FRAME_AREABYTES);
}

/*
============
SV_CheckFrameSizes

A client load of another map replaces the collision map, so the sizes the block was made for are checked
============
*/
static void SV_CheckFrameSizes (void)
{
	if ((CM_NumClusters () + 31) >> 5 > frame_pvslongs || (CM_NumAreas () + 7) >> 3 > frame_areabytes)
		Com_Error (ERR_DROP, "SV_CheckFrameSizes: the collision map is not the map the frame buffers were sized for");
}

/*
============
SV_FrameAreaBits

Points the frame at its client's slot in the block and writes the visible areas of clientarea there
============
*/
static void SV_FrameAreaBits (client_t *client, client_frame_t *frame, int clientarea)
{
	size_t	slot;

	SV_CheckFrameSizes ();
	slot = (size_t)(client - svs.clients) * UPDATE_BACKUP + (size_t)(frame - client->frames);
	frame->areabits = frame_areabits + slot * (size_t)frame_areabytes;
	frame->areabytes = CM_WriteAreaBits (frame->areabits, clientarea);
}

/*
============
SV_FatPVS

The client will interpolate the view position,
so we can't use a single PVS point
===========
*/
void SV_FatPVS (vec3_t org)
{
	int		leafs[64];
	int		i, j, count;
	int		longs;
	byte	*src;
	vec3_t	mins, maxs;

	for (i=0 ; i<3 ; i++)
	{
		mins[i] = org[i] - 8;
		maxs[i] = org[i] + 8;
	}

	count = CM_BoxLeafnums (mins, maxs, leafs, 64, NULL);
	if (count < 1)
		Com_Error (ERR_FATAL, "SV_FatPVS: count < 1");
	SV_CheckFrameSizes ();
	longs = (CM_NumClusters()+31)>>5;

	// convert leafs to clusters
	for (i=0 ; i<count ; i++)
		leafs[i] = CM_LeafCluster(leafs[i]);

	memcpy (fatpvs, CM_ClusterPVS(leafs[0]), longs<<2);
	// or in all the other leaf bits
	for (i=1 ; i<count ; i++)
	{
		for (j=0 ; j<i ; j++)
			if (leafs[i] == leafs[j])
				break;
		if (j != i)
			continue;		// already have the cluster we want
		src = CM_ClusterPVS(leafs[i]);
		for (j=0 ; j<longs ; j++)		// longs counts 32-bit words
			((uint32_t *)fatpvs)[j] |= ((uint32_t *)src)[j];
	}
}


/*
=============
SV_FrameEvent

The event an entity is sent with in a client's frame: the greater of its event in this server frame and the one the client
kept from the server frames it was not sent (SV_KeepEvents)
=============
*/
static int SV_FrameEvent (const client_t *client, int e, const edict_t *ent)
{
	if (e >= MAX_EDICTS || ent->s.event > client->events[e])
		return ent->s.event;
	return client->events[e];
}

// where a client's view is from: the eye, its area and the clusters its PHS holds (SV_ClientView)
typedef struct
{
	edict_t	*clent;
	vec3_t	org;
	int		area;
	byte	*phs;
} sv_view_t;

/*
=============
SV_FramePlayerPos

The frame's player position and velocity in 32 bits (the wide position the game library gave the client, else the
player state's own), and the eye the client sees from
=============
*/
static void SV_FramePlayerPos (const client_t *client, client_frame_t *frame, vec3_t org)
{
	int		i;

	if (!SV_MoveWidePos ((int)(client - svs.clients), &frame->pmw))
		PM_WidenState (&frame->ps.pmove, &frame->pmw);
	for (i=0 ; i<3 ; i++)
		org[i] = frame->pmw.origin[i]*0.125 + frame->ps.viewoffset[i];
}

/*
=============
SV_ClientView

The client's view for this frame: the frame's player state and area bits, and the merged PVS (fatpvs) of its eye
=============
*/
static void SV_ClientView (client_t *client, client_frame_t *frame, sv_view_t *v)
{
	int		leafnum;

	v->clent = client->edict;

	// grab the current player_state_t, and the eye for the client's PVS
	frame->ps = v->clent->client->ps;
	SV_FramePlayerPos (client, frame, v->org);

	leafnum = CM_PointLeafnum (v->org);
	v->area = CM_LeafArea (leafnum);

	// calculate the visible areas
	SV_FrameAreaBits (client, frame, v->area);

	SV_FatPVS (v->org);
	v->phs = CM_ClusterPHS (CM_LeafCluster (leafnum));
}

/*
=============
SV_EntityShown

Whether the client's view shows the entity, with the event it is sent with (which alone can make it shown)
=============
*/
static qboolean SV_EntityShown (const sv_view_t *v, const edict_t *ent, int event)
{
	int		i, l;
	byte	*bitvector;

	// ignore ents without visible models
	if (ent->svflags & SVF_NOCLIENT)
		return false;

	// ignore ents without visible models unless they have an effect
	if (!ent->s.num_parts && !ent->s.modelindex && !ent->s.effects && !ent->s.sound && !event)
		return false;

	// ignore if not touching a PV leaf
	if (ent == v->clent)
		return true;

	// check area
	if (!CM_AreasConnected (v->area, ent->areanum))
	{	// doors can legally straddle two areas, so
		// we may need to check another one
		if (!ent->areanum2
			|| !CM_AreasConnected (v->area, ent->areanum2))
			return false;		// blocked by a door
	}

	// beams check the PHS, everything else the PVS
	// FIXME: if an ent has a model and a sound, but isn't
	// in the PVS, only the PHS, clear the model
	if (ent->s.renderfx & RF_BEAM)
		bitvector = v->phs;
	else
		bitvector = fatpvs;

	if (ent->num_clusters == -1)
	{	// too many leafs for individual check, go by headnode
		if (!CM_HeadnodeVisible (ent->headnode, bitvector))
			return false;
	}
	else
	{	// check individual leafs
		for (i=0 ; i < ent->num_clusters ; i++)
		{
			l = ent->clusternums[i];
			if (bitvector[l >> 3] & (1 << (l&7) ))
				break;
		}
		if (i == ent->num_clusters)
			return false;		// not visible
	}

	if (!(ent->s.renderfx & RF_BEAM) && !ent->s.modelindex && !ent->s.num_parts)
	{	// don't send sounds if they will be attenuated away
		vec3_t	delta;
		float	len;

		VectorSubtract (v->org, ent->s.origin, delta);
		len = VectorLength (delta);
		if (len > 400)
			return false;
	}
	return true;
}

// kpded2's GMF_CLIENTNOENTS: the game asked for no entities for this client (a spectator not allowed to watch)
static qboolean SV_NoEntities (const edict_t *clent)
{
	return (svs.game_features & GMF_CLIENTNOENTS) && SV_GCLIENT_EXT (clent)->noents;
}

/*
=============
SV_BuildClientFrame

Decides which entities are going to be visible to the client, and
copies off the playerstat and areabits.
=============
*/
void SV_BuildClientFrame (client_t *client)
{
	int		e, event;
	edict_t	*ent;
	client_frame_t	*frame;
	entity_state_t	*state;
	sv_view_t	view;

	if (!client->edict->client)
		return;		// not in game yet

	// this is the frame we are creating
	frame = &client->frames[SV_CLIENT_FRAME (client) & UPDATE_MASK];

	frame->senttime = svs.realtime; // save it for ping calc later

	SV_ClientView (client, frame, &view);

	// build up the list of visible entities
	frame->num_entities = 0;
	frame->first_entity = svs.next_client_entities;
	frame->entities_made = svs.entities_made;

	if (SV_NoEntities (view.clent))
		return;

	for (e=1 ; e<ge->num_edicts ; e++)
	{
		ent = EDICT_NUM(e);
		event = SV_FrameEvent (client, e, ent);
		if (!SV_EntityShown (&view, ent, event))
			continue;

		// add it to the circular client_entities array
		state = &svs.client_entities[svs.next_client_entities];
		if (ent->s.number != e)
		{
			Com_DPrintf ("FIXING ENT->S.NUMBER!!!\n");
			ent->s.number = e;
		}
		*state = ent->s;
		state->event = event;

		// don't mark players missiles as solid
		if (ent->owner == client->edict)
			state->solid = 0;

		// kpded2's GMF_CLIENTPOV: the player this client looks through (eyecam chase) is sent without a model, so it is not in the
		// way of the view; its sounds, effects and events stay. Not solid, so its name is not shown under the crosshair
		if ((svs.game_features & GMF_CLIENTPOV) && e == SV_GCLIENT_EXT (view.clent)->pov + 1 && ent != view.clent)
		{
			state->modelindex = 0;
			state->num_parts = 0;
			state->solid = 0;
		}

		svs.next_client_entities = (svs.next_client_entities + 1) % svs.num_client_entities;
		frame->num_entities++;
	}
	svs.entities_made += frame->num_entities;
	memset (client->events, 0, sizeof(client->events));		// the kept events went out with this frame
}

/*
=============
SV_BuildClientView

The entities SV_BuildClientFrame would put in the client's frame, by number only, in rising order and below limit
(numbers holds limit); the frame gets the area bits and the player state. For a client whose entities' states are read from
elsewhere (KPNP's tick rows): no state is copied and the frame keeps no entities. Returns the count.
=============
*/
int SV_BuildClientView (client_t *client, client_frame_t *frame, int limit, int *numbers)
{
	int		e, count;
	edict_t	*ent;
	sv_view_t	view;

	if (!client->edict->client)
		return 0;		// not in game yet

	SV_ClientView (client, frame, &view);
	frame->num_entities = 0;
	if (SV_NoEntities (view.clent))
		return 0;

	count = 0;
	for (e=1 ; e<ge->num_edicts && e<limit ; e++)
	{
		ent = EDICT_NUM(e);
		if (SV_EntityShown (&view, ent, SV_FrameEvent (client, e, ent)))
			numbers[count++] = e;
	}
	memset (client->events, 0, sizeof(client->events));
	return count;
}

/*
==================
SV_KeepEvents

Each server frame, after the clients due were sent their frames and before the entities' events are cleared: a spawned
client not due in this frame keeps the greatest event of each entity for its next frame
==================
*/
void SV_KeepEvents (void)
{
	int			i, e, num_edicts;
	client_t	*cl;
	edict_t		*ent;

	if (svs.frame_msec == SV_BASE_MSEC)
		return;		// every client is sent every frame

	num_edicts = ge->num_edicts < MAX_EDICTS ? ge->num_edicts : MAX_EDICTS;
	for (i=0, cl=svs.clients ; i<maxclients->value ; i++, cl++)
	{
		if (cl->state != cs_spawned || SV_CLIENT_DUE (cl))
			continue;
		if ((svs.game_features & GMF_CLIENTNOENTS) && SV_GCLIENT_EXT (cl->edict)->noents)
		{	// it is sent no entities: what it kept goes too
			memset (cl->events, 0, sizeof(cl->events));
			continue;
		}

		for (e=1 ; e<num_edicts ; e++)
		{
			ent = EDICT_NUM(e);
			if (ent->inuse && ent->s.event > cl->events[e])
				cl->events[e] = (byte)ent->s.event;
		}
	}
}


/*
==================
SV_RecordDemoMessage

Save everything in the world out without deltas.
Used for recording footage for merged or assembled demos
==================
*/
void SV_RecordDemoMessage (void)
{
	int			e;
	edict_t		*ent;
	entity_state_t	nostate;
	sizebuf_t	buf;
	byte		buf_data[32768];
	int			len;

	if (!svs.demofile)
		return;

	memset (&nostate, 0, sizeof(nostate));
	SZ_Init (&buf, buf_data, sizeof(buf_data));

	// write a frame message that doesn't contain a player_state_t
	MSG_WriteByte (&buf, svc_frame);
	MSG_WriteLong (&buf, sv.framenum);

	MSG_WriteByte (&buf, svc_packetentities);

	e = 1;
	ent = EDICT_NUM(e);
	while (e < ge->num_edicts) 
	{
		// ignore ents without visible models unless they have an effect
		if (ent->inuse &&
			ent->s.number && 
			(ent->client || ent->s.num_parts || ent->s.modelindex || ent->s.effects || ent->s.sound || ent->s.event) && 
			!(ent->svflags & SVF_NOCLIENT))
			MSG_WriteDeltaEntity (&nostate, &ent->s, &buf, false, true, 0, 100);

		e++;
		ent = EDICT_NUM(e);
	}

	MSG_WriteShort (&buf, 0);		// end of packetentities

	// now add the accumulated multicast information
	SZ_Write (&buf, svs.demo_multicast.data, svs.demo_multicast.cursize);
	SZ_Clear (&svs.demo_multicast);

	// now write the entire message to the file, prefixed by the length
	len = LittleLong (buf.cursize);
	fwrite (&len, 4, 1, svs.demofile);
	fwrite (buf.data, buf.cursize, 1, svs.demofile);
}

