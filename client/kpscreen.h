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
 * layer too). A module registers a layer once and pushes it when it is to be shown. A layer has seven calls:
 * LayerDrawing, KeyPressed, KeyReleased, KeyCancelled, CharacterTyped, MouseMoved and LayerPopped; a call that is NULL
 * is not made. While a layer that takes input is on the stack the keys go to the menus (key_dest is key_menu), and
 * the layer on top receives the input and draws, over the layers below it that it is pushed over (KP_LAYER_OVER). A
 * layer pushed with KP_LAYER_GAME (a game-mode layer, see Game mode) is not one of them. The calls:
 *   LayerDrawing    once per screen drawn while the layer is on top, or under layers pushed over it (a game-mode layer:
 *                   in every one): after everything else the client draws in two dimensions in that frame (the game's
 *                   view, the status display, the centre print, the pause picture, the FPS counter, the graphs and the
 *                   console: its notify lines, or the whole console while the client is disconnected or connecting),
 *                   before the loading plaque, the lowest layer first. Also while a cinematic plays (then there is no
 *                   game view under it), but not on the loading plaque's black frame, and (a game-mode layer, the only
 *                   one then) not while the console covers a cinematic. The registrant draws in two dimensions through
 *                   the renderer's table, in the layer's units (the menus' scale, set around the call); the game goes
 *                   on underneath (a layer does not pause it, nor dim it).
 *   KeyPressed      a key, mouse button or wheel notch went down; repeat is 0, then 1, 2... for the auto-repeats of a
 *                   key held down. Keys are the engine's key numbers (keys.h, K_*), as the keyboard's places give them:
 *                   shift is a key of its own, and typed text comes as characters. A wheel notch is K_MWHEELUP or
 *                   K_MWHEELDOWN (K_MWHEELLEFT, K_MWHEELRIGHT), pressed and released at once. A layer pushed while a
 *                   key is held does not see that key's press: it gets the key's next auto-repeat, with repeat above 0,
 *                   and the release after it (KeyReleased) only if it got such a KeyPressed; not when a game-mode layer
 *                   below it holds the key, which gets them. (Among game-mode layers a key that one of them holds is
 *                   that layer's: its auto-repeats go to no other.) Returns 1 when the layer takes the key and 0 to
 *                   decline it; a NULL KeyPressed declines every key. A declined key behaves as with no layer on the
 *                   stack, except that its character still arrives (CharacterTyped): its binding runs (+attack for a
 *                   key bound to it, and the - command at its release), the engine's own work for a key press happens
 *                   (see below), and a declined Escape opens the main menu over the layer. A layer takes the keys whose
 *                   characters it uses and the mouse buttons it uses, because the binding of a key it declines runs
 *                   while the character still arrives. Every auto-repeat is offered too, and a declined repeat is
 *                   dropped (it does not run the binding again). A declined press is not held: it gets no KeyReleased
 *                   and no KeyCancelled; a declined repeat of a press the layer took leaves that press held. A
 *                   KeyPressed that pushes another layer that takes input takes the layer off the top: the
 *                   KeyCancelled calls for the keys it holds, this key's among them, arrive inside that KeyPressed,
 *                   before it returns, whether it returns 1 or 0 (pushed again itself, it keeps them). A game-mode
 *                   layer's KeyPressed that pushes a game-mode layer cancels nothing: the layer holds the key if it
 *                   returns 1.
 *   KeyReleased     a key went up that this layer took the press of.
 *   KeyCancelled    a key this layer received the press of will not be released to it: the window lost the input
 *                   focus, the layer left the top of the stack (popped, or another layer pushed over it; a game-mode
 *                   layer: it left the stack, or a layer that takes input was pushed), or the engine let every key go
 *                   (Key_ClearStates). The press is to be undone, not acted on.
 *   CharacterTyped  a character was typed, as the keyboard layout made it: 32 to 126, the console key's excluded.
 *                   Not called for a game-mode layer.
 *   MouseMoved      the pointer moved, in either pointer mode: x and y are where it is in the window and dx, dy how
 *                   far it moved, all in the layer's units (the system's own acceleration applies). Never the raw
 *                   counts the game turns the view by. Not called for a game-mode layer.
 *   LayerPopped     the layer left the stack: popped by its module, by a push of a layer below it, or cleared with the
 *                   rest of the stack (the console or the chat prompt opened over it, or one of upstream's menus
 *                   started or loaded a game, saved one, or joined or started a server: these clear the layers that
 *                   take input only; the client disconnected, which clears every layer). Not called for a layer that
 *                   KP_ScreenLayerRemove takes off.
 * Input: the engine decides where input goes, and a layer claims input only by being on the stack: every character
 * and mouse motion goes to the top layer only, and so does every key (a game-mode layer's: see Game mode). A key it
 * declines goes to the key's binding, never to the layers below it (a game-mode layer's declined key goes to the
 * game-mode layer below it, and from the last to the game). A layer is pushed and popped as a menu is. Escape goes to
 * the layer too: a layer that should close on it pops itself. A layer that received the press of a key or mouse button
 * receives its release, or a KeyCancelled when the window loses the input focus or the layer leaves the top of the
 * stack (a game-mode layer: the stack), so that no press is left held.
 *
 * Pointer: KP_ScreenLayerPush says how the layer uses the mouse while it is on top. In both modes the mouse is free
 * (the game does not turn the view by it) and the layer gets the system pointer's positions (MouseMoved, and
 * pointer_x and pointer_y of kpscreen_t, -1, -1 while the pointer is not over the window). KP_POINTER_SYSTEM shows the
 * system's pointer; KP_POINTER_OWN hides it and holds it inside the window, for a layer that draws its own. A mouse
 * button pressed over the window stays the window's until it goes up: the release arrives when the pointer has left
 * the window too, and while the button is held MouseMoved goes on, and so do the positions (pointer_x, pointer_y),
 * which may lie outside the window (outside 0..width and 0..height) as the window keeps its focus while the button is
 * held. When a layer takes the mouse from the game, or the pointer is outside the window, the pointer is put at the
 * window's centre; otherwise it stays where it is. The mode of the layer on top applies; when no layer is left the
 * game's own mouse mode is back (it depends on the window and the console). The pointer is shown and released whenever
 * the window is not active. A layer may set its own 2D scale inside LayerDrawing: a position in the screen's pixels is
 * converted with screen->scale (pixels divided by it gives the layer's units); each layer starts in
 * screen->scale (a layer that set its own does not leave it to the next), and the scale is 1 after the last.
 *
 * Registration: KP_ScreenLayerAdd, with the struct begun by KPSCREENLAYER_INIT. The table holds 16 registrations of
 * modules (upstream's own menus have places apart from them). A module registers its layer in its
 * start-up list calls (KP-RFC 0001 section 8.2) and pushes or pops it later through the handle; a push from a key
 * binding or a command is a use, not a registration. The table keeps a copy. A registration made outside the modules'
 * calls is upstream's own: it belongs to no module and is not removed at a module's Shutdown call (the test host's
 * host_layer layers, registered by a console command, are upstream's own in this sense). A member that does not lie
 * within size reads as NULL, and a NULL call is not made. Refused, with one line printed and 0 returned: no
 * layer (NULL), a size below the end of LayerDrawing or above sizeof (kpscreenlayer_t), and any registration while the
 * table is full.
 * Stack: KP_ScreenLayerPush puts the layer on top and returns 1 when the layer is on the stack as it returns: on top,
 * or for a game-mode layer possibly under layers that take input. A layer is on the stack at most once: pushing one
 * that takes input and is already there takes off the layers above it (each gets LayerPopped), and its new pointer mode
 * applies. KP_ScreenLayerFlags gives the flags a layer is on the stack with: those of the push that put it there, or of
 * its last push since (a layer that takes input pushed again with another pointer mode or KP_LAYER_OVER, a game-mode
 * layer with KP_LAYER_OVER or without); a refused push leaves them as they were, and during a push the calls it makes
 * (KeyCancelled, LayerPopped) still see the earlier flags, 0 for a layer that was not on the stack. A layer that can be
 * pushed from more than one place (a command, a binding, a menu) reads its mode from it, not from what one of those
 * places last chose. KP_ScreenLayerPop takes the layer off wherever it is; the layers above it stay. The stack holds 16
 * layers, the menus included. Push is refused (a line is printed, 0 returned) for a handle that is not registered,
 * flags or a pointer mode that are not defined, a pointer mode with KP_LAYER_GAME, a layer that is on the stack pushed
 * again as the other kind (game mode or not: pop it first), a full stack (nothing changes), a layer that a call made
 * during the push has removed, and layers that keep pushing themselves from LayerPopped (the pops stop after a bounded
 * number). A module pushes and pops its own layers only: upstream's layers (the menus) are pushed and popped by
 * upstream, which never gives a module their handles. Inside a module's start-up-list call, a push of one of upstream's
 * layers is refused (a line is printed, 0 returned) and a pop is ignored; a handle that is not the module's own is
 * never to be used.
 * KP_LAYER_OVER: a layer pushed with it is drawn over the layer below it, which is drawn first, and that one over the
 * one below it if it was pushed so too: the drawing starts at the lowest layer that every layer above it is pushed
 * over, and goes up to the top. Input goes to the top only (game-mode layers: see Game mode). A game-mode layer is
 * drawn in every frame, before the layers that take input, which are drawn over it; their chain of layers pushed over
 * one another stops at the last game-mode layer. KP_LAYER_OVER on a game-mode layer is accepted and has no effect.
 * Game mode: a layer pushed with KP_LAYER_GAME (pointer bits 0: any pointer mode with it is refused, with a line) is a
 * layer for the game's screen, as a heads-up display's overlay is. While the game has the keys (the console, the chat
 * prompt and the menus do not) and the client is active, it is asked for keys first, before the key's binding; a key it
 * declines goes to the game-mode layer below it, and, when every game-mode layer declines it, to the game as with no
 * layer: the engine's own work for the key, the game's Escape (puts the inventory or help computer away, or else opens
 * the main menu over the layer) and the binding or the console; the release of a key it declined is not delivered to
 * the layer, and a declined auto-repeat is dropped (KeyPressed). It leaves the mouse, the characters and
 * the pause to the game: no MouseMoved or CharacterTyped call, the mouse mode is the game's own and a menu over it
 * pauses the game as without it. A demo is a running game for it (the client is active): its keys are offered to the
 * layer during playback, and only the mouse wheel is kept back, which controls the demo before any layer; a cinematic
 * plays under it and the layer is drawn over it, except while the console covers the cinematic. It is always below the
 * layers that take input, which a push of a layer without the flag puts above it, and it never changes where the keys
 * go (key_dest). A push of a game-mode layer puts it just above the other game-mode layers; it cancels no key: the
 * game-mode layers under it keep the keys they hold. Pushing a game-mode layer that is on the stack leaves it where it
 * is and pops nothing. The game-mode layers are asked from the top down until one takes the key (returns 1): a layer
 * that declines it, or has no KeyPressed (one that only draws), leaves it to the game-mode layer below, and the key
 * goes to the game when none takes it. The layer that takes a key holds it: that key's auto-repeats and its release go
 * to it alone, wherever it is among the game-mode layers, and they are cancelled when it leaves the stack or a layer
 * that takes input is pushed. A layer above can keep a key from those below only by taking it. A layer pushed, popped
 * or removed during these calls: one that is not on the stack when its turn comes is not asked, one pushed is not asked
 * for this press, and the asking stops when a layer that takes input was pushed. The console key takes the layers that
 * take input off the stack and leaves a game-mode layer, which gets no keys while the console is open (its held keys
 * get KeyCancelled, as Key_ClearStates lets every key go) and is still drawn. The chat prompt opened from the game
 * (messagemode, messagemode2) cancels no key: the layer gets no new press while it is open, and a key it holds gets its
 * KeyReleased as the key goes up, Escape's included, whatever key_dest is by then (the chat prompt opened over a menu
 * is the console's case, through M_ForceMenuOff); a disconnect removes every layer, each with LayerPopped. When a
 * game-mode layer pushes a menu from its KeyPressed (for F4, say) the layer's own KeyCancelled(F4) arrives inside that
 * KeyPressed, and the layer pushed gets F4's auto-repeats (repeat above 0): a layer that toggles on a key tests repeat
 * == 0. A key that the layer declined, whose binding pushes a layer, gets no KeyCancelled: the layer never held it.
 * Order: the layer leaving the top (a game-mode layer: the stack) gets KeyCancelled for each key it holds, then
 * LayerPopped if it left the stack. Whether a registrant stops those after it from seeing an event (KP-RFC 0001 section
 * 7.2): a key goes to the layer on top and to no other, except among game-mode layers, where a layer that takes a key
 * stops the layers below it from seeing it and one that declines it does not; characters and mouse motion go to the top
 * layer only; in LayerDrawing no layer stops another's drawing beyond what KP_LAYER_OVER states. Upstream's work for a
 * key no layer takes comes after the calls. What the engine keeps for itself, before any layer (the layer on top gets
 * the input in place of the game, except this):
 *   - the console key: it opens the console (or closes it), which takes every layer that takes input off the stack;
 *   - F1 to F12 run their bindings while one of upstream's menus is on top (a module's layer on top gets them as any
 *     other key);
 *   - a key's release sends the - command of a binding that starts with + (-attack) for any key, whichever layer is
 *     on top and whether or not the layer received the press;
 *   - the first press of a key numbered 200 or above that has no binding prints "is unbound, hit F4 to set.", and
 *     the left mouse button's press starts a demo's view drag, but only for a key no module's layer takes;
 *   - with in_script set no key and no mouse motion reaches a layer, and a layer's pointer mode is not applied (the
 *     game's applies); typed characters still arrive. A key a layer holds is not released by the script's keys; the
 *     usual events still cancel it (KeyCancelled): the window losing the input focus, the console key, the layer
 *     leaving the top (a game-mode layer: the stack);
 *   - the arrow keys are sent to the server as commands (cmd leftarrow, ...) when cl_sendarrows is set or a server
 *     runs in this process, but only when no module's layer takes the key;
 *   - the mouse wheel scrolls the console while it is shown, and controls a demo that plays (before any layer);
 *   - F12 quits when win_f12quit is set;
 *   - upstream's menus take every layer that takes input off the stack, each with LayerPopped, as the console does
 *     (M_ForceMenuOff): when one starts a game, loads or saves one, joins or starts a server, or opens the console; a
 *     game-mode layer stays, and its held keys are cancelled;
 *   - the commands messagemode, messagemode2 and togglechat (a server's text may run them) do the same when a layer
 *     that takes input or a menu is on the stack. From the game they take no layer off and cancel no key.
 * Names: LayerDrawing is called during the drawing of the screen; the other calls once their event has happened.
 * Threads: the main thread only, for the calls and for the functions below.
 * Errors: a registrant never ends by Com_Error, its own or one raised by an upstream function it calls; it prints its
 * problem once and leaves its feature off.
 * Arguments: user is the registrant's, handed back unchanged. screen is the caller's and valid for the call only. Keys,
 * characters and the mouse are the local player's input, never a server's.
 * Changes during a call: a registrant may push, pop and remove layers from any of its calls, its own included; a
 * module adds layers only in its start-up-list calls (one added elsewhere is upstream's own: it belongs to no module
 * and is not removed at the module's Shutdown). The call that is running ends normally, and the next event goes to
 * whichever layer is then on top (a key's repeat or release: the layer that holds the key).
 * Detach: KP_ScreenLayerRemove with the handle KP_ScreenLayerAdd returned; the layer leaves the stack if it is on it
 * (cancelling its keys, without LayerPopped) and is not called again. Upstream's own layers (the menus) cannot be
 * removed: a call with their handle is ignored, as one with a handle that is not registered. After a module's
 * Shutdown call upstream removes the layers the module registered, taking any that are on the stack off it (their held
 * keys are let go without a call: a module is not called after its Shutdown), so that a module need not remove them
 * there; with the log at debug level it prints one line for each module that had any. A layer that belongs to no
 * module is removed only by KP_ScreenLayerRemove.
 * Layers stay registered, and on the stack, across a renderer restart and a map change. A disconnect clears every
 * layer, but not when the client is already disconnected: a game-mode layer pushed then stays until the next
 * disconnect.
 * A push may come from server text: it can come from the module's own command run by the server's text (KP-RFC 0001
 * section 10). A module pushes a layer meant for the player alone from a command, which asks Cmd_FromServer (), not
 * from the value of a console variable: server text can set a variable.
 * Cost when unused: while no layer is on the stack, a test of the stack for each key, character, mouse motion and
 * frame.
 * Absence: KP_HAVE_SCREEN_LAYERS is defined while screen layers exist.
 *
 * Menu entries and controls: a module adds lines to two of upstream's menus. KP_MenuEntryAdd adds a line to the Options
 * menu; choosing it pushes the entry's layer with its pointer mode and KP_LAYER_OVER, so that the Options menu is drawn
 * under the layer and is on top again when the layer pops itself. KP_ControlAdd adds a line to Customize Controls for
 * one of the module's commands; the player binds and clears keys for it there as for upstream's lines, and the
 * bindings are the player's own (bind, unbind, the config file). Neither registration has calls or a user pointer:
 * upstream never calls the module through them (choosing an entry pushes the module's layer, whose own calls then run,
 * and choosing a control writes a binding).
 *   Where and order: upstream's lines first, unchanged; then, after one empty line, the registered lines in the order
 *   they were registered. With no line registered both menus are exactly as before. Customize Controls shows the lines
 *   that fit above its status bar (at 640x480, upstream's lines and 7 controls); when there are more it scrolls: the
 *   cursor stays on the screen, PgUp and PgDn move it a screen less one line, Home and End to the first and last line
 *   (the keypad's keys as well), the mouse wheel three lines, and a ^ and a v at the right end of the status bar show
 *   that lines are hidden above or below (where its text leaves room: not on a menu narrower than about 610). While a
 *   key is being chosen for a line, these keys are bound as any other.
 *   Up to 3 entries and 64 controls, those of every registrant together (the modules' and those registered outside a
 *   module's calls); one more is refused. A layer may have more than one entry; labels are not checked for duplicates.
 *   Registration: in the module's start-up-list calls, as layers are; each line records the module whose call made it
 *   (KP_ModuleCalling). A line registered outside a module's calls (KP-RFC 0001 section 7.2: from a command or a
 *   layer's call, where KP_ModuleCalling () is -1) is upstream's own, which is not one of upstream's built-in rows: an
 *   entry is refused there, since its layer is not the same registrant's, and a control is filed as upstream's own,
 *   which belongs to no module and is not removed at a Shutdown call. The table keeps a copy of the label and the
 *   command. Refused, with one line printed and 0 returned: no struct (NULL), a size below the end of the last member
 *   or above sizeof, a label that is empty, longer than 24 characters or has a character outside 32 to 126, an entry
 *   whose layer is not a layer the same registrant registered (upstream's menus never are) or whose pointer is not
 *   KP_POINTER_SYSTEM or KP_POINTER_OWN, a command that is not of the form prefix_name or +prefix_name (KP-RFC 0001
 *   section 9: a prefix of 2 to 8 letters and digits, the first a letter, that is not KP in any case, then _, then
 *   letters, digits and _), is longer than 31 characters, is not a registered command (for +prefix_name: both
 *   +prefix_name and -prefix_name), or is already a control, and a full table. The form rule (the section 9 prefix, and
 *   KP refused) applies to every registrant, upstream's own included. Upstream does not check that the prefix is the
 *   module's (KP-RFC 0001 section 9 binds the module). The test for a control that is already there ignores case, and
 *   Cmd_Exists does not, so a control's command is spelled as it was registered. A module removes only the handles it
 *   was given. A control's command is the module's command like any other: server text can run it, and one meant for
 *   the player alone asks Cmd_FromServer () (KP-RFC 0001 section 10).
 *   The entry's layer: it is pushed from the Options menu's key, as any push from a key; it takes Escape and pops
 *   itself to return to the Options menu (an Escape it declines runs Escape's binding, which opens the main menu). If
 *   the player holds the key that chose the entry, the layer receives that key's auto-repeats (repeat above 0), and its
 *   release only if it got such a KeyPressed; a mouse button that chose the entry does not reach the layer. A layer
 *   acts on repeat 0. Choosing the entry takes the layer off the stack wherever it is (under the menus, or stacked as a
 *   game-mode layer: it is popped, with LayerPopped) and pushes it over the Options menu as an input layer, so that it
 *   is always over that menu. The layer is a layer like any other: the console, the chat prompt and a disconnect take
 *   it off the stack, with LayerPopped. Removing a layer removes the entries that name it.
 *   Names: none of these is a call. Threads: the main thread only. Errors: nothing here ends by Com_Error.
 *   Arguments: label and command are the registrant's and are copied; the registrant may free or change them once the
 *   call returns. The registration does not come from a server.
 *   Detach: KP_MenuEntryRemove and KP_ControlRemove with the handle; handles are never reused, and one sequence serves
 *   layers, entries and controls, so a handle of one kind given to another kind's function is ignored. After a module's
 *   Shutdown call upstream removes its controls, its entries and its layers, and with the log at debug level prints one
 *   line for each module that had any of them. A menu that is open keeps showing a removed line until it is opened
 *   again; choosing it then does nothing, and binding or clearing keys on a removed control's line does nothing. The
 *   keys bound to a removed control's command stay bound and are written to config.cfg; a build without the module
 *   sends the word to the server as an unknown command, like any bind the player typed. Entries and controls stay
 *   registered across a renderer restart and a map change.
 *   Cost when unused: a test of a count when the Options menu or Customize Controls is built, and while Customize
 *   Controls is open a test of the count of controls for each frame and each key; nothing in the Options menu per frame
 *   or per key.
 *   Absence: KP_HAVE_SCREEN_LAYERS covers them.
 *
 * Provisional: the declarations above the block marked internal can change with an entry in the change section of
 * DOWNSTREAM.md and no transition period.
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
// takes keys it accepts while the game has them; mouse, characters, pause: the game's
#define KP_LAYER_GAME			0x200

typedef struct
{
	int		time;							// the client's real time, ms
	int		screen_width, screen_height;	// in pixels
	int		width, height;					// the screen in the layer's units, which this call's 2D drawing uses
	float	scale;							// pixels per unit, 1 or more
	// where the pointer is, in the layer's units; -1, -1 when not known; outside 0..width, 0..height while a button
	// pressed over the window is held and the pointer is dragged outside it
	float	pointer_x, pointer_y;
	// read-only, from here on (the engine fills them in; a module built with an older header does not see them)
	// pixels per unit of the console's text (con_scale, 1 or more): the console's own scale, not the layer's
	float	console_scale;
	// the y of the top of the chat lines now drawn, in the layer's units; where a new line would start when none is
	// shown; -1 when the chat is part of the notify lines (cl_oldchat); every other value, a negative one too, is the
	// position, divided by the scale
	float	chat_top_y;
} kpscreen_t;

typedef struct
{
	int		size;				// sizeof as the module was built: KPSCREENLAYER_INIT sets it
	void	(*LayerDrawing) (void *user, const kpscreen_t *screen);
	int		(*KeyPressed) (void *user, int key, int repeat);
	void	(*KeyReleased) (void *user, int key);
	void	(*KeyCancelled) (void *user, int key);
	void	(*CharacterTyped) (void *user, int c);
	void	(*MouseMoved) (void *user, float dx, float dy, float x, float y);
	void	(*LayerPopped) (void *user);
} kpscreenlayer_t;

// begins a kpscreenlayer_t: { KPSCREENLAYER_INIT, .LayerDrawing = F }
#define KPSCREENLAYER_INIT	.size = (int)sizeof (kpscreenlayer_t)

// a handle above 0; 0 when refused (a line is printed), also for no layer (NULL)
int		KP_ScreenLayerAdd (const kpscreenlayer_t *layer, void *user);
// off the stack and not called again; a handle that is not registered, or is upstream's own, is ignored
void	KP_ScreenLayerRemove (int handle);
// flags: a kppointer_t with KP_LAYER_OVER or not, or KP_LAYER_GAME alone. 1 on the stack (on top, or a game-mode layer
// under layers that take input); 0 refused (a line is printed)
int		KP_ScreenLayerPush (int handle, int flags);
void	KP_ScreenLayerPop (int handle);		// off the stack, LayerPopped called; a layer not on it is ignored
int		KP_ScreenLayerStacked (int handle);	// 1 while the layer is on the stack
int		KP_ScreenLayerOnTop (int handle);	// 1 while the layer is on top of the stack
// the flags of the push that put the layer on the stack, or of its last push since; 0 while it is not on the stack (a
// module's layer on the stack never has 0: its push names a pointer mode or KP_LAYER_GAME)
int		KP_ScreenLayerFlags (int handle);

// a line of upstream's Options menu that pushes a module's layer over the menu when chosen
typedef struct
{
	int			size;		// sizeof as the module was built: KPMENUENTRY_INIT sets it
	const char	*label;		// the line's text: 1 to 24 printable ASCII characters; copied
	int			layer;		// a handle KP_ScreenLayerAdd returned to the same registrant
	kppointer_t	pointer;	// how the layer is pushed: KP_POINTER_SYSTEM or KP_POINTER_OWN; the push adds KP_LAYER_OVER
} kpmenuentry_t;

// begins a kpmenuentry_t: { KPMENUENTRY_INIT, .label = "my features", .layer = h, .pointer = KP_POINTER_SYSTEM }
#define KPMENUENTRY_INIT	.size = (int)sizeof (kpmenuentry_t)

// a handle above 0; 0 when refused (a line is printed), also for no entry (NULL)
int		KP_MenuEntryAdd (const kpmenuentry_t *entry);
// the line leaves the Options menu; a handle that is not registered is ignored
void	KP_MenuEntryRemove (int handle);

// a line of Customize Controls that binds keys to a module's command, as upstream's lines do
typedef struct
{
	int			size;		// sizeof as the module was built: KPCONTROL_INIT sets it
	const char	*label;		// the line's text: 1 to 24 printable ASCII characters; copied
	// the module's own command, one word: prefix_name, or +prefix_name for a key held down (both +prefix_name and
	// -prefix_name registered); letters, digits and _ after the prefix; at most 31 characters; copied
	const char	*command;
} kpcontrol_t;

// begins a kpcontrol_t: { KPCONTROL_INIT, .label = "vote yes", .command = "example_vote_yes" }
#define KPCONTROL_INIT		.size = (int)sizeof (kpcontrol_t)

// a handle above 0; 0 when refused (a line is printed), also for no control (NULL)
int		KP_ControlAdd (const kpcontrol_t *control);
// the line leaves Customize Controls; the keys bound to the command stay bound and are written to config.cfg (a build
// without the module sends the word to the server as an unknown command, like any bind the player typed); a handle
// that is not registered is ignored
void	KP_ControlRemove (int handle);

// ---- internal: not part of the extension point; may change at any time without an entry in DOWNSTREAM.md ----

// The client's side. Upstream's own layers (the menus, KP_MAX_UPSTREAM_LAYERS of them, apart from the modules' 16, so a
// full table of modules cannot refuse them) are registered as a module's are, and refused, with one line printed and 0
// returned, inside a module's call, so that a module cannot take upstream's places; they alone may be pushed with
// KP_POINTER_GAME, which leaves the mouse as the game has it under a menu.
#define KP_MAX_UPSTREAM_LAYERS	32
#define KP_POINTER_GAME		0
int		KP_ScreenLayerAddUpstream (const kpscreenlayer_t *layer, void *user);
int		KP_ScreenLayerDepth (void);		// how many layers are on the stack
int		KP_ScreenLayerTop (void);		// the handle of the layer on top, 0 when the stack is empty
// the top's kppointer_t; KP_POINTER_GAME when the stack is empty or a game-mode layer is on top
int		KP_ScreenLayerPointer (void);
// every layer that takes input off, the top first (cancels, LayerPopped); game-mode layers too when game_layers is set
void	KP_ScreenLayersClear (int game_layers);
// LayerDrawing of the top and the layers under it, lowest first, in the menus' scale
void	KP_ScreenLayersDraw (void);
// a press for the top layer, or the game-mode layers from the top down; a release for the layer that holds the press
int		KP_ScreenLayersKey (int key, int down, int repeat);
void	KP_ScreenLayersCharacter (int c);
void	KP_ScreenLayersMouse (float dx, float dy, float x, float y);	// pixels, divided by the scale
void	KP_ScreenLayersCancel (void);	// every held key cancelled

// The input log. An upstream layer's name in it (static text; a menu's, as "main"); a layer given none is "menu". A
// module's layer is "m<index>#<handle>", the index being the module's place in the build's module list
// (KP_ENGINE_MODULE_LIST, qcommon/kpmodule.c), and one registered outside a module's call "layer#<handle>".
void	KP_ScreenLayerName (int handle, const char *name);
// A note keeps what the stack does while one input event is handled: the stack and where the keys go before, the layers
// asked about a key and their answers, each push, pop and removal, in order. Begin opens it (1: the caller ends it; 0:
// no logging, or a note of this frame is open and what happens goes into that one; a note left open by an earlier
// frame is written first as input.aborted: Com_Error's longjmp skips the caller's End, and skips KPLog_Frame, so a
// layer call outside a key event goes into that stale note until its frame ends). End writes the note's text into out
// (always terminated, cut at size; out NULL: no text), "dest=.. stack=.. [steps=..] [dest_after=..] [stack_after=..]",
// closes it and gives Noted's answer. Noted: nonzero while the open note has a layer that took a press or got a release,
// or a stack change. The layer calls above (push, pop, removal, clear, a module's detach) make their own note, and write
// it as input.layer, when none is open.
#define KP_SCREEN_NOTE_TEXT		2304		// a note's text fits
int		KP_ScreenLayersNoteBegin (void);
int		KP_ScreenLayersNoted (void);
int		KP_ScreenLayersNoteEnd (char *out, int size);

// The menus' side: the lines as they are now, in registration order, copied out. The limits are stated in the contract
// above as numbers, so that these names are not part of it.
#define KP_MAX_MENU_ENTRIES		3
#define KP_MAX_CONTROLS			64
#define KP_MAX_LINE_LABEL		24
#define KP_MAX_CONTROL_COMMAND	31
typedef struct
{
	int		handle;
	char	label[KP_MAX_LINE_LABEL + 1];
} kpentryline_t;
typedef struct
{
	int		handle;
	char	label[KP_MAX_LINE_LABEL + 1];
	char	command[KP_MAX_CONTROL_COMMAND + 1];
} kpcontrolline_t;
int		KP_MenuEntryLine (int i, kpentryline_t *line);		// the i-th entry (0 up): 1 and *line filled; 0 past the end
int		KP_ControlLine (int i, kpcontrolline_t *line);		// the same for the controls
// the entry's layer on top over the menu (popped first when it is stacked, pushed with its pointer and KP_LAYER_OVER);
// 0 when the entry is gone or the push is refused
int		KP_MenuEntryPush (int handle);
int		KP_ControlListed (int handle);	// 1 while the control is registered

#endif	// KPSCREEN_H
