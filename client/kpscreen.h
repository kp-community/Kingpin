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
 * the keys go to the menus (key_dest is key_menu), and the layer on top receives the input and draws, with the layers below it that it is drawn over (KP_LAYER_OVER):
 *   LayerDrawing    once per screen drawn while the layer is on top or shown under layers drawn over it: after the game's view, the status display and
 *                   the console's notify lines, before the loading plaque. The registrant draws in two dimensions
 *                   through the renderer's table, in the layer's units (the menus' scale, set around the call); the
 *                   game goes on underneath (a layer does not pause it, nor dim it). A layer under others is drawn first, the top last.
 *   KeyPressed      a key, mouse button or wheel notch went down; repeat is 0, then 1, 2... for the auto-repeats of
 *                   a key held down. Keys are the engine's key numbers (keys.h, K_*), as the keyboard's places give
 *                   them: shift is a key of its own, and typed text comes as characters. A wheel notch is K_MWHEELUP
 *                   or K_MWHEELDOWN (K_MWHEELLEFT, K_MWHEELRIGHT), pressed and released at once.
 *   KeyReleased     a key this layer received the press of went up.
 *   KeyCancelled    a key this layer received the press of will not be released to it: the window lost the input
 *                   focus, the layer left the top of the stack (popped, or another layer pushed over it), or the
 *                   engine let every key go (Key_ClearStates). The press is to be undone, not acted on.
 *   CharacterTyped  a character was typed, as the keyboard layout made it: 32 to 126, the console key's excluded.
 *   MouseMoved      the mouse moved. With KP_POINTER_SYSTEM, x and y are where the system's pointer is on the
 *                   screen and dx, dy how far it moved, all in the layer's units; with KP_POINTER_OWN, dx and dy are
 *                   the mouse's own counts (the motion the game would turn the view by, before sensitivity) and x
 *                   and y are 0.
 *   LayerPopped     the layer left the stack: popped by its module, by a push of a layer below it, or cleared with
 *                   the rest of the stack (the console opened, the client disconnected). Not called for a layer that
 *                   KP_ScreenLayerRemove takes off.
 * The engine decides where input goes, before any layer: the console key opens the console (which clears the stack),
 * F1 to F12 run their bindings while one of upstream's menus is on top (a module's layer on top gets them as any other
 * key), and a key released that was pressed for the game still ends its binding (-attack). Every other key, character and mouse motion goes to the top layer only. Escape
 * goes to the layer too: a layer that should close on it pops itself.
 *
 * Pointer: KP_ScreenLayerPush says how the layer uses the mouse while it is on top. KP_POINTER_SYSTEM shows the
 * system's pointer and gives its positions on the screen; KP_POINTER_OWN hides it and holds the mouse in the window,
 * giving its motion only (the layer draws its own pointer). When the layer leaves the top the engine applies the mode
 * of the new top, or the game's own (which depends on the window and the console) when none is left.
 *
 * Registration: KP_ScreenLayerAdd, from one of its start-up list calls (Startup), with the struct begun by
 * KPSCREENLAYER_INIT. The table keeps a copy. A member that does not lie within size reads as NULL, and a NULL call is
 * not made. Refused, with one line printed and 0 returned: a size below the end of LayerDrawing or above
 * sizeof (kpscreenlayer_t), and any registration while the table is full.
 * Stack: KP_ScreenLayerPush puts the layer on top. A layer is on the stack at most once: pushing one that is already
 * there takes off the layers above it (each gets LayerPopped), and its new pointer mode applies. KP_ScreenLayerPop
 * takes the layer off wherever it is; the layers above it stay. A layer pushed with KP_LAYER_OVER is drawn over the layer
 * below it: the drawing starts at the lowest layer that every layer above it is over, and goes up to the top; a layer
 * pushed without KP_LAYER_OVER is drawn alone, with the layers over it. The stack holds 16 layers, the menus included; a push
 * onto a full stack is refused (a line is printed, 0 returned) and changes nothing.
 * Order: only the top layer gets input (the layers shown under it get LayerDrawing only); it cannot hand an event on to
 * the layers below it. The layer leaving the top
 * gets KeyCancelled for each key it holds, then LayerPopped if it left the stack.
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
	KP_POINTER_SYSTEM = 1,		// the system's pointer shown, its positions on the screen given
	KP_POINTER_OWN				// the system's pointer hidden and the mouse held in the window, its motion given
} kppointer_t;

#define KP_LAYER_POINTERMASK	0xff
#define KP_LAYER_OVER			0x100	// drawn over the layer below it (which is drawn too), as the top and the layers over it

typedef struct
{
	int		time;							// the client's real time, ms
	int		screen_width, screen_height;	// in pixels
	int		width, height;					// the screen in the layer's units, which this call's 2D drawing uses
	float	scale;							// pixels per unit, 1 or more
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

int		KP_ScreenLayerAdd (const kpscreenlayer_t *layer, void *user);	// a handle above 0; 0 when refused (a line is printed)
void	KP_ScreenLayerRemove (int handle);	// off the stack and not called again; a handle that is not registered is ignored
int		KP_ScreenLayerPush (int handle, int flags);	// flags: a kppointer_t, with KP_LAYER_OVER or not. 1 on top; 0 refused (a line is printed)
void	KP_ScreenLayerPop (int handle);		// off the stack, LayerPopped called; a layer not on the stack is ignored
int		KP_ScreenLayerStacked (int handle);	// 1 while the layer is on the stack
int		KP_ScreenLayerOnTop (int handle);	// 1 while the layer is on top of the stack

// the client's side: not for modules.
// Upstream's own layers (the menus, up to 32 apart from the modules' 16, so a full table of modules cannot refuse them)
// are registered as a module's are; they alone may be pushed with KP_POINTER_GAME, which leaves the mouse as the game
// has it under a menu.
#define KP_POINTER_GAME		0
int		KP_ScreenLayerAddUpstream (const kpscreenlayer_t *layer, void *user);
int		KP_ScreenLayerDepth (void);		// how many layers are on the stack
int		KP_ScreenLayerTop (void);		// the handle of the layer on top, 0 when the stack is empty
int		KP_ScreenLayerPointer (void);	// the top's kppointer_t; KP_POINTER_GAME when the stack is empty
void	KP_ScreenLayersClear (void);	// every layer off, the top first (cancels, LayerPopped)
void	KP_ScreenLayersDraw (void);		// LayerDrawing of the top layer and the layers it is over, lowest first, in the menus' scale
void	KP_ScreenLayersKey (int key, int down, int repeat);	// a key event for the top layer (a release only if it holds the press)
void	KP_ScreenLayersCharacter (int c);
void	KP_ScreenLayersMouse (float dx, float dy, float x, float y);	// x, y in pixels (KP_POINTER_SYSTEM; else 0)
void	KP_ScreenLayersCancel (void);	// the top layer's held keys cancelled

#endif	// KPSCREEN_H
