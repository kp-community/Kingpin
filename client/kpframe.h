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
 * Three moments of the client's frame call the functions registered here:
 *   SceneBegin  once per scene built: the clock is fitted to the snapshots, no entity is added yet;
 *   SceneEnd    once per scene built: every entity upstream adds is in the list and the view is known; the list is
 *               not yet counted and sorted;
 *   FrameEnd    once per client frame that runs: the frame is drawn, the sound is not yet mixed.
 * A scene is built only while a game is drawn and not paused (a paused game shows its last scene again; a video
 * change forces one rebuild), twice in a stereo frame (eye 0 and 1), never during a loading plaque, a cinematic or
 * the main menu. FrameEnd also runs while disconnected and in menus.
 *
 * Entities: KP_SceneAddEntity adds a whole entity to the scene in SceneBegin and SceneEnd; no index is returned (the
 * list is sorted after SceneEnd), and models and skins must come from the current renderer.
 *
 * Registration: KP_FrameEventsAdd, from a module's start-up call or upstream's own initialisation. The table keeps
 * a copy of the struct; any member may be NULL.
 * Order: the order of registration. A registrant cannot stop the frame or the registrants after it.
 * Threads: the main thread only.
 * Changes during an event: a registrant added during an event is first called at the next event; one removed is
 * not called again, in this event or later.
 * Arguments: frame and what it holds are valid for the call only. time, lerpfrac, gravity and the view come from a
 * server or a demo: they are values, never indexes or sizes.
 * Errors: a registrant reports its own failure once and turns itself off; it does not call Com_Error for it.
 * Cost when unused: one loop over the registrants for each event.
 * Absence: KP_FRAME_EVENTS is defined while these events exist.
 *
 * Provisional: these declarations can change with a changelog entry and no transition period.
 */
#ifndef KPFRAME_H
#define KPFRAME_H

#define KP_FRAME_EVENTS		1

#define KPF_ACTIVE		1		// in a game
#define KPF_PAUSED		2
#define KPF_DEMO		4		// a demo is playing
#define KPF_TIMEDEMO	8
#define KPF_VIEWWEAPON	16		// SceneEnd: the view weapon is in this scene's list

typedef struct
{
	int		framecount;			// the same in every event of one client frame
	int		flags;				// KPF_*
	int		epoch;				// changes when the world is cleared (map change, disconnect) or a demo goes back
	int		time;				// game time, ms; in the scene events after it is fitted to the snapshots
	float	time_frac;			// what the smooth clock adds to it, -1 to 1 ms
	int		frame_ms;			// game time this frame covers, whole ms
	float	frame_exact_ms;		// the same from the performance counter; not repeatable between plays
	// the scene events (zero in FrameEnd)
	int		eye;				// 0; 1 for the second eye of a stereo frame
	float	lerpfrac;			// between the last two snapshots, 0 to 1
	int		gravity;			// the player's gravity as the server sent it (0: the game's default)
	// SceneEnd (zero in SceneBegin)
	float	vieworg[3], forward[3], right[3], up[3];
	float	fov_x, fov_y, gun_fov_y;
	int		x, y, width, height;	// the view's rectangle in pixels
} kpframe_t;

typedef struct
{
	void	(*SceneBegin) (void *user, const kpframe_t *frame);
	void	(*SceneEnd) (void *user, const kpframe_t *frame);
	void	(*FrameEnd) (void *user, const kpframe_t *frame);
} kpframeevents_t;

int		KP_FrameEventsAdd (const kpframeevents_t *events, void *user);	// a handle above 0; 0 when the table is full
void	KP_FrameEventsRemove (int handle);	// not called again; a handle that is not registered is ignored

struct entity_s;
int		KP_SceneAddEntity (const struct entity_s *ent);	// SceneBegin and SceneEnd only: a copy goes into the scene's list, its anim and drawn cleared; 1 added, 0 refused (outside those events, or the list is full)

// the client's side: the moments that fire the events (cl_view.c, cl_main.c); not for modules
typedef enum { KP_SCENEBEGIN, KP_SCENEEND, KP_FRAMEEND, KP_NUMFRAMEEVENTS } kpframeevent_t;

void	KP_FrameEventsFire (kpframeevent_t event, const kpframe_t *frame);
int		KP_FrameEventsInScene (void);	// 1 while SceneBegin or SceneEnd registrants are being called
void	KP_FrameEventsReset (void);		// no event is running (CL_Frame: an error may have left one)

#endif	// KPFRAME_H
