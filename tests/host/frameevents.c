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
// the client's frame events (client/kpframe.h) as the scenes see them: host_frameevents registers two observers, A and
// B, that count the events and check their order, and prints what they saw since the last print. A registers its
// HudDrawing after the status display and B before it, so that the scene events show registration order (A first) and
// HudDrawing the side (B first); only B has FrameDrawn. Nothing registers until the command says so, so the other
// scenes run as they did.
#include "../../client/client.h"
#include "host.h"

#define BOX_MODEL	"models/gen/box.md2"
#define CUBE_MODEL	"models/gen/cube.md2"

// what an observer counts
typedef struct
{
	int		assembling, assembled, hud, drawn;
} counts_t;

static int			handle_a, handle_b;
static counts_t		count_a, count_b;
static int			flags_seen, epoch_seen, eyes_seen;
static int			order_bad, added, refused, outside;
static int			drawing;			// each observer draws one fill in HudDrawing
static int			scening;			// A and B use the scene's entries as modules would (the section below)
static int			b_hud;				// B has been called in HudDrawing since A last was
static int			screen_w, screen_h, hud_w, hud_h;	// from B's last HudDrawing
static float		hud_scale;
static int			a_called[KP_NUMFRAMEEVENTS];	// A has been called in the event's present round

// the models A adds (and swaps in), and the epoch they were registered in
static struct model_s	*box_model, *cube_model;
static int				box_epoch = -1;

// the checks of B, which stays registered; the first break is printed and the checks stop
static int	broken;
static int	open_eye = -1;			// the eye whose SceneAssembling has no SceneAssembled yet
static int	scene_framecount = -1;	// the framecount of the last scene event
static int	scene_eye = -1;			// the eye of the last scene, until a HudDrawing has seen it
static int	scene_epoch = -1;		// the epoch of the last scene
static int	last_drawn = -1;		// the framecount of the last FrameDrawn

static void Fail (const char *what)
{
	if (!broken)
		Com_Printf ("host_frameevents error %s\n", what);
	broken = 1;
}

static void Note (const kpframe_t *frame)
{
	flags_seen |= frame->flags;
	epoch_seen = frame->epoch;
	if (frame->frame_ms < 0)
		Fail ("frame_ms below 0");
}

// B must be called after A in every event while A is registered
static void CheckOrder (kpframeevent_t event)
{
	if (handle_a && !a_called[event])
		order_bad = 1;
	a_called[event] = 0;
}

static void Early_B (void);
static void Edit_B (const kpframe_t *frame);
static void Rendered_B (const kpframe_t *frame);
static void Outside (const char *where);

static void SceneAssembling_B (void *user, const kpframe_t *frame)
{
	CheckOrder (KP_SCENEASSEMBLING);
	count_b.assembling++;
	Note (frame);
	if (open_eye >= 0)
		Fail ("SceneAssembling inside a scene");
	open_eye = frame->eye;
	scene_framecount = frame->framecount;
	if (scening)
		Early_B ();
}

static void SceneAssembled_B (void *user, const kpframe_t *frame)
{
	CheckOrder (KP_SCENEASSEMBLED);
	count_b.assembled++;
	Note (frame);
	if (open_eye != frame->eye)
		Fail ("SceneAssembled without its SceneAssembling");
	if (frame->framecount != scene_framecount)
		Fail ("framecount changed within a scene");
	open_eye = -1;
	scene_eye = frame->eye;
	scene_epoch = frame->epoch;
	if (scening)
		Edit_B (frame);
}

static void HudDrawing_B (void *user, const kpframe_t *frame)
{
	entity_t	ent;

	count_b.hud++;
	Note (frame);
	if (frame->eye)
		eyes_seen++;
	if (open_eye >= 0)
		Fail ("HudDrawing inside a scene");
	if (scene_eye >= 0 && scene_eye != frame->eye)
		Fail ("HudDrawing's eye is not that of the scene");
	if (scening && scene_eye >= 0)
		Rendered_B (frame);
	Outside ("HudDrawing");
	scene_eye = -1;
	if (scene_epoch != frame->epoch)
		Fail ("HudDrawing before any scene of its epoch");
	if (frame->hud_width <= 0 || frame->hud_height <= 0 || frame->hud_scale < 1)
		Fail ("HudDrawing's HUD size is not set");
	screen_w = frame->screen_width;
	screen_h = frame->screen_height;
	hud_w = frame->hud_width;
	hud_h = frame->hud_height;
	hud_scale = frame->hud_scale;
	b_hud = 1;
	memset (&ent, 0, sizeof(ent));
	if (KP_SceneAddEntity (&ent))
		outside++;
	if (drawing)
	{
		re.DrawFill (0, 0, 8, 8, 1);
		// the client sets the HUD's scale again after this call: A's fill after the status display is drawn at the HUD's,
		// which A checks
		if (re.Set2DScale)
			re.Set2DScale (3);
	}
}

