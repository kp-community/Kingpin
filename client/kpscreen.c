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
// the client's screen layers: the registered layers, the menu stack they are pushed on and the input of its top
// (kpscreen.h)
#include "client.h"
#include "kpscreen.h"

#define MAX_REGISTRANTS		16	// modules'
#define MAX_STACK			16
#define MAX_KEYS			256

// a registration of at least this size has the member (ref_ex.h)
#define CALL_END(m)		REFEX_END (kpscreenlayer_t, m)

typedef struct
{
	int				handle;		// 0: a free entry
	qboolean		upstream;
	int				module;		// the module whose call registered it (KP_ModuleCalling), -1 for none
	const char		*name;		// upstream's: its name in the input log (static text), NULL for none
	kpscreenlayer_t	calls;		// a full struct: the members past the registrant's size are NULL
	void			*user;
} registrant_t;

typedef struct
{
	registrant_t	*reg;
	int				flags;		// the pointer mode (kppointer_t, or KP_POINTER_GAME), KP_LAYER_OVER and KP_LAYER_GAME
} layer_t;

// a line of a menu: a copy of what the registrant gave, in registration order
typedef struct
{
	int				handle;
	int				module;		// the module whose call registered it (KP_ModuleCalling), -1 for none
	int				layer;		// the layer an entry pushes
	int				pointer;	// the entry's kppointer_t
	char			label[KP_MAX_LINE_LABEL + 1];
} entry_t;

typedef struct
{
	int				handle;
	int				module;
	char			label[KP_MAX_LINE_LABEL + 1];
	char			command[KP_MAX_CONTROL_COMMAND + 1];
} control_t;

static registrant_t	regs[KP_MAX_UPSTREAM_LAYERS + MAX_REGISTRANTS];	// upstream's first
static int			last_handle;	// handles are never reused, and one sequence serves layers, entries and controls
static entry_t		entries[KP_MAX_MENU_ENTRIES];
static int			num_entries;
static control_t	controls[KP_MAX_CONTROLS];
static int			num_controls;
static layer_t		stack[MAX_STACK];
static int			depth;
static int			detach_added;	// KP_ModulesAddDetach has been called
static int			held[MAX_KEYS];	// per key, the handle of the layer that took its press and has not had its release

static void RemoveModule (int module);

static registrant_t *Find (int handle)
{
	int		i;

	if (handle <= 0)
		return NULL;
	for (i = 0; i < (int)(sizeof(regs) / sizeof(regs[0])); i++)
	{
		if (regs[i].handle == handle)
			return &regs[i];
	}
	return NULL;
}

// the place of the registrant on the stack, -1 when it is not on it
static int StackIndex (const registrant_t *r)
{
	int		i;

	for (i = 0; i < depth; i++)
	{
		if (stack[i].reg == r)
			return i;
	}
	return -1;
}

static registrant_t *Top (void)
{
	return depth ? stack[depth - 1].reg : NULL;
}

// the member's value when the registration's size reaches it, else NULL
#define CALL_OF(layer, m)	((layer)->size >= (int)CALL_END (m) ? (layer)->m : NULL)

// the first registration of a module, of any kind, has upstream remove what the module leaves after its Shutdown
static void EnsureDetach (void)
{
	if (detach_added)
		return;
	KP_ModulesAddDetach (RemoveModule);
	detach_added = 1;
}

static int Add (const kpscreenlayer_t *layer, void *user, int first, int count)
{
	registrant_t	*r;
	int		i;

	if (!layer)
	{
		Com_Printf ("screen layers: a registration of no layer is refused\n");
		return 0;
	}
	if (layer->size < (int)CALL_END (LayerDrawing) || layer->size > (int)sizeof (*layer))
	{
		Com_Printf ("screen layers: a registration of size %i is refused (%i to %i)\n", layer->size,
			(int)CALL_END (LayerDrawing), (int)sizeof (*layer));
		return 0;
	}
	for (i = first; i < first + count && regs[i].handle; i++)
		;
	if (i == first + count)
	{
		Com_Printf ("screen layers: the table holds %i layers, one more is not added\n", count);
		return 0;
	}
	if (first)
		EnsureDetach ();
	r = &regs[i];
	memset (&r->calls, 0, sizeof(r->calls));
	r->calls.size = (int)sizeof (r->calls);
	r->calls.LayerDrawing = layer->LayerDrawing;
	r->calls.KeyPressed = CALL_OF (layer, KeyPressed);
	r->calls.KeyReleased = CALL_OF (layer, KeyReleased);
	r->calls.KeyCancelled = CALL_OF (layer, KeyCancelled);
	r->calls.CharacterTyped = CALL_OF (layer, CharacterTyped);
	r->calls.MouseMoved = CALL_OF (layer, MouseMoved);
	r->calls.LayerPopped = CALL_OF (layer, LayerPopped);
	r->user = user;
	r->upstream = first == 0;
	r->name = NULL;
	r->module = r->upstream ? -1 : KP_ModuleCalling ();		// upstream's own belong to no module
	r->handle = ++last_handle;
	return r->handle;
}

