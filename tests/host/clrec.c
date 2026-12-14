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
/*
 * clrec.c: the client-state log. What the client rebuilds from the server's datagrams, read from its own variables
 * after each datagram it parsed, after each datagram it sent and after each frame, and written as text, one record per
 * line (tests/README.md, "The client-state log"):
 *   clrec 1, host os= arch= cc= protocol=      the header
 *   pkt <seq> rel= ack= relack= len= [refused=1] dropped=    a datagram the client read (refused=1: the netchan's
 *                                              incoming sequence is not its sequence after it; pkt oob "<text>": out of band)
 *   print "<text>"                             what the client printed while it parsed the datagram
 *   cs <index> "<string>"                      a configstring that changed
 *   base <number> field=...                    an entity baseline's fields that changed
 *   layout "<text>", inv <item>=<count>...     the layout and the inventory items that changed
 *   frame <serverframe> delta= time= valid= nents= suppress= areabits=     a new server frame
 *   ps field=...                               the frame's player state fields that changed
 *   e <number> field=...                       an entity of the frame: the fields that changed since it was last written
 *                                              (an entity that was not in the last frame is written even if none did)
 *   x <number>                                 an entity of the last frame that is not in this one
 *   c <serverframe>                            the end of the frame
 *   out <seq> rel= ack= relack= len= sha= [cmd field=...]      a datagram the client sent, with its move command
 *   tick <n> state= time= lerp= pred_org= pred_ang= pred_err= step= view_org= view_ang= [refdef= ... calls=]
 *                                              after each frame; the null renderer's section hashes of the frame drawn
 * Fields are written by name from the tables below (rrtext.h's form: floats with %.9g, which gives the bits back).
 * The network carries the parsed state exactly; tick lines hold what the client computes from it in floating point
 * (prediction, interpolation) and what it gives the renderer.
 */
#include "../../client/client.h"
#include "../../qcommon/sha256.h"
#include "../replay/rrtext.h"
#include "host.h"

#if defined (__x86_64__) || defined (_M_X64)
#define HOST_ARCH	"x86_64"
#elif defined (__i386__) || defined (_M_IX86)
#define HOST_ARCH	"x86"
#elif defined (__aarch64__) || defined (_M_ARM64)
#define HOST_ARCH	"arm64"
#else
#define HOST_ARCH	"other"
#endif

#if defined (__clang__)
#define HOST_CC		"clang"
#elif defined (__GNUC__)
#define HOST_CC		"gcc"
#elif defined (_MSC_VER)
#define HOST_CC		"msvc"
#else
#define HOST_CC		"other"
#endif

#define OOB_TEXT	256		// the most of an out-of-band datagram's text written

// ---- the field tables ----

