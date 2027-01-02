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
 * A module registers to be called at four moments of the client's frame:
 *   SceneAssembling  once per scene built: the scene is cleared and the clock fitted to the snapshots; the client has
 *                    added none of its entities, particles and lights yet, so that the module adds its own;
 *   SceneAssembled   once per scene built: the client's entities are in the scene and the view is known; the list is
 *                    not yet counted, sorted and rendered, so that the module inspects, changes or adds entries;
 *   HudDrawing       once per view drawn: the view is drawn, the console and the menus are not yet; the registrant
 *                    draws in two dimensions through the renderer's table, before the client's status display (status
 *                    bar, layout, inventory), which then draws over it, or after it, as its hudside says;
 *   FrameDrawn       once per client frame: the frame is drawn and the sound is not yet mixed. It comes also when no
 *                    game is shown (in a menu, in a loading plaque, in the console, with no game, while paused), in
 *                    a frame whose drawing was skipped (the screen is disabled), and once for a stereo frame, not once
 *                    for each eye.
 * A frame event is a notification: the registrant cannot stop the frame or the other registrants. SceneAssembling and
 * SceneAssembled come once for each scene built, so none while a game is paused, except the one rebuild a video change
 * forces, and two in a stereo frame; HudDrawing comes each time the view is drawn, a paused game included.
 * A scene is built while a game is drawn and not paused (a paused game shows its last scene again; a video change
 * forces one rebuild). A view is drawn while a game is on the screen, paused or not, the console over it included;
 * not under a loading plaque over black, a cinematic or the main menu (which also covers a game the menu paused), and
 * not before the map is prepared. Every HudDrawing comes after at least one scene of the current map. A stereo frame
 * has eye 0, then eye 1, each with its scene events and then its HudDrawing calls. A loading plaque started over a
 * game draws one more pass outside the client's frame, with that frame's framecount.
 *
 * Entities: KP_SceneAddEntity adds a whole entity in SceneAssembling and SceneAssembled, and refuses one in
 * HudDrawing, in FrameDrawn and outside the events. The entry just added is the last of the list, at
 * KP_SceneEntityCount () - 1; models and skins must come from the current renderer.
 * Lights: KP_SceneAddLight adds a copy of a light (rlights.h: its origin and axes in the world) under the same rule, as
 * the last of the scene's lights, at KP_SceneLightCount () - 1; its cookie must come from the current renderer.
 * KP_SceneLightsDrawn says at any time whether the renderer answered RLIGHTS_DRAWN for the last scene the client sent
 * it.
 * Reading and changing the lists (the entities' with KP_SceneEntityCount, KP_SceneEntity and KP_SceneEntityHide; the
 * lights' with KP_SceneLightCount, KP_SceneLight and KP_SceneLightHide):
 *   When: they work only while SceneAssembling or SceneAssembled registrants are being called; otherwise a count is 0,
 *     KP_SceneEntity and KP_SceneLight give NULL and a hide does nothing, as they do for an index outside 0 to the
 *     count minus 1. SceneAssembling sees the entries of the registrants called before it; SceneAssembled sees all of
 *     the client's.
 *   Lifetime: the pointer KP_SceneEntity or KP_SceneLight returns is the list's own entry and is valid during the
 *     registrant's call only. Inside the two events an entry keeps its index, and the entry a registrant has just
 *     added is the last. No index or pointer says anything about a list as rendered: after SceneAssembled the hidden
 *     entries are taken out, the entities are sorted, and the lights are sorted nearest the view first.
 *   Order: first the entries added in SceneAssembling, in the order the registrants were called; then the client's.
 *     Its entities: the server's entities (the entries of one server entity next to each other), the client's own
 *     (beams, explosions), the view weapon and the casings (upstream's SceneAssembled registrant). Its lights: those
 *     the server's entities carry, then the map's (its kp_light entities). Last, the entries added in SceneAssembled by
 *     the modules, in the order they registered. The last writer wins.
 *   What a module may change: any member of an entry, to a value this header, rlights.h or the renderer's interface
 *     defines for it; never an entity's drawn. It sets an entity's anim only to 0, or leaves the value
 *     KP_SceneEntityPose set (kppose.h), and must set 0 when it changes model, and does when its own frame and
 *     oldframe are to count; any other value is ignored (the entry is drawn from its animation request). On an entity
 *     the client added it leaves RF_VIEWERMODEL, RF_WEAPONMODEL, RF_DEPTHHACK and RF_BEAM as they are; on its own it
 *     sets them as it needs. A model, skin or cookie comes from the current renderer. A light's holder is 0 or a server
 *     entity's number + 1; a light left with a value outside rlights.h's rules is not drawn (the renderer prints one
 *     line at the developer level for each reason), and the scene's other lights are. Bits and values this header and
 *     the renderer's interface do not define are upstream's (KP-RFC 0001 section 5.2); an outline, for example, is a
 *     renderer capability to request (section 5.3), not a free bit.
 *   Hide: any registrant may hide any entry, and hidden in the info tells the registrants after it. An entry is not
 *     shown again in that scene (there is no unhide). A hidden entity counts towards the entities' limit until
 *     SceneAssembled is over, so changing an entry in place is better than hiding it and adding another. The lights
 *     have no limit of the client's.
 *   Info: kpsceneentity_t, begun by KPSCENEENTITY_INIT, says what an entity is: kind, number (a server entity's),
 *     part (the model part 0 to 7 or a KP_SCENE_PART_* value; KP_SCENE_PART_WHOLE for the client's own and a
 *     module's entries), owner (the module's registration that added it) and hidden. kpscenelight_t, begun by
 *     KPSCENELIGHT_INIT, says the same of a light: kind (KP_SCENE_LIGHT_*), number, light and index (where it came
 *     from), owner and hidden. Only the members that lie within size are filled, each tested by name; a size above the
 *     record's own leaves info as it is, and one below the end of number fills nothing. info may be NULL. A scene
 *     records where its entities came from only when a module had a SceneAssembling or SceneAssembled call registered
 *     as the scene was cleared; in a scene that did not, KP_SceneEntity still gives the entry, and info has kind,
 *     number, part and owner 0 and hidden as marked. A light's information is always recorded. A registrant added
 *     during a scene's events (modules register only in their start-up calls, so this is upstream's own) gets the
 *     entities' information from the next scene. A registration struct of a wrong size is refused with a line, while
 *     an info record larger than the engine's own is left untouched: a module built later reads what this engine
 *     knows.
 *   Upstream's own entries: they are visible and changeable under the same rules. The player's own body is not in
 *     the entities' list in first person (the client skips it), though the lights it carries are in the lights'; in
 *     the chase camera it is, as the server entity playernum. The casings are KP_SCENE_LOCAL.
 *   Scenes: a stereo frame has two scenes, and a module makes its changes in each; state it advances per entity
 *     advances on framecount, not per call. While a game is paused no scene is built: the last one is drawn again
 *     as the registrants left it. A demo going back or a map change raises epoch, and the module drops what it keeps
 *     by entity number.
 *   Untrusted values: number is a valid entity number, since the client checked it when it was parsed, but which one
 *     it is is the server's choice: the module checks it against its own tables before using it as an index; so with
 *     a light's light and index. An entity's origin, angles, frame, oldframe and skinnum, and every value of a light
 *     the client added, came from a server, a demo or the map.
 *   Errors, threads and absence: no call ends by Com_Error, except KP_SceneAddLight when the computer is out of memory,
 *     as any allocation of the engine does; all are for the main thread; KP_HAVE_FRAME_EVENTS covers them, with an
 *     entry in the change section of DOWNSTREAM.md when they are added.
 *   Cost when unused: in a scene with no module's SceneAssembling or SceneAssembled call, one test of a flag for each
 *     entity added and one test of a count before the sort; a scene with one copies four ints for each entity added.
 *     A scene with no light costs one test; one with lights copies five ints for each light, with or without such a
 *     call.
 * Drawing: HudDrawing's 2D drawing is laid out in the HUD's units, as the status display's is: the screen is
 * hud_width by hud_height of them, each hud_scale pixels. The view's rectangle is in pixels. A registrant may change
 * the renderer's 2D scale (re.Set2DScale); the client sets the HUD's scale again after each registrant's call, so the
 * next registrant and the status display draw at the HUD's scale.
 *
 * Registration: KP_FrameEventsAdd, with the struct begun by KPFRAMEEVENTS_INIT. The table keeps a copy. A module makes
 * its registrations in its start-up-list calls (KP-RFC 0001 section 8.2) and uses what it registered later through the
 * handle; a registration made outside the modules' calls is upstream's own: it belongs to no module and is not removed
 * at a module's Shutdown call (the test host's recorders, registered by a console command, are upstream's own in this
 * sense). A member that does not lie within size reads as NULL (hudside as KP_HUD_BEFORESTATUS), and a NULL call is
 * not made. Refused, with one line printed and 0 returned: a size below the end of SceneAssembling or above
 * sizeof (kpframeevents_t), a HudDrawing whose hudside is not a KP_HUD_* value, and any registration while the table
 * is full.
 * Order: upstream's own registrants (the view-weapon casings) are called first at each event, so a module's
 * SceneAssembled sees the casings in the scene; then the modules' registrants, in the order they registered. The two
 * sides of HudDrawing are two events, the one before the status display first. A registrant cannot stop the frame or
 * the registrants after it.
 * What upstream keeps for itself while the events are in use: its own registrants, called first; the client's own
 * entities, particles and lights, added between SceneAssembling and SceneAssembled; the scene list's limit
 * (MAX_ENTITIES entities, KP_SceneAddEntity refuses one more), taking out the hidden entries, and its sort, count and
 * render after SceneAssembled (cl_add_entities included); the client's status display (status bar, layout,
 * inventory), drawn between the two sides of HudDrawing; and, drawn after
 * the second side, in this order: the net icon, the centre print, the crosshair name, the debug graphs, the pause
 * picture, the FPS counter, the console, the menus and the loading picture.
 * Names: SceneAssembling and HudDrawing are called during their phase, SceneAssembled and FrameDrawn once their
 * state is in place.
 * Threads: the main thread only.
 * Errors: a registrant never ends by Com_Error (the error routine's jump), its own or one raised by an upstream
 * function it calls; it prints its problem once and leaves its feature off.
 * State: after each HudDrawing registrant's call the renderer's 2D scale is the HUD's (hud_scale) again, whatever the
 * registrant set. The other events set no 2D scale.
 * Arguments: user is the registrant's, handed back unchanged. frame is the caller's and valid for the call only. In
 * FrameDrawn it has the frame-wide fields (framecount to frame_exact_ms); eye, lerpfrac, gravity and the view and HUD
 * fields are zero.
 * time, lerpfrac, gravity, the view and the fields of view came from a server or a demo, as did the scene's
 * entities: they are values, never indexes or sizes, until the registrant has checked them. The other fields are
 * the client's own.
 * Changes during an event: a registrant added during an event is first called at the next event; one removed is not
 * called again, in this event or later.
 * Detach: KP_FrameEventsRemove with the handle KP_FrameEventsAdd returned; a handle is removed only by the module's
 * own call or its Shutdown, and upstream's registrants cannot be removed. After a module's Shutdown call upstream
 * removes the module's registrants that are left, so that a module need not remove them there; with the log at debug
 * level it prints one line for each module that had any. A registrant that belongs to no module is removed only by
 * KP_FrameEventsRemove.
 * Registrants stay across a renderer restart and a map change.
 * Cost when unused: one test of a count for each event (the registrants, the modules' and upstream's, that have a call
 * for it); FrameDrawn and a side of HudDrawing with no registrant set up nothing.
 * Absence: KP_HAVE_FRAME_EVENTS is defined while these events exist.
 *
 * Provisional: the declarations above the block marked internal can change with an entry in the change section of
 * DOWNSTREAM.md and no transition period.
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
	// SceneAssembled and HudDrawing (zero in SceneAssembling and FrameDrawn); in HudDrawing the view just drawn
	float	vieworg[3], forward[3], right[3], up[3];
	float	fov_x, fov_y, gun_fov_y;
	int		x, y, width, height;	// the view's rectangle in pixels
	// HudDrawing (zero in the other events)
	int		screen_width, screen_height;	// in pixels
	int		hud_width, hud_height;			// the screen in the HUD's units, which this call's 2D drawing uses
	float	hud_scale;						// pixels per HUD unit, 1 or more
	// SceneAssembling, SceneAssembled and HudDrawing (zero in FrameDrawn)
	int		playernum;			// the entity number of the client's own player, as the server gave it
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
	void	(*FrameDrawn) (void *user, const kpframe_t *frame);	// after hudside: a module built before it has a smaller size
} kpframeevents_t;

