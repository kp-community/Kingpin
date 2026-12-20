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
	kpscreenlayer_t	calls;		// a full struct: the members past the registrant's size are NULL
	void			*user;
} registrant_t;

typedef struct
{
	registrant_t	*reg;
	int				flags;		// the pointer mode (kppointer_t, or KP_POINTER_GAME), KP_LAYER_OVER and KP_LAYER_GAME
} layer_t;

static registrant_t	regs[KP_MAX_UPSTREAM_LAYERS + MAX_REGISTRANTS];	// upstream's first
static int			last_handle;	// handles are never reused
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
	if (first && !detach_added)
	{
		KP_ModulesAddDetach (RemoveModule);
		detach_added = 1;
	}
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

// takes the entry at index i off the stack; the keys it holds are cancelled first (the layer is called for each only
// when call is set)
static void Unstack (int i, qboolean popped, qboolean call)
{
	registrant_t	*r = stack[i].reg;
	qboolean	took_input;

	CancelKeys (r, call);
	i = StackIndex (r);		// a KeyCancelled may have changed the stack
	if (i < 0)
		return;
	took_input = TakesInput (&stack[i]);
	memmove (&stack[i], &stack[i + 1], (depth - i - 1) * sizeof(stack[0]));
	depth--;
	if (took_input && depth == GameLayers ())
		cls.key_dest = key_game;
	if (popped && r->calls.LayerPopped)
		r->calls.LayerPopped (r->user);
}

// takes a module's layer off the stack and out of the table; call: the layer's KeyCancelled is called
static void Detach (registrant_t *r, qboolean call)
{
	int		i = StackIndex (r), handle = r->handle;

	if (i >= 0)
		Unstack (i, false, call);
	if (r->handle == handle)		// a KeyCancelled may have registered into the slot again
		r->handle = 0;
}

void KP_ScreenLayerRemove (int handle)
{
	registrant_t	*r = Find (handle);

	if (r && !r->upstream)		// upstream's own layers are not removed
		Detach (r, true);
}

// a module's Shutdown has ended: its layers are removed, and the module is not called any more (KP_ModulesAddDetach)
static void RemoveModule (int module)
{
	int		i, n = 0;

	for (i = KP_MAX_UPSTREAM_LAYERS; i < (int)(sizeof(regs) / sizeof(regs[0])); i++)
	{
		if (regs[i].handle && regs[i].module == module)
		{
			Detach (&regs[i], false);
			n++;
		}
	}
	if (n)
		Com_DPrintf ("screen layers: %d layers of module %d removed\n", n, module);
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
	int		i = StackIndex (r), at;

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
	if (!(flags & KP_LAYER_GAME))
		cls.key_dest = key_menu;	// the only write into key_menu in the client: it holds exactly while a layer that takes input is stacked
	return 1;
}

int KP_ScreenLayerPush (int handle, int flags)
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

void KP_ScreenLayerPop (int handle)
{
	registrant_t	*r = Find (handle);
	int		i = r ? StackIndex (r) : -1;

	if (i >= 0 && !(r->upstream && KP_ModuleCalling () >= 0))		// upstream pops its own layers
		Unstack (i, true, true);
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
	if (!PopDownTo (NULL, !game_layers))
	{
		int		keep = game_layers ? 0 : GameLayers ();

		Com_Printf ("screen layers: the layers keep pushing while the stack is cleared; %i are dropped\n", depth - keep);
		memset (held, 0, sizeof(held));
		depth = keep;
		cls.key_dest = key_game;
	}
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

	if (!r->calls.KeyPressed)
		return 0;
	held[key] = handle;
	taken = r->calls.KeyPressed (r->user, key, repeat) != 0;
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
	if (r && StackIndex (r) >= 0 && r->calls.KeyReleased)
		r->calls.KeyReleased (r->user, key);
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
