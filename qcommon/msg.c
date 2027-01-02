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
// msg.c -- message reading and writing (MSG_*) and the size buffers they write to (SZ_*)
#include <limits.h>

#include "qcommon.h"

/*
==============================================================================

			MESSAGE IO FUNCTIONS

Handles byte ordering and avoids alignment errors
==============================================================================
*/

vec3_t	bytedirs[NUMVERTEXNORMALS] =
{
#include "../client/anorms.h"
};

/*
==============================================================================

THE WRITE LOG AND THE ITEM READER

What GAMEDATA (KP-RFC 0003, Section 9.3) carries. A buffer with a log (sizebuf_t.log) keeps each MSG_Write call made
into it as one item, with the value as passed, after the call's bytes are written. A buffer with an item reader
(sizebuf_t.item) gives each MSG_Read call the value of one item instead of bytes, cut to the width protocol 32's write
cuts it to, so that the read gives what protocol 32 reads from the same call.
==============================================================================
*/

// adds an item to the buffer's log, when it has one; a full log becomes unusable
static void MSG_LogItem (sizebuf_t *sb, const msgitem_t *item)
{
	msglog_t	*log = sb->log;

	if (!log)
		return;
	if (log->count < log->max)
		log->item[log->count++] = *item;
	else
		log->unusable = true;
}

// an integer item (the test of the log saves filling the item for every write into a buffer without one)
static void MSG_LogNum (sizebuf_t *sb, int kind, int64_t num)
{
	msgitem_t	item;

	if (!sb->log)
		return;
	item.kind = kind;
	item.u.num = num;
	MSG_LogItem (sb, &item);
}

// a coordinate in eighths of a unit, cut toward zero as protocol 32's write cuts it; one outside the 32-bit range, or
// not a number, as a value outside that range whose low 16 bits are 0 (the bytes protocol 32 always wrote for it),
// which GAMEDATA does not carry
static int64_t MSG_Eighths (float f)
{
	double	e = (double)f * 8;

	if (e >= 2147483648.0 || isnan (e))
		return 4294967296LL;
	if (e <= -2147483649.0)
		return -4294967296LL;
	return (int64_t)e;
}

// item mode: the read past the end that a message cut short makes in protocol 32, also for an item that is refused.
// Always false
static qboolean MSG_ItemFail (sizebuf_t *msg)
{
	msg->readcount = msg->cursize + 1;
	return false;
}

// an integer item, or each coordinate of a position, within the 32-bit range (9.3)
static qboolean MSG_ItemInRange (const msgitem_t *item)
{
	const int64_t	*v;
	int				i, n;

	if (item->kind == MI_POS)
	{
		v = item->u.pos;
		n = 3;
	}
	else if (item->kind >= MI_BYTE && item->kind <= MI_LONG)
	{
		v = &item->u.num;
		n = 1;
	}
	else
		return true;
	for (i = 0; i < n; i++)
		if (v[i] < INT32_MIN || v[i] > INT32_MAX)
			return false;
	return true;
}

// item mode: the next item, of any kind; false when there is none or it is refused (an item the reader leaves
// unfilled is of no kind)
static qboolean MSG_NextItem (sizebuf_t *msg, msgitem_t *item)
{
	item->kind = 0;
	if (msg->readcount < 0 || msg->readcount >= msg->cursize)
		return MSG_ItemFail (msg);
	if (!msg->item (msg, item) || !MSG_ItemInRange (item))
		return MSG_ItemFail (msg);
	return true;
}

// item mode: the next item, which must be of kind
static qboolean MSG_TakeItem (sizebuf_t *msg, int kind, msgitem_t *item)
{
	if (!MSG_NextItem (msg, item))
		return false;
	if (item->kind != kind)
		return MSG_ItemFail (msg);
	return true;
}

// item mode: the integer of the next item of kind, cut to its low bits (8 or 16, signed or not) as protocol 32's write
// cuts it, or whole (32); -1 when there is none, as protocol 32's read past the end gives
static int MSG_ItemInt (sizebuf_t *msg, int kind, int bits, qboolean is_signed)
{
	msgitem_t	item;
	uint32_t	low;

	if (!MSG_TakeItem (msg, kind, &item))
		return -1;
	if (bits == 32)
		return (int)item.u.num;
	low = (uint32_t)item.u.num & ((1u << bits) - 1);
	return is_signed && (low >> (bits - 1)) ? (int)low - (1 << bits) : (int)low;
}

static float MSG_ItemFloat (sizebuf_t *msg)
{
	msgitem_t	item;
	union
	{
		uint32_t	l;
		float		f;
	} dat;

	if (!MSG_TakeItem (msg, MI_FLOAT, &item))
		return -1;
	dat.l = item.u.f32;
	return dat.f;
}