// begins a kpframeevents_t: { KPFRAMEEVENTS_INIT, .SceneAssembled = F }
#define KPFRAMEEVENTS_INIT	.size = (int)sizeof (kpframeevents_t)

int		KP_FrameEventsAdd (const kpframeevents_t *events, void *user);	// a handle above 0; 0 when refused (a line is printed), also for no events (NULL)
void	KP_FrameEventsRemove (int handle);	// not called again; a handle that is not registered is ignored

struct entity_s;
int		KP_SceneAddEntity (const struct entity_s *ent);	// SceneAssembling and SceneAssembled only: a copy goes into the scene's list, its anim and drawn cleared; 1 added, 0 refused (outside those events, no entity (NULL), or the list is full)

// what KP_SceneEntity says of an entry, besides the entry itself
#define KP_SCENE_SERVER		1	// a server entity: its model, one of its parts, or what the client draws with it
#define KP_SCENE_VIEWWEAPON	2	// a part of the view weapon
#define KP_SCENE_LOCAL		3	// the client's own: a beam, an explosion, a casing
#define KP_SCENE_MODULE		4	// a module's, added with KP_SceneAddEntity

#define KP_SCENE_PART_WHOLE		(-1)	// the entity's one model; also the part of KP_SCENE_LOCAL and KP_SCENE_MODULE entries
#define KP_SCENE_PART_SHELL		(-2)	// the colour shell drawn over a server entity
#define KP_SCENE_PART_ATTACHED	(-3)	// a model drawn with a server entity (the money bag, the power screen)
#define KP_SCENE_PART_WEAPON	(-4)	// the weapon a player holds

