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
 * example_r_main.c: the renderer part of the example module. Each call prints a "downstream:" line through the
 * renderer's import table, which the tests read for the order of the calls. At start-up it adds post passes: one that
 * swaps red and blue over the view, one that darkens the window's edge and multiplies the rest by one of the game's
 * pictures, one that copies the window as it is, one whose text does not compile (the renderer removes it), one it
 * removes itself at once, and three the renderer refuses.
 */
#include "ref_gl/gl_local.h"
#include "qcommon/kpmodule.h"

#ifdef KP_HAVE_POST_PASSES
#define EXAMPLE_FRAME_IMAGE	"/pics/gen_panel.tga"	// a picture of the replay tests' content

static const char	EXAMPLE_TintText[] =
	"void main ()\n"
	"{\n"
	"\tkp_FragColor = vec4 (kp_Sample (kp_UV).bgr, 1.0);\n"
	"}\n";

// the pixels within 4 of the area's edge darkened by kp_Params[0].x, the others multiplied by kp_Image0; kp_Image1
// names no image, so it reads black and adds nothing
static const char	EXAMPLE_FrameText[] =
	"void main ()\n"
	"{\n"
	"\tvec2 pixel = kp_AreaUV * kp_Area.zw;\n"
	"\tfloat edge = min (min (pixel.x, pixel.y), min (kp_Area.z - pixel.x, kp_Area.w - pixel.y));\n"
	"\tvec3 colour = kp_Sample (kp_UV).rgb;\n"
	"\tif (edge < 4.0)\n"
	"\t\tcolour *= kp_Params[0].x;\n"
	"\telse\n"
	"\t\tcolour *= texture (kp_Image0, kp_AreaUV).rgb;\n"
	"\tkp_FragColor = vec4 (colour + texture (kp_Image1, kp_AreaUV).rgb, 1.0);\n"
	"}\n";

// the picture as it is: a second screen pass, so that the stage draws from one target into the other
static const char	EXAMPLE_CopyText[] =
	"void main ()\n"
	"{\n"
	"\tkp_FragColor = kp_Sample (kp_UV);\n"
	"}\n";

static const char	EXAMPLE_BrokenText[] =
	"void main ()\n"
	"{\n"
	"\tkp_FragColor = example_no_such_value;\n"
	"}\n";

// whether each pass was asked to draw since the renderer started: the first time prints a line
static qboolean	EXAMPLE_TintAsked, EXAMPLE_FrameAsked;

// user points at the pass's Asked flag
static int EXAMPLE_TintDrawing (void *user, const kppostframe_t *frame, kppostvalues_t *values)
{
	qboolean	*asked = user;

	if (!*asked)
		ri.Con_Printf (PRINT_ALL, "downstream: example r_pass view\n");
	*asked = true;
	return 1;
}

static int EXAMPLE_FrameDrawing (void *user, const kppostframe_t *frame, kppostvalues_t *values)
{
	qboolean	*asked = user;

	values->params[0][0] = 0.5f;
	values->images[0] = EXAMPLE_FRAME_IMAGE;
	if (!*asked)
		ri.Con_Printf (PRINT_ALL, "downstream: example r_pass screen\n");
	*asked = true;
	return 1;
}

// a pass removed as soon as it is added: it must never be asked
static int EXAMPLE_RemovedDrawing (void *user, const kppostframe_t *frame, kppostvalues_t *values)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_pass removed pass ran\n");
	return 0;
}

// always asks to be drawn: the copy pass draws, and the broken pass has its program built, which fails
static int EXAMPLE_AlwaysDrawing (void *user, const kppostframe_t *frame, kppostvalues_t *values)
{
	return 1;
}

static const kppostpass_t	EXAMPLE_TintPass = { KPPOSTPASS_INIT, .name = "example_tint", .stage = KP_POST_VIEW,
	.fragment = EXAMPLE_TintText, .PassDrawing = EXAMPLE_TintDrawing };

static const kppostpass_t	EXAMPLE_FramePass = { KPPOSTPASS_INIT, .name = "example_frame", .stage = KP_POST_SCREEN,
	.fragment = EXAMPLE_FrameText, .PassDrawing = EXAMPLE_FrameDrawing };

static const kppostpass_t	EXAMPLE_RemovedPass = { KPPOSTPASS_INIT, .name = "example_removed", .stage = KP_POST_VIEW,
	.fragment = EXAMPLE_TintText, .PassDrawing = EXAMPLE_RemovedDrawing };

static const kppostpass_t	EXAMPLE_BrokenPass = { KPPOSTPASS_INIT, .name = "example_broken", .stage = KP_POST_SCREEN,
	.fragment = EXAMPLE_BrokenText, .PassDrawing = EXAMPLE_AlwaysDrawing };

static const kppostpass_t	EXAMPLE_CopyPass = { KPPOSTPASS_INIT, .name = "example_copy", .stage = KP_POST_SCREEN,
	.fragment = EXAMPLE_CopyText, .PassDrawing = EXAMPLE_AlwaysDrawing };

// two passes the renderer must refuse: an unknown stage, and no PassDrawing
static const kppostpass_t	EXAMPLE_NoStagePass = { KPPOSTPASS_INIT, .name = "example_nostage", .stage = 99,
	.fragment = EXAMPLE_TintText, .PassDrawing = EXAMPLE_TintDrawing };

static const kppostpass_t	EXAMPLE_NoDrawingPass = { KPPOSTPASS_INIT, .name = "example_nodrawing", .stage = KP_POST_VIEW,
	.fragment = EXAMPLE_TintText };

// adds the module's passes (one removed again at once), then three the renderer must refuse, and prints how many it
// refused
static void EXAMPLE_PostPassesAdd (void)
{
	int		refused;

	EXAMPLE_TintAsked = EXAMPLE_FrameAsked = false;
	KP_PostPassAdd (&EXAMPLE_TintPass, &EXAMPLE_TintAsked);
	KP_PostPassAdd (&EXAMPLE_FramePass, &EXAMPLE_FrameAsked);
	KP_PostPassRemove (KP_PostPassAdd (&EXAMPLE_RemovedPass, NULL));
	KP_PostPassAdd (&EXAMPLE_BrokenPass, NULL);
	KP_PostPassAdd (&EXAMPLE_CopyPass, NULL);
	refused = !KP_PostPassAdd (NULL, NULL);
	refused += !KP_PostPassAdd (&EXAMPLE_NoStagePass, NULL);
	refused += !KP_PostPassAdd (&EXAMPLE_NoDrawingPass, NULL);
	ri.Con_Printf (PRINT_ALL, "downstream: example r_pass refused %d\n", refused);
}
#endif

static void EXAMPLE_RefStartup (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_startup\n");
#ifdef KP_HAVE_POST_PASSES
	EXAMPLE_PostPassesAdd ();
#endif
}

static void EXAMPLE_RefShutdown (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_shutdown\n");
}

static void EXAMPLE_RefAssetSourcesChanged (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_assetsources\n");
}

static void EXAMPLE_RefMapRegistering (void)
{
	ri.Con_Printf (PRINT_ALL, "downstream: example r_mapregistering\n");
}

const refmodule_t	EXAMPLE_RefModule = {
	REFMODULE_INIT,
	.Startup = EXAMPLE_RefStartup,
	.Shutdown = EXAMPLE_RefShutdown,
	.AssetSourcesChanged = EXAMPLE_RefAssetSourcesChanged,
	.MapRegistering = EXAMPLE_RefMapRegistering,
};