// 1 when every field of the frame other than the frame-wide ones (framecount to frame_exact_ms) is zero
static int FrameWideOnly (const kpframe_t *frame)
{
	static const kpframe_t	zero;
	kpframe_t	rest = *frame;

	rest.framecount = rest.flags = rest.epoch = rest.time = rest.frame_ms = 0;
	rest.time_frac = rest.frame_exact_ms = 0;
	return !memcmp (&rest, &zero, sizeof(rest));
}

// once per client frame, whatever is on the screen; it has the frame-wide values only, and no entity is added in it
static void FrameDrawn_B (void *user, const kpframe_t *frame)
{
	entity_t	ent;

	count_b.drawn++;
	if (frame->frame_ms < 0)
		Fail ("frame_ms below 0");
	if (!FrameWideOnly (frame))
		Fail ("FrameDrawn has a scene, view or HUD value");
	if (open_eye >= 0)
		Fail ("FrameDrawn inside a scene");
	if (frame->framecount <= last_drawn)
		Fail ("framecount did not go up");
	last_drawn = frame->framecount;
	Outside ("FrameDrawn");
	memset (&ent, 0, sizeof(ent));
	if (KP_SceneAddEntity (&ent))
		outside++;
}

static void HudDrawing_A (void *user, const kpframe_t *frame)
{
	// after the status display, so after B, which draws before it
	if (!b_hud)
		order_bad = 1;
	b_hud = 0;
	count_a.hud++;
	if (drawing)
	{
		// B changed the 2D scale: the client set the HUD's again after B's call
		if (Null_Scale2D () != frame->hud_scale)
			Fail ("a HudDrawing registrant's 2D scale change reached the next registrant");
		re.DrawFill (8, 0, 8, 8, 2);
	}
}

static void Early_A (void);
static void Edit_A (const kpframe_t *frame);

static void SceneAssembling_A (void *user, const kpframe_t *frame)
{
	a_called[KP_SCENEASSEMBLING] = 1;
	count_a.assembling++;
	if (scening)
		Early_A ();
}

// a box 64 units in front of the view
static void AddBox (const kpframe_t *frame)
{
	entity_t	ent;
	int			i;

	memset (&ent, 0, sizeof(ent));
	ent.model = box_model;
	ent.scale = 1;
	ent.alpha = 1;
	for (i = 0; i < 3; i++)
		ent.origin[i] = ent.oldorigin[i] = frame->vieworg[i] + 64 * frame->forward[i];
	if (KP_SceneAddEntity (&ent))
		added++;
	else
		refused++;
}

// ---- the scene's entries as modules would use them (host_frameevents scene) ----

#define SCENE_HIDE		3		// the server entity A replaces with a model of its own
#define SCENE_PARTS		4		// the one with three model parts, of which A changes the second
#define SCENE_SHELL		5		// the one with a colour shell, which A hides (and the shell only)
#define SCENE_SWAP		6		// the one A draws with another model
#define SCENE_POWER		7		// the one drawn with an attached model (the power screen), which A hides
#define SNAP_MAX		MAX_ENTITIES

// the entries of the scene at the end of SceneAssembled, as B finds them: its copy, to find them in the renderer's list
typedef struct
{
	entity_t	ent;
	int			hidden;
} snap_t;

// what A found in the last scene, and did to it
static struct
{
	int		playernum;
	int		count, walked, past;		// the count, the entries KP_SceneEntity gave up to its end, and beyond it
	int		kinds[KP_SCENE_MODULE + 1];
	int		beams, casings, stray, own;	// RF_BEAM entries; the casings (the client's, of the casing model); entries of
										// kinds with no number or owner that have one; the player's
	int		early;						// the entries A saw when its SceneAssembling began
	int		hidden, marked, swapped, tinted;
	int		sizes;						// the info sizes that left info as it was
	int		order;						// the entries came in the order the header gives, by position
	char	server[200], weapon[24];	// the server entities' parts in list order; the view weapon's
} edit_a;

// what B, called after A, found in the same scene
static struct
{
	int		early, count, hidden, of_a, of_b, of_none, half, swapped, swap_anim;
	int		last;						// B's own entry is the last of the list
} edit_b;

// the scenes of the two eyes of a stereo frame, as A saw them: the same counts and kinds
static struct
{
	int		framecount, signature, pairs, same;
} eyes_a;

// the renderer's list against the entries B copied
static struct
{
	int		rendered, expected, missing, hidden_drawn, extra, half;
} drawn_b;

static snap_t	snaps[SNAP_MAX];
static int		snap_count;


