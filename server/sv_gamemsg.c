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

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

// sv_gamemsg.c -- the messages between the engine and the 32-bit game host (sv_gamehost.h), compiled into both

#define KPLOG_AREA	LA_SERVER		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "sv_gamehost.h"
#include <stddef.h>

#define	GH_MAX_MESSAGE	0x10000000		// larger than any map file; a longer length is a damaged message

/*
========================================================================

WRITING

========================================================================
*/

static void GH_Reserve (ghmsg_t *msg, int size)
{
	byte	*data;

	if (size <= msg->maxsize)
		return;
	size += size / 2 + 4096;
	data = realloc (msg->data, size);
	if (!data)
		Com_Error (ERR_FATAL, "GH_Reserve: failed on allocation of %i bytes", size);
	msg->data = data;
	msg->maxsize = size;
}

void GH_Clear (ghmsg_t *msg)
{
	GH_Reserve (msg, sizeof(ghheader_t));
	msg->cursize = msg->readcount = sizeof(ghheader_t);
}

void GH_PutData (ghmsg_t *msg, const void *data, int length)
{
	GH_Reserve (msg, msg->cursize + length);
	memcpy (msg->data + msg->cursize, data, length);
	msg->cursize += length;
}

void GH_PutInt (ghmsg_t *msg, int i)
{
	GH_PutData (msg, &i, sizeof(i));
}

void GH_PutFloat (ghmsg_t *msg, float f)
{
	GH_PutData (msg, &f, sizeof(f));
}

void GH_PutString (ghmsg_t *msg, const char *s)
{
	int		length = s ? (int)strlen (s) + 1 : 0;

	GH_PutInt (msg, length);
	if (s)
		GH_PutData (msg, s, length);
}

void GH_PutVector (ghmsg_t *msg, const float *v)
{
	GH_PutInt (msg, v != NULL);
	if (v)
		GH_PutData (msg, v, sizeof(vec3_t));
}

/*
========================================================================

READING

========================================================================
*/

void *GH_GetData (ghmsg_t *msg, int length)
{
	byte	*data = msg->data + msg->readcount;

	if (length < 0 || length > msg->cursize - msg->readcount)
		Com_Error (ERR_FATAL, "Game host: damaged message");
	msg->readcount += length;
	return data;
}

int GH_GetInt (ghmsg_t *msg)
{
	int		i;

	memcpy (&i, GH_GetData (msg, sizeof(i)), sizeof(i));
	return i;
}

float GH_GetFloat (ghmsg_t *msg)
{
	float	f;

	memcpy (&f, GH_GetData (msg, sizeof(f)), sizeof(f));
	return f;
}

char *GH_GetString (ghmsg_t *msg)
{
	int		length = GH_GetInt (msg);
	char	*s;

	if (!length)
		return NULL;
	s = GH_GetData (msg, length);
	if (s[length - 1])
		Com_Error (ERR_FATAL, "Game host: damaged message");
	return s;
}

float *GH_GetVector (ghmsg_t *msg, vec3_t v)
{
	if (!GH_GetInt (msg))
		return NULL;
	memcpy (v, GH_GetData (msg, sizeof(vec3_t)), sizeof(vec3_t));
	return v;
}

/*
========================================================================

EDICTS AND CLIENTS

The structures hold pointers, so their layouts differ between the two programs. Between the pointers they are the same:
a message carries those runs of fields.

========================================================================
*/

typedef struct
{
	int		offset, length;
} ghrun_t;

#define	RUN(type, first, last)	{ offsetof (type, first), \
	offsetof (type, last) + sizeof(((type *)0)->last) - offsetof (type, first) }

static const ghrun_t	gh_part_runs[] = {
	RUN (model_part_t, modelindex, object_bounds),
	RUN (model_part_t, baseskin, hit_scale),
	{ 0, 0 }
};

static const ghrun_t	gh_edict_runs[] = {
	RUN (edict_t, s.number, s.num_parts),
	RUN (edict_t, s.model_lighting, s.last_lighting_vec_update_pos),
	RUN (edict_t, s.last_time, s.scale),
	RUN (edict_t, inuse, linkcount),
	RUN (edict_t, num_clusters, clipmask),
	RUN (edict_t, voice_pitch, voice_pitch),
	{ 0, 0 }
};

static const ghrun_t	gh_client_runs[] = {
	RUN (gclient_t, ps.pmove, ps.num_parts),
	RUN (gclient_t, ps.weapon_usage, ps.weapon_usage),
	RUN (gclient_t, ping, ping),
	{ 0, 0 }
};

static void GH_PutRuns (ghmsg_t *msg, const void *base, const ghrun_t *run)
{
	for ( ; run->length ; run++)
		GH_PutData (msg, (const byte *)base + run->offset, run->length);
}

static void GH_GetRuns (ghmsg_t *msg, void *base, const ghrun_t *run)
{
	for ( ; run->length ; run++)
		memcpy ((byte *)base + run->offset, GH_GetData (msg, run->length), run->length);
}

static int GH_RunSize (const ghrun_t *run)
{
	int		size = 0;

	for ( ; run->length ; run++)
		size += run->length;
	return size;
}

void GH_PutEdict (ghmsg_t *msg, const edict_t *ent)
{
	int		i;

	GH_PutRuns (msg, ent, gh_edict_runs);
	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
		GH_PutRuns (msg, &ent->s.model_parts[i], gh_part_runs);
}

void GH_GetEdict (ghmsg_t *msg, edict_t *ent)
{
	int		i;

	GH_GetRuns (msg, ent, gh_edict_runs);
	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
		GH_GetRuns (msg, &ent->s.model_parts[i], gh_part_runs);
}

void GH_PutClient (ghmsg_t *msg, const gclient_t *client)
{
	int		i;

	GH_PutRuns (msg, client, gh_client_runs);
	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
		GH_PutRuns (msg, &client->ps.model_parts[i], gh_part_runs);
}

void GH_GetClient (ghmsg_t *msg, gclient_t *client)
{
	int		i;

	GH_GetRuns (msg, client, gh_client_runs);
	for (i=0 ; i<MAX_MODEL_PARTS ; i++)
		GH_GetRuns (msg, &client->ps.model_parts[i], gh_part_runs);
}

int GH_StateSize (void)
{
	return GH_RunSize (gh_edict_runs) + GH_RunSize (gh_client_runs) + 2 * MAX_MODEL_PARTS * GH_RunSize (gh_part_runs);
}

/*
========================================================================

SENDING AND RECEIVING

========================================================================
*/

qboolean GH_Send (ghmsg_t *msg, ghkind_t kind)
{
	ghheader_t	header;

	header.kind = kind;
	header.length = msg->cursize - sizeof(header);
	memcpy (msg->data, &header, sizeof(header));
	return GH_Write (msg->data, msg->cursize);
}

qboolean GH_Receive (ghmsg_t *msg, ghkind_t *kind)
{
	ghheader_t	header;

	GH_Clear (msg);
	if (!GH_Read (&header, sizeof(header)) || header.length < 0 || header.length > GH_MAX_MESSAGE)
		return false;
	GH_Reserve (msg, sizeof(header) + header.length);
	if (!GH_Read (msg->data + sizeof(header), header.length))
		return false;
	msg->cursize = sizeof(header) + header.length;
	*kind = header.kind;
	return true;
}
