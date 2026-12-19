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
 * kpscreen.h: the client's screen layers (provisional).
 *
 * A screen layer is an entry on the engine's menu stack, the stack upstream's own menus are on (each of them is a
 * layer too). A module registers a layer once and pushes it when it is to be shown; while any layer is on the stack
 * the keys go to the menus (key_dest is key_menu), and the layer on top receives the input and draws, over the layers
 * below it that it is pushed over (KP_LAYER_OVER):
 *   LayerDrawing    once per screen drawn while the layer is on top, or under layers pushed over it: after the game's
 *                   view, the status display and the console's notify lines, before the loading plaque, the lowest
 *                   layer first. The registrant draws in two dimensions through the renderer's table, in the layer's
 *                   units (the menus' scale, set around the call); the game goes on underneath (a layer does not pause
 *                   it, nor dim it).
 *   KeyPressed      a key, mouse button or wheel notch went down; repeat is 0, then 1, 2... for the auto-repeats of
 *                   a key held down. Keys are the engine's key numbers (keys.h, K_*), as the keyboard's places give
 *                   them: shift is a key of its own, and typed text comes as characters. A wheel notch is K_MWHEELUP
 *                   or K_MWHEELDOWN (K_MWHEELLEFT, K_MWHEELRIGHT), pressed and released at once.
 *   KeyReleased     a key this layer received the press of went up.
 *   KeyCancelled    a key this layer received the press of will not be released to it: the window lost the input
 *                   focus, the layer left the top of the stack (popped, or another layer pushed over it), or the
 *                   engine let every key go (Key_ClearStates). The press is to be undone, not acted on.
 *   CharacterTyped  a character was typed, as the keyboard layout made it: 32 to 126, the console key's excluded.
 *   MouseMoved      the pointer moved, in either pointer mode: x and y are where it is in the window and dx, dy how
 *                   far it moved, all in the layer's units (the system's own acceleration applies). Never the raw
 *                   counts the game turns the view by.
 *   LayerPopped     the layer left the stack: popped by its module, by a push of a layer below it, or cleared with
 *                   the rest of the stack (the console opened, the client disconnected). Not called for a layer that
 *                   KP_ScreenLayerRemove takes off.
 * The engine decides where input goes, before any layer: the console key opens the console (which clears the stack),
 * F1 to F12 run their bindings while one of upstream's menus is on top (a module's layer on top gets them as any other
 * key), and a key released that was pressed for the game still ends its binding (-attack). Every other key, character
 * and mouse motion goes to the top layer only. Escape goes to the layer too: a layer that should close on it pops
 * itself.
 *
 * Pointer: KP_ScreenLayerPush says how the layer uses the mouse while it is on top. In both modes the mouse is free
 * (the game does not turn the view by it) and the layer gets the system pointer's positions (MouseMoved, and
 * pointer_x and pointer_y of kpscreen_t). KP_POINTER_SYSTEM shows the system's pointer; KP_POINTER_OWN hides it and
 * holds it inside the window, for a layer that draws its own. When a layer comes to the top and the game had the mouse
 * just before, or the pointer is outside the window, the pointer is placed at the window's centre; otherwise it stays
 * where it is. A layer may set its own 2D scale inside LayerDrawing: a position in the screen's pixels is converted
 * with screen->scale (pixels divided by it gives the layer's units). When the layer leaves the top the engine applies
 * the mode of the new top, or the game's own (which depends on the window and the console) when none is left; the
 * pointer is shown and released whenever the window is not active.
 *
 * Registration: KP_ScreenLayerAdd, from one of its start-up list calls (Startup), with the struct begun by
 * KPSCREENLAYER_INIT. The table keeps a copy. A member that does not lie within size reads as NULL, and a NULL call is
 * not made. Refused, with one line printed and 0 returned: a size below the end of LayerDrawing or above
 * sizeof (kpscreenlayer_t), and any registration while the table is full.
 * Stack: KP_ScreenLayerPush puts the layer on top. A layer is on the stack at most once: pushing one that is already
 * there takes off the layers above it (each gets LayerPopped), and its new pointer mode applies. KP_ScreenLayerPop
 * takes the layer off wherever it is; the layers above it stay. A layer pushed with KP_LAYER_OVER is drawn over the
 * layer below it: the drawing starts at the lowest layer that every layer above it is pushed over, and goes up to the
 * top. The stack holds 16 layers, the menus included; a push onto a full stack is refused (a line is printed, 0
 * returned) and changes nothing.
 * Order: only the top layer gets input (the layers drawn under it get LayerDrawing only); it cannot hand an event on to
 * the layers below it. The layer leaving the top gets KeyCancelled for each key it holds, then LayerPopped if it left
 * the stack.
 * Names: LayerDrawing is called during the drawing of the screen; the other calls once their event has happened.
 * Threads: the main thread only, for the calls and for the functions below.
 * Errors: a registrant never ends by Com_Error, its own or one raised by an upstream function it calls; it prints its
 * problem once and leaves its feature off.
 * Arguments: user is the registrant's, handed back unchanged. screen is the caller's and valid for the call only. Keys,
 * characters and the mouse are the local player's input, never a server's.
 * Changes during a call: a registrant may push, pop, add and remove layers from any of its calls, its own included;
 * the call that is running ends normally, and the next event goes to whichever layer is then on top.
 * Detach: KP_ScreenLayerRemove with the handle KP_ScreenLayerAdd returned; the layer leaves the stack if it is on it
 * (cancelling its keys, without LayerPopped) and is not called again. Upstream is to remove a module's remaining
 * registrants at its Shutdown call once the start-up list calls modules; until then a module removes its own there.
 * Layers stay registered, and on the stack, across a renderer restart and a map change.
 * Cost when unused: while no layer is on the stack, one test of the key destination for each input event.
 * Absence: KP_HAVE_SCREEN_LAYERS is defined while screen layers exist.
 *
 * Provisional: these declarations can change with an entry in the change section of DOWNSTREAM.md and no transition
 * period.
 */
#ifndef KPSCREEN_H
#define KPSCREEN_H

#define KP_HAVE_SCREEN_LAYERS	1

// how a layer uses the mouse while it is on top (KP_ScreenLayerPush); KP_ScreenLayerPush's flags hold this in the bits
// of KP_LAYER_POINTERMASK
typedef enum
{
	KP_POINTER_SYSTEM = 1,		// the system's pointer shown, free; its positions given
	KP_POINTER_OWN				// the system's pointer hidden and held inside the window; its positions given
} kppointer_t;

#define KP_LAYER_POINTERMASK	0xff
#define KP_LAYER_OVER			0x100	// drawn over the layer below it, which is drawn first

typedef struct
{
	int		time;							// the client's real time, ms
	int		screen_width, screen_height;	// in pixels
	int		width, height;					// the screen in the layer's units, which this call's 2D drawing uses
	float	scale;							// pixels per unit, 1 or more
	float	pointer_x, pointer_y;			// where the pointer is, in the layer's units; -1, -1 when not known
} kpscreen_t;

typedef struct
{
	int		size;				// sizeof as the module was built: KPSCREENLAYER_INIT sets it
	void	(*LayerDrawing) (void *user, const kpscreen_t *screen);
	void	(*KeyPressed) (void *user, int key, int repeat);
	void	(*KeyReleased) (void *user, int key);
	void	(*KeyCancelled) (void *user, int key);
	void	(*CharacterTyped) (void *user, int c);
	void	(*MouseMoved) (void *user, float dx, float dy, float x, float y);
	void	(*LayerPopped) (void *user);
} kpscreenlayer_t;

// begins a kpscreenlayer_t: { KPSCREENLAYER_INIT, .LayerDrawing = F }
#define KPSCREENLAYER_INIT	.size = (int)sizeof (kpscreenlayer_t)

// a handle above 0; 0 when refused (a line is printed)
int		KP_ScreenLayerAdd (const kpscreenlayer_t *layer, void *user);
// off the stack and not called again; a handle that is not registered is ignored
void	KP_ScreenLayerRemove (int handle);
// flags: a kppointer_t, with KP_LAYER_OVER or not. 1 on top; 0 refused (a line is printed)
int		KP_ScreenLayerPush (int handle, int flags);
void	KP_ScreenLayerPop (int handle);		// off the stack, LayerPopped called; a layer not on the stack is ignored
int		KP_ScreenLayerStacked (int handle);	// 1 while the layer is on the stack
int		KP_ScreenLayerOnTop (int handle);	// 1 while the layer is on top of the stack

// the client's side: not for modules.
// Upstream's own layers (the menus, KP_MAX_UPSTREAM_LAYERS of them, apart from the modules' 16, so a full table of
// modules cannot refuse them) are registered as a module's are; they alone may be pushed with KP_POINTER_GAME, which
// leaves the mouse as the game has it under a menu.
#define KP_MAX_UPSTREAM_LAYERS	32
#define KP_POINTER_GAME		0
int		KP_ScreenLayerAddUpstream (const kpscreenlayer_t *layer, void *user);
int		KP_ScreenLayerDepth (void);		// how many layers are on the stack
int		KP_ScreenLayerTop (void);		// the handle of the layer on top, 0 when the stack is empty
int		KP_ScreenLayerPointer (void);	// the top's kppointer_t; KP_POINTER_GAME when the stack is empty
void	KP_ScreenLayersClear (void);	// every layer off, the top first (cancels, LayerPopped)
void	KP_ScreenLayersDraw (void);		// LayerDrawing of the top and the layers under it, lowest first, in the menus' scale
void	KP_ScreenLayersKey (int key, int down, int repeat);	// for the top layer (a release only if it holds the press)
void	KP_ScreenLayersCharacter (int c);
void	KP_ScreenLayersMouse (float dx, float dy, float x, float y);	// pixels, divided by the scale
void	KP_ScreenLayersCancel (void);	// the top layer's held keys cancelled

#endif	// KPSCREEN_H
