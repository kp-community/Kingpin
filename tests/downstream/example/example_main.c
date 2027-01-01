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
 * example_main.c: the engine part of the example module. Each call prints a "downstream:" line, which the tests read
 * for the order of the calls. At start-up it registers two console variables and a command; the second variable
 * announces the module to servers in the userinfo. It also registers a frame event and does not remove it at Shutdown,
 * where upstream removes it; the event's SceneAssembled reads the scene's entries, so that the build shows the calls
 * compile and link for a module. It also registers asset sources, with the same rule: at each assembly it inserts two
 * memory sources in front of the list: one supplies example_hello.cfg (a script) as a local asset; the other, which is
 * asked only for the names that begin with pics/, supplies pics/example_logo.tga (an image's encoded bytes) as a local
 * asset, and pics/example_made.tga, which it makes from pics/example_second.tga, an asset of a source behind it, that
 * it reads through its read, declaring the lesser of the read's origin and its own. The command example_origin prints
 * whose text runs it, and example_assets reports the two images. Like the frame event's
 * SceneAssembled, its AssetSourcesAssembling also links every other call of the point: it reads each entry of the list
 * with KP_AssetSourceInfo, makes a move that changes nothing, asks for a folder and a pack that are not there and for a
 * join outside the list, which are refused, and asks the rank of the asset it reads from; the command example_detach
 * reaches KP_AssetSourcesRemove (the tests do not run it: they look at the registration upstream removes after Shutdown). The command example_reassemble calls KP_AssetSourcesReassemble and
 * prints what it returned; example_refuse WHERE... makes the module call it once from each place it names
 * (mapregistering, hud, gamefolder, sourceschanged), where upstream refuses it, and print what it returned; the places
 * setgame_gamefolder and setgame_sourceschanged make it change the game folder from there, which upstream refuses too
 * (it prints 0 when the folder is as it was). With entity pose data it also poses an entry of its own in
 * SceneAssembled with a one-piece pose and sends one pose that must be refused, and in MapRegistering asks the renderer for
 * a model as a frame shows it and gives it a binding of each point to its own piece, and a binding for another handle,
 * which must be refused: each prints one "downstream: example pose" line. Each time a renderer is loaded, the module
 * makes a picture from pixels with re.RegisterImageRGBA where the renderer offers that slot, and prints whether it did.
 * In SceneAssembled it also adds a light of its own at the view and dims the first light a server entity carries, and
 * prints once that it added its light ("downstream: example light added").
 */
#include "qcommon/qcommon.h"
#include "qcommon/kpmodule.h"
#include "client/client.h"	// every point the engine offers, with its KP_HAVE_ macro (KP-RFC 0001 section 4.4)
#include <stdlib.h>

static void EXAMPLE_Hello_f (void)
{
	// any server can send "example_hello": it only prints
	Com_Printf ("downstream: example hello\n");
}

// example_origin: the player's text or the server's runs it (what the asset sources' origins decide)
static void EXAMPLE_Origin_f (void)
{
	Com_Printf ("downstream: example origin %s\n", Cmd_FromServer () ? "server" : "local");
}

// what FS_LoadExecFile says of an asset: its length, whether a server could have sent it (its declared origin) and its first
// pixel's first byte, which the two images differ in
static void EXAMPLE_Report (const char *label, char *name)
{
	void		*buf;
	qboolean	fromserver = false;
	int			len = FS_LoadExecFile (name, &buf, &fromserver);

	if (len < 0)
	{
		Com_Printf ("downstream: example %s missing\n", label);
		return;
	}
	Com_Printf ("downstream: example %s %d %s %d\n", label, len, fromserver ? "server" : "local",
		len > 18 ? ((byte *)buf)[18] : -1);
	FS_FreeFile (buf);
}

static void EXAMPLE_Assets_f (void)
{
	EXAMPLE_Report ("logo", "pics/example_logo.tga");
	EXAMPLE_Report ("made", "pics/example_made.tga");
}

#ifdef KP_HAVE_ASSET_SOURCES
static const char	EXAMPLE_HelloText[] = "echo downstream: example asset\nexample_origin\n";

// a 2 by 1 image of 32 bits (an uncompressed TGA: its 18 byte header, then a blue, green, red and alpha byte for each pixel)
static const byte	EXAMPLE_Logo[] = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 32, 8,
	16, 32, 48, 255, 64, 80, 96, 255 };