int KP_ScreenLayerAdd (const kpscreenlayer_t *layer, void *user)
{
	return Add (layer, user, KP_MAX_UPSTREAM_LAYERS, MAX_REGISTRANTS);
}

int KP_ScreenLayerAddUpstream (const kpscreenlayer_t *layer, void *user)
{
	if (KP_ModuleCalling () >= 0)
	{
		Com_Printf ("screen layers: upstream's registration is refused inside a module's call\n");
		return 0;
	}
	return Add (layer, user, 0, KP_MAX_UPSTREAM_LAYERS);
}

// the layer lets go of every key it holds (r is NULL: every layer's keys): KeyCancelled for each when call is set
static void CancelKeys (const registrant_t *r, qboolean call)
{
	registrant_t	*holder;
	int		only = r ? r->handle : 0, key, handle;

	for (key = 0; key < MAX_KEYS; key++)
	{
		handle = held[key];
		if (!handle || (only && handle != only))
			continue;
		held[key] = 0;
		// the holder is looked up each time: a KeyCancelled may change the stack
		holder = call ? Find (handle) : NULL;
		if (holder && StackIndex (holder) >= 0 && holder->calls.KeyCancelled)
			holder->calls.KeyCancelled (holder->user, key);
	}
}

void KP_ScreenLayersCancel (void)
{
	CancelKeys (NULL, true);
}

// whether the layer takes the keys and the mouse: a game-mode layer is asked for keys only while the game has them
static qboolean TakesInput (const layer_t *l)
{
	return !(l->flags & KP_LAYER_GAME);
}

// how many layers at the bottom of the stack take no input: the game-mode layers, which Push keeps below the others
static int GameLayers (void)
{
	int		n = 0;

	while (n < depth && !TakesInput (&stack[n]))
		n++;
	return n;
}

// ---- the input log's note (kpscreen.h): what the stack does while one input event is handled ----

#define NOTE_BEFORE		640		// "dest=.. stack=..": sixteen layers' tokens of about 34 characters each fit
#define NOTE_STEPS		1024
#define NOTE_TOKEN		64

static struct
{
	qboolean	open;
	int			frame;			// the host frame it was opened in
	int			dest;			// cls.key_dest then
	qboolean	changed;		// the stack changed
	qboolean	engaged;		// a layer took a press or got a release
	qboolean	full;			// the steps ended in ",..."
	int			steps_len;
	char		before[NOTE_BEFORE];
	char		steps[NOTE_STEPS];		// chronological, comma-separated
} note;

// appends to out, never past size - 1
static void Put (char *out, int size, int *len, const char *fmt, ...) KP_PRINTF (4, 5);

static void Put (char *out, int size, int *len, const char *fmt, ...)
{
	va_list	ap;
	int		n;

	if (*len >= size - 1)
		return;
	va_start (ap, fmt);
	n = vsnprintf (out + *len, size - *len, fmt, ap);
	va_end (ap);
	if (n < 0)
		out[*len] = 0;
	else
		*len += n < size - *len ? n : size - 1 - *len;
}

static const char *DestName (int dest)
{
	switch (dest)
	{
	case key_console:	return "console";
	case key_message:	return "message";
	case key_menu:		return "menu";
	default:			return "game";
	}
}

// a layer's flags as the log spells them: system, own or game, then +over; other values in hex; "" for none
static void FlagsText (char *out, int size, int flags)
{
	int		pointer = flags & KP_LAYER_POINTERMASK;
	const char	*base = flags & KP_LAYER_GAME ? "game" : pointer == KP_POINTER_SYSTEM ? "system" :
		pointer == KP_POINTER_OWN ? "own" : "";
	qboolean	usual = !(flags & ~(KP_LAYER_POINTERMASK | KP_LAYER_OVER | KP_LAYER_GAME)) && pointer <= KP_POINTER_OWN &&
		!((flags & KP_LAYER_GAME) && pointer);

	if (!usual)
		snprintf (out, size, "0x%x", (unsigned)flags);
	else
		snprintf (out, size, "%s%s", base, !(flags & KP_LAYER_OVER) ? "" : base[0] ? "+over" : "over");
}

// <name>#<handle>[:<flags>]: a menu by its name (upstream's layer with none: "menu"), a module's layer as m<index>, the
// index being the module's place in the build's module list, any other as "layer"
static void TokenText (char *out, int size, const registrant_t *r, int flags)
{
	char	who[16], text[32];

	if (r->upstream)
		snprintf (who, sizeof(who), "%.15s", r->name ? r->name : "menu");
	else if (r->module >= 0)
		snprintf (who, sizeof(who), "m%d", r->module);
	else
		snprintf (who, sizeof(who), "layer");
	FlagsText (text, sizeof(text), flags);
	snprintf (out, size, "%s#%d%s%s", who, r->handle, text[0] ? ":" : "", text);
}

// the token of the layer as it is on the stack now (flags 0 when it is not); "" when no note is open
static void NoteToken (char *out, int size, const registrant_t *r)
{
	int		i;

	out[0] = 0;
	if (!note.open)
		return;
	i = StackIndex (r);
	TokenText (out, size, r, i >= 0 ? stack[i].flags : 0);
}

