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
 * kppost.c: post passes (kppost.h): the passes modules add, run over the view and over the whole picture.
 */
#include "gl_local.h"
#include "gl_core.h"
#include "ref_shaders.h"

_Static_assert (KP_POST_PARAMS == 8 && KP_POST_IMAGES == 4, "the pass prelude declares kp_Params[8] and kp_Image0 to 3");

// what kppost.h says a pass's text can use; the module's text follows it

// the smallest kppostpass_t the renderer can read: every member up to PassDrawing
#define POST_PASS_SIZE	((int) (offsetof (kppostpass_t, PassDrawing) + sizeof (((kppostpass_t *) 0)->PassDrawing)))

// one image slot of a pass: what its last lookup asked for and found, kept until something could change the answer
typedef struct
{
	char		name[MAX_QPATH];		// the name looked up; empty: none yet
	int			sequence;				// registration_sequence at that lookup
	image_t		*image;					// what it found, or NULL
	char		image_name[MAX_QPATH];	// image->name then: a freed or reused image no longer has it
} postimage_t;

typedef struct
{
	int			handle;
	int			stage;
	char		name[KP_POST_NAME];
	char		*fragment;				// the pass prelude and the module's text
	int			(*PassDrawing) (void *user, const kppostframe_t *frame, kppostvalues_t *values);
	void		*user;
	glprog_t	program;				// built at the pass's first run
	qboolean	built;
	qboolean	removed;				// goes when the stage running now has run
	qboolean	running;				// draws in the stage running now
	int			u_area, u_window, u_params;
	kppostvalues_t	values;
	postimage_t	slots[KP_POST_IMAGES];
	image_t		*images[KP_POST_IMAGES];	// what values.images found this frame
} postpass_t;

// Pointers, so that an entry stays where it is when the list grows: the program cache keeps a pointer to its glprog_t.
static postpass_t	**post_passes;		// in the order added
static int			post_count, post_max;
static int			post_next_handle = 1;
static qboolean		post_stage_running;
static gltarget_t	post_targets[2];	// window-sized, shared by both stages: the picture goes from one to the other
static int			post_refused_width, post_refused_height;	// the target size GL refused: not asked for again

/*
==============================================================================

ADDING AND REMOVING

==============================================================================
*/

// The checks that do not need the pass's name; true, with one line, when one fails.
static qboolean PostPass_RefusedUnnamed (const kppostpass_t *pass)
{
	if (!pass)
	{
		R_Printf (PRINT_ALL, "post pass refused: none given\n");
		return true;
	}
	if (pass->size < POST_PASS_SIZE)
	{
		R_Printf (PRINT_ALL, "post pass refused: its size %d is below %d (KPPOSTPASS_INIT sets it)\n", pass->size,
			POST_PASS_SIZE);
		return true;
	}
	if (!pass->name || !pass->name[0])
	{
		R_Printf (PRINT_ALL, "post pass refused: it has no name\n");
		return true;
	}
	if (strnlen (pass->name, KP_POST_NAME) == KP_POST_NAME)
	{
		R_Printf (PRINT_ALL, "post pass refused: its name is longer than %d characters\n", KP_POST_NAME - 1);
		return true;
	}
	return false;
}

// Every check of KP_PostPassAdd but memory; true, with one line naming the pass, when one fails.
static qboolean PostPass_Refused (const kppostpass_t *pass)
{
	const char	*problem = NULL;

	if (PostPass_RefusedUnnamed (pass))
		return true;
	if (pass->stage != KP_POST_VIEW && pass->stage != KP_POST_SCREEN)
		problem = "its stage is neither KP_POST_VIEW nor KP_POST_SCREEN";
	else if (!pass->fragment || !pass->fragment[0])
		problem = "it has no fragment text";
	else if (!pass->PassDrawing)
		problem = "it has no PassDrawing";
	if (problem)
		R_Printf (PRINT_ALL, "post pass %s refused: %s\n", pass->name, problem);
	return problem != NULL;
}