// item mode: the next string item into string (size bytes); of a longer one, the size - 1 bytes protocol 32's read
// keeps (the item is taken whole)
static char *MSG_ItemString (sizebuf_t *msg, char *string, int size)
{
	msgitem_t	item;
	int			len = 0;

	if (MSG_TakeItem (msg, MI_STRING, &item) && item.u.str.len > 0)
	{
		len = item.u.str.len < size - 1 ? item.u.str.len : size - 1;
		memcpy (string, item.u.str.text, len);
	}
	string[len] = 0;
	return string;
}

// item mode: a position, as one position item or as three short or three long items, each coordinate in eighths of a
// unit, taken whole; protocol 32's read past the end when there is none
static void MSG_ItemPos (sizebuf_t *msg, vec3_t pos)
{
	msgitem_t	item, next;
	int64_t		e[3] = {-1, -1, -1};
	int			i;

	if (MSG_NextItem (msg, &item))
	{
		if (item.kind == MI_POS)
			memcpy (e, item.u.pos, sizeof(e));
		else if (item.kind == MI_SHORT || item.kind == MI_LONG)
		{
			e[0] = item.u.num;
			for (i = 1; i < 3 && MSG_TakeItem (msg, item.kind, &next); i++)
				e[i] = next.u.num;
		}
		else
			MSG_ItemFail (msg);
	}
	for (i = 0; i < 3; i++)
		pos[i] = msg->readcount > msg->cursize ? -1.0f / 8 : (float)(e[i] * (1.0 / 8));
}

//
// writing functions
//

static void MSG_PutByte (sizebuf_t *sb, int c)
{
	byte	*buf;

	buf = SZ_GetSpace (sb, 1);
	buf[0] = c;
}

static void MSG_PutShort (sizebuf_t *sb, int c)
{
	byte	*buf;

	buf = SZ_GetSpace (sb, 2);
	buf[0] = c&0xff;
	buf[1] = c>>8;
}

void MSG_WriteChar (sizebuf_t *sb, int c)
{
#ifdef PARANOID
	if (c < -128 || c > 127)
		Com_Error (ERR_FATAL, "MSG_WriteChar: range error");
#endif

	MSG_PutByte (sb, c);
	MSG_LogNum (sb, MI_BYTE, c);
}

void MSG_WriteByte (sizebuf_t *sb, int c)
{
#ifdef PARANOID
	if (c < 0 || c > 255)
		Com_Error (ERR_FATAL, "MSG_WriteByte: range error");
#endif

	MSG_PutByte (sb, c);
	MSG_LogNum (sb, MI_BYTE, c);
}

void MSG_WriteShort (sizebuf_t *sb, int c)
{
#ifdef PARANOID
	if (c < ((short)0x8000) || c > (short)0x7fff)
		Com_Error (ERR_FATAL, "MSG_WriteShort: range error");
#endif

	MSG_PutShort (sb, c);
	MSG_LogNum (sb, MI_SHORT, c);
}

void MSG_WriteLong (sizebuf_t *sb, int c)
{
	byte	*buf;
	
	buf = SZ_GetSpace (sb, 4);
	buf[0] = c&0xff;
	buf[1] = (c>>8)&0xff;
	buf[2] = (c>>16)&0xff;
	buf[3] = c>>24;
	MSG_LogNum (sb, MI_LONG, c);
}

void MSG_WriteFloat (sizebuf_t *sb, float f)
{
	msgitem_t	item;
	union
	{
		float	f;
		int	l;
	} dat;

	dat.f = f;
	item.kind = MI_FLOAT;
	item.u.f32 = (uint32_t)dat.l;
	dat.l = LittleLong (dat.l);
	memcpy (SZ_GetSpace (sb, 4), &dat.l, 4);
	MSG_LogItem (sb, &item);
}

void MSG_WriteString (sizebuf_t *sb, char *s)
{
	msgitem_t	item;
	const char	*text = s ? s : "";
	int			len = (int)strlen (text);

	item.kind = MI_STRING;
	item.u.str.text = memcpy (SZ_GetSpace (sb, len + 1), text, len + 1);
	item.u.str.len = len;
	MSG_LogItem (sb, &item);
}

void MSG_WriteCoord (sizebuf_t *sb, float f)
{
	MSG_WriteShort (sb, (int)(f*8));
}

// protocol 32's three shorts: the low 16 bits of each coordinate's eighths; logged as one position item
void MSG_WritePos (sizebuf_t *sb, vec3_t pos)
{
	msgitem_t	item;
	int			i;

	item.kind = MI_POS;
	for (i = 0; i < 3; i++)
	{
		item.u.pos[i] = MSG_Eighths (pos[i]);
		MSG_PutShort (sb, (int)(item.u.pos[i] & 0xffff));
	}
	MSG_LogItem (sb, &item);
}