// the stack's tokens, the top first, or "none"
static void PutStack (char *out, int size, int *len)
{
	char	token[NOTE_TOKEN];
	int		i;

	for (i = depth - 1; i >= 0; i--)
	{
		TokenText (token, sizeof(token), stack[i].reg, stack[i].flags);
		Put (out, size, len, "%s%s", i == depth - 1 ? "" : ",", token);
	}
	if (!depth)
		Put (out, size, len, "none");
}

// adds a step; a step that would not fit ends the text with ",..." and the ones after it are not kept
static void AddStep (const char *step)
{
	int		sep = note.steps_len > 0;

	if (note.full)
		return;
	if (note.steps_len + sep + (int)strlen (step) > NOTE_STEPS - 5)
	{
		Put (note.steps, NOTE_STEPS, &note.steps_len, ",...");
		note.full = true;
		return;
	}
	Put (note.steps, NOTE_STEPS, &note.steps_len, "%s%s", sep ? "," : "", step);
}

// the stack changed: op + (pushed), ^ (pushed again), - (popped), x (removed) or ! (dropped by a clear that gave up)
static void NoteChange (char op, const registrant_t *r, int flags)
{
	char	token[NOTE_TOKEN], step[NOTE_TOKEN + 2];

	if (!note.open)
		return;
	TokenText (token, sizeof(token), r, flags);
	snprintf (step, sizeof(step), "%c%s", op, token);
	AddStep (step);
	note.changed = true;
}

// the layer (its token from NoteToken) was asked about a key and answered; engaged: it took the press or got its
// release
static void NoteAsked (const char *token, const char *answer, qboolean engaged)
{
	char	step[NOTE_TOKEN + 16];

	if (!note.open)
		return;
	snprintf (step, sizeof(step), "%s/%s", token, answer);
	AddStep (step);
	note.engaged |= engaged;
}

// the note's text: where the keys went and the stack before, the steps, and with after the keys and the stack now
static void NoteText (char *out, int size, qboolean after)
{
	int		len = 0;

	out[0] = 0;
	Put (out, size, &len, "%s", note.before);
	if (note.steps_len)
		Put (out, size, &len, " steps=%s", note.steps);
	if (after && cls.key_dest != note.dest)
		Put (out, size, &len, " dest_after=%s", DestName (cls.key_dest));
	if (after && note.changed)
	{
		Put (out, size, &len, " stack_after=");
		PutStack (out, size, &len);
	}
}

// an earlier frame's note was never ended (an error unwound past its caller): written as it was
static void NoteAbort (void)
{
	char	text[KP_SCREEN_NOTE_TEXT];

	NoteText (text, sizeof(text), false);
	note.open = false;
	KPLOG (LA_INPUT, LL_DEBUG, "input.aborted", "%s", text);
}

int KP_ScreenLayersNoteBegin (void)
{
	int		frame = KPLog_FrameCount (), len = 0;

	if (!KPLOG_ON (LA_INPUT, LL_DEBUG))
		return 0;
	if (note.open)
	{
		if (note.frame == frame)
			return 0;
		NoteAbort ();
	}
	note.open = true;
	note.frame = frame;
	note.dest = cls.key_dest;
	note.changed = note.engaged = note.full = false;
	note.steps_len = 0;
	note.steps[0] = 0;
	note.before[0] = 0;
	Put (note.before, sizeof(note.before), &len, "dest=%s stack=", DestName (note.dest));
	PutStack (note.before, sizeof(note.before), &len);
	return 1;
}

int KP_ScreenLayersNoted (void)
{
	return note.open && ( note.changed || note.engaged );
}

int KP_ScreenLayersNoteEnd (char *out, int size)
{
	int		result = KP_ScreenLayersNoted ();

	if (out && size > 0)
	{
		out[0] = 0;
		if (note.open)
			NoteText (out, size, true);
	}
	note.open = false;
	return result;
}

// a call that opened a note ends it here: the input.layer event is head + the note, written when the stack changed, or
// always (a refused push)
static void CallEnd (qboolean always, const char *fmt, ...) KP_PRINTF (2, 3);

static void CallEnd (qboolean always, const char *fmt, ...)
{
	char	head[96], text[KP_SCREEN_NOTE_TEXT];
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (head, sizeof(head), fmt, ap);
	va_end (ap);
	if (KP_ScreenLayersNoteEnd (text, sizeof(text)) || always)
		KPLOG (LA_INPUT, LL_DEBUG, "input.layer", "%s %s", head, text);
}

void KP_ScreenLayerName (int handle, const char *name)
{
	registrant_t	*r = Find (handle);

	if (r && r->upstream)
		r->name = name;
}