static void PostPass_Free (postpass_t *entry)
{
	if (!entry)
		return;
	GLP_Free (&entry->program);
	free (entry->fragment);
	free (entry);
}

// A new entry for a checked pass, with its text joined; NULL without the memory.
static postpass_t *PostPass_New (const kppostpass_t *pass, void *user)
{
	size_t		prelude = sizeof (glsl_post_pass_prelude) - 1, text = strlen (pass->fragment);
	postpass_t	*entry = calloc (1, sizeof (*entry));

	if (!entry)
		return NULL;
	entry->fragment = malloc (prelude + text + 1);
	if (!entry->fragment)
	{
		free (entry);
		return NULL;
	}
	memcpy (entry->fragment, glsl_post_pass_prelude, prelude);
	memcpy (entry->fragment + prelude, pass->fragment, text + 1);
	Com_sprintf (entry->name, sizeof (entry->name), "%s", pass->name);
	entry->stage = pass->stage;
	entry->PassDrawing = pass->PassDrawing;
	entry->user = user;
	return entry;
}

// Room for one more entry in the list; false without the memory.
static qboolean PostPasses_Grow (void)
{
	postpass_t	**grown;
	int			max = post_max ? post_max * 2 : 8;

	if (post_count < post_max)
		return true;
	grown = realloc (post_passes, max * sizeof (*grown));
	if (!grown)
		return false;
	post_passes = grown;
	post_max = max;
	return true;
}

int KP_PostPassAdd (const kppostpass_t *pass, void *user)
{
	postpass_t	*entry;

	if (PostPass_Refused (pass))
		return 0;
	entry = PostPass_New (pass, user);
	if (!entry || !PostPasses_Grow ())
	{
		PostPass_Free (entry);
		R_Printf (PRINT_ALL, "post pass %s refused: no memory for it\n", pass->name);
		return 0;
	}
	entry->handle = post_next_handle++;
	post_passes[post_count++] = entry;
	return entry->handle;
}

// Frees the entries marked removed; the others keep their order.
static void PostPasses_Sweep (void)
{
	int		i, kept = 0;

	for (i = 0; i < post_count; i++)
	{
		if (post_passes[i]->removed)
			PostPass_Free (post_passes[i]);
		else
			post_passes[kept++] = post_passes[i];
	}
	post_count = kept;
}

// Inside a stage the entry is only marked: it goes when the stage has run.
void KP_PostPassRemove (int handle)
{
	int		i;

	for (i = 0; i < post_count; i++)
	{
		if (post_passes[i]->handle != handle || post_passes[i]->removed)
			continue;
		post_passes[i]->removed = true;
		if (!post_stage_running)
			PostPasses_Sweep ();
		return;
	}
}

void KP_PostPassesClear (void)
{
	int		i;

	for (i = 0; i < post_count; i++)
		PostPass_Free (post_passes[i]);
	free (post_passes);
	post_passes = NULL;
	post_count = post_max = 0;
	GLT_Free (&post_targets[0]);
	GLT_Free (&post_targets[1]);
	post_refused_width = post_refused_height = 0;
}

/*
==============================================================================

A STAGE

==============================================================================
*/

static qboolean PostPasses_HaveStage (int stage)
{
	int		i;

	for (i = 0; i < post_count; i++)
		if (post_passes[i]->stage == stage)
			return true;
	return false;
}

// frame with its area cut to the window; false when nothing of it is left
static qboolean PostPasses_CutArea (const kppostframe_t *frame, kppostframe_t *area)
{
	int		right = frame->x + frame->width, top = frame->y + frame->height;

	*area = *frame;
	area->x = frame->x < 0 ? 0 : frame->x;
	area->y = frame->y < 0 ? 0 : frame->y;
	if (right > frame->window_width)
		right = frame->window_width;
	if (top > frame->window_height)
		top = frame->window_height;
	area->width = right - area->x;
	area->height = top - area->y;
	return area->width > 0 && area->height > 0;
}

