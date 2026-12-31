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
 * kppost.h: post passes (provisional). A module's renderer part adds passes: fragment programs the renderer draws over
 * the picture; each reads the picture so far and writes it again. The point belongs to the renderer's post-frame work
 * (bloom and the screen blend).
 *
 * Stages: a pass runs in one of two.
 *   KP_POST_VIEW    over the view of a scene with a world, once the renderer has drawn it, its bloom and its screen
 *                   blend (the tints for damage, water and fire) included, before anything is drawn in two dimensions.
 *                   Not for a scene drawn without a world (RDF_NOWORLDMODEL, RDF_NOWORLDMODELALPHA: the player model in
 *                   the menus, the models of the inventory). The area is the view's rectangle, cut to the window.
 *   KP_POST_SCREEN  over the whole window once a frame, after everything the frame drew (the view, the HUD, the menus,
 *                   the console, a cinematic), before the picture is read for a screenshot or shown.
 * Neither stage runs while the renderer draws in stereo or into the front buffer.
 *
 * Order: the passes of a stage run in the order they were added, which follows the order of the modules in the build
 * input. None can stop the others: a pass whose PassDrawing returns 0 is left out of that frame only. The renderer's own
 * work at the view (bloom, the screen blend) comes before the first view pass; upstream adds no pass of its own.
 *
 * Registration: KP_PostPassAdd, with the struct begun by KPPOSTPASS_INIT, only in the module's refmodule_t calls
 * (Startup, usually). A pass added while a stage runs first runs at the next stage of its kind.
 * Names: the point has one call, PassDrawing, made once for each pass each time the pass's stage runs.
 * Detach: KP_PostPassRemove with the handle KP_PostPassAdd returned, at any time on the main thread. Called inside
 * PassDrawing, it stops that pass's PassDrawing being called again, and a pass that already returned nonzero in this stage is
 * still drawn this frame. Every pass still added is removed at the renderer's shutdown, after the renderer parts'
 * Shutdown calls, without a call to it: a module adds its passes again in its next Startup.
 *
 * The program: at a pass's first run the renderer compiles the pass's fragment text with its own text in front, which
 * declares:
 *   sampler2D kp_Picture        the picture so far; only the area's pixels are valid
 *   vec4 kp_Sample (vec2 uv)    kp_Picture at uv, with uv kept inside the area, so a filtered read never takes a pixel
 *                               from outside it
 *   in vec2 kp_UV               this pixel's place in kp_Picture
 *   in vec2 kp_AreaUV           0 to 1 across the area, from its bottom left corner
 *   uniform vec4 kp_Area        the area's x, y, width and height in window pixels, from the bottom left
 *   uniform vec2 kp_PictureSize the window's width and height in pixels: one texel of kp_Picture is 1 / kp_PictureSize
 *   uniform vec4 kp_Params[KP_POST_PARAMS]   the values PassDrawing gave
 *   sampler2D kp_Image0 to kp_Image3         the images PassDrawing named, with their top row at t = 0 (read one
 *                                            upright over the area at vec2 (kp_AreaUV.x, 1.0 - kp_AreaUV.y)); an
 *                                            image it did not name, that is not found, or that is a picture from
 *                                            an 8-bit file smaller than 64 x 64, reads as opaque black. An image
 *                                            made with RIMG_EXACT reads the values it was given; any other is
 *                                            brightened by the texture settings. One made with RIMG_NEAREST reads
 *                                            the nearest texel; one with RIMG_EXACT alone is blended between texels
 *   out vec4 kp_FragColor       what the pass writes at this pixel, alpha included; nothing is blended
 * The picture is 8 bits a channel, values 0 to 1.
 * The text is GLSL 3.30 core, without a #version line: no compatibility built-ins (gl_FragColor, texture2D,
 * gl_TexCoord). Names starting with kp_ are the renderer's. A pass whose program does not build is removed at that first
 * run, with one line naming it and the driver's log. The text comes only from the module's code: the renderer never
 * reads a pass from a file.
 *
 * Threads: the main thread, for every call here and for PassDrawing.
 * Errors: PassDrawing must not raise the engine's error (ri.Sys_Error); it reports a problem by printing it and
 * returning 0.
 * Arguments: KP_PostPassAdd copies name and fragment, and keeps PassDrawing and user, which the renderer hands back
 * unchanged. frame and values are the renderer's, valid during the call. Nothing here comes from an untrusted party; a
 * module that sets values from what a server sent answers for them.
 * Cost when unused: one test of an empty list for each stage in each frame.
 * Absence: KP_HAVE_POST_PASSES is defined while post passes exist. A module's renderer part reaches this header through
 * ref_gl/gl_local.h and tests the macro there.
 *
 * Provisional: the declarations here can change with an entry in the change section of DOWNSTREAM.md and no transition
 * period.
 */