// takes the entry at index i off the stack; the keys it holds are cancelled first (the layer is called for each only
// when call is set)
static void Unstack (int i, qboolean popped, qboolean call)
{
	registrant_t	*r = stack[i].reg;
	qboolean	took_input;
	int		flags;

	CancelKeys (r, call);
	i = StackIndex (r);		// a KeyCancelled may have changed the stack
	if (i < 0)
		return;
	took_input = TakesInput (&stack[i]);
	flags = stack[i].flags;
	memmove (&stack[i], &stack[i + 1], (depth - i - 1) * sizeof(stack[0]));
	depth--;
	if (took_input && depth == GameLayers ())
		cls.key_dest = key_game;
	NoteChange (popped ? '-' : 'x', r, flags);
	if (popped && r->calls.LayerPopped)
		r->calls.LayerPopped (r->user);
}

static void DropEntry (int i)
{
	memmove (&entries[i], &entries[i + 1], (num_entries - i - 1) * sizeof(entries[0]));
	num_entries--;
}

static void DropControl (int i)
{
	memmove (&controls[i], &controls[i + 1], (num_controls - i - 1) * sizeof(controls[0]));
	num_controls--;
}

// the entries that push the layer leave the menu
static void RemoveEntriesOf (int layer)
{
	int		i;

	for (i = num_entries - 1; i >= 0; i--)
	{
		if (entries[i].layer == layer)
			DropEntry (i);
	}
}

// takes a module's layer off the stack and out of the table; call: the layer's KeyCancelled is called
static void Detach (registrant_t *r, qboolean call)
{
	int		i = StackIndex (r), handle = r->handle;

	RemoveEntriesOf (handle);
	if (i >= 0)
		Unstack (i, false, call);
	if (r->handle == handle)		// a KeyCancelled may have registered into the slot again
		r->handle = 0;
}

void KP_ScreenLayerRemove (int handle)
{
	registrant_t	*r = Find (handle);
	int		opened = KP_ScreenLayersNoteBegin ();

	if (r && !r->upstream)		// upstream's own layers are not removed
		Detach (r, true);
	if (opened)
		CallEnd (false, "call=remove handle=%d", handle);
}

// the module's controls leave the menu: how many
static int RemoveControlsOf (int module)
{
	int		i, n = 0;

	for (i = num_controls - 1; i >= 0; i--)
	{
		if (controls[i].module == module)
		{
			DropControl (i);
			n++;
		}
	}
	return n;
}

// the module's entries leave the menu: how many
static int RemoveEntriesOfModule (int module)
{
	int		i, n = 0;

	for (i = num_entries - 1; i >= 0; i--)
	{
		if (entries[i].module == module)
		{
			DropEntry (i);
			n++;
		}
	}
	return n;
}

// a module's Shutdown has ended: its controls, entries and layers are removed, and the module is not called any more
// (KP_ModulesAddDetach)
static void RemoveModule (int module)
{
	int		i, layers = 0, opened = KP_ScreenLayersNoteBegin ();
	int		removed_controls = RemoveControlsOf (module), removed_entries = RemoveEntriesOfModule (module);

	for (i = KP_MAX_UPSTREAM_LAYERS; i < (int)(sizeof(regs) / sizeof(regs[0])); i++)
	{
		if (regs[i].handle && regs[i].module == module)
		{
			Detach (&regs[i], false);
			layers++;
		}
	}
	if (removed_entries || removed_controls)
		Com_DPrintf ("screen layers: %d layers, %d menu entries, %d controls of module %d removed\n", layers,
			removed_entries, removed_controls, module);
	else if (layers)
		Com_DPrintf ("screen layers: %d layers of module %d removed\n", layers, module);
	if (opened)
		CallEnd (false, "call=detach handle=%d", module);
}

// takes layers off the stack, the top first, until r is on top (r is NULL: until the stack is empty, or holds only
// the game-mode layers when keep_game is set). Each LayerPopped may push again, so this stops after MAX_STACK * 4
// pops: false then. true as well when r left the stack, which the caller finds out for itself
static qboolean PopDownTo (const registrant_t *r, qboolean keep_game)
{
	int		guard;

	for (guard = 0; ; guard++)
	{
		int		keep = r ? StackIndex (r) + 1 : keep_game ? GameLayers () : 0;

		if ((r && !keep) || depth <= keep)
			return true;
		if (guard == MAX_STACK * 4)
			return false;
		Unstack (depth - 1, true, true);
	}
}

// whether the flags are refused for the registrant: the line says why. Upstream's own layers (the menus) alone may
// have no pointer mode, which leaves the mouse as the game has it under a menu
static qboolean FlagsRefused (const registrant_t *r, int flags)
{
	int		pointer = flags & KP_LAYER_POINTERMASK;

	if (flags & ~(KP_LAYER_POINTERMASK | KP_LAYER_OVER | KP_LAYER_GAME))
	{
		Com_Printf ("screen layers: flags %#x are refused (only a pointer mode, KP_LAYER_OVER and KP_LAYER_GAME)\n", flags);
		return true;
	}
	if (flags & KP_LAYER_GAME)
	{
		if (pointer)
			Com_Printf ("screen layers: a pointer mode with KP_LAYER_GAME is refused (the game keeps the mouse)\n");
		return pointer != 0;
	}
	if (pointer != KP_POINTER_SYSTEM && pointer != KP_POINTER_OWN && !(pointer == KP_POINTER_GAME && r->upstream))
	{
		Com_Printf ("screen layers: pointer %i is refused (1 the system's, 2 the layer's own)\n", pointer);
		return true;
	}
	return false;
}