void MSG_WriteAngle (sizebuf_t *sb, float f)
{
	int		b = AngleToInt(f*256/360) & 255;

	MSG_PutByte (sb, b);
	MSG_LogNum (sb, MI_ANGLE, b);
}

void MSG_WriteAngle16 (sizebuf_t *sb, float f)
{
	MSG_WriteShort (sb, ANGLE2SHORT(f));
}


void MSG_WriteDeltaUsercmd (sizebuf_t *buf, usercmd_t *from, usercmd_t *cmd)
{
	int		bits;

//
// send the movement message
//
	bits = 0;
	if (cmd->angles[0] != from->angles[0])
		bits |= CM_ANGLE1;
	if (cmd->angles[1] != from->angles[1])
		bits |= CM_ANGLE2;
	if (cmd->angles[2] != from->angles[2])
		bits |= CM_ANGLE3;
	if (cmd->forwardmove != from->forwardmove)
		bits |= CM_FORWARD;
	if (cmd->sidemove != from->sidemove)
		bits |= CM_SIDE;
	if (cmd->upmove != from->upmove)
		bits |= CM_UP;
	if (cmd->buttons != from->buttons)
		bits |= CM_BUTTONS;
	if (cmd->impulse != from->impulse)
		bits |= CM_IMPULSE;

    MSG_WriteByte (buf, bits);

	if (bits & CM_ANGLE1)
		MSG_WriteShort (buf, cmd->angles[0]);
	if (bits & CM_ANGLE2)
		MSG_WriteShort (buf, cmd->angles[1]);
	if (bits & CM_ANGLE3)
		MSG_WriteShort (buf, cmd->angles[2]);
	
	if (bits & CM_FORWARD)
		MSG_WriteShort (buf, cmd->forwardmove);
	if (bits & CM_SIDE)
	  	MSG_WriteShort (buf, cmd->sidemove);
	if (bits & CM_UP)
		MSG_WriteShort (buf, cmd->upmove);

 	if (bits & CM_BUTTONS)
	  	MSG_WriteByte (buf, cmd->buttons);
 	if (bits & CM_IMPULSE)
	    MSG_WriteByte (buf, cmd->impulse);

    MSG_WriteByte (buf, cmd->msec);
	MSG_WriteByte (buf, cmd->lightlevel);
}


void MSG_WriteDir (sizebuf_t *sb, vec3_t dir)
{
	int		i, best;
	float	d, bestd;

	bestd = 0;
	best = 0;
	if (dir)
	{
		for (i=0 ; i<NUMVERTEXNORMALS ; i++)
		{
			d = DotProduct (dir, bytedirs[i]);
			if (d > bestd)
			{
				bestd = d;
				best = i;
			}
		}
	}
	MSG_PutByte (sb, best);
	MSG_LogNum (sb, MI_DIR, best);
}


// Reads a direction index and puts its normal in dir. Returns false, with dir cleared, for an index outside the table
// or a message that ends before it
qboolean MSG_ReadDir (sizebuf_t *sb, vec3_t dir)
{
	int		b;

	b = sb->item ? MSG_ItemInt (sb, MI_DIR, 8, false) : MSG_ReadByte (sb);
	if (b >= 0 && b < NUMVERTEXNORMALS)
	{
		VectorCopy (bytedirs[b], dir);
		return true;
	}
	if (sb->item)		// item mode: a bad direction ends the message, as a read past its end does
		MSG_ItemFail (sb);
	VectorClear (dir);
	return false;
}


/*
==================
MSG_ModelPartChanges

What a delta of one model part carries: 1 modelindex, 2 invisible_objects,
4 skinnum. Only these fields are sent, so only they count as a change; the
rest of a model_part_t and its padding never reach the wire. Zero means
there is nothing to send for the part.
==================
*/
int MSG_ModelPartChanges (const model_part_t *from, const model_part_t *to)
{
	int		b;

	b = 0;
	if (to->modelindex != from->modelindex)
		b |= 1;
	if (to->invisible_objects != from->invisible_objects)
		b |= 2;
	if (memcmp (to->skinnum, from->skinnum, MAX_MODELPART_OBJECTS))
		b |= 4;
	return b;
}


/*
==================
MSG_ModelLightingBits

What an entity's lighting is on the wire: up to three light indexes (+1) in
10 bit fields. Only these are sent, so only they count as a change; the other
fields of a model_lighting_t (the client fills them from its own light table)
and its padding never reach the wire.
==================
*/
int MSG_ModelLightingBits (const model_lighting_t *lighting)
{
	int		n, bits;

	bits = 0;
	for (n=0 ; n<lighting->num_dir_lights ; n++)
		bits += (lighting->light_indexes[n] + 1) << (n*10);
	return bits;
}