// the part's name in a listing: W the whole model, S the shell, A an attached model, G the weapon held, 0 to 7 a part
static void PartName (int part, char *out)
{
	switch (part)
	{
	case KP_SCENE_PART_WHOLE:		strcpy (out, "W"); break;
	case KP_SCENE_PART_SHELL:		strcpy (out, "S"); break;
	case KP_SCENE_PART_ATTACHED:	strcpy (out, "A"); break;
	case KP_SCENE_PART_WEAPON:		strcpy (out, "G"); break;
	default:						sprintf (out, "%d", part);
	}
}

// " 4:W,0,1,2": the part joins the run of the last entity listed when it is that entity's; an entity whose entries are
// not next to each other shows twice
static void ListAdd (char *list, size_t size, int *last, const kpsceneentity_t *info)
{
	char	part[12];
	size_t	n = strlen (list);

	PartName (info->part, part);
	if (info->number != *last)
		snprintf (list + n, size - n, " %d:%s", info->number, part);
	else
		snprintf (list + n, size - n, ",%s", part);
	*last = info->number;
}

// a mark that is not what an info member can hold: the members KP_SceneEntity leaves alone still have it
#define SENTINEL	(-7)

static kpsceneentity_t Sentinel (int size)
{
	kpsceneentity_t	info = { SENTINEL, SENTINEL, SENTINEL, SENTINEL, SENTINEL, SENTINEL };

	info.size = size;
	return info;
}

static int Untouched (const kpsceneentity_t *info, int from)
{
	const int	*member = &info->size;
	int			i;

	for (i = from; i < (int)(sizeof(*info) / sizeof(int)); i++)
		if (member[i] != SENTINEL)
			return 0;
	return 1;
}

// every call outside SceneAssembling and SceneAssembled finds nothing: no count, no entry, an info as it was, and Hide
// has nothing to hide (the list an earlier scene left is not shown)
static void Outside (const char *where)
{
	kpsceneentity_t	info = Sentinel ((int)sizeof(info));
	char			what[80];

	if (KP_SceneEntityCount () || KP_SceneEntity (0, &info) || KP_SceneEntity (0, NULL) || !Untouched (&info, 1))
	{
		snprintf (what, sizeof(what), "the scene's list is shown in %s", where);
		Fail (what);
	}
	KP_SceneEntityHide (0);
	KP_SceneEntityHide (-1);
}

// the info sizes of an older module: the members within the size are filled, the others left as they were, and a size
// above ours leaves the info as it is
static int InfoSizes (void)
{
	struct { kpsceneentity_t info; int more[4]; }	big = { Sentinel ((int)sizeof(kpsceneentity_t) + 4) };
	kpsceneentity_t	none = Sentinel ((int)offsetof (kpsceneentity_t, number));
	kpsceneentity_t	number = Sentinel ((int)offsetof (kpsceneentity_t, kind));
	kpsceneentity_t	part = Sentinel ((int)offsetof (kpsceneentity_t, owner));
	kpsceneentity_t	negative = Sentinel (-4);
	int				ok = 0;

	if (!KP_SceneEntity (0, &none) || !KP_SceneEntity (0, &number) || !KP_SceneEntity (0, &part)
		|| !KP_SceneEntity (0, &big.info) || !KP_SceneEntity (0, &negative))
		return 0;
	ok += Untouched (&none, 1);
	ok += number.number != SENTINEL && number.kind == SENTINEL && Untouched (&number, 2);
	ok += part.kind != SENTINEL && part.part != SENTINEL && part.owner == SENTINEL && part.hidden == SENTINEL;
	ok += Untouched (&big.info, 1);
	ok += Untouched (&negative, 1);
	return ok;
}

static void Early_A (void)
{
	entity_t	ent;

	memset (&ent, 0, sizeof(ent));
	ent.model = box_model;
	ent.scale = 1;
	edit_a.early = KP_SceneEntityCount ();
	KP_SceneAddEntity (&ent);
}

// B's SceneAssembling: the entry A added in its own is there, as a module's of A's registration, and it is the first
static void Early_B (void)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };

	edit_b.early = KP_SceneEntityCount () == 1 && KP_SceneEntity (0, &info) && info.kind == KP_SCENE_MODULE
		&& info.owner == handle_a && !info.number && info.part == KP_SCENE_PART_WHOLE;
}

// a per-entity change: the second of the three parts of SCENE_PARTS is made translucent, the others left
static void Edit_Part (entity_t *ent, const kpsceneentity_t *info)
{
	if (info->part != 1)
		return;
	ent->flags |= RF_TRANSLUCENT;
	ent->alpha = 0.5f;
	edit_a.tinted++;
}

static void Edit_Swap (entity_t *ent)
{
	ent->model = cube_model;
	ent->skin = NULL;
	ent->skinnum = 0;
	ent->frame = ent->oldframe = 0;
	ent->anim = 0;
	edit_a.swapped++;
}