// whether a layer on the stack would change between game mode and taking input with these flags, which would break
// the stack's order: refused, with a line
static qboolean KindRefused (const registrant_t *r, int flags)
{
	int		i = StackIndex (r);

	if (i < 0 || TakesInput (&stack[i]) == ((flags & KP_LAYER_GAME) == 0))
		return false;
	Com_Printf ("screen layers: a layer on the stack is not pushed again as the other kind of layer, pop it first\n");
	return true;
}

// whether a push of the registrant with these flags is refused: the line says why
static qboolean PushRefused (const registrant_t *r, int handle, int flags)
{
	if (!r)
	{
		Com_Printf ("screen layers: push of %i, which is not a registered layer, is refused\n", handle);
		return true;
	}
	if (r->upstream && KP_ModuleCalling () >= 0)
	{
		Com_Printf ("screen layers: push of %i, one of upstream's layers, is refused inside a module's call\n", handle);
		return true;
	}
	return FlagsRefused (r, flags) || KindRefused (r, flags);
}

// whether the stack has no place for one more layer: the line says so
static qboolean StackFull (void)
{
	if (depth < MAX_STACK)
		return false;
	Com_Printf ("screen layers: more than %i layers stacked, this one is not pushed\n", MAX_STACK);
	return true;
}

// puts the layer on the stack when it is not there: a game-mode layer just above the others, any other on top; the
// flags apply, and a layer that takes input has the keys
static int Place (registrant_t *r, int flags)
{
	int		i = StackIndex (r), at, was = i >= 0;

	if (i < 0)
	{
		if (StackFull ())
			return 0;
		at = flags & KP_LAYER_GAME ? GameLayers () : depth;
		memmove (&stack[at + 1], &stack[at], (depth - at) * sizeof(stack[0]));
		stack[at].reg = r;
		depth++;
		i = at;
	}
	else if (KindRefused (r, flags))		// a KeyCancelled has pushed it meanwhile
		return 0;
	stack[i].flags = flags;
	NoteChange (was ? '^' : '+', r, flags);
	if (!(flags & KP_LAYER_GAME))
		cls.key_dest = key_menu;	// the only write into key_menu in the client: it holds exactly while a layer that takes input is stacked
	return 1;
}

static int Push (int handle, int flags)
{
	registrant_t	*r = Find (handle);
	qboolean	game = (flags & KP_LAYER_GAME) != 0;

	if (PushRefused (r, handle, flags) || (StackIndex (r) < 0 && StackFull ()))		// refused before anything changes
		return 0;
	// a layer that takes input and is not on the stack becomes the top: every held key is cancelled first, and a
	// KeyCancelled may change the stack, the layer's own registration and place in it included
	if (StackIndex (r) < 0 && !game)
	{
		KP_ScreenLayersCancel ();
		r = Find (handle);
	}
	// a layer that takes input and is already on the stack comes back to the top: those above it are popped, the top
	// first (a game-mode layer stays where it is)
	if (r && !game && StackIndex (r) >= 0)
	{
		if (!PopDownTo (r, false))
		{
			Com_Printf ("screen layers: the layers keep pushing while this one is brought up, it is not pushed\n");
			return 0;
		}
		r = Find (handle);		// a LayerPopped may have removed it
	}
	if (!r)
	{
		Com_Printf ("screen layers: push of %i, which was removed meanwhile, is refused\n", handle);
		return 0;
	}
	return Place (r, flags);
}

// a push, pop, removal or clear that no open note covers (a command, a disconnect, a module's detach) is an input.layer
// event of its own; one made inside a key event or another call adds to that note
int KP_ScreenLayerPush (int handle, int flags)
{
	int		opened = KP_ScreenLayersNoteBegin (), pushed = Push (handle, flags);
	char	text[32];

	if (opened)
	{
		FlagsText (text, sizeof(text), flags);
		CallEnd (!pushed, "call=push handle=%d flags=%s result=%d", handle, text[0] ? text : "0", pushed);
	}
	return pushed;
}

void KP_ScreenLayerPop (int handle)
{
	registrant_t	*r = Find (handle);
	int		i = r ? StackIndex (r) : -1, opened = KP_ScreenLayersNoteBegin ();

	if (i >= 0 && !(r->upstream && KP_ModuleCalling () >= 0))		// upstream pops its own layers
		Unstack (i, true, true);
	if (opened)
		CallEnd (false, "call=pop handle=%d", handle);
}

int KP_ScreenLayerStacked (int handle)
{
	registrant_t	*r = Find (handle);

	return r && StackIndex (r) >= 0;
}

int KP_ScreenLayerOnTop (int handle)
{
	registrant_t	*r = Top ();

	return r && handle > 0 && r->handle == handle;
}

int KP_ScreenLayerFlags (int handle)
{
	registrant_t	*r = Find (handle);
	int		i = r ? StackIndex (r) : -1;

	return i >= 0 ? stack[i].flags : 0;
}

int KP_ScreenLayerDepth (void)
{
	return depth;
}