// writes v as a varint, for a part's model index that a byte cannot hold: seven bits to a byte, the low bits first, with
// the high bit set on every byte but the last (at most 5 bytes)
static void MSG_WriteVarint (sizebuf_t *msg, unsigned v)
{
	for ( ; v >= 0x80 ; v >>= 7)
		MSG_WriteByte (msg, (int)(v & 0x7f) | 0x80);
	MSG_WriteByte (msg, (int)v);
}

// reads what MSG_WriteVarint writes; a sixth byte, a value above INT_MAX or a value not in its fewest bytes (a last byte
// of 0 after the first, KP-RFC 0003 6.1) ends the message as a read past its end does
static int MSG_ReadVarint (sizebuf_t *msg)
{
	int64_t	v = 0;
	int		shift, b;

	for (shift = 0 ; shift < 35 ; shift += 7)
	{
		b = MSG_ReadByte (msg);
		if (b < 0)
			return -1;		// cut short (the read is past the end)
		v |= (int64_t)(b & 0x7f) << shift;
		if (!(b & 0x80))
		{
			if (v > INT_MAX || (shift && !b))
				break;
			return (int)v;
		}
	}
	MSG_ItemFail (msg);
	return -1;
}

// a part's model index, a byte in protocol 32's run and a varint in a wide one
static void MSG_WritePartIndex (sizebuf_t *msg, int index, qboolean wide)
{
	if (wide)
		MSG_WriteVarint (msg, (unsigned)index);
	else
		MSG_WriteByte (msg, index);
}

static int MSG_ReadPartIndex (sizebuf_t *msg, qboolean wide)
{
	return wide ? MSG_ReadVarint (msg) : MSG_ReadByte (msg);
}


/*
==================
MSG_WriteModelParts

A mask of the parts that differ, then for each of them a mask of what
differs (MSG_ModelPartChanges) and the changed fields; a skin change sends
a mask of the skins that differ and those skins. A wide run sends each model
index as a varint in place of a byte.
==================
*/
void MSG_WriteModelParts (sizebuf_t *msg, const model_part_t *from, const model_part_t *to, qboolean wide)
{
	int		partmask, i, j, b, skinmask;

	partmask = 0;
	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
	{
		if (MSG_ModelPartChanges (&from[i], &to[i]))
			partmask |= 1<<i;
	}
	MSG_WriteByte (msg, partmask);

	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
	{
		if (!(partmask & (1<<i)))
			continue;
		b = MSG_ModelPartChanges (&from[i], &to[i]);
		MSG_WriteByte (msg, b);

		if (b & 1)
			MSG_WritePartIndex (msg, to[i].modelindex, wide);
		if (b & 2)
			MSG_WriteByte (msg, to[i].invisible_objects);
		if (b & 4)
		{
			skinmask = 0;
			for (j=0 ; j<MAX_MODELPART_OBJECTS ; j++)
			{
				if (to[i].skinnum[j] != from[i].skinnum[j])
					skinmask |= 1<<j;
			}
			MSG_WriteByte (msg, skinmask);
			for (j=0 ; j<MAX_MODELPART_OBJECTS ; j++)
			{
				if (skinmask & (1<<j))
					MSG_WriteByte (msg, to[i].skinnum[j]);
			}
		}
	}
}


/*
==================
MSG_ReadModelParts

Reads what MSG_WriteModelParts writes into the parts it was written against
==================
*/
void MSG_ReadModelParts (sizebuf_t *msg, model_part_t *to, qboolean wide)
{
	int			i, j;
	unsigned	partmask, submask, skinmask;

	partmask = MSG_ReadByte (msg);
	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
	{
		if (!(partmask & (1<<i)))
			continue;
		submask = MSG_ReadByte (msg);
		if (submask & 1)
			to[i].modelindex = MSG_ReadPartIndex (msg, wide);
		if (submask & 2)
			to[i].invisible_objects = MSG_ReadByte (msg);
		if (submask & 4)
		{
			skinmask = MSG_ReadByte (msg);
			for (j=0 ; j<MAX_MODELPART_OBJECTS ; j++)
			{
				if (skinmask & (1<<j))
					to[i].skinnum[j] = MSG_ReadByte (msg);
			}
		}
	}
}