static int EXAMPLE_ScriptHas (void *user, const char *name, const kpassetread_t *read, int *length)
{
	if (Q_stricmp ((char *)name, "example_hello.cfg"))
		return 0;
	*length = (int)sizeof(EXAMPLE_HelloText) - 1;
	return KP_ORIGIN_LOCAL;
}

static int EXAMPLE_ScriptLoad (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset)
{
	asset->data = EXAMPLE_HelloText;
	asset->length = (int)sizeof(EXAMPLE_HelloText) - 1;
	asset->origin = KP_ORIGIN_LOCAL;
	return 1;
}

static int EXAMPLE_AssetHas (void *user, const char *name, const kpassetread_t *read, int *length)
{
	int		origin;

	if (!Q_stricmp ((char *)name, "pics/example_logo.tga"))
	{
		*length = (int)sizeof(EXAMPLE_Logo);
		return KP_ORIGIN_LOCAL;
	}
	if (!Q_stricmp ((char *)name, "pics/example_made.tga"))
	{
		// made of what the read gives: no more trusted than that, and no more than the module's own data (local)
		origin = KP_AssetHas (read, "pics/example_second.tga", length);
		if (!KP_AssetRank (read, "pics/example_second.tga"))	// a rank above 0 wherever KP_AssetHas found it
			return 0;
		return origin < KP_ORIGIN_LOCAL ? origin : KP_ORIGIN_LOCAL;
	}
	return 0;
}

static int EXAMPLE_AssetLoad (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset)
{
	kpasset_t	got;

	if (!Q_stricmp ((char *)name, "pics/example_logo.tga"))
	{
		asset->data = EXAMPLE_Logo;
		asset->length = (int)sizeof(EXAMPLE_Logo);
		asset->origin = KP_ORIGIN_LOCAL;
		return 1;
	}
	if (!KP_AssetRead (read, "pics/example_second.tga", &got))
		return 0;
	*asset = got;	// passed on as it is: Release gives it back
	if (asset->origin > KP_ORIGIN_LOCAL)
		asset->origin = KP_ORIGIN_LOCAL;
	return 1;
}

static void EXAMPLE_AssetRelease (void *user, kpasset_t *asset)
{
	if (asset->data != EXAMPLE_Logo)
		KP_AssetFree (asset);
}

static const kpassetsource_t	EXAMPLE_ScriptSource = { KPASSETSOURCE_INIT, .label = "example_cfg", .Has = EXAMPLE_ScriptHas,
	.Load = EXAMPLE_ScriptLoad };

static const kpassetsource_t	EXAMPLE_AssetSource = { KPASSETSOURCE_INIT, .label = "example_mem", .Has = EXAMPLE_AssetHas,
	.Load = EXAMPLE_AssetLoad, .Release = EXAMPLE_AssetRelease, .prefix = "pics/" };

static int	EXAMPLE_AssetHandle;

// the places example_refuse arms: a reassembly is asked for once from each, where upstream refuses it
enum { EXAMPLE_FROM_MAPREGISTERING = 1, EXAMPLE_FROM_HUD = 2, EXAMPLE_FROM_GAMEFOLDER = 4, EXAMPLE_FROM_SOURCESCHANGED = 8,
	EXAMPLE_SETGAME_GAMEFOLDER = 16, EXAMPLE_SETGAME_SOURCESCHANGED = 32 };
static int	EXAMPLE_Armed;

static void EXAMPLE_ReassembleFrom (int where, const char *name)
{
	if (!(EXAMPLE_Armed & where))
		return;
	EXAMPLE_Armed &= ~where;
	Com_Printf ("downstream: example refused %s %d\n", name, KP_AssetSourcesReassemble ());
}

// a change of the game folder asked for, as a module does, by setting the game cvar (each place sets its own value) from one of
// the calls that tell of a change of the sources: refused, so the folder stays
static void EXAMPLE_SetGameFrom (int where, const char *name, char *folder)
{
	char	before[MAX_QPATH];

	if (!(EXAMPLE_Armed & where))
		return;
	EXAMPLE_Armed &= ~where;
	Com_sprintf (before, sizeof(before), "%s", Cvar_VariableString ("gamedir"));
	Cvar_Set ("game", folder);
	Com_Printf ("downstream: example refused setgame_%s %d\n", name, strcmp (before, Cvar_VariableString ("gamedir")) != 0);
}