// A hides the entry i, twice, and prints what the info then holds
static void Edit_Hide (int i)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };

	KP_SceneEntityHide (i);
	KP_SceneEntityHide (i);
	if (KP_SceneEntity (i, &info) && info.hidden == 1)
		edit_a.marked++;
	edit_a.hidden++;
}

// A's changes to one server entity's entry
static void Edit_Server (int i, entity_t *ent, const kpsceneentity_t *info)
{
	switch (info->number)
	{
	case SCENE_HIDE:
		Edit_Hide (i);
		break;
	case SCENE_PARTS:
		Edit_Part (ent, info);
		break;
	case SCENE_SHELL:
		if (info->part == KP_SCENE_PART_SHELL)
			Edit_Hide (i);
		break;
	case SCENE_SWAP:
		Edit_Swap (ent);
		break;
	case SCENE_POWER:
		if (info->part == KP_SCENE_PART_ATTACHED)
			Edit_Hide (i);
		break;
	}
}

// the view weapon is drawn a little further from the eye
static void Edit_ViewWeapon (entity_t *ent, const kpframe_t *frame)
{
	int		k;

	for (k = 0; k < 3; k++)
		ent->origin[k] = ent->oldorigin[k] = ent->origin[k] + 2 * frame->forward[k];
}

// the entries of the list, one by one: A's reading, then its changes
static void Edit_Walk (const kpframe_t *frame, vec3_t at)
{
	char	part[12];
	int		i, last = 0, first_module = 0;
	struct { int server, beam, weapon, weapon_end, casing; }	pos = { -1, -1, -1, -1, -1 };	// positions in the list

	for (i = 0; i < edit_a.count; i++)
	{
		kpsceneentity_t	info = { KPSCENEENTITY_INIT };
		entity_t		*ent = KP_SceneEntity (i, &info);

		if (!ent || info.kind < KP_SCENE_SERVER || info.kind > KP_SCENE_MODULE)
		{
			Fail ("an entry of the scene's list has no kind");
			return;
		}
		edit_a.kinds[info.kind]++;
		if (i == 0)
			first_module = info.kind == KP_SCENE_MODULE && info.owner == handle_a;
		if (info.kind == KP_SCENE_SERVER)
			pos.server = i;
		if ((ent->flags & RF_BEAM) && pos.beam < 0)
			pos.beam = i;
		if (info.kind == KP_SCENE_VIEWWEAPON)
		{
			pos.weapon_end = i;
			if (pos.weapon < 0)
				pos.weapon = i;
		}
		if (info.kind == KP_SCENE_LOCAL && ent->model == cube_model && pos.casing < 0)
			pos.casing = i;
		edit_a.beams += (ent->flags & RF_BEAM) != 0;
		edit_a.casings += info.kind == KP_SCENE_LOCAL && ent->model == cube_model;
		if (info.kind != KP_SCENE_SERVER && info.kind != KP_SCENE_MODULE)
			edit_a.stray += info.number != 0 || info.owner != 0;
		if (info.kind == KP_SCENE_VIEWWEAPON)
		{
			PartName (info.part, part);
			snprintf (edit_a.weapon + strlen (edit_a.weapon), sizeof(edit_a.weapon) - strlen (edit_a.weapon), " %s", part);
			Edit_ViewWeapon (ent, frame);
		}
		if (info.kind != KP_SCENE_SERVER)
			continue;
		ListAdd (edit_a.server, sizeof(edit_a.server), &last, &info);
		edit_a.own += info.number == frame->playernum;
		if (info.number == SCENE_HIDE)
			VectorCopy (ent->origin, at);
		Edit_Server (i, ent, &info);
	}
	// A's SceneAssembling entry first, then the server's entities, the client's own, the view weapon, the casings
	edit_a.order = first_module && pos.server > 0 && pos.server < pos.beam && pos.beam < pos.casing
		&& (pos.weapon < 0 || (pos.beam < pos.weapon && pos.weapon_end < pos.casing));
}

// A puts one entry of its own where the hidden one was, and adds a second that it hides at once (it differs from the
// first in its position, so that the renderer's list tells them apart)
static void Edit_Replace (const vec3_t at)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };
	entity_t		own;
	int				where = KP_SceneEntityCount ();

	memset (&own, 0, sizeof(own));
	own.model = box_model;
	own.scale = 1;
	VectorCopy (at, own.origin);
	VectorCopy (at, own.oldorigin);
	own.angles[2] = 90;
	KP_SceneAddEntity (&own);
	edit_a.order &= where == edit_a.count && KP_SceneEntityCount () == where + 1;	// after all the client's
	own.origin[2] += 8;
	if (KP_SceneAddEntity (&own) && KP_SceneEntity (KP_SceneEntityCount () - 1, &info) && info.owner == handle_a)
		Edit_Hide (KP_SceneEntityCount () - 1);
}