#ifndef KPPOST_H
#define KPPOST_H

#define KP_HAVE_POST_PASSES		1

#define KP_POST_VIEW			1		// over the drawn view, before the 2D
#define KP_POST_SCREEN			2		// over the whole window at the end of the frame

#define KP_POST_PARAMS			8		// vec4 values a pass gets each frame (kp_Params)
#define KP_POST_IMAGES			4		// images a pass can read (kp_Image0 to kp_Image3)
#define KP_POST_NAME			32		// the longest pass name, its terminating zero included

// what the renderer tells a pass each frame
typedef struct
{
	int		stage;							// KP_POST_VIEW or KP_POST_SCREEN
	int		x, y, width, height;			// the area, in window pixels from the bottom left (kp_Area)
	int		window_width, window_height;	// kp_PictureSize
	float	time;							// seconds: the scene's time (refdef_t.time) at KP_POST_VIEW, the wall clock
											// at KP_POST_SCREEN
} kppostframe_t;

// what a pass gives for this frame; the renderer zeroes it before each call
typedef struct
{
	float		params[KP_POST_PARAMS][4];	// kp_Params
	// kp_Image0 to kp_Image3: a picture name as DrawPic takes it ("/" before the name of a file or of an image made with
	// RegisterImageRGBA); NULL: none. The text need last only until PassDrawing returns: the renderer reads it then and
	// keeps no pointer
	const char	*images[KP_POST_IMAGES];
} kppostvalues_t;

typedef struct
{
	int			size;					// sizeof as the module was built: KPPOSTPASS_INIT sets it
	const char	*name;					// for messages, the module's prefix first: 1 to KP_POST_NAME - 1 characters
	int			stage;					// KP_POST_VIEW or KP_POST_SCREEN
	const char	*fragment;				// the pass's GLSL text (above)
	// called each time the pass's stage runs: nonzero to draw the pass with values as filled, 0 to leave it out this
	// time
	int			(*PassDrawing) (void *user, const kppostframe_t *frame, kppostvalues_t *values);
} kppostpass_t;

// begins a kppostpass_t: { KPPOSTPASS_INIT, .name = "example_tint", .stage = KP_POST_VIEW, .fragment = F, .PassDrawing = D }
#define KPPOSTPASS_INIT		.size = (int)sizeof (kppostpass_t)

// Adds a pass. Returns its handle (above 0, never reused while the renderer runs), or 0 with one console line when the
// pass is refused: a member missing or empty, an unknown stage, a name too long, or no memory
int		KP_PostPassAdd (const kppostpass_t *pass, void *user);
void	KP_PostPassRemove (int handle);			// a handle not given, or already removed, is ignored

// the renderer's side; not for modules
void	KP_PostPassesRun (const kppostframe_t *frame);	// runs the passes of frame->stage over frame's area
void	KP_PostPassesClear (void);						// removes every pass and frees its program and the stages' targets;
														// not from PassDrawing

#endif
