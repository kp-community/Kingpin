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
 * kpmodule.h: the calls of a downstream module (KP-RFC 0001, section 8.2).
 *
 * A downstream project adds its own code to the engine and the renderer through outside folders named by the build
 * input KP_DOWNSTREAM_DIRS. Each folder's kp-downstream.cmake names a module, its files for each program, and for each
 * program a constant of the type below (ENGINE_CALLS, RENDERER_CALLS), set up with KPMODULE_INIT or REFMODULE_INIT.
 * The build generates a list of those constants in the order of the build input, and the program calls each module
 * through it, and in no other way.
 *
 * A call is made only when its member lies within the size the module was built with and is not NULL, so a call
 * added later is absent, not wrong, in a module built before it. All calls are made on the main thread, in list
 * order, except Shutdown, which is in reverse list order. When the game folder changes the renderer parts'
 * AssetSourcesChanged comes before the engine parts' GameFolderChanged; in a map registration the engine parts'
 * MapRegistering comes before the renderer parts'.
 *
 * Errors: only the engine part's Startup may end by Com_Error (the program then ends, after the message is printed).
 * Every other call must not: it reports a problem by printing it and leaves its feature off.
 *
 * Source-stable (KP-RFC 0001, section 4.2): kpmodule_t, refmodule_t, their members, KPMODULE_INIT and REFMODULE_INIT.
 * A call added later is a new member at the end. The timing stated at each member is part of the promise.
 */
#ifndef KPMODULE_H
#define KPMODULE_H

// the source-stable interface's number (KP-RFC 0001, section 4.2): raised when a source-stable declaration changes or
// goes incompatibly
#define KP_DOWNSTREAM_API_VERSION	1

// a module's engine part
typedef struct
{
	int		size;				// sizeof (kpmodule_t) as the module was built: KPMODULE_INIT sets it

	// Once, when the command, console variable and file services exist and before the configuration files (default.cfg,
	// the modules' defaults files, config.cfg, autoexec.cfg) and the first frame run. Register commands and console
	// variables here. The client, the server and the renderer are not started yet, and the player's configuration has
	// not been read: read a console variable's value when it is used, not here.
	void	(*Startup) (void);

	// Once, on an orderly quit, before the server and the client shut down. Release what the module holds and remove
	// its commands. Not called after a fatal error or a crash.
	void	(*Shutdown) (void);

	// After each initialisation of the renderer library, the first included (never on a dedicated server). Obtain
	// here what the module needs from the renderer, such as registered images: those of an earlier renderer are gone.
	void	(*RendererLoaded) (void);

	// After the game folder has changed, once its files are in place. Every sound and every image the module
	// registered is freed by then, two-dimensional pictures included: drop what was loaded from the old folder, and
	// load or register again what is still needed. A module whose start-up changes the game folder gets this call
	// before its start-up returns.
	void	(*GameFolderChanged) (void);

	// During the registration of a map's assets, after the client has registered the map's models, skins and pictures
	// and before the renderer frees what was not registered for the map: register again every model and image the
	// module keeps. Only two-dimensional pictures survive a map registration without being registered again.
	void	(*MapRegistering) (void);
} kpmodule_t;

// a module's renderer part
typedef struct
{
	int		size;				// sizeof (refmodule_t) as the module was built: REFMODULE_INIT sets it

	// Each time the renderer library has been initialised, at the end of a successful start. Register through the
	// renderer's import table (ri) here.
	void	(*Startup) (void);

	// Each time the renderer library shuts down, first. Release what the module holds.
	void	(*Shutdown) (void);

	// After the sources the renderer reads its assets from have changed (the renderer's view of a change of the game
	// folder), once the new sources are in place. Every image a module registered is freed by then, two-dimensional
	// pictures included: drop what was loaded from the old sources, and load again what is still needed.
	void	(*AssetSourcesChanged) (void);

	// During the registration of a map's assets, after the world and the models are loaded and before the renderer
	// frees the models and images that were not registered for the map: register again every model and image the
	// module keeps. Only two-dimensional pictures survive a map registration without being registered again.
	void	(*MapRegistering) (void);
} refmodule_t;

// the first members of a module's constant: const kpmodule_t EXAMPLE_EngineModule = { KPMODULE_INIT, .Startup = ... };
#define KPMODULE_INIT		.size = (int)sizeof (kpmodule_t)
#define REFMODULE_INIT		.size = (int)sizeof (refmodule_t)

#endif	// KPMODULE_H