typedef struct
{
	int		size;		// sizeof as the module was built: KPSCENEENTITY_INIT sets it; members past it are left as they are
	int		number;		// KP_SCENE_SERVER: the server entity's number; else 0
	int		kind;		// KP_SCENE_*
	int		part;		// KP_SCENE_SERVER and KP_SCENE_VIEWWEAPON: the model part 0 to 7, or a KP_SCENE_PART_* value
	int		owner;		// KP_SCENE_MODULE: the handle of the registration whose call added it; else 0
	int		hidden;		// 1 once KP_SceneEntityHide has marked it
} kpsceneentity_t;

#define KPSCENEENTITY_INIT	.size = (int)sizeof (kpsceneentity_t)

int				KP_SceneEntityCount (void);		// the entries in the list, in SceneAssembling and SceneAssembled; else 0
struct entity_s	*KP_SceneEntity (int index, kpsceneentity_t *info);	// the entry, or NULL (see above); info may be NULL
void			KP_SceneEntityHide (int index);	// the entry is not drawn; one that is not there, or hidden, is ignored

// what KP_SceneLight says of a light, besides the light itself
#define KP_SCENE_LIGHT_MAP		1	// one of the map's kp_light entities
#define KP_SCENE_LIGHT_SERVER	2	// one a server entity carries
#define KP_SCENE_LIGHT_MODULE	3	// a module's, added with KP_SceneAddLight