static void EXAMPLE_AssetSourcesAssembling (void *user)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };
	int		i;

	Com_Printf ("downstream: example assetsources\n");
	KP_AssetSourceInsert (0, &EXAMPLE_AssetSource, NULL);
	KP_AssetSourceInsert (0, &EXAMPLE_ScriptSource, NULL);
	for (i = 0; i < KP_AssetSourceCount (); i++)
		KP_AssetSourceInfo (i, &info);
	KP_AssetSourceMove (0, 0);		// the entry stays where it is
	KP_AssetSourceJoin (-1, 0);		// refused: outside the list
	KP_AssetSourceInsertFolder (KP_AssetSourceCount (), "example_missing_folder", KP_ORIGIN_LOCAL);	// refused: not there
	KP_AssetSourceInsertPack (KP_AssetSourceCount (), "example_missing.pak", KP_ORIGIN_LOCAL);
}

// example_detach: the registration is removed, and with it the source it inserted
static void EXAMPLE_Detach_f (void)
{
	if (Cmd_FromServer ())		// any server can send it: it is the player's alone
	{
		Com_Printf ("example_detach can only be used locally\n");
		return;
	}
	KP_AssetSourcesRemove (EXAMPLE_AssetHandle);
	EXAMPLE_AssetHandle = 0;
}

// example_reassemble: the list is assembled again, and the command prints what the call returned
static void EXAMPLE_Reassemble_f (void)
{
	if (Cmd_FromServer ())		// any server can send it: it is the player's alone
	{
		Com_Printf ("example_reassemble can only be used locally\n");
		return;
	}
	Com_Printf ("downstream: example reassemble %d\n", KP_AssetSourcesReassemble ());
}

// example_refuse WHERE...: arms the places the module asks for a reassembly from, once each
static void EXAMPLE_Refuse_f (void)
{
	static const struct { const char *name; int where; }	places[] = { { "mapregistering", EXAMPLE_FROM_MAPREGISTERING },
		{ "hud", EXAMPLE_FROM_HUD }, { "gamefolder", EXAMPLE_FROM_GAMEFOLDER },
		{ "sourceschanged", EXAMPLE_FROM_SOURCESCHANGED }, { "setgame_gamefolder", EXAMPLE_SETGAME_GAMEFOLDER },
		{ "setgame_sourceschanged", EXAMPLE_SETGAME_SOURCESCHANGED } };
	int		i, j;

	if (Cmd_FromServer ())
	{
		Com_Printf ("example_refuse can only be used locally\n");
		return;
	}
	for (i = 1; i < Cmd_Argc (); i++)
		for (j = 0; j < (int)(sizeof(places) / sizeof(places[0])); j++)
			if (!Q_stricmp (Cmd_Argv (i), (char *)places[j].name))
				EXAMPLE_Armed |= places[j].where;
}

static const kpassetsources_t	EXAMPLE_AssetSources = { KPASSETSOURCES_INIT,
	.AssetSourcesAssembling = EXAMPLE_AssetSourcesAssembling };
#endif

#ifdef KP_HAVE_ENTITY_POSE_DATA
#define EXAMPLE_POSE_MODEL	"models/gen/box.md2"

static struct model_s	*EXAMPLE_PoseModel;		// registered in the map registration; its handle lasts as long as the model does

// one piece that leaves the model where it is
static const float	EXAMPLE_PosePiece[1][3][4] = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } };

// the binding of each of the model's points to its own piece alone, from what the query gives
static int EXAMPLE_PoseBinding (const rpose_points_t *points, unsigned handle)
{
	rpose_binding_t	binding = { .size = (int)sizeof(binding) };
	unsigned char	(*pieces)[4] = calloc ((size_t)points->num_points, sizeof(*pieces));
	unsigned char	(*weights)[4] = calloc ((size_t)points->num_points, sizeof(*weights));
	int				i, kept = 0;

	if (pieces && weights)
	{
		for (i = 0; i < points->num_points; i++)
		{
			pieces[i][0] = points->piece[i] < 0 ? 0 : (unsigned char)points->piece[i];
			weights[i][0] = 255;
		}
		binding.handle = handle;
		binding.num_points = points->num_points;
		binding.pieces = pieces;
		binding.weights = weights;
		kept = re.SetModelPoseBinding (EXAMPLE_PoseModel, &binding);
	}
	free (pieces);
	free (weights);
	return kept;
}

