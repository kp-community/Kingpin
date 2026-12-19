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
 * kpframe.h: the client's frame events (provisional).
 *
 * A module registers to be called at three moments of the client's frame:
 *   SceneAssembling  once per scene built: the scene is cleared and the clock fitted to the snapshots; the client has
 *                    added none of its entities, particles and lights yet;
 *   SceneAssembled   once per scene built: the client's entities are in the scene and the view is known; the list is
 *                    not yet counted, sorted and rendered;
 *   HudDrawing       once per view drawn: the view is drawn, the console and the menus are not yet; the registrant
 *                    draws in two dimensions through the renderer's table, before the client's status display (status
 *                    bar, layout, inventory), which then draws over it, or after it, as its hudside says.
 * A scene is built while a game is drawn and not paused (a paused game shows its last scene again; a video change
 * forces one rebuild). A view is drawn while a game is on the screen, paused or not, the console over it included;
 * not under a loading plaque over black, a cinematic or the main menu (which also covers a game the menu paused), and
 * not before the map is prepared. Every HudDrawing comes after at least one scene of the current map. A stereo frame
 * has eye 0, then eye 1, each with its scene events and then its HudDrawing calls. A loading plaque started over a
 * game draws one more pass outside the client's frame, with that frame's framecount.
 *
 * Entities: KP_SceneAddEntity adds a whole entity in SceneAssembling and SceneAssembled, and refuses one in
 * HudDrawing and outside the events. No index is returned (the list is sorted after SceneAssembled), and models and
 * skins must come from the current renderer.
 * Drawing: HudDrawing's 2D drawing is laid out in the HUD's units, as the status display's is: the screen is
 * hud_width by hud_height of them, each hud_scale pixels. The view's rectangle is in pixels.
 *
 * Registration: KP_FrameEventsAdd, from a module's start-up call or upstream's own initialisation, with the struct
 * begun by KPFRAMEEVENTS_INIT. The table keeps a copy. A member that does not lie within size reads as NULL (hudside
 * as KP_HUD_BEFORESTATUS), and a NULL call is not made. Refused, with one line printed and 0 returned: a size below
 * the end of SceneAssembling or above sizeof (kpframeevents_t), a HudDrawing whose hudside is not a KP_HUD_* value,
 * and any registration while the table is full.
 * Order: within each event, the order of registration; the two sides of HudDrawing are two events, the one before the
 * status display first. A registrant cannot stop the frame or the registrants after it.
 * Names: SceneAssembling and HudDrawing are called during their phase, SceneAssembled once its state is in place.
 * Threads: the main thread only.
 * Errors: a registrant never ends by Com_Error, its own or one raised by an upstream function it calls; it prints its
 * problem once and leaves its feature off.
 * Arguments: user is the registrant's, handed back unchanged. frame is the caller's and valid for the call only.
 * time, lerpfrac, gravity, the view and the fields of view came from a server or a demo, as did the scene's
 * entities: they are values, never indexes or sizes, until the registrant has checked them. The other fields are
 * the client's own.
 * Changes during an event: a registrant added during an event is first called at the next event; one removed is not
 * called again, in this event or later.
 * Detach: KP_FrameEventsRemove with the handle KP_FrameEventsAdd returned. Upstream is to remove a module's remaining
 * registrants at its Shutdown call once the start-up list calls modules; until then a module removes its own there.
 * Registrants stay across a renderer restart and a map change.
 * Cost when unused: one test of the count for each event; a side of HudDrawing with no registrant sets up nothing.
 * Absence: KP_HAVE_FRAME_EVENTS is defined while these events exist.
 *
 * Provisional: these declarations can change with a changelog entry and no transition period.
 */
#ifndef KPFRAME_H
#define KPFRAME_H

#define KP_HAVE_FRAME_EVENTS	1

#define KPF_ACTIVE		1		// in a game
#define KPF_PAUSED		2
#define KPF_DEMO		4		// a demo is playing
#define KPF_TIMEDEMO	8
#define KPF_VIEWWEAPON	16		// SceneAssembled: the view weapon is in this scene's list

typedef struct
{
	int		framecount;			// the same in every event of one client frame
	int		flags;				// KPF_*
	int		epoch;				// changes when the world is cleared (map change, disconnect) or a demo goes back
	int		time;				// game time, ms; fitted to the snapshots when a scene is built, run on while none is
	float	time_frac;			// what the smooth clock adds to it, -1 to 1 ms
	int		frame_ms;			// game time this client frame covers, whole ms (the same for both eyes)
	float	frame_exact_ms;		// the same from the performance counter; not repeatable between plays
	int		eye;				// 0; 1 for the second eye of a stereo frame
	float	lerpfrac;			// between the last two snapshots, 0 to 1
	int		gravity;			// the player's gravity as the server sent it (0: the game's default)
	// SceneAssembled and HudDrawing (zero in SceneAssembling); in HudDrawing the view just drawn
	float	vieworg[3], forward[3], right[3], up[3];
	float	fov_x, fov_y, gun_fov_y;
	int		x, y, width, height;	// the view's rectangle in pixels
	// HudDrawing (zero in the scene events)
	int		screen_width, screen_height;	// in pixels
	int		hud_width, hud_height;			// the screen in the HUD's units, which this call's 2D drawing uses
	float	hud_scale;						// pixels per HUD unit, 1 or more
} kpframe_t;

typedef enum
{
	KP_HUD_BEFORESTATUS,		// HudDrawing before the client's status display, which draws over it
	KP_HUD_AFTERSTATUS			// after it, under the console and the menus
} kphudside_t;

typedef struct
{
	int		size;				// sizeof as the module was built: KPFRAMEEVENTS_INIT sets it
	void	(*SceneAssembling) (void *user, const kpframe_t *frame);
	void	(*SceneAssembled) (void *user, const kpframe_t *frame);
	void	(*HudDrawing) (void *user, const kpframe_t *frame);
	int		hudside;			// kphudside_t: where HudDrawing is called
} kpframeevents_t;

// begins a kpframeevents_t: { KPFRAMEEVENTS_INIT, .SceneAssembled = F }
#define KPFRAMEEVENTS_INIT	.size = sizeof (kpframeevents_t)

int		KP_FrameEventsAdd (const kpframeevents_t *events, void *user);	// a handle above 0; 0 when refused (a line is printed)
void	KP_FrameEventsRemove (int handle);	// not called again; a handle that is not registered is ignored

struct entity_s;
int		KP_SceneAddEntity (const struct entity_s *ent);	// SceneAssembling and SceneAssembled only: a copy goes into the scene's list, its anim and drawn cleared; 1 added, 0 refused (outside those events, or the list is full)

// the client's side: the moments that fire the events (cl_view.c, cl_scrn.c); not for modules. HudDrawing is two
// events, one for each side of the status display.
typedef enum
{
	KP_SCENEASSEMBLING,
	KP_SCENEASSEMBLED,
	KP_HUDDRAWING_BEFORESTATUS,
	KP_HUDDRAWING_AFTERSTATUS,
	KP_NUMFRAMEEVENTS
} kpframeevent_t;

void	KP_FrameEventsFire (kpframeevent_t event, const kpframe_t *frame);
int		KP_FrameEventsHas (kpframeevent_t event);	// 1 when a registrant has a call for the event
int		KP_FrameEventsInScene (void);	// 1 while SceneAssembling or SceneAssembled registrants are being called
void	KP_FrameEventsReset (void);		// no event is running (CL_Frame: an error may have left one)

#endif	// KPFRAME_H