typedef struct
{
	int		size;		// sizeof as the module was built: KPSCENELIGHT_INIT sets it; members past it are left alone
	int		number;		// KP_SCENE_LIGHT_MAP: which of the map's lights; KP_SCENE_LIGHT_SERVER: the entity's number
	int		kind;		// KP_SCENE_LIGHT_*
	int		light;		// KP_SCENE_LIGHT_SERVER: the entity's light number; else 0
	int		index;		// KP_SCENE_LIGHT_SERVER: which of that number's lights, from 0; else 0
	int		owner;		// KP_SCENE_LIGHT_MODULE: the handle of the registration whose call added it; else 0
	int		hidden;		// 1 once KP_SceneLightHide has marked it
} kpscenelight_t;

#define KPSCENELIGHT_INIT	.size = (int)sizeof (kpscenelight_t)

struct rlight_s;
// SceneAssembling and SceneAssembled only: a copy of light (rlights.h; origin and axes in the world) joins the scene's
// lights; 1 added, 0 refused (outside those events, or NULL). A light that breaks a rule of rlights.h is not drawn
int				KP_SceneAddLight (const struct rlight_s *light);
int				KP_SceneLightCount (void);		// the scene's lights, in SceneAssembling and SceneAssembled; else 0
struct rlight_s	*KP_SceneLight (int index, kpscenelight_t *info);	// the scene's own record, or NULL; info may be NULL
void			KP_SceneLightHide (int index);	// the light is not drawn; one that is not there, or hidden, is ignored
// at any time: 1 when the renderer said of the last scene sent that it draws the scene's lights; 0 when it has no
// light pass, the player has turned the lights off, the renderer could not build its light programs, or no scene has
// been sent yet
int				KP_SceneLightsDrawn (void);