// the two scenes of a stereo frame have the same entries by kind (the eye 0 scene's, kept to compare)
static void Edit_Eyes (const kpframe_t *frame)
{
	int		k, signature = edit_a.count;

	for (k = KP_SCENE_SERVER; k <= KP_SCENE_MODULE; k++)
		signature = signature * 64 + edit_a.kinds[k];
	if (frame->eye == 0)
	{
		eyes_a.framecount = frame->framecount;
		eyes_a.signature = signature;
	}
	else if (frame->framecount == eyes_a.framecount)
	{
		eyes_a.pairs++;
		eyes_a.same += signature == eyes_a.signature;
	}
}

// A's uses, at SceneAssembled, before A adds its own box
static void Edit_A (const kpframe_t *frame)
{
	vec3_t	at = { 0, 0, 0 };
	int		early = edit_a.early;

	memset (&edit_a, 0, sizeof(edit_a));
	edit_a.early = early;
	edit_a.playernum = frame->playernum;
	edit_a.count = KP_SceneEntityCount ();
	while (KP_SceneEntity (edit_a.walked, NULL))
		edit_a.walked++;
	edit_a.past = KP_SceneEntity (edit_a.count, NULL) != NULL || KP_SceneEntity (-1, NULL) != NULL;
	if (frame->playernum < 1)
		Fail ("playernum is not an entity number");
	Edit_Walk (frame, at);
	if (edit_a.hidden)
		Edit_Replace (at);
	if (edit_a.count > 0)
		edit_a.sizes = InfoSizes ();
	Edit_Eyes (frame);
	KP_SceneEntityHide (-1);
	KP_SceneEntityHide (KP_SceneEntityCount ());
}

// B's, after A: another module sees A's entries, changes and marks
static void Edit_Count (void)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };
	entity_t		*ent;
	int				i;

	for (i = 0; i < edit_b.count; i++)
	{
		ent = KP_SceneEntity (i, &info);
		if (!ent)
			continue;
		edit_b.hidden += info.hidden;
		edit_b.of_none += info.kind != KP_SCENE_MODULE && info.owner != 0;
		edit_b.of_a += info.kind == KP_SCENE_MODULE && info.owner == handle_a;
		edit_b.half += ent->alpha == 0.5f && (ent->flags & RF_TRANSLUCENT);
		if (info.number == SCENE_SWAP)
		{
			edit_b.swapped += ent->model == cube_model;
			edit_b.swap_anim = ent->anim;
		}
	}
}

// the entries as they are when the registrants are done, to find in the renderer's list
static void Edit_Snapshot (void)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };
	entity_t		*ent;
	int				i, n = KP_SceneEntityCount ();

	snap_count = 0;
	for (i = 0; i < n && snap_count < SNAP_MAX; i++)
	{
		ent = KP_SceneEntity (i, &info);
		if (!ent)
			continue;
		snaps[snap_count].ent = *ent;
		snaps[snap_count].hidden = info.hidden;
		snap_count++;
	}
}

// B adds an entry of its own, in front of the view, and finds it its own
static void Edit_Add (const kpframe_t *frame)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };
	entity_t		own;
	int				i;

	memset (&own, 0, sizeof(own));
	own.model = box_model;
	own.scale = 1;
	for (i = 0; i < 3; i++)
		own.origin[i] = own.oldorigin[i] = frame->vieworg[i] + 96 * frame->forward[i];
	if (KP_SceneAddEntity (&own) && KP_SceneEntity (KP_SceneEntityCount () - 1, &info) && info.owner == handle_b)
	{
		edit_b.of_b++;
		edit_b.last = KP_SceneEntityCount () - 1 == edit_b.count;	// after A's, which were added before
	}
}

static void Edit_B (const kpframe_t *frame)
{
	int		early = edit_b.early;

	memset (&edit_b, 0, sizeof(edit_b));
	edit_b.early = early;
	edit_b.count = KP_SceneEntityCount ();
	if (frame->playernum != edit_a.playernum)
		Fail ("playernum is not the same for both registrants");
	Edit_Count ();
	Edit_Add (frame);
	Edit_Snapshot ();
}

static int Same (const entity_t *a, const entity_t *b)
{
	return a->model == b->model && a->skin == b->skin && a->skinnum == b->skinnum && a->frame == b->frame
		&& a->oldframe == b->oldframe && a->flags == b->flags && a->alpha == b->alpha && a->anim == b->anim
		&& !memcmp (a->origin, b->origin, sizeof(a->origin)) && !memcmp (a->angles, b->angles, sizeof(a->angles));
}

// the first rendered entity that is the snapshot's and not taken yet, or -1
static int Find (const entity_t *list, int n, const unsigned char *used, const entity_t *ent)
{
	int		j;

	for (j = 0; j < n; j++)
		if (!used[j] && Same (&list[j], ent))
			return j;
	return -1;
}

