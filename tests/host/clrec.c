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
 *   kpkt in|out len= head=                     a KPNP datagram (not connectionless, while a KPNP connection is open) in place
 *                                              of pkt or out: its length, and the hash of its flags byte and sequence
 *                                              (the connection identifier between them is random); cldiff.py keeps
 *                                              these lines out of the state hashes
 *   print "<text>"                             what the client printed while it parsed the datagram
 *   cs <index> "<string>"                      a configstring that changed
 *   base <number> field=...                    an entity baseline's fields that changed
 *   layout "<text>", inv <item>=<count>...     the layout and the inventory items that changed
 *   hud <id> kind= ..., hudslot <id> <n> ..., hudgone <id>     a HUD element (game/kp_hud.h) or a slot of it that
 *                                              changed, and an element the client no longer holds
 *   frame <serverframe> delta= time= valid= nents= suppress= areabits= [areabytes=] [pmw=]     a new server frame;
 *                                              pmw=: the player's position in eighths when it is beyond 16 bits (past
 *                                              4,096 units, on a wide level)
 *   ps field=...                               the frame's player state fields that changed
 *   e <number> field=...                       an entity of the frame: the fields that changed since it was last written
 *                                              (an entity that was not in the last frame is written even if none did);
 *                                              dir=<set>,<pitch>,<yaw> when the entity's direction (cl_entdirs, kept
 *                                              by KPNP frames) changed since it was last written, dir=- when it went
 *                                              to none; an entity that never had one writes no dir;
 *                                              shape=<kind>,<mins>,<maxs> (three numbers each, and for a capsule its
 *                                              ends a and b after them) when its own collision shape
 *                                              (cl_parse_shapes) changed, shape=- when it went to none; an
 *                                              entity that never had one writes no shape; partlayout=<n> when its
 *                                              part layout number (cl_entlayouts) changed, 0 for none; an entity
 *                                              that never had one writes no partlayout
 *   x <number>                                 an entity of the last frame that is not in this one
 *   c <serverframe>                            the end of the frame
 *   out <seq> rel= ack= relack= len= sha= [cmd field=...]      a datagram the client sent, with its move command
 *                                              (out oob "<text>": out of band; in both the userinfo "ver" is '#'s)
 *   tick <n> state= time= lerp= pred_org= pred_ang= pred_err= step= view_org= view_ang= [hudstat=] [refdef= ... calls=]
 *                                              after each frame; the null renderer's section hashes of the frame drawn;
 *                                              hudstat=<stat>,<value>,<level>, once for each stat a binding gives in
 *                                              this frame, in stat order: the stat, the value the layout reads for it
 *                                              and its level (-1 for a number)
 * Fields are written by name from the tables of rrfields.h (rrtext.h's form: floats with %.9g, which gives the bits
 * back). The network carries the parsed state exactly; tick lines hold what the client computes from it in floating
 * point (prediction, interpolation) and what it gives the renderer.
 */
#include "../../client/client.h"
#include "../../qcommon/sha256.h"
#include "../replay/rrtext.h"
#include "../replay/rrfields.h"
#include "host.h"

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
static qboolean			pending_kpnp;			// ... and it is a KPNP datagram
static byte				pending_head[8];
static int				pending_len;
static char				pending_oob[OOB_TEXT];
static rr_buf_t			prints;					// what the client printed while it parsed it

static char				cs_seen[MAX_CONFIGSTRINGS + 1][MAX_QPATH];	// a row of zeros ends the last one
static entity_state_t	base_seen[MAX_EDICTS];
static char				layout_seen[sizeof (cl.layout)];
static int				inventory_seen[MAX_ITEMS];
static hudset_t			hud_seen;				// the HUD elements as the log last wrote them
static frame_key_t		frame_seen;
static player_state_t	ps_seen;
static entity_state_t	ent_seen[MAX_EDICTS];
static entdir_t			dir_seen[MAX_EDICTS];	// the direction last written (none: not set)
static cmentshape_t		shape_seen[MAX_EDICTS];	// the shape last written (none: kind CM_ENTSHAPE_NONE)
static byte				partlayout_seen[MAX_EDICTS];	// the part layout number last written (0: none)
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

// the text of an out-of-band datagram (after its 0xffffffff), as far as its first zero byte; returns how many bytes
// it copied
static int OobText (const byte *data, int len, char *text)
{
	int		n = len - 4 < OOB_TEXT - 1 ? len - 4 : OOB_TEXT - 1;

	if (n < 0)
		n = 0;
	memcpy (text, data + 4, n);
	text[n] = 0;
	return n;
}