// ---- internal: not part of the extension point; may change at any time without an entry in DOWNSTREAM.md ----

// the end of a member in a struct, as REFEX_END in ref_ex.h: a struct of at least this size has the member
#define KP_MEMBER_END(type, m)	(offsetof (type, m) + sizeof (((type *)0)->m))

// the client's side: upstream's own registrants (up to 4, apart from the modules' 16, so a full table of modules cannot
// refuse them); the same as KP_FrameEventsAdd, and called before the modules' at each event. Refused, with one line
// printed and 0 returned, inside a module's call, so that a module cannot take upstream's places.
int		KP_FrameEventsAddUpstream (const kpframeevents_t *events, void *user);

// the registration being called: its handle, and in *upstream whether it is upstream's own; 0 and 0 outside a call.
// Inside an event fired from a call, the inner call's values, and the outer's again once it has returned.
int		KP_FrameEventsCalling (int *upstream);

// the client's side: the moments that fire the events (cl_view.c, cl_scrn.c); not for modules. HudDrawing is two
// events, one for each side of the status display.
typedef enum
{
	KP_SCENEASSEMBLING,
	KP_SCENEASSEMBLED,
	KP_HUDDRAWING_BEFORESTATUS,
	KP_HUDDRAWING_AFTERSTATUS,
	KP_FRAMEDRAWN,
	KP_NUMFRAMEEVENTS
} kpframeevent_t;

// after_call, when not NULL, is called after each registrant's call to the event (HudDrawing: sets the HUD's scale again)
void	KP_FrameEventsFire (kpframeevent_t event, const kpframe_t *frame, void (*after_call) (void));
int		KP_FrameEventsHas (kpframeevent_t event);	// 1 when a registrant has a call for the event
int		KP_FrameEventsModulesInScene (void);	// 1 when a module has a SceneAssembling or SceneAssembled call
int		KP_FrameEventsInScene (void);	// 1 while SceneAssembling or SceneAssembled registrants are being called
void	KP_FrameEventsReset (void);		// no event is running (CL_Frame: an error may have left one)

#endif	// KPFRAME_H