// B's HudDrawing, after a scene: the renderer got the entries that were not hidden, as the registrants left them, and
// none of the hidden ones
static void Rendered_B (const kpframe_t *frame)
{
	unsigned char	used[MAX_ENTITIES];
	const entity_t	*list;
	int				i, j, n;

	if (frame->playernum != edit_a.playernum)
		Fail ("playernum changed within a scene");
	list = Null_SceneEntities (&n);
	memset (&drawn_b, 0, sizeof(drawn_b));
	memset (used, 0, sizeof(used));
	drawn_b.rendered = n;
	for (i = 0; i < snap_count; i++)
	{
		j = Find (list, n, used, &snaps[i].ent);
		if (snaps[i].hidden)
			drawn_b.hidden_drawn += j >= 0;
		else if (j >= 0)
			used[j] = 1;
		else
			drawn_b.missing++;
		drawn_b.expected += !snaps[i].hidden;
	}
	for (j = 0; j < n; j++)
	{
		drawn_b.extra += !used[j];
		drawn_b.half += list[j].alpha == 0.5f && (list[j].flags & RF_TRANSLUCENT);
	}
}

static void Scene_Summary (void)
{
	Com_Printf ("host_frameevents list count %d walked %d past_end %d early a %d b %d\n", edit_a.count, edit_a.walked,
		edit_a.past, edit_a.early, edit_b.early);
	Com_Printf ("host_frameevents kinds server %d viewweapon %d local %d (beams %d casings %d) module %d stray %d\n",
		edit_a.kinds[KP_SCENE_SERVER], edit_a.kinds[KP_SCENE_VIEWWEAPON], edit_a.kinds[KP_SCENE_LOCAL], edit_a.beams,
		edit_a.casings, edit_a.kinds[KP_SCENE_MODULE], edit_a.stray);
	Com_Printf ("host_frameevents server%s\n", edit_a.server);
	Com_Printf ("host_frameevents viewweapon parts%s playernum %d own entries %d\n", edit_a.weapon, edit_a.playernum,
		edit_a.own);
	Com_Printf ("host_frameevents edits hidden %d marked %d tinted %d swapped %d sizes %d\n",
		edit_a.hidden, edit_a.marked, edit_a.tinted, edit_a.swapped, edit_a.sizes);
	Com_Printf ("host_frameevents second count %d hidden %d of_a %d of_b %d of_none %d half %d swapped %d anim %d\n",
		edit_b.count, edit_b.hidden, edit_b.of_a, edit_b.of_b, edit_b.of_none, edit_b.half, edit_b.swapped,
		edit_b.swap_anim);
	Com_Printf ("host_frameevents order a %d b %d eyes pairs %d same %d\n", edit_a.order, edit_b.last, eyes_a.pairs,
		eyes_a.same);
	eyes_a.pairs = eyes_a.same = 0;
	Com_Printf ("host_frameevents rendered %d expected %d missing %d hidden_drawn %d extra %d half %d\n",
		drawn_b.rendered, drawn_b.expected, drawn_b.missing, drawn_b.hidden_drawn, drawn_b.extra, drawn_b.half);
}

static void SceneAssembled_A (void *user, const kpframe_t *frame)
{
	a_called[KP_SCENEASSEMBLED] = 1;
	count_a.assembled++;
	if (scening)
		Edit_A (frame);
	if (box_epoch != frame->epoch)
	{
		box_model = re.RegisterModel (BOX_MODEL);
		if (scening)
			cube_model = re.RegisterModel (CUBE_MODEL);
		box_epoch = frame->epoch;
	}
	AddBox (frame);
}

// ---- a scene in which no module has a scene call (host_frameevents late) ----
// C is upstream's own registrant (the modules' table has none with a scene call), and in its first SceneAssembling adds
// D to the modules' table with a SceneAssembled call. A scene records where its entries came from only when the table
// has such a call as the scene is cleared, so D, called at that scene's SceneAssembled, finds no source (kind, number,
// part and owner 0) but the entries themselves, and hiding works; D finds them in every scene after it.

static int	handle_c, handle_d;
static struct
{
	int		scenes, first_count, first_kinds, first_zero, later_count, later_kinds, marked, expect, rendered, wrong;
} late;

static void Late_D_Hud (void *user, const kpframe_t *frame)
{
	const entity_t	*list;
	int				n;

	if (late.expect < 0)
		return;
	list = Null_SceneEntities (&n);
	late.rendered += list != NULL && n == late.expect;
	late.wrong += n != late.expect;
	late.expect = -1;
}