int KP_ScreenLayerTop (void)
{
	registrant_t	*r = Top ();

	return r ? r->handle : 0;
}

int KP_ScreenLayerPointer (void)
{
	return depth ? stack[depth - 1].flags & KP_LAYER_POINTERMASK : KP_POINTER_GAME;
}

void KP_ScreenLayersClear (int game_layers)
{
	int		opened = KP_ScreenLayersNoteBegin (), i;

	if (!PopDownTo (NULL, !game_layers))
	{
		int		keep = game_layers ? 0 : GameLayers ();

		Com_Printf ("screen layers: the layers keep pushing while the stack is cleared; %i are dropped\n", depth - keep);
		for (i = keep; i < depth; i++)
			NoteChange ('!', stack[i].reg, stack[i].flags);
		memset (held, 0, sizeof(held));
		depth = keep;
		cls.key_dest = key_game;
	}
	if (opened)
		CallEnd (false, "call=clear handle=0 flags=%d", game_layers != 0);
}

// the frame's size, scale and pointer position, as the layers draw in them
static void ScreenSetup (kpscreen_t *s)
{
	int		chat_top;

	s->time = cls.realtime;
	s->screen_width = viddef.width;
	s->screen_height = viddef.height;
	s->scale = SCR_MenuScale ();
	s->width = (int)(viddef.width / s->scale);
	s->height = (int)(viddef.height / s->scale);
	if (IN_PointerPosition (&s->pointer_x, &s->pointer_y))
	{
		s->pointer_x /= s->scale;
		s->pointer_y /= s->scale;
	}
	else
		s->pointer_x = s->pointer_y = -1;
	s->console_scale = SCR_ConScale ();
	if (Con_ChatTopY (&chat_top))
		s->chat_top_y = chat_top / s->scale;
	else
		s->chat_top_y = -1;
}

// every game-mode layer, then the top layer that takes input and the layers it is drawn over (they stop at the last
// game-mode layer), the lowest first, and how many they are; the list is made before any layer draws, as a
// LayerDrawing may change the stack
static int ShownLayers (registrant_t **shown, int *handles)
{
	int		i, n = 0, games = GameLayers (), first = depth - 1;

	while (first > games && (stack[first].flags & KP_LAYER_OVER))
		first--;
	if (first < games)		// no layer takes input
		first = depth;
	for (i = 0; i < depth; i++)
	{
		if (i >= games && i < first)
			continue;
		shown[n] = stack[i].reg;
		handles[n] = shown[n]->handle;
		n++;
	}
	return n;
}

// a layer that an earlier one popped or removed is not drawn
static qboolean CanDraw (const registrant_t *r, int handle)
{
	return r->handle == handle && StackIndex (r) >= 0 && r->calls.LayerDrawing;
}

void KP_ScreenLayersDraw (void)
{
	registrant_t	*shown[MAX_STACK];
	int				handles[MAX_STACK];
	kpscreen_t		screen;
	int		i, n;
	qboolean	module_drew = false;	// a layer that may have changed the 2D scale has drawn

	if (!depth)
		return;
	n = ShownLayers (shown, handles);
	ScreenSetup (&screen);
	for (i = 0; i < n; i++)
	{
		if (!CanDraw (shown[i], handles[i]))
			continue;
		// each layer starts in the screen's scale: a module's layer before it may have set its own (the menus do not)
		if (re.Set2DScale && (screen.scale > 1.0f || module_drew))
			re.Set2DScale (screen.scale);
		shown[i]->calls.LayerDrawing (shown[i]->user, &screen);
		module_drew |= !shown[i]->upstream;
	}
	if (re.Set2DScale && (screen.scale > 1.0f || module_drew))
		re.Set2DScale (1);
}

// offers the press to the layer, which holds the key while it is called: a KeyPressed that takes the layer off the
// stack gets this key's KeyCancelled. Returns whether the layer took it
static int LayerKeyPressed (registrant_t *r, int key, int repeat)
{
	int		handle = r->handle, had = held[key] == handle, taken;
	char	token[NOTE_TOKEN];

	NoteToken (token, sizeof(token), r);
	if (!r->calls.KeyPressed)
	{
		NoteAsked (token, "nocall", false);
		return 0;
	}
	held[key] = handle;
	taken = r->calls.KeyPressed (r->user, key, repeat) != 0;
	NoteAsked (token, taken ? "took" : "declined", taken);		// after the call: its pushes and pops come before it
	if (!taken && !had && held[key] == handle)		// declined: not held, unless an earlier press of it was taken
		held[key] = 0;
	return taken;
}

// offers the press to the game-mode layers from the top down until one takes it. The layers are listed first, as a
// KeyPressed may change the stack: one that left is skipped, one pushed is not asked, and the asking stops when a layer
// that takes input was pushed (the loop's condition: while every layer on the stack is a game-mode layer, each one
// found on it is one)
static int GameKeyPressed (int key, int repeat)
{
	int		handles[MAX_STACK], n = GameLayers (), i;

	for (i = 0; i < n; i++)
		handles[i] = stack[n - 1 - i].reg->handle;
	for (i = 0; i < n && depth == GameLayers (); i++)
	{
		registrant_t	*r = Find (handles[i]);

		if (r && StackIndex (r) >= 0 && LayerKeyPressed (r, key, repeat))
			return 1;
	}
	return 0;
}

