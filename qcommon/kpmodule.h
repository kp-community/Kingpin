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
 * kpmodule.h: the calls of a downstream module (provisional).
 *
 * A downstream project adds its own code to the engine and the renderer through outside folders named by the build
 * input KP_DOWNSTREAM_DIRS. Each folder's kp-downstream.cmake names a module, its files for each program, and for each
 * program a constant of the type below (ENGINE_CALLS, RENDERER_CALLS). The build generates a list of those constants in
 * the order of the build input, and the program calls each module through it, and in no other way. Every member may be
 * NULL. All calls are made on the main thread, in list order, except shutdown, which is in reverse list order.
 *
 * Provisional: these declarations can change with a changelog entry and no transition period.
 */
#ifndef KPMODULE_H
#define KPMODULE_H

// a module's engine part
typedef struct
{
	// Once, when the command, console variable and file services exist and before the configuration files (default.cfg,
	// config.cfg, autoexec.cfg) and the first frame run. Register commands and console variables here. The client,
	// the server and the renderer are not started yet.
	void	(*Startup) (void);

	// Once, on an orderly quit, before the server and the client shut down. Release what the module holds and remove
	// its commands. Not called after a fatal error or a crash.
	void	(*Shutdown) (void);

	// After each load of the renderer: the first, and again after every video restart (never on a dedicated server).
	// Obtain here what the module needs from the renderer, such as registered images: those of an earlier renderer
	// are gone.
	void	(*RendererLoaded) (void);

	// After the game folder has changed. Every image and sound was freed before the change: drop what was loaded from
	// the old folder and register again what is still needed. A module whose start-up changes the game folder gets
	// this call before its start-up returns.
	void	(*GameFolderChange) (void);
} kpmodule_t;

// a module's renderer part
typedef struct
{
	// Each time the renderer library has been initialised, at the end of a successful start. Register through the
	// renderer's import table (ri) here.
	void	(*Startup) (void);

	// Each time the renderer library shuts down, first. A game-folder change frees every image without shutting the
	// renderer down: a renderer part keeps no image across one.
	void	(*Shutdown) (void);
} refmodule_t;

#endif	// KPMODULE_H