/*
==================
MSG_WriteDeltaEntity

Writes part of a packetentities message.
Can delta from either a baseline or a previous packet_entity
==================
*/
void MSG_WriteDeltaEntity (entity_state_t *from, entity_state_t *to, sizebuf_t *msg, qboolean force, qboolean newentity, int closeorigin, int version)
{
	int				partmasko1, im, lightbitsj;
	int	bits1;

	if (!to->number)
		Com_Error (ERR_FATAL, "Unset entity number");
	if (to->number >= MAX_EDICTS)
		Com_Error (ERR_FATAL, "Entity number >= MAX_EDICTS");

// send an update
	bits1 = 0;

	if (to->number >= 256)
		bits1 |= U_NUMBER16;		// number8 is implicit otherwise

	if (to->origin[0] != from->origin[0])
		bits1 |= U_ORIGIN1;
	if (to->origin[1] != from->origin[1])
		bits1 |= U_ORIGIN2;
	if (to->origin[2] != from->origin[2])
		bits1 |= U_ORIGIN3;

	// Kingpin: a small step is sent as three bytes (see U_ORIGIN_BYTE)
	if (closeorigin && (bits1 & (U_ORIGIN1|U_ORIGIN2|U_ORIGIN3)) && VectorDistance (to->origin, from->origin) < 32)
		bits1 |= U_ORIGIN_BYTE;

	if ( to->angles[0] != from->angles[0] )
		bits1 |= U_ANGLE1;		
	if ( to->angles[1] != from->angles[1] )
		bits1 |= U_ANGLE2;
	if ( to->angles[2] != from->angles[2] )
		bits1 |= U_ANGLE3;
		
	if ( to->skinnum != from->skinnum )
	{
		if ((unsigned)to->skinnum < 256)
			bits1 |= U_SKIN8;
		else if ((unsigned)to->skinnum < 0x10000)
			bits1 |= U_SKIN16;
		else
			bits1 |= (U_SKIN8|U_SKIN16);
	}
		
	if ( to->frame != from->frame )
	{
		if (to->frame < 256)
			bits1 |= U_FRAME8;
		else
			bits1 |= U_FRAME16;
	}

	if ( to->effects != from->effects )
	{
		if (to->effects < 256)
			bits1 |= U_EFFECTS8;
		else if (to->effects < 0x8000)
			bits1 |= U_EFFECTS16;
		else
			bits1 |= U_EFFECTS16|U_EFFECTS8;
	}

	if ( to->renderfx != from->renderfx )
	{
		if (to->renderfx < 256)
			bits1 |= U_RENDERFX8;
		else if (0x8000 > to->renderfx)
			bits1 |= U_RENDERFX16;
		else
			bits1 |= U_RENDERFX8|U_RENDERFX16;
	}
	
	// renderfx2 travels with renderfx (the reader fills both from the same bits)
	if ( to->renderfx2 != from->renderfx2 )
	{
		if (to->renderfx2 < 256)
			bits1 |= U_RENDERFX8;
		else if (to->renderfx2 < 0x8000)
			bits1 |= U_RENDERFX16;
		else
			bits1 |= U_RENDERFX8|U_RENDERFX16;
	}

	if ( to->solid != from->solid )
		bits1 |= U_SOLID;

	// event is not delta compressed, just 0 compressed
	if ( to->event  )
		bits1 |= U_EVENT;
	
	if ( to->modelindex != from->modelindex )
		bits1 |= U_MODEL;
	partmasko1 = 0;
	if (!(to->modelindex == 255 && version >= 0x72))
	{
		if ( to->num_parts != from->num_parts)
			bits1 |= U_NUMPARTS;
		for (im=0 ; im<MAX_MODEL_PARTS ; im++)
		{
			if (MSG_ModelPartChanges (&from->model_parts[im], &to->model_parts[im]))
				partmasko1 |= 1<<im;
		}
		if (partmasko1)
			bits1 |= U_MODELPARTS;
	}
	else
	{
		// the custom player model: the weapon part (model_parts[3]) is sent as a single byte
		if ( to->model_parts[3].modelindex == 255 ||
			(from->model_parts[3].modelindex == 255 && to->model_parts[3].modelindex != from->model_parts[3].modelindex))
			bits1 |= U_MODEL3;
	}

	if ( to->sound != from->sound )
	{
		if (to->sound > 255)
			bits1 |= U_SOUND16;
		else
			bits1 |= U_SOUND;
	}

	if (newentity || (to->renderfx & RF_BEAM))
		bits1 |= U_OLDORIGIN;

	//
	// write the message
	//
	lightbitsj = MSG_ModelLightingBits (&to->model_lighting);
	if (lightbitsj != MSG_ModelLightingBits (&from->model_lighting))
		bits1 |= U_MODELLIGHTING;

	if (to->scale != from->scale)
		bits1 |= U_SCALE;

	//
	// write the message
	//
	if (!bits1 && !force)
		return;
	{
		if (bits1 & 0xff000000)
			bits1 |= U_MOREBITS3 | U_MOREBITS2 | U_MOREBITS1;
	else if (bits1 & 0x00ff0000)
			bits1 |= U_MOREBITS2 | U_MOREBITS1;
	else if (bits1 & 0x0000ff00)
			bits1 |= U_MOREBITS1;

	MSG_WriteByte (msg,	bits1&255 );

	if (bits1 & 0xff000000)
	{
		MSG_WriteByte (msg,	(bits1>>8)&255 );
		MSG_WriteByte (msg,	(bits1>>16)&255 );
		MSG_WriteByte (msg,	(bits1>>24)&255 );
	}
	else if (bits1 & 0x00ff0000)
	{
		MSG_WriteByte (msg,	(bits1>>8)&255 );
		MSG_WriteByte (msg,	(bits1>>16)&255 );
	}
	else if (bits1 & 0x0000ff00)
	{
		MSG_WriteByte (msg,	(bits1>>8)&255 );
	}

	//----------

	if (bits1 & U_NUMBER16)
		MSG_WriteShort (msg, to->number);
	else
		MSG_WriteByte (msg,	to->number);

	if (bits1 & U_MODEL)
		MSG_WriteByte (msg,	to->modelindex);
	if (bits1 & U_NUMPARTS)
		MSG_WriteByte (msg,	to->num_parts);
	if (bits1 & U_MODELPARTS)
		MSG_WriteModelParts (msg, from->model_parts, to->model_parts, false);
	if (bits1 & U_MODEL3)
		MSG_WriteByte (msg,	to->model_parts[3].modelindex);
	if (bits1 & U_FRAME8)
		MSG_WriteByte (msg, to->frame);
	if (bits1 & U_FRAME16)
		MSG_WriteShort (msg, to->frame);

	if ((bits1 & U_SKIN8) && (bits1 & U_SKIN16))		//used for laser colors
		MSG_WriteLong (msg, to->skinnum);
	else if (bits1 & U_SKIN8)
		MSG_WriteByte (msg, to->skinnum);
	else if (U_SKIN16 & bits1)
		MSG_WriteShort (msg, to->skinnum);


	if ( (bits1 & (U_EFFECTS8|U_EFFECTS16)) == (U_EFFECTS8|U_EFFECTS16) )
		MSG_WriteLong (msg, to->effects);
	else if (bits1 & U_EFFECTS8)
		MSG_WriteByte (msg, to->effects);
	else if (bits1 & U_EFFECTS16)
		MSG_WriteShort (msg, to->effects);

	if ( (bits1 & (U_RENDERFX8|U_RENDERFX16)) == (U_RENDERFX8|U_RENDERFX16) )
		MSG_WriteLong (msg, to->renderfx);
	else if (bits1 & U_RENDERFX8)
		MSG_WriteByte (msg, to->renderfx);
	else if (bits1 & U_RENDERFX16)
		MSG_WriteShort (msg, to->renderfx);

	if ( (U_RENDERFX8|U_RENDERFX16) == (bits1 & (U_RENDERFX8|U_RENDERFX16)) )
			MSG_WriteLong (msg, to->renderfx2);
		else if (bits1 & U_RENDERFX8)
			MSG_WriteByte (msg, to->renderfx2);
		else if (bits1 & U_RENDERFX16)
			MSG_WriteShort (msg, to->renderfx2);
	
		if (bits1 & U_ORIGIN_BYTE)
		{
			// the difference to the old origin in quarter units, biased by 128
			if (U_ORIGIN1 & bits1)
				MSG_WriteByte (msg, (int)((to->origin[0] - from->origin[0]) * 4.0 + 128.0f));
			if (bits1 & U_ORIGIN2)
				MSG_WriteByte (msg, (int)((to->origin[1] - from->origin[1]) * 4.0 + 128.0f));
			if (bits1 & U_ORIGIN3)
				MSG_WriteByte (msg, (int)((to->origin[2] - from->origin[2]) * 4.0 + 128.0));
		}
		else
		{
			if (bits1 & U_ORIGIN1)
		MSG_WriteCoord (msg, to->origin[0]);		
	if (bits1 & U_ORIGIN2)
		MSG_WriteCoord (msg, to->origin[1]);
	if (bits1 & U_ORIGIN3)
		MSG_WriteCoord (msg, to->origin[2]);
		}
	
		if (bits1 & U_ANGLE1)
		MSG_WriteAngle(msg, to->angles[0]);
	if (bits1 & U_ANGLE2)
		MSG_WriteAngle(msg, to->angles[1]);
	if (bits1 & U_ANGLE3)
		MSG_WriteAngle(msg, to->angles[2]);

	if (bits1 & U_OLDORIGIN)
	{
		MSG_WriteCoord (msg, to->old_origin[0]);
		MSG_WriteCoord (msg, to->old_origin[1]);
		MSG_WriteCoord (msg, to->old_origin[2]);
	}

	if (bits1 & U_SOUND)
		MSG_WriteByte (msg, to->sound);
	if (bits1 & U_SOUND16)
		MSG_WriteShort (msg, to->sound);

	if (bits1 & U_EVENT)
		MSG_WriteByte (msg, to->event);
	if (bits1 & U_SOLID)
		MSG_WriteShort (msg, to->solid);

	if (bits1 & U_SCALE)
		MSG_WriteByte (msg, (int)((to->scale + 1.0) * 127.0f));

	if (bits1 & U_MODELLIGHTING)
		MSG_WriteLong (msg, lightbitsj);
	}
}