// a key's release goes to the layer that holds the press (none: nothing). Returns whether a layer held it
static int LayerKeyReleased (int key)
{
	registrant_t	*r = Find (held[key]);
	int		holds = held[key] != 0;

	held[key] = 0;
	if (r && StackIndex (r) >= 0)
	{
		char	token[NOTE_TOKEN];

		NoteToken (token, sizeof(token), r);
		qboolean	called = r->calls.KeyReleased != NULL;	// read before the call, which may remove the layer

		if (called)
			r->calls.KeyReleased (r->user, key);
		NoteAsked (token, called ? "released" : "nocall", true);
	}
	return holds;
}

int KP_ScreenLayersKey (int key, int down, int repeat)
{
	registrant_t	*r;

	if (!depth || key < 0 || key >= MAX_KEYS)
		return 0;
	if (!down)
		return LayerKeyReleased (key);
	if (TakesInput (&stack[depth - 1]))
		return LayerKeyPressed (Top (), key, repeat);
	r = Find (held[key]);
	if (r)		// held by a game-mode layer: its auto-repeats are that layer's
		return LayerKeyPressed (r, key, repeat);
	return GameKeyPressed (key, repeat);
}

void KP_ScreenLayersCharacter (int c)
{
	registrant_t	*r = Top ();

	if (r && TakesInput (&stack[depth - 1]) && r->calls.CharacterTyped)
		r->calls.CharacterTyped (r->user, c);
}

void KP_ScreenLayersMouse (float dx, float dy, float x, float y)
{
	registrant_t	*r = Top ();
	float			scale;

	if (!r || !TakesInput (&stack[depth - 1]) || !r->calls.MouseMoved)
		return;
	scale = SCR_MenuScale ();
	r->calls.MouseMoved (r->user, dx / scale, dy / scale, x / scale, y / scale);
}

// ---- menu entries and controls ----

static int FindEntry (int handle)
{
	int		i;

	for (i = 0; handle > 0 && i < num_entries; i++)
	{
		if (entries[i].handle == handle)
			return i;
	}
	return -1;
}

static int FindControl (int handle)
{
	int		i;

	for (i = 0; handle > 0 && i < num_controls; i++)
	{
		if (controls[i].handle == handle)
			return i;
	}
	return -1;
}

// whether the size of a menu entry or control registration is refused: the line says so
static qboolean RegistrationSizeRefused (const char *what, int size, int end, int full)
{
	if (size >= end && size <= full)
		return false;
	Com_Printf ("screen layers: a %s of size %i is refused (%i to %i)\n", what, size, end, full);
	return true;
}

// whether the label is refused: 1 to KP_MAX_LINE_LABEL characters from 32 to 126
static qboolean LabelRefused (const char *label)
{
	size_t	i, n = label ? strlen (label) : 0;

	for (i = 0; i < n && label[i] >= 32 && label[i] <= 126; i++)
		;
	if (n >= 1 && n <= KP_MAX_LINE_LABEL && i == n)
		return false;
	Com_Printf ("screen layers: a label that is not 1 to %i characters of 32 to 126 is refused\n", KP_MAX_LINE_LABEL);
	return true;
}

