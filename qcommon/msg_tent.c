/*
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
#include "qcommon.h"
#include "msg_tent.h"

// what each temporary entity carries after its type, in message order: p a position, d a direction, b a byte, s a short,
// a an angle. No row: a type the decoder refuses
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

// reads one temporary entity, from its type byte on. false: a type with no row, and only the type byte was read
qboolean MSG_ReadTEnt (sizebuf_t *msg, tent_t *te)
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

// reads one muzzle flash. false: the entity number is out of range, and the weapon byte was not read
qboolean MSG_ReadMuzzleFlash (sizebuf_t *msg, mflash_t *mf)
{
	memset (mf, 0, sizeof(*mf));
	mf->entity = MSG_ReadShort (msg);
	if (mf->entity < 1 || mf->entity >= MAX_EDICTS)
		return false;
	mf->weapon = MSG_ReadByte (msg);
	return true;
}

// reads one sound message from its flags byte on. false: the message ends before its last field
qboolean MSG_ReadSound (sizebuf_t *msg, msgk_sound_t *s)
{
	int		flags, channel;

	memset (s, 0, sizeof(*s));
	flags = MSG_ReadByte (msg);
	s->index = MSG_ReadByte (msg);

	if (flags & SND_VOLUME)
		s->volume = MSG_ReadByte (msg) / 255.0;
	else
		s->volume = DEFAULT_SOUND_PACKET_VOLUME;

	if (flags & SND_ATTENUATION)
		s->attenuation = MSG_ReadByte (msg) / 64.0;
	else
		s->attenuation = DEFAULT_SOUND_PACKET_ATTENUATION;

	if (flags & SND_OFFSET)
		s->offset = MSG_ReadByte (msg) / 1000.0;
	else if (flags & SND_OFFSET_NEG)
	{
		s->offset = MSG_ReadByte (msg) / 64.0;
		s->offset *= -1.0;
	}

	if (flags & SND_ENT)
	{	// entity relative
		channel = MSG_ReadShort (msg);
		s->entity = channel >> 3;
		s->channel = channel & 7;
	}

	if (flags & SND_POS)
	{	// positioned in space
		MSG_ReadPos (msg, s->origin);
		s->flags = MSGK_SOUND_POSITIONED;
	}
	return msg->readcount <= msg->cursize;
}

int MSG_ConfigstringRoom (int cs)
{
	if (cs >= CS_STATUSBAR && cs < CS_AIRACCEL)
		return (CS_AIRACCEL - cs) * MAX_QPATH;
	return MAX_QPATH;
}
