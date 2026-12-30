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
 * swaps red and blue over the view, one that frames the whole window and multiplies the rest by a picture of the game's,
 * one whose text does not compile (the renderer removes it), and three the renderer refuses.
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

// the pixels within 4 of the area's edge darkened by kp_Params[0].x, the others multiplied by kp_Image0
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
	"\tkp_FragColor = vec4 (colour, 1.0);\n"
	"}\n";

static const char	EXAMPLE_BrokenText[] =
	"void main ()\n"
	"{\n"
	"\tkp_FragColor = example_no_such_value;\n"
	"}\n";

// whether each pass has drawn since the renderer started: its first draw prints a line
static qboolean	EXAMPLE_TintDrawn, EXAMPLE_FrameDrawn;

static int EXAMPLE_TintDrawing (void *user, const kppostframe_t *frame, kppostvalues_t *values)
{
	if (!EXAMPLE_TintDrawn)
		ri.Con_Printf (PRINT_ALL, "downstream: example r_pass view\n");
	EXAMPLE_TintDrawn = true;
	return 1;
}

static int EXAMPLE_FrameDrawing (void *user, const kppostframe_t *frame, kppostvalues_t *values)
{
	values->params[0][0] = 0.5f;
	values->images[0] = EXAMPLE_FRAME_IMAGE;
	if (!EXAMPLE_FrameDrawn)
		ri.Con_Printf (PRINT_ALL, "downstream: example r_pass screen\n");
	EXAMPLE_FrameDrawn = true;
	return 1;
}

// asks to be drawn, so that the renderer builds its program, which fails
static int EXAMPLE_BrokenDrawing (void *user, const kppostframe_t *frame, kppostvalues_t *values)
{
	return 1;
}

static const kppostpass_t	EXAMPLE_TintPass = { KPPOSTPASS_INIT, .name = "example_tint", .stage = KP_POST_VIEW,
	.fragment = EXAMPLE_TintText, .PassDrawing = EXAMPLE_TintDrawing };

static const kppostpass_t	EXAMPLE_FramePass = { KPPOSTPASS_INIT, .name = "example_frame", .stage = KP_POST_SCREEN,
	.fragment = EXAMPLE_FrameText, .PassDrawing = EXAMPLE_FrameDrawing };

static const kppostpass_t	EXAMPLE_BrokenPass = { KPPOSTPASS_INIT, .name = "example_broken", .stage = KP_POST_SCREEN,
	.fragment = EXAMPLE_BrokenText, .PassDrawing = EXAMPLE_BrokenDrawing };

// two passes the renderer must refuse: an unknown stage, and no PassDrawing
static const kppostpass_t	EXAMPLE_NoStagePass = { KPPOSTPASS_INIT, .name = "example_nostage", .stage = 99,
	.fragment = EXAMPLE_TintText, .PassDrawing = EXAMPLE_TintDrawing };

static const kppostpass_t	EXAMPLE_NoDrawingPass = { KPPOSTPASS_INIT, .name = "example_nodrawing", .stage = KP_POST_VIEW,
	.fragment = EXAMPLE_TintText };

// adds the module's three passes, then three the renderer must refuse, and says how many it refused
static void EXAMPLE_PostPassesAdd (void)
{
	int		refused;

	EXAMPLE_TintDrawn = EXAMPLE_FrameDrawn = false;
	KP_PostPassAdd (&EXAMPLE_TintPass, NULL);
	KP_PostPassAdd (&EXAMPLE_FramePass, NULL);
	KP_PostPassAdd (&EXAMPLE_BrokenPass, NULL);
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