static qboolean IsLetter (char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static qboolean IsAlnum (char c)
{
	return IsLetter (c) || (c >= '0' && c <= '9');
}

// whether the text is prefix_name or +prefix_name (KP-RFC 0001 section 9): a prefix of 2 to 8 letters and digits, the
// first a letter, that is not KP in any case, then _, then letters, digits and _. *button is set for the + form. The
// tail holds nothing the keys menu's bind line would split at (a quote, a semicolon, a line break)
static qboolean CommandForm (const char *c, qboolean *button)
{
	int		n = 0;

	*button = *c == '+';
	c += *button;
	if (!IsLetter (*c))
		return false;
	while (IsAlnum (c[n]))
		n++;
	if (n < 2 || n > 8 || c[n] != '_' || (n == 2 && (c[0] | 32) == 'k' && (c[1] | 32) == 'p'))
		return false;
	c += n + 1;
	if (!*c)
		return false;
	while (IsAlnum (*c) || *c == '_')
		c++;
	return !*c;
}

// why the command is refused as a control's, NULL when it is not: not the form, already a control, not registered (for
// +name: with its -name). name is a copy of it that Cmd_Exists takes
static const char *CommandProblem (const char *command, char *name)
{
	qboolean	button;
	int			i;

	if (!command || strlen (command) > KP_MAX_CONTROL_COMMAND || !CommandForm (command, &button))
		return "is not prefix_name or +prefix_name of at most 31 characters";
	memcpy (name, command, strlen (command) + 1);
	for (i = 0; i < num_controls; i++)
	{
		if (!Q_stricmp (controls[i].command, name))
			return "is already a control";
	}
	if (!Cmd_Exists (name))
		return "is not a registered command";
	name[0] = '-';
	if (button && !Cmd_Exists (name))
		return "has no registered - command";
	return NULL;
}

// whether the entry is refused: the line says why
static qboolean EntryRefused (const kpmenuentry_t *entry)
{
	registrant_t	*l;

	if (!entry)
	{
		Com_Printf ("screen layers: a menu entry of no struct is refused\n");
		return true;
	}
	if (RegistrationSizeRefused ("menu entry", entry->size, (int)REFEX_END (kpmenuentry_t, pointer),
		(int)sizeof (*entry)) || LabelRefused (entry->label))
		return true;
	l = Find (entry->layer);
	if (!l || l->upstream || l->module != KP_ModuleCalling ())
		Com_Printf ("screen layers: a menu entry for %i, which is not a layer of the same registrant, is refused\n",
			entry->layer);
	else if (entry->pointer != KP_POINTER_SYSTEM && entry->pointer != KP_POINTER_OWN)
		Com_Printf ("screen layers: pointer %i is refused for a menu entry (1 the system's, 2 the layer's own)\n",
			entry->pointer);
	else if (num_entries == KP_MAX_MENU_ENTRIES)
		Com_Printf ("screen layers: the Options menu holds %i entries, one more is not added\n", KP_MAX_MENU_ENTRIES);
	else
		return false;
	return true;
}

int KP_MenuEntryAdd (const kpmenuentry_t *entry)
{
	entry_t		*e;

	if (EntryRefused (entry))
		return 0;
	EnsureDetach ();
	e = &entries[num_entries++];
	e->handle = ++last_handle;
	e->module = KP_ModuleCalling ();
	e->layer = entry->layer;
	e->pointer = entry->pointer;
	memcpy (e->label, entry->label, strlen (entry->label) + 1);
	return e->handle;
}

void KP_MenuEntryRemove (int handle)
{
	int		i = FindEntry (handle);

	if (i >= 0)
		DropEntry (i);
}

// the command's text for a printed line: up to 40 characters, and no further than the first one outside 32 to 126
// (the module's string may hold anything), with "..." where it stops short
static const char *CommandText (const char *command, char *buf)
{
	int		n = 0;

	if (!command)
		return "(none)";
	while (n < 40 && command[n] >= 32 && command[n] <= 126)
		n++;
	memcpy (buf, command, n);
	strcpy (buf + n, command[n] ? "..." : "");
	return buf;
}

// whether the control is refused: the line says why
static qboolean ControlRefused (const kpcontrol_t *control)
{
	char			name[KP_MAX_CONTROL_COMMAND + 1], text[44];
	const char		*problem;

	if (!control)
	{
		Com_Printf ("screen layers: a control of no struct is refused\n");
		return true;
	}
	if (RegistrationSizeRefused ("control", control->size, (int)REFEX_END (kpcontrol_t, command),
		(int)sizeof (*control)) || LabelRefused (control->label))
		return true;
	problem = CommandProblem (control->command, name);
	if (problem)
		Com_Printf ("screen layers: the command %s %s, so the control is refused\n",
			CommandText (control->command, text), problem);
	else if (num_controls == KP_MAX_CONTROLS)
		Com_Printf ("screen layers: Customize Controls holds %i controls, one more is not added\n", KP_MAX_CONTROLS);
	return problem != NULL || num_controls == KP_MAX_CONTROLS;
}

int KP_ControlAdd (const kpcontrol_t *control)
{
	control_t	*c;

	if (ControlRefused (control))
		return 0;
	EnsureDetach ();
	c = &controls[num_controls++];
	c->handle = ++last_handle;
	c->module = KP_ModuleCalling ();
	memcpy (c->label, control->label, strlen (control->label) + 1);
	memcpy (c->command, control->command, strlen (control->command) + 1);
	return c->handle;
}

void KP_ControlRemove (int handle)
{
	int		i = FindControl (handle);

	if (i >= 0)
		DropControl (i);
}

int KP_MenuEntryLine (int i, kpentryline_t *line)
{
	if (i < 0 || i >= num_entries)
		return 0;
	line->handle = entries[i].handle;
	memcpy (line->label, entries[i].label, sizeof(line->label));
	return 1;
}

int KP_ControlLine (int i, kpcontrolline_t *line)
{
	if (i < 0 || i >= num_controls)
		return 0;
	line->handle = controls[i].handle;
	memcpy (line->label, controls[i].label, sizeof(line->label));
	memcpy (line->command, controls[i].command, sizeof(line->command));
	return 1;
}

int KP_MenuEntryPush (int handle)
{
	int		i = FindEntry (handle), layer, pointer;

	if (i < 0)
		return 0;
	layer = entries[i].layer;
	pointer = entries[i].pointer;
	// a layer already stacked (under the menus, after a declined Escape) would take the menus off with it when it came
	// back to the top: it leaves first, and is pushed over the menu that chose it
	KP_ScreenLayerPop (layer);
	return KP_ScreenLayerPush (layer, pointer | KP_LAYER_OVER);
}

int KP_ControlListed (int handle)
{
	return FindControl (handle) >= 0;
}