//============================================================

//
// reading functions
//

// reads bytes from the start (an item reader left by a GAMEDATA parse is no longer used)
void MSG_BeginReading (sizebuf_t *msg)
{
	msg->readcount = 0;
	msg->item = NULL;
}

// returns -1 if no more characters are available
int MSG_ReadChar (sizebuf_t *msg_read)
{
	int	c;
	
	if (msg_read->item)
		return MSG_ItemInt (msg_read, MI_BYTE, 8, true);
	if (msg_read->readcount+1 > msg_read->cursize)
		c = -1;
	else
	{
		c = msg_read->data[msg_read->readcount];
		if (c > 127)
			c -= 256;		// the byte is signed
	}
	msg_read->readcount++;
	
	return c;
}

int MSG_ReadByte (sizebuf_t *msg_read)
{
	int	c;
	
	if (msg_read->item)
		return MSG_ItemInt (msg_read, MI_BYTE, 8, false);
	if (msg_read->readcount+1 > msg_read->cursize)
		c = -1;
	else
		c = (unsigned char)msg_read->data[msg_read->readcount];
	msg_read->readcount++;
	
	return c;
}

int MSG_ReadShort (sizebuf_t *msg_read)
{
	int	c;
	
	if (msg_read->item)
		return MSG_ItemInt (msg_read, MI_SHORT, 16, true);
	if (msg_read->readcount+2 > msg_read->cursize)
		c = -1;
	else		
		c = (short)(msg_read->data[msg_read->readcount]
		+ (msg_read->data[msg_read->readcount+1]<<8));
	
	msg_read->readcount += 2;
	
	return c;
}