// The image a slot's name gives. It is looked up again only when the name, the registration or the image found has
// changed, so a name that finds nothing does not search the game folders every frame. A found image is touched, so
// that a registration keeps it.
static image_t *PostImage_Find (postimage_t *slot, const char *name)
{
	char	lookup[MAX_QPATH];		// Draw_FindPic lower-cases its argument, and the module's text is const

	if (!name || !name[0] || strnlen (name, MAX_QPATH) == MAX_QPATH)
		return NULL;
	if (strcmp (slot->name, name) || slot->sequence != registration_sequence
		|| (slot->image && strcmp (slot->image->name, slot->image_name)))
	{
		Com_sprintf (slot->name, sizeof (slot->name), "%s", name);
		Com_sprintf (lookup, sizeof (lookup), "%s", name);
		slot->sequence = registration_sequence;
		slot->image = Draw_FindPic (lookup);
		if (slot->image)
			Com_sprintf (slot->image_name, sizeof (slot->image_name), "%s", slot->image->name);
	}
	if (slot->image)
		slot->image->registration_sequence = registration_sequence;
	return slot->image;
}

// Asks each pass of the stage whether it draws this frame, and finds the images it names before the next call can
// change them. A pass added meanwhile first runs in the next frame. Returns how many draw.
static int PostPasses_Ask (const kppostframe_t *area)
{
	int			count = post_count, drawing = 0, i, slot;
	postpass_t	*pass;

	for (i = 0; i < count; i++)
	{
		pass = post_passes[i];
		pass->running = false;
		if (pass->stage != area->stage || pass->removed)
			continue;
		memset (&pass->values, 0, sizeof (pass->values));
		if (pass->PassDrawing (pass->user, area, &pass->values) != 1)
			continue;
		for (slot = 0; slot < KP_POST_IMAGES; slot++)
			pass->images[slot] = PostImage_Find (&pass->slots[slot], pass->values.images[slot]);
		pass->running = true;
		drawing++;
	}
	return drawing;
}

// Builds the pass's program at its first run and points its samplers at their units; false when it does not build.
static qboolean PostPass_Build (postpass_t *pass)
{
	glprog_t	*program = &pass->program;
	char		sampler[16];
	int			i;

	if (pass->built)
		return true;
	if (!GLP_Build330 (program, pass->name, glsl_post_pass_vert, pass->fragment, NULL))
		return false;
	pass->built = true;
	pass->u_area = GLP_Uniform (program, "kp_Area");
	pass->u_window = GLP_Uniform (program, "kp_PostWindow");
	pass->u_params = GLP_Uniform (program, "kp_Params");
	GLP_Set1i (program, GLP_Uniform (program, "kp_Picture"), 0);
	for (i = 0; i < KP_POST_IMAGES; i++)
	{
		Com_sprintf (sampler, sizeof (sampler), "kp_Image%d", i);
		GLP_Set1i (program, GLP_Uniform (program, sampler), 1 + i);
	}
	return true;
}

// Builds the drawing passes' programs; a pass whose program does not build is removed. Returns how many still draw.
static int PostPasses_Build (void)
{
	int			drawing = 0, i;
	postpass_t	*pass;

	for (i = 0; i < post_count; i++)
	{
		pass = post_passes[i];
		if (!pass->running)
			continue;
		if (PostPass_Build (pass))
		{
			drawing++;
			continue;
		}
		R_Printf (PRINT_ALL, "post pass %s: its program did not build; removed\n", pass->name);
		pass->running = false;
		pass->removed = true;
	}
	return drawing;
}