// reads the scene's entries (the sources of each) and hides the first
static void Late_D (void *user, const kpframe_t *frame)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };
	int				i, n = KP_SceneEntityCount (), kinds = 0, zero = 0;

	for (i = 0; i < n; i++)
	{
		if (!KP_SceneEntity (i, &info))
			continue;
		kinds += info.kind != 0;
		zero += !info.kind && !info.number && !info.part && !info.owner;
	}
	if (!late.scenes)
	{
		late.first_count = n;
		late.first_kinds = kinds;
		late.first_zero = zero;
	}
	late.later_count = n;
	late.later_kinds = kinds;
	late.scenes++;
	KP_SceneEntityHide (0);
	if (KP_SceneEntity (0, &info) && info.hidden == 1)
		late.marked++;
	late.expect = n - 1;
}

static const kpframeevents_t	events_d = { KPFRAMEEVENTS_INIT, .SceneAssembled = Late_D, .HudDrawing = Late_D_Hud };

static void Late_C (void *user, const kpframe_t *frame)
{
	if (!handle_d)
		handle_d = KP_FrameEventsAdd (&events_d, NULL);
}

static const kpframeevents_t	events_c = { KPFRAMEEVENTS_INIT, .SceneAssembling = Late_C };

static void Late_Summary (void)
{
	Com_Printf ("host_frameevents late scenes %d first count %d kinds %d zero %d later count %d kinds %d hidden %d "
		"rendered %d wrong %d\n", late.scenes, late.first_count, late.first_kinds, late.first_zero, late.later_count,
		late.later_kinds, late.marked, late.rendered, late.wrong);
}

static const kpframeevents_t	events_a = { KPFRAMEEVENTS_INIT, .SceneAssembling = SceneAssembling_A, .SceneAssembled = SceneAssembled_A,
	.HudDrawing = HudDrawing_A, .hudside = KP_HUD_AFTERSTATUS };
static const kpframeevents_t	events_b = { KPFRAMEEVENTS_INIT, .SceneAssembling = SceneAssembling_B, .SceneAssembled = SceneAssembled_B,
	.HudDrawing = HudDrawing_B, .hudside = KP_HUD_BEFORESTATUS, .FrameDrawn = FrameDrawn_B };

static void Reset (void)
{
	memset (&count_a, 0, sizeof(count_a));
	memset (&count_b, 0, sizeof(count_b));
	memset (a_called, 0, sizeof(a_called));
	flags_seen = eyes_seen = 0;
	epoch_seen = -1;		// -1 for an interval with no event
	order_bad = added = refused = outside = 0;
	b_hud = 0;
	screen_w = screen_h = hud_w = hud_h = 0;
	hud_scale = 0;
}

static void Observers_On (void)
{
	KP_FrameEventsRemove (handle_a);
	KP_FrameEventsRemove (handle_b);
	Reset ();
	broken = 0;
	open_eye = scene_framecount = scene_eye = scene_epoch = last_drawn = -1;
	box_model = re.RegisterModel (BOX_MODEL);
	if (scening)
		cube_model = re.RegisterModel (CUBE_MODEL);
	box_epoch = cls.epoch;
	memset (&edit_a, 0, sizeof(edit_a));
	memset (&edit_b, 0, sizeof(edit_b));
	memset (&drawn_b, 0, sizeof(drawn_b));
	memset (&eyes_a, 0, sizeof(eyes_a));
	snap_count = 0;
	handle_a = KP_FrameEventsAdd (&events_a, NULL);
	handle_b = KP_FrameEventsAdd (&events_b, NULL);
}

static void Observers_Off (void)
{
	KP_FrameEventsRemove (handle_a);
	handle_a = 0;
}

// the summary of the interval since the last print: B's counts, and A's when A is on, which must agree
static void Scene_Summary (void);

static void Summary (void)
{
	if (handle_a && (count_a.assembling != count_b.assembling || count_a.assembled != count_b.assembled
		|| count_a.hud != count_b.hud))
		Fail ("A and B were called a different number of times");
	Com_Printf ("host_frameevents assembling %d assembled %d hud %d drawn %d flags %d epoch %d eyes %d order %s added %d "
		"refused %d outside %d screen %dx%d hud %dx%d scale %g\n",
		count_b.assembling, count_b.assembled, count_b.hud, count_b.drawn, flags_seen, epoch_seen, eyes_seen,
		order_bad ? "bad" : "ab", added, refused, outside, screen_w, screen_h, hud_w, hud_h, hud_scale);
	if (scening)
		Scene_Summary ();
	Reset ();
}

