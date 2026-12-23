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
 * order, except Shutdown, which is in reverse list order. When the asset sources change (a change of the game folder, a
 * reassembly a module asked for, or a change of the files of a server's level that stand in for names) the renderer
 * parts' AssetSourcesChanged comes first, then the engine parts' AssetSourcesChanged, then, at a change of the game
 * folder only, the engine parts' GameFolderChanged; in a map registration the engine parts' MapRegistering comes before
 * the renderer parts'.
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

	// After the game folder has changed, once its files are in place and after the engine parts' AssetSourcesChanged for
	// that change. Every sound and every image the module registered is freed by then, two-dimensional pictures
	// included. Do here what belongs to the folder itself. What the module loaded or registered from the old sources it
	// can drop and load again here, or in AssetSourcesChanged, which serves a reassembly too. A module whose start-up
	// changes the game folder gets this call before its start-up returns.
	void	(*GameFolderChanged) (void);

	// During the registration of a map's assets, after the client has registered the map's models, skins and pictures
	// and before the renderer frees what was not registered for the map: register again every model and image the
	// module keeps. Only two-dimensional pictures survive a map registration without being registered again.
	void	(*MapRegistering) (void);

	// After the asset sources have changed, once the new sources are in place and after the renderer parts'
	// AssetSourcesChanged: at every change of the game folder (before GameFolderChanged) and after a reassembly a module
	// asked for (qcommon/kpassets.h); not for the assemblies of the program's start (a change of the game folder made in
	// Startup does bring it). Also when the files of a server's level begin or stop standing in for names (a KPNP level's
	// files, kept apart from the game folders): before such a level is loaded, when the next level of that connection
	// begins, when the connection ends, and when the player's redownload drops them before connecting again; each time
	// only when the set of names or their content changed (up to twice between two levels; never when the store supplies
	// none of the level's files). Then GameFolderChanged does not follow and the list of sources is not assembled again
	// (no source is asked to register; a module's registrations stay); the level before may still be the client's state,
	// but it is not drawn again and no map is registered before the next level loads.
	// Every image the module registered is freed by then, two-dimensional pictures included: register again what is
	// still needed. A sound keeps its handle; its data is freed at a change of the game folder and at a change of the
	// server's files, and loads again when it is first played; after a reassembly with a map in play it is loaded again
	// before this call. When a map is in play its models and images are registered again before the next frame is drawn,
	// with MapRegistering. A name the server's files stand in for is found before every source, a module's own included,
	// and before a link; its file counts as a server's (KP_ORIGIN_SERVER) and ranks as the game folder in play. No
	// source's Has or Load is asked for such a name, and KP_AssetRead, KP_AssetHas and KP_AssetRank, which read the sources
	// below the one asking, do not see it: a source that makes an asset from such a name reads the installed file, or none.
	void	(*AssetSourcesChanged) (void);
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

	// After the sources the renderer reads its assets from have changed, at a change of the game folder, a reassembly a
	// module asked for, or a change of the files of a server's level that stand in for names (the engine part's
	// AssetSourcesChanged says when), once the new sources are in place. Every image a module registered is freed by
	// then, two-dimensional pictures included: drop what was loaded from the old sources, and load again what is still
	// needed.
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