int MSG_ReadLong (sizebuf_t *msg_read)
{
	int	c;
	
	if (msg_read->item)
		return MSG_ItemInt (msg_read, MI_LONG, 32, true);
	if (msg_read->readcount+4 > msg_read->cursize)
		c = -1;
	else
		c = (int)(msg_read->data[msg_read->readcount]
		+ (msg_read->data[msg_read->readcount+1]<<8)
		+ (msg_read->data[msg_read->readcount+2]<<16)
		+ ((unsigned)msg_read->data[msg_read->readcount+3]<<24));
	
	msg_read->readcount += 4;
	
	return c;
}

float MSG_ReadFloat (sizebuf_t *msg_read)
{
	union
	{
		byte	b[4];
		float	f;
		int	l;
	} dat;
	
	if (msg_read->item)
		return MSG_ItemFloat (msg_read);
	if (msg_read->readcount+4 > msg_read->cursize)
		dat.f = -1;
	else
	{
		dat.b[0] =	msg_read->data[msg_read->readcount];
		dat.b[1] =	msg_read->data[msg_read->readcount+1];
		dat.b[2] =	msg_read->data[msg_read->readcount+2];
		dat.b[3] =	msg_read->data[msg_read->readcount+3];
	}
	msg_read->readcount += 4;
	
	dat.l = LittleLong (dat.l);

	return dat.f;	
}

char *MSG_ReadString (sizebuf_t *msg_read)
{
	static char	string[2048];
	int		l,c;
	
	if (msg_read->item)
		return MSG_ItemString (msg_read, string, sizeof(string));
	l = 0;
	do
	{
		c = MSG_ReadChar (msg_read);
		if (c == -1 || c == 0)
			break;
		string[l] = c;
		l++;
	} while (l < sizeof(string)-1);
	
	string[l] = 0;
	
	return string;
}

char *MSG_ReadStringLine (sizebuf_t *msg_read)
{
	static char	string[2048];
	int		l,c;
	
	if (msg_read->item)
		MSG_ItemFail (msg_read);		// no GAMEDATA layout has it
	l = 0;
	do
	{
		c = MSG_ReadChar (msg_read);
		if (c == -1 || c == 0 || c == '\n')
			break;
		string[l] = c;
		l++;
	} while (l < sizeof(string)-1);
	
	string[l] = 0;
	
	return string;
}

float MSG_ReadCoord (sizebuf_t *msg_read)
{
	return MSG_ReadShort(msg_read) * (1.0/8);
}