// a module tests the renderer's slots as DOWNSTREAM.md says: within re.size and not NULL
static void EXAMPLE_PoseMapRegistering (void)
{
	rpose_query_t	query = { .size = (int)sizeof(query) };
	rpose_points_t	points = { .size = (int)sizeof(points) };

	EXAMPLE_PoseModel = NULL;
	if (!re.RegisterModel)
		return;		// no renderer
	if (re.size < (int)(offsetof (refexport_t, ModelPosePoints) + sizeof (re.ModelPosePoints)) || !re.SetModelPoseBinding
		|| !re.ModelPosePoints)
	{
		Com_Printf ("downstream: example pose slots absent\n");
		return;
	}
	EXAMPLE_PoseModel = re.RegisterModel (EXAMPLE_POSE_MODEL);
	query.model = EXAMPLE_PoseModel;
	if (!re.ModelPosePoints (&query, &points))
	{
		Com_Printf ("downstream: example pose points refused\n");
		return;
	}
	Com_Printf ("downstream: example pose binding %d\n", EXAMPLE_PoseBinding (&points, points.handle));
	Com_Printf ("downstream: example pose stale %d\n", EXAMPLE_PoseBinding (&points, points.handle + 1));
}

// an entry of the module's own follows a pose, and a pose without pieces is refused; the line is printed once
static void EXAMPLE_PoseScene (void)
{
	static int		told;
	kppose_t		pose = { KPPOSE_INIT, .num_pieces = 1, .pieces = EXAMPLE_PosePiece };
	kppose_t		none = { KPPOSE_INIT };
	entity_t		ent;
	int				posed, refused;

	if (told || !EXAMPLE_PoseModel)
		return;
	memset (&ent, 0, sizeof(ent));
	ent.model = EXAMPLE_PoseModel;
	ent.scale = 1;
	if (!KP_SceneAddEntity (&ent))
		return;
	posed = KP_SceneEntityPose (KP_SceneEntityCount () - 1, KP_ScenePoseAdd (&pose), 0);
	refused = !KP_ScenePoseAdd (&none);
	told = 1;
	Com_Printf ("downstream: example pose scene posed %d refused %d\n", posed, refused);
}
#endif

#ifdef KP_HAVE_FRAME_EVENTS
// does nothing: the test looks at the registration, which upstream removes after the module's Shutdown call
static void EXAMPLE_FrameDrawn (void *user, const kpframe_t *frame)
{
}

// a white point light at the view joins the scene, and the first light a server entity carries is dimmed by half;
// the line is printed once
static void EXAMPLE_LightScene (const kpframe_t *frame)
{
	static int		told;
	kpscenelight_t	info = { KPSCENELIGHT_INIT };
	rlight_t		light = { .kind = RLIGHT_POINT, .forward = {1, 0, 0}, .up = {0, 0, 1}, .color = {1, 1, 1},
		.range = 200, .cone = 60, .flare_size = 1 };
	rlight_t		*server;
	int				i, added;

	VectorCopy (frame->vieworg, light.origin);
	VectorCopy (frame->vieworg, light.flare_origin);
	added = KP_SceneAddLight (&light);
	for (i = 0; i < KP_SceneLightCount (); i++)
	{
		server = KP_SceneLight (i, &info);
		if (server && info.kind == KP_SCENE_LIGHT_SERVER)
		{
			VectorScale (server->color, 0.5f, server->color);
			break;
		}
	}
	KP_SceneLightHide (-1);		// no such light: ignored
	if (added && !told)
	{
		told = 1;
		Com_Printf ("downstream: example light added\n");
	}
}

// a link check: the three calls that read and hide the scene's entries compile and link for a module; then the
// module's light
static void EXAMPLE_SceneAssembled (void *user, const kpframe_t *frame)
{
	kpsceneentity_t	info = { KPSCENEENTITY_INIT };
	int		i;

	for (i = 0; i < KP_SceneEntityCount (); i++)
		KP_SceneEntity (i, &info);
	KP_SceneEntityHide (-1);	// no such entry: ignored
	EXAMPLE_LightScene (frame);
#ifdef KP_HAVE_ENTITY_POSE_DATA
	EXAMPLE_PoseScene ();
#endif
}

// a reassembly asked for while a frame is drawn is refused
static void EXAMPLE_HudDrawing (void *user, const kpframe_t *frame)
{
#ifdef KP_HAVE_ASSET_SOURCES
	EXAMPLE_ReassembleFrom (EXAMPLE_FROM_HUD, "hud");
#endif
}

static const kpframeevents_t	EXAMPLE_FrameEvents = { KPFRAMEEVENTS_INIT, .SceneAssembled = EXAMPLE_SceneAssembled,
	.FrameDrawn = EXAMPLE_FrameDrawn, .HudDrawing = EXAMPLE_HudDrawing };