// host_frameevents [on|draw|scene|late|off]: on registers the observers, draw does too and has each draw a fill in
// HudDrawing, scene does too and has them read and change the scene's entries (Scene_Summary prints what they found in
// the last scene), late registers the one upstream's observer of the scene with no module's scene call, off removes A, none prints the interval's summary. Every form also tries to add an entity from
// outside the events, which must be refused, and to look at the scene's entries from outside them, which must show
// nothing.
static void Host_FrameEvents_f (void)
{
	const char	*what = Cmd_Argc () > 1 ? Cmd_Argv (1) : "";
	entity_t	ent;

	memset (&ent, 0, sizeof(ent));
	if (!strcmp (what, "late") && !handle_c)
	{
		late.expect = -1;
		handle_c = KP_FrameEventsAddUpstream (&events_c, NULL);
	}
	else if (!strcmp (what, "on") || !strcmp (what, "draw") || !strcmp (what, "scene"))
	{
		drawing = *what == 'd';
		scening = *what == 's';
		Observers_On ();
	}
	else if (!strcmp (what, "off"))
		Observers_Off ();
	else if (*what)
	{
		Com_Printf ("usage: host_frameevents [on|draw|scene|late|off]\n");
		return;
	}
	if (KP_SceneAddEntity (&ent))
		outside++;
	Outside ("the console");
	if (!*what)
	{
		if (handle_c)
			Late_Summary ();
		else
			Summary ();
	}
}

// host_hudreassemble: the next HudDrawing asks for the asset sources to be assembled again, which is refused while the frame is
// drawn; the line prints what the call returned
static int	hudre_armed;

static void HudDrawing_Reassemble (void *user, const kpframe_t *frame)
{
	if (!hudre_armed)
		return;
	hudre_armed = 0;
	Com_Printf ("host_hudreassemble %d\n", KP_AssetSourcesReassemble ());
}

static const kpframeevents_t	events_reassemble = { KPFRAMEEVENTS_INIT, .HudDrawing = HudDrawing_Reassemble };

static void Host_HudReassemble_f (void)
{
	static int	handle;

	if (!handle)
		handle = KP_FrameEventsAdd (&events_reassemble, NULL);
	hudre_armed = 1;
}

// ---- the scene's lights as a module uses them (host_scenelights) ----
// host_scenelights on registers E, whose SceneAssembled adds SCENE_LIGHTS point lights in a row, then writes a colour
// through the pointer to its first light, taken before it added the others, hides its second and reads its third back.
// host_scenelights alone prints what E found in its last scene and removes it.

#define SCENE_LIGHTS	65		// more than the client keeps in one block of its list, so that the list grows

static int	handle_e;
static struct
{
	int		scenes, added, first_kept, hidden, read;
} lights_e;

static void SceneAssembled_E (void *user, const kpframe_t *frame)
{
	kpscenelight_t	info = { KPSCENELIGHT_INIT };
	rlight_t		light, *first = NULL, *third;
	int				i, base = KP_SceneLightCount ();

	memset (&light, 0, sizeof(light));
	light.kind = RLIGHT_POINT;
	VectorSet (light.forward, 1, 0, 0);
	VectorSet (light.up, 0, 0, 1);
	VectorSet (light.color, 1, 1, 1);
	light.range = 64;
	for (i = 0; i < SCENE_LIGHTS; i++)
	{
		VectorSet (light.origin, 128 + 4 * i, 128, 64);
		if (!KP_SceneAddLight (&light))
			break;
		if (!i)
			first = KP_SceneLight (base, NULL);
	}
	lights_e.scenes++;
	lights_e.added = KP_SceneLightCount () - base;
	if (!first)
		return;
	first->color[0] = 0.5f;
	lights_e.first_kept = KP_SceneLight (base, NULL) == first && first->color[0] == 0.5f;
	KP_SceneLightHide (base + 1);
	lights_e.hidden = KP_SceneLight (base + 1, &info) && info.hidden == 1;
	third = KP_SceneLight (base + 2, &info);
	lights_e.read = third && third->origin[0] == 136 && info.kind == KP_SCENE_LIGHT_MODULE && info.owner == handle_e
		&& !info.hidden;
}

static const kpframeevents_t	events_e = { KPFRAMEEVENTS_INIT, .SceneAssembled = SceneAssembled_E };

static void Host_SceneLights_f (void)
{
	if (Cmd_Argc () > 1 && !strcmp (Cmd_Argv (1), "on"))
	{
		memset (&lights_e, 0, sizeof(lights_e));
		if (!handle_e)
			handle_e = KP_FrameEventsAdd (&events_e, NULL);
		return;
	}
	Com_Printf ("host_scenelights scenes %s added %d first_kept %d hidden %d read %d\n",
		lights_e.scenes ? "some" : "none", lights_e.added, lights_e.first_kept, lights_e.hidden, lights_e.read);
	KP_FrameEventsRemove (handle_e);
	handle_e = 0;
}

void Host_FrameEventsInit (void)
{
	Cmd_AddCommand ("host_frameevents", Host_FrameEvents_f);
	Cmd_AddCommand ("host_hudreassemble", Host_HudReassemble_f);
	Cmd_AddCommand ("host_scenelights", Host_SceneLights_f);
}