// The two targets at the window's size, made at the first need and again when the size changes; false without them.
static qboolean PostTargets_Ready (int width, int height)
{
	gltarget_t	*a = &post_targets[0], *b = &post_targets[1];

	if (a->fbo && a->width == width && a->height == height)
		return true;
	if (width == post_refused_width && height == post_refused_height)
		return false;
	GLT_Free (a);
	GLT_Free (b);
	if (GLT_Make (a, width, height, GLC_RGBA8, GL_LINEAR) && GLT_Make (b, width, height, GLC_RGBA8, GL_LINEAR))
		return true;
	GLT_Free (a);
	post_refused_width = width;
	post_refused_height = height;
	R_Printf (PRINT_ALL, "post passes: GL made no %d x %d render target; they are not drawn\n", width, height);
	return false;
}

// One pass over the area, reading picture; the framebuffer it draws into is bound.
static void PostPass_Draw (postpass_t *pass, const gltarget_t *picture, const kppostframe_t *area)
{
	glprog_t	*program = &pass->program;
	float		rect[4] = { (float) area->x, (float) area->y, (float) area->width, (float) area->height };
	float		window[4] = { (float) area->window_width, (float) area->window_height, 0, 0 };
	int			i;

	GL_BindUnit (0, (int) picture->texture);
	for (i = 0; i < KP_POST_IMAGES; i++)
		GL_BindUnit (1 + i, pass->images[i] ? pass->images[i]->texnum : 0);
	GLP_Use (program);
	GLP_Set4fv (program, pass->u_area, rect);
	GLP_Set4fv (program, pass->u_window, window);
	GLP_Set4fvN (program, pass->u_params, KP_POST_PARAMS, pass->values.params[0]);
	GLT_DrawFullScreen ();
}

// Copies the window's area into one target and draws each pass from one target into the other, the last into the
// window; then puts back the program, the viewport and the texture units as the rest of the frame expects them.
static void PostPasses_Draw (const kppostframe_t *area, int drawing)
{
	gltarget_t	*from = &post_targets[0], *to = &post_targets[1], *swap;
	float		viewport[4];
	int			i, drawn = 0;

	memcpy (viewport, GLF_Frame ()->viewport, sizeof (viewport));
	GLT_Copy (0, from->fbo, area->x, area->y, area->width, area->height);
	GLT_PlainState ();
	GLF_SetViewport (area->x, area->y, area->width, area->height);
	for (i = 0; i < post_count && drawn < drawing; i++)
	{
		if (!post_passes[i]->running)
			continue;
		drawn++;
		GLT_Bind (GLC_FRAMEBUFFER, drawn == drawing ? 0 : to->fbo);
		PostPass_Draw (post_passes[i], from, area);
		swap = from;
		from = to;
		to = swap;
	}
	GLP_Use (NULL);
	GLF_SetViewport ((int) viewport[0], (int) viewport[1], (int) viewport[2], (int) viewport[3]);
	for (i = 1; i <= KP_POST_IMAGES; i++)
		GL_BindUnit (i, 0);
	GL_SelectUnit0 ();
}

// The passes of the stage that draw this frame, over the area.
static void PostPasses_Stage (const kppostframe_t *area)
{
	int		drawing = PostPasses_Ask (area);

	if (!drawing)
		return;
	drawing = PostPasses_Build ();
	if (!drawing)
		return;
	if (PostTargets_Ready (area->window_width, area->window_height))
		PostPasses_Draw (area, drawing);
	else
		GLP_Use (NULL);		// a build sets its samplers through its program
}

void KP_PostPassesRun (const kppostframe_t *frame)
{
	kppostframe_t	area;

	if (!PostPasses_HaveStage (frame->stage))
		return;
	if (gl_state.stereo_enabled || Q_stricmp (gl_drawbuffer->string, "GL_BACK"))
		return;
	if (!PostPasses_CutArea (frame, &area))
		return;
	post_stage_running = true;
	PostPasses_Stage (&area);
	post_stage_running = false;
	PostPasses_Sweep ();
}