#endif

static void EXAMPLE_Startup (void)
{
	Com_Printf ("downstream: example startup\n");
	Cvar_Get ("example_greeting", "1", CVAR_ARCHIVE);
	Cvar_Get ("example_ver", "0.1", CVAR_USERINFO | CVAR_NOSET);
	Cmd_AddCommand ("example_hello", EXAMPLE_Hello_f);
	Cmd_AddCommand ("example_origin", EXAMPLE_Origin_f);
	Cmd_AddCommand ("example_assets", EXAMPLE_Assets_f);
#ifdef KP_HAVE_FRAME_EVENTS
	KP_FrameEventsAdd (&EXAMPLE_FrameEvents, NULL);
#endif
#ifdef KP_HAVE_ASSET_SOURCES
	EXAMPLE_AssetHandle = KP_AssetSourcesAdd (&EXAMPLE_AssetSources, NULL);
	Cmd_AddCommand ("example_detach", EXAMPLE_Detach_f);
	Cmd_AddCommand ("example_reassemble", EXAMPLE_Reassemble_f);
	Cmd_AddCommand ("example_refuse", EXAMPLE_Refuse_f);
#endif
}

static void EXAMPLE_Shutdown (void)
{
	Com_Printf ("downstream: example shutdown\n");
	Cmd_RemoveCommand ("example_hello");
	Cmd_RemoveCommand ("example_origin");
	Cmd_RemoveCommand ("example_assets");
#ifdef KP_HAVE_ASSET_SOURCES
	Cmd_RemoveCommand ("example_detach");
	Cmd_RemoveCommand ("example_reassemble");
	Cmd_RemoveCommand ("example_refuse");
#endif
}

// makes a 2 by 1 picture from pixels where the renderer offers the slot (within re.size, not NULL), and prints what
// happened
static void EXAMPLE_ImageMake (void)
{
	static const unsigned char	pixels[2 * 4] = { 255, 0, 0, 255, 0, 0, 255, 255 };

	if (re.size < (int)(offsetof (refexport_t, RegisterImageRGBA) + sizeof (re.RegisterImageRGBA)) || !re.RegisterImageRGBA)
	{
		Com_Printf ("downstream: example image not offered\n");
		return;
	}
	if (!re.RegisterImageRGBA ("example_rgba.tga", 2, 1, pixels, 0))
		Com_Printf ("downstream: example image refused\n");
	else
		Com_Printf ("downstream: example image made\n");
}

static void EXAMPLE_RendererLoaded (void)
{
	Com_Printf ("downstream: example renderer\n");
	EXAMPLE_ImageMake ();
}

static void EXAMPLE_GameFolderChanged (void)
{
	Com_Printf ("downstream: example gamefolder\n");
#ifdef KP_HAVE_ASSET_SOURCES
	EXAMPLE_ReassembleFrom (EXAMPLE_FROM_GAMEFOLDER, "gamefolder");
	EXAMPLE_SetGameFrom (EXAMPLE_SETGAME_GAMEFOLDER, "gamefolder", "kpdm_third");
#endif
}

static void EXAMPLE_AssetSourcesChanged (void)
{
	Com_Printf ("downstream: example sourceschanged\n");
#ifdef KP_HAVE_ASSET_SOURCES
	EXAMPLE_ReassembleFrom (EXAMPLE_FROM_SOURCESCHANGED, "sourceschanged");
	EXAMPLE_SetGameFrom (EXAMPLE_SETGAME_SOURCESCHANGED, "sourceschanged", "kpdm_fourth");
#endif
}

static void EXAMPLE_MapRegistering (void)
{
	Com_Printf ("downstream: example mapregistering\n");
#ifdef KP_HAVE_ASSET_SOURCES
	EXAMPLE_ReassembleFrom (EXAMPLE_FROM_MAPREGISTERING, "mapregistering");
#endif
#ifdef KP_HAVE_ENTITY_POSE_DATA
	EXAMPLE_PoseMapRegistering ();
#endif
}

const kpmodule_t	EXAMPLE_EngineModule = {
	KPMODULE_INIT,
	.Startup = EXAMPLE_Startup,
	.Shutdown = EXAMPLE_Shutdown,
	.RendererLoaded = EXAMPLE_RendererLoaded,
	.GameFolderChanged = EXAMPLE_GameFolderChanged,
	.MapRegistering = EXAMPLE_MapRegistering,
	.AssetSourcesChanged = EXAMPLE_AssetSourcesChanged,
};