void MSG_ReadPos (sizebuf_t *msg_read, vec3_t pos)
{
	if (msg_read->item)
	{
		MSG_ItemPos (msg_read, pos);
		return;
	}
	pos[0] = MSG_ReadShort(msg_read) * (1.0/8);
	pos[1] = MSG_ReadShort(msg_read) * (1.0/8);
	pos[2] = MSG_ReadShort(msg_read) * (1.0/8);
}

float MSG_ReadAngle (sizebuf_t *msg_read)
{
	if (msg_read->item)
		return MSG_ItemInt (msg_read, MI_ANGLE, 8, true) * (360.0/256);
	return MSG_ReadChar(msg_read) * (360.0/256);
}

float MSG_ReadAngle16 (sizebuf_t *msg_read)
{
	return SHORT2ANGLE(MSG_ReadShort(msg_read));
}

void MSG_ReadDeltaUsercmd (sizebuf_t *msg_read, usercmd_t *from, usercmd_t *move)
{
	int bits;

	memcpy (move, from, sizeof(*move));

	bits = MSG_ReadByte (msg_read);
		
// read current angles
	if (bits & CM_ANGLE1)
		move->angles[0] = MSG_ReadShort (msg_read);
	if (bits & CM_ANGLE2)
		move->angles[1] = MSG_ReadShort (msg_read);
	if (bits & CM_ANGLE3)
		move->angles[2] = MSG_ReadShort (msg_read);
		
// read movement
	if (bits & CM_FORWARD)
		move->forwardmove = MSG_ReadShort (msg_read);
	if (bits & CM_SIDE)
		move->sidemove = MSG_ReadShort (msg_read);
	if (bits & CM_UP)
		move->upmove = MSG_ReadShort (msg_read);
	
// read buttons
	if (bits & CM_BUTTONS)
		move->buttons = MSG_ReadByte (msg_read);

	if (bits & CM_IMPULSE)
		move->impulse = MSG_ReadByte (msg_read);

// read time to run command
	move->msec = MSG_ReadByte (msg_read);

// read the light level
	move->lightlevel = MSG_ReadByte (msg_read);
}


void MSG_ReadData (sizebuf_t *msg_read, void *data, int len)
{
	int		i;

	if (msg_read->item)
		MSG_ItemFail (msg_read);		// no GAMEDATA layout has it
	for (i=0 ; i<len ; i++)
		((byte *)data)[i] = MSG_ReadByte (msg_read);
}


//===========================================================================

void SZ_Init (sizebuf_t *buf, byte *data, int length)
{
	memset (buf, 0, sizeof(*buf));
	buf->data = data;
	buf->maxsize = length;
}

void SZ_Clear (sizebuf_t *buf)
{
	buf->cursize = 0;
	buf->overflowed = false;
	if (buf->log)
	{
		buf->log->count = 0;
		buf->log->unusable = false;
	}
}

// bytes written into a buffer with a log by other means than an MSG_Write call: its items no longer match its bytes
static void SZ_Unlogged (sizebuf_t *buf)
{
	if (buf->log)
		buf->log->unusable = true;
}

void *SZ_GetSpace (sizebuf_t *buf, int length)
{
	void	*data;
	
	if (buf->cursize + length > buf->maxsize)
	{
		if (!buf->allowoverflow)
			Com_Error (ERR_FATAL, "SZ_GetSpace: overflow without allowoverflow set\n(Cursize = %i, Requested = %i, Max = %i)", buf->cursize, length, buf->maxsize);
		
		if (length > buf->maxsize)
			Com_Error (ERR_FATAL, "SZ_GetSpace: %i is > full buffer size", length);
			
		Com_Printf ("SZ_GetSpace: overflow\n");
		SZ_Clear (buf); 
		buf->overflowed = true;
		SZ_Unlogged (buf);
	}

	data = buf->data + buf->cursize;
	buf->cursize += length;
	
	return data;
}

void SZ_Write (sizebuf_t *buf, void *data, int length)
{
	if (length == 0)		// memcpy needs valid pointers even for no bytes; callers may pass no data
		return;
	memcpy (SZ_GetSpace(buf,length),data,length);		
	SZ_Unlogged (buf);
}

void SZ_Print (sizebuf_t *buf, char *data)
{
	int		len;
	
	len = strlen(data)+1;
	SZ_Unlogged (buf);

	if (buf->cursize)
	{
		if (buf->data[buf->cursize-1])
			memcpy ((byte *)SZ_GetSpace(buf, len),data,len); // no trailing 0
		else
			memcpy ((byte *)SZ_GetSpace(buf, len-1)-1,data,len); // write over trailing 0
	}
	else
		memcpy ((byte *)SZ_GetSpace(buf, len),data,len);
}