// a model part as the network carries it (object_bounds, baseskin, hitpoints and hit_scale stay on the server)
#define MODEL_PART(st, i) \
	RRN (st, "mp" #i ".modelindex", model_parts[i].modelindex, RR_I32, 1), \
	RRN (st, "mp" #i ".invisible_objects", model_parts[i].invisible_objects, RR_U8, 1), \
	RRN (st, "mp" #i ".skinnum", model_parts[i].skinnum, RR_U8, MAX_MODELPART_OBJECTS)
#define MODEL_PARTS(st) \
	MODEL_PART (st, 0), MODEL_PART (st, 1), MODEL_PART (st, 2), MODEL_PART (st, 3), \
	MODEL_PART (st, 4), MODEL_PART (st, 5), MODEL_PART (st, 6), MODEL_PART (st, 7)

// what the network carries and the model lighting the client takes from it; not the client's own scratch
// (flamejunc_head, flamejunc_head2, last_time, prev_last_time, broken_flag) nor the server's (last_lighting_*)
static const rr_field_t entity_fields[] =
{
	RRF (entity_state_t, origin, RR_F32, 3),
	RRF (entity_state_t, angles, RR_F32, 3),
	RRF (entity_state_t, old_origin, RR_F32, 3),
	RRF (entity_state_t, modelindex, RR_I32, 1),
	RRF (entity_state_t, frame, RR_I32, 1),
	RRF (entity_state_t, skinnum, RR_I32, 1),
	RRF (entity_state_t, effects, RR_I32, 1),
	RRF (entity_state_t, renderfx, RR_I32, 1),
	RRF (entity_state_t, solid, RR_I32, 1),
	RRF (entity_state_t, sound, RR_I32, 1),
	RRF (entity_state_t, event, RR_I32, 1),
	RRF (entity_state_t, renderfx2, RR_I32, 1),
	RRF (entity_state_t, num_parts, RR_I32, 1),
	MODEL_PARTS (entity_state_t),
	RRN (entity_state_t, "ml.light_indexes", model_lighting.light_indexes, RR_I32, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_state_t, "ml.light_vecs", model_lighting.light_vecs, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRN (entity_state_t, "ml.light_colors", model_lighting.light_colors, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRN (entity_state_t, "ml.light_intensities", model_lighting.light_intensities, RR_F32, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_state_t, "ml.light_styles", model_lighting.light_styles, RR_U8, MAX_MODEL_DIR_LIGHTS),
	RRN (entity_state_t, "ml.num_dir_lights", model_lighting.num_dir_lights, RR_I32, 1),
	RRN (entity_state_t, "ml.light_orgs", model_lighting.light_orgs, RR_F32, MAX_MODEL_DIR_LIGHTS * 3),
	RRF (entity_state_t, alpha, RR_F32, 1),
	RRF (entity_state_t, scale, RR_F32, 1),
	{ NULL }
};

static const rr_field_t player_fields[] =
{
	RRN (player_state_t, "pm_type", pmove.pm_type, RR_I32, 1),
	RRN (player_state_t, "origin", pmove.origin, RR_I16, 3),
	RRN (player_state_t, "velocity", pmove.velocity, RR_I16, 3),
	RRN (player_state_t, "pm_flags", pmove.pm_flags, RR_U8, 1),
	RRN (player_state_t, "pm_time", pmove.pm_time, RR_U8, 1),
	RRN (player_state_t, "gravity", pmove.gravity, RR_I16, 1),
	RRN (player_state_t, "delta_angles", pmove.delta_angles, RR_I16, 3),
	RRN (player_state_t, "runscale", pmove.runscale, RR_U8, 1),
	RRF (player_state_t, viewangles, RR_F32, 3),
	RRF (player_state_t, viewoffset, RR_F32, 3),
	RRF (player_state_t, kick_angles, RR_F32, 3),
	RRF (player_state_t, gunangles, RR_F32, 3),
	RRF (player_state_t, gunoffset, RR_F32, 3),
	RRF (player_state_t, gunindex, RR_I32, 1),
	RRF (player_state_t, gunframe, RR_I32, 1),
	RRF (player_state_t, blend, RR_F32, 4),
	RRF (player_state_t, fov, RR_F32, 1),
	RRF (player_state_t, rdflags, RR_I32, 1),
	RRF (player_state_t, stats, RR_I16, MAX_STATS),
	RRF (player_state_t, num_parts, RR_I32, 1),
	MODEL_PARTS (player_state_t),
	RRF (player_state_t, weapon_usage, RR_I32, 1),
	{ NULL }
};

static const rr_field_t usercmd_fields[] =
{
	RRF (usercmd_t, msec, RR_U8, 1),
	RRF (usercmd_t, buttons, RR_U8, 1),
	RRF (usercmd_t, angles, RR_I16, 3),
	RRF (usercmd_t, forwardmove, RR_I16, 1),
	RRF (usercmd_t, sidemove, RR_I16, 1),
	RRF (usercmd_t, upmove, RR_I16, 1),
	RRF (usercmd_t, impulse, RR_U8, 1),
	RRF (usercmd_t, lightlevel, RR_U8, 1),
	{ NULL }
};

// ---- what was last written ----

typedef struct
{
	int			serverframe, servertime;
	qboolean	valid;
} frame_key_t;

static FILE				*out;
static rr_buf_t			buf;
static int				ticks;

static qboolean			pending;				// a datagram was read and has not been written yet
static byte				pending_head[8];
static int				pending_len;
static char				pending_oob[OOB_TEXT];
static rr_buf_t			prints;					// what the client printed while it parsed it

static char				cs_seen[MAX_CONFIGSTRINGS + 1][MAX_QPATH];	// a row of zeros ends the last one
static entity_state_t	base_seen[MAX_EDICTS];
static char				layout_seen[sizeof (cl.layout)];
static int				inventory_seen[MAX_ITEMS];
static frame_key_t		frame_seen;
static player_state_t	ps_seen;
static entity_state_t	ent_seen[MAX_EDICTS];
static qboolean			in_frame[MAX_EDICTS];	// in the last frame written

// a datagram's 32-bit word at p
static int Long (const byte *p)
{
	int		v;

	memcpy (&v, p, sizeof (v));
	return LittleLong (v);
}

static void Flush (void)
{
	fwrite (buf.p, 1, buf.len, out);
	buf.len = 0;
}

// the text of an out-of-band datagram (after its 0xffffffff), as far as its first zero byte
static void OobText (const byte *data, int len, char *text)
{
	int		n = len - 4 < OOB_TEXT - 1 ? len - 4 : OOB_TEXT - 1;

	memcpy (text, data + 4, n > 0 ? n : 0);
	text[n > 0 ? n : 0] = 0;
}

// " <seq> rel= ack= relack=" from a sequenced datagram's header
static void SequenceNumbers (const byte *data)
{
	int		seq = Long (data), ack = Long (data + 4);

	RR_Printf (&buf, " %d rel=%d ack=%d relack=%d", seq & ~(1u << 31), (unsigned)seq >> 31, ack & ~(1u << 31),
		(unsigned)ack >> 31);
}

static void Configstrings (void)
{
	int		i;

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		if (!strcmp (cl.configstrings[i], cs_seen[i]))
			continue;
		RR_Printf (&buf, "cs %d ", i);
		RR_PutString (&buf, cl.configstrings[i]);
		RR_Printf (&buf, "\n");
		memcpy (cs_seen[i], cl.configstrings[i], sizeof (cs_seen[i]));
	}
}

// a structure's changed fields as a line "<tag><fields>"; with always, the line is written even when none changed
static void ChangedLine (const char *tag, const rr_field_t *fields, const void *now, void *seen, size_t size,
	qboolean always)
{
	size_t	start = buf.len;

	RR_Printf (&buf, "%s", tag);
	if (RR_PutChanged (&buf, fields, now, seen, NULL) || always)
		RR_Printf (&buf, "\n");
	else
		buf.len = start;
	memcpy (seen, now, size);
}

static void Baselines (void)
{
	char	tag[16];
	int		i;

	// equal bytes are equal fields; unequal bytes (padding too) go to the field compare
	for (i = 0; i < MAX_EDICTS; i++)
	{
		if (!memcmp (&cl_entities[i].baseline, &base_seen[i], sizeof (base_seen[i])))	// NOLINT(bugprone-suspicious-memory-comparison,cert-exp42-c,cert-flp37-c)
			continue;
		snprintf (tag, sizeof (tag), "base %d", i);
		ChangedLine (tag, entity_fields, &cl_entities[i].baseline, &base_seen[i], sizeof (base_seen[i]), false);
	}
}

static void LayoutAndInventory (void)
{
	int		i;
	size_t	start;

	if (strcmp (cl.layout, layout_seen))
	{
		RR_Printf (&buf, "layout ");
		RR_PutString (&buf, cl.layout);
		RR_Printf (&buf, "\n");
		memcpy (layout_seen, cl.layout, sizeof (layout_seen));
	}

	start = buf.len;
	RR_Printf (&buf, "inv");
	for (i = 0; i < MAX_ITEMS; i++)
		if (cl.inventory[i] != inventory_seen[i])
		{
			inventory_seen[i] = cl.inventory[i];
			RR_Printf (&buf, " %d=%d", i, cl.inventory[i]);
		}
	if (buf.len - start > 3)
		RR_Printf (&buf, "\n");
	else
		buf.len = start;
}

// the frame the client holds, when it is not the one last written
static void Frame (void)
{
	static qboolean	in_now[MAX_EDICTS];
	frame_key_t		key = { cl.frame.serverframe, cl.frame.servertime, cl.frame.valid };
	entity_state_t	*s;
	char			tag[16];
	int				i, n;

	if (!memcmp (&key, &frame_seen, sizeof (key)))
		return;
	frame_seen = key;

	RR_Printf (&buf, "frame %d delta=%d time=%d valid=%d nents=%d suppress=%d areabits=", cl.frame.serverframe,
		cl.frame.deltaframe, cl.frame.servertime, cl.frame.valid, cl.frame.num_entities, cl.surpressCount);
	for (i = 0; i < MAX_MAP_AREAS / 8; i++)
		RR_Printf (&buf, "%02x", cl.frame.areabits[i]);
	RR_Printf (&buf, "\n");
	ChangedLine ("ps", player_fields, &cl.frame.playerstate, &ps_seen, sizeof (ps_seen), false);

	memset (in_now, 0, sizeof (in_now));
	for (i = 0; i < cl.frame.num_entities; i++)
	{
		s = &cl_parse_entities[(cl.frame.parse_entities + i) & (MAX_PARSE_ENTITIES - 1)];
		n = s->number;
		if (n < 0 || n >= MAX_EDICTS)
			continue;
		snprintf (tag, sizeof (tag), "e %d", n);
		ChangedLine (tag, entity_fields, s, &ent_seen[n], sizeof (ent_seen[n]), !in_frame[n]);
		in_now[n] = true;
	}
	for (i = 0; i < MAX_EDICTS; i++)
		if (in_frame[i] && !in_now[i])
			RR_Printf (&buf, "x %d\n", i);
	memcpy (in_frame, in_now, sizeof (in_frame));
	RR_Printf (&buf, "c %d\n", cl.frame.serverframe);
}

// what changed since the last call: the datagram read before it, then the client's state
static void Changes (void)
{
	if (pending)
	{
		pending = false;
		if (pending_oob[0])
		{
			RR_Printf (&buf, "pkt oob ");
			RR_PutString (&buf, pending_oob);
		}
		else
		{
			RR_Printf (&buf, "pkt");
			SequenceNumbers (pending_head);
			RR_Printf (&buf, " len=%d", pending_len);
			if ((Long (pending_head) & ~(1u << 31)) != cls.netchan.incoming_sequence)
				RR_Printf (&buf, " refused=1");
			RR_Printf (&buf, " dropped=%d", cls.netchan.dropped);
		}
		RR_Printf (&buf, "\n");
		RR_Printf (&buf, "%.*s", (int)prints.len, prints.p ? prints.p : "");
		prints.len = 0;
	}
	Configstrings ();
	Baselines ();
	LayoutAndInventory ();
	Frame ();
}

// ---- the host's hooks ----

void Clrec_Open (FILE *f)
{
	out = f;
	RR_Printf (&buf, "clrec 1\nhost os=%s arch=%s cc=%s protocol=%d\n", host_os, HOST_ARCH, HOST_CC, PROTOCOL_VERSION);
	Flush ();
}

void Clrec_Close (void)
{
	free (buf.p);
	free (prints.p);
	memset (&buf, 0, sizeof (buf));
	memset (&prints, 0, sizeof (prints));
	out = NULL;
}

// The client asks for its next datagram: the one before is parsed.
void Clrec_Parsed (void)
{
	if (!out)
		return;
	Changes ();
	Flush ();
}

void Clrec_Received (const void *data, int len)
{
	if (!out)
		return;
	pending = true;
	pending_len = len;
	memset (pending_head, 0, sizeof (pending_head));
	memcpy (pending_head, data, len < 8 ? len : 8);
	pending_oob[0] = 0;
	if (len >= 4 && Long (data) == -1)
		OobText (data, len, pending_oob);
}

void Clrec_Sent (const void *data, int len)
{
	const byte	*d = data;
	char		hex[SHA256_HEX], text[OOB_TEXT];
	int			at;

	if (!out)
		return;
	if (len >= 4 && Long (d) == -1)
	{
		OobText (d, len, text);
		RR_Printf (&buf, "out oob ");
		RR_PutString (&buf, text);
		RR_Printf (&buf, "\n");
		Flush ();
		return;
	}
	if (len < 10)
		return;

	SHA256_Of (data, len, hex);
	hex[16] = 0;
	RR_Printf (&buf, "out");
	SequenceNumbers (d);
	RR_Printf (&buf, " len=%d sha=%s", len, hex);
	// after the header and the qport, the reliable message if it carries one, then the unreliable part
	at = 10 + ((unsigned)Long (d) >> 31 ? cls.netchan.reliable_length : 0);
	if (at < len && d[at] == clc_move)
	{
		RR_Printf (&buf, " cmd");
		RR_PutStruct (&buf, usercmd_fields,
			&cl.cmds[Long (d) & (CMD_BACKUP - 1)], NULL, NULL);
	}
	RR_Printf (&buf, "\n");
	Flush ();
}

// console text while a datagram is parsed
void Clrec_Print (const char *text)
{
	if (!out || !pending)
		return;
	RR_Printf (&prints, "print ");
	RR_PutString (&prints, text);
	RR_Printf (&prints, "\n");
}

void Clrec_Tick (void)
{
	const char	*ref = Null_FrameDigest ();

	if (!out)
		return;
	Changes ();
	RR_Printf (&buf, "tick %d state=%d time=%d lerp=%.9g", ++ticks, cls.state, cl.time, cl.lerpfrac);
	RR_Printf (&buf, " pred_org=%.9g,%.9g,%.9g", cl.predicted_origin[0], cl.predicted_origin[1], cl.predicted_origin[2]);
	RR_Printf (&buf, " pred_ang=%.9g,%.9g,%.9g", cl.predicted_angles[0], cl.predicted_angles[1], cl.predicted_angles[2]);
	RR_Printf (&buf, " pred_err=%.9g,%.9g,%.9g", cl.prediction_error[0], cl.prediction_error[1],
		cl.prediction_error[2]);
	RR_Printf (&buf, " step=%.9g view_org=%.9g,%.9g,%.9g", cl.predicted_step, cl.refdef.vieworg[0],
		cl.refdef.vieworg[1], cl.refdef.vieworg[2]);
	RR_Printf (&buf, " view_ang=%.9g,%.9g,%.9g%s\n", cl.refdef.viewangles[0], cl.refdef.viewangles[1],
		cl.refdef.viewangles[2], ref ? ref : "");
	Flush ();
}