// The digits of the userinfo "ver" (the client's release, \ver\122) in what the client sends, as '#': the log is the
// same for every release.
static void MaskVersion (byte *data, int len)
{
	static const char	key[] = "\\ver\\";
	const int			n = (int)sizeof (key) - 1;
	int					i, j;

	for (i = 0; i + n <= len; i++)
		if (!memcmp (data + i, key, n))
			for (j = i + n; j < len && data[j] >= '0' && data[j] <= '9'; j++)
				data[j] = '#';
}

// " <seq> rel= ack= relack=" from a sequenced datagram's header
static void SequenceNumbers (const byte *data)
{
	int		seq = Long (data), ack = Long (data + 4);

	RR_Printf (&buf, " %d rel=%d ack=%d relack=%d", seq & ~(1u << 31), (unsigned)seq >> 31, ack & ~(1u << 31),
		(unsigned)ack >> 31);
}

// A KPNP datagram's header: flags (1 byte), connection identifier (4), sequence (2).
#define	KPKT_HEADER		7

// " len=<bytes> head=<hash>" of a KPNP datagram, the hash of its flags byte and sequence (the identifier is random)
static void KpnpDatagram (const byte *data, int len)
{
	byte	head[3];
	char	hex[SHA256_HEX];
	int		n = 0;

	if (len > 0)
		head[n++] = data[0];
	if (len >= KPKT_HEADER)
	{
		head[n++] = data[5];
		head[n++] = data[6];
	}
	SHA256_Of (head, n, hex);
	hex[16] = 0;
	RR_Printf (&buf, " len=%d head=%s", len, hex);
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
		ChangedLine (tag, rr_entstate_fields, &cl_entities[i].baseline, &base_seen[i], sizeof (base_seen[i]), false);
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

// whether slot of a is as b has it; a slot b lacks counts as empty
static qboolean SameSlot (const hudelem_t *a, const hudelem_t *b, int slot)
{
	static const hudslot_t	empty = {0};
	const hudslot_t			*x = &a->slots[slot];
	const hudslot_t			*y = slot < b->numslots ? &b->slots[slot] : &empty;

	return x->source == y->source && x->number == y->number && x->len == y->len
		&& (!x->len || !memcmp (x->text, y->text, x->len));
}

// writes an element's line and its slots' lines where they differ from what the log last wrote
static void HudElement (const hudelem_t *now)
{
	const kp_hud_element_t	*e = &now->e;
	const hudelem_t			*seen = HUD_Find (&hud_seen, now->id);
	const hudslot_t			*s;
	int						i;

	if (seen && seen->e.kind == e->kind && seen->numslots > now->numslots)
	{	// fewer slots than the log wrote: it was removed and set again, so its slots start empty
		RR_Printf (&buf, "hudgone %d\n", (int)now->id);
		HUD_Remove (&hud_seen, now->id);
		seen = NULL;
	}
	if (!seen || memcmp (&seen->e, e, sizeof (*e)))
	{
		RR_Printf (&buf, "hud %d kind=%d anchor=%d x=%d y=%d w=%d h=%d depth=%d colour=0x%08x align=%d scale=%d "
			"flags=0x%x picture=%d", (int)now->id, (int)e->kind, (int)e->anchor, (int)e->x, (int)e->y, (int)e->width,
			(int)e->height, (int)e->depth, (unsigned)e->colour, (int)e->align, (int)e->text_scale, (unsigned)e->flags,
			(int)e->picture);
		for (i = 0; e->kind == KP_HUD_KIND_TABLE && i < KP_HUD_COLUMNS; i++)
			RR_Printf (&buf, "%s%d:%d", i ? "," : " cols=", (int)e->column_x[i], (int)e->column_align[i]);
		RR_Printf (&buf, "\n");
		HUD_SetElement (&hud_seen, now->id, e);
		seen = HUD_Find (&hud_seen, now->id);
	}
	for (i = 0; i < now->numslots; i++)
	{
		if (SameSlot (now, seen, i))
			continue;
		s = &now->slots[i];
		RR_Printf (&buf, "hudslot %d %d source=%d number=%d text=", (int)now->id, i, s->source, (int)s->number);
		RR_PutString (&buf, s->len ? s->text : "");
		RR_Printf (&buf, "\n");
		HUD_SetSlot (&hud_seen, now->id, i, s->source, s->number, s->len ? s->text : "", s->len);
	}
}

// the client's HUD elements that changed since they were last written, then those it no longer holds
static void HudElements (void)
{
	int		i;

	for (i = 0; i < cl.hud.numelems; i++)
		HudElement (&cl.hud.elems[i]);
	for (i = hud_seen.numelems - 1; i >= 0; i--)
	{
		if (HUD_Find (&cl.hud, hud_seen.elems[i].id))
			continue;
		RR_Printf (&buf, "hudgone %d\n", (int)hud_seen.elems[i].id);
		HUD_Remove (&hud_seen, hud_seen.elems[i].id);
	}
}

// a position beyond the 16 bits of pmove_state_t
static qboolean Wide (const int origin[3])
{
	int		i;

	for (i = 0; i < 3; i++)
		if (origin[i] < -32768 || origin[i] > 32767)
			return true;
	return false;
}

// " dir=<set>,<pitch>,<yaw>" (" dir=-" for none) when entity n's direction is not the one last written; returns whether
// it wrote
static qboolean Direction (int n)
{
	const entdir_t	*now = &cl_entdirs[n].current;
	entdir_t		*seen = &dir_seen[n];

	if (now->set == seen->set && (!now->set || (now->angles[PITCH] == seen->angles[PITCH]
		&& now->angles[YAW] == seen->angles[YAW])))
		return false;
	if (now->set)
		RR_Printf (&buf, " dir=1,%.9g,%.9g", now->angles[PITCH], now->angles[YAW]);
	else
		RR_Printf (&buf, " dir=-");
	*seen = *now;
	return true;
}

// writes " shape=<kind>,<mins>,<maxs>", with a capsule's two ends after them, or " shape=-" for none, when entity
// n's shape is not the one last written; returns whether it wrote
static qboolean Shape (int n, const cmentshape_t *now)
{
	cmentshape_t	*seen = &shape_seen[n];

	if (CM_EntityShapesEqual (now, seen))
		return false;
	if (now->kind == CM_ENTSHAPE_NONE)
		RR_Printf (&buf, " shape=-");
	else
		RR_Printf (&buf, " shape=%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g", now->kind, now->mins[0], now->mins[1],
			now->mins[2], now->maxs[0], now->maxs[1], now->maxs[2]);
	if (now->kind == CM_ENTSHAPE_CAPSULE)
		RR_Printf (&buf, ",%.9g,%.9g,%.9g,%.9g,%.9g,%.9g", now->a[0], now->a[1], now->a[2], now->b[0], now->b[1],
			now->b[2]);
	*seen = *now;
	return true;
}

// " partlayout=<n>" when entity n's part layout number is not the one last written; returns whether it wrote
static qboolean PartLayout (int n)
{
	if (cl_entlayouts[n] == partlayout_seen[n])
		return false;
	RR_Printf (&buf, " partlayout=%d", cl_entlayouts[n]);
	partlayout_seen[n] = cl_entlayouts[n];
	return true;
}

// the line of entity n of the frame (s and shape are its parse slot's): the fields, direction, shape and part layout
// number that changed since they were last written. Nothing is written when none changed, unless always is set
static void EntityLine (int n, const entity_state_t *s, const cmentshape_t *shape, qboolean always)
{
	size_t		start = buf.len;
	qboolean	changed;

	RR_Printf (&buf, "e %d", n);
	changed = RR_PutChanged (&buf, rr_entstate_fields, s, &ent_seen[n], NULL) != 0;
	changed |= Direction (n);
	changed |= Shape (n, shape);
	changed |= PartLayout (n);
	if (changed || always)
		RR_Printf (&buf, "\n");
	else
		buf.len = start;
	memcpy (&ent_seen[n], s, sizeof (ent_seen[n]));
}

// the frame the client holds, when it is not the one last written
static void Frame (void)
{
	static qboolean	in_now[MAX_EDICTS];
	frame_key_t		key = { cl.frame.serverframe, cl.frame.servertime, cl.frame.valid };
	entity_state_t	*s;
	int				i, n, slot;

	if (!memcmp (&key, &frame_seen, sizeof (key)))
		return;
	frame_seen = key;

	RR_Printf (&buf, "frame %d delta=%d time=%d valid=%d nents=%d suppress=%d areabits=", cl.frame.serverframe,
		cl.frame.deltaframe, cl.frame.servertime, cl.frame.valid, cl.frame.num_entities, cl.surpressCount);
	for (i = 0; i < MAX_MAP_AREAS / 8; i++)
		RR_Printf (&buf, "%02x", i < cl.frame.areabytes ? cl.frame.areabits[i] : 0);
	if (cl.frame.areabytes > MAX_MAP_AREAS / 8)
		RR_Printf (&buf, " areabytes=%d", cl.frame.areabytes);	// the run is longer than the bytes above: its length
	if (Wide (cl.frame.pmw.origin))
		RR_Printf (&buf, " pmw=%d,%d,%d", cl.frame.pmw.origin[0], cl.frame.pmw.origin[1], cl.frame.pmw.origin[2]);
	RR_Printf (&buf, "\n");
	ChangedLine ("ps", rr_player_fields, &cl.frame.playerstate, &ps_seen, sizeof (ps_seen), false);

	memset (in_now, 0, sizeof (in_now));
	for (i = 0; i < cl.frame.num_entities; i++)
	{
		slot = (cl.frame.parse_entities + i) & (MAX_PARSE_ENTITIES - 1);
		s = &cl_parse_entities[slot];
		n = s->number;
		if (n < 0 || n >= MAX_EDICTS)
			continue;
		EntityLine (n, s, &cl_parse_shapes[slot], !in_frame[n]);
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
		else if (pending_kpnp)
		{
			RR_Printf (&buf, "kpkt in");
			KpnpDatagram (pending_head, pending_len);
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
	HudElements ();
	Frame ();
}

// ---- the host's hooks ----

void Clrec_Open (FILE *f)
{
	static const hudroom_t	unlimited = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};

	out = f;
	HUD_Init (&hud_seen, &unlimited, false);
	RR_Printf (&buf, "clrec 1\nhost os=%s arch=%s cc=%s protocol=%d\n", host_os, HOST_ARCH, HOST_CC, PROTOCOL_VERSION);
	Flush ();
}

void Clrec_Close (void)
{
	free (buf.p);
	free (prints.p);
	HUD_Free (&hud_seen);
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
	pending_kpnp = !pending_oob[0] && CL_KpnpActive ();
}

void Clrec_Sent (const void *data, int len)
{
	const byte	*d = data;
	byte		masked[MAX_MSGLEN];
	char		hex[SHA256_HEX], text[OOB_TEXT];
	int			at, n;

	if (!out)
		return;
	if (len >= 4 && Long (d) == -1)
	{
		MaskVersion ((byte *)text, OobText (d, len, text));
		RR_Printf (&buf, "out oob ");
		RR_PutString (&buf, text);
		RR_Printf (&buf, "\n");
		Flush ();
		return;
	}
	if (CL_KpnpActive ())
	{
		RR_Printf (&buf, "kpkt out");
		KpnpDatagram (d, len);
		RR_Printf (&buf, "\n");
		Flush ();
		return;
	}
	if (len < 10)
		return;

	n = len < MAX_MSGLEN ? len : MAX_MSGLEN;	// the netchan sends no more
	memcpy (masked, data, n);
	MaskVersion (masked, n);
	SHA256_Of (masked, n, hex);
	hex[16] = 0;
	RR_Printf (&buf, "out");
	SequenceNumbers (d);
	RR_Printf (&buf, " len=%d sha=%s", len, hex);
	// after the header and the qport, the reliable message if it carries one, then the unreliable part
	at = 10 + ((unsigned)Long (d) >> 31 ? cls.netchan.reliable_length : 0);
	if (at < len && d[at] == clc_move)
	{
		RR_Printf (&buf, " cmd");
		RR_PutStruct (&buf, rr_usercmd_fields,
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

// writes a tick line's hudstat= field for each stat a binding gives in this frame
static void HudStatFields (void)
{
	int		stat;

	for (stat = 0; stat < MAX_STATS; stat++)
		if (cl.hudstat.stats[stat].on)
			RR_Printf (&buf, " hudstat=%d,%d,%d", stat, cl.hudstat.stats[stat].value, cl.hudstat.stats[stat].level);
}

void Clrec_Tick (void)
{
	const char	*ref = Null_FrameDigest ();

	if (!out)
		return;
	Changes ();
	RR_Printf (&buf, "tick %d state=%d time=%d lerp=%.9g", ++ticks, cls.state, cl.time, cl.lerpfrac);
	RR_Printf (&buf, " pred_org=%.9g,%.9g,%.9g", cl.pred.origin[0], cl.pred.origin[1], cl.pred.origin[2]);
	RR_Printf (&buf, " pred_ang=%.9g,%.9g,%.9g", cl.pred.angles[0], cl.pred.angles[1], cl.pred.angles[2]);
	RR_Printf (&buf, " pred_err=%.9g,%.9g,%.9g", cl.pred.error[0], cl.pred.error[1], cl.pred.error[2]);
	RR_Printf (&buf, " step=%.9g view_org=%.9g,%.9g,%.9g", cl.pred.step, cl.refdef.vieworg[0],
		cl.refdef.vieworg[1], cl.refdef.vieworg[2]);
	RR_Printf (&buf, " view_ang=%.9g,%.9g,%.9g", cl.refdef.viewangles[0], cl.refdef.viewangles[1],
		cl.refdef.viewangles[2]);
	HudStatFields ();
	RR_Printf (&buf, "%s\n", ref ? ref : "");
	Flush ();
}
