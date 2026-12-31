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

// one image of a pass: what its last lookup asked for and found, kept until something could change the answer
typedef struct
{
	char		name[MAX_QPATH];		// the name looked up; empty: none yet
	int			registration;			// registration_sequence at that lookup
	int			names_changed;			// image_names_changed at that lookup
	image_t		*image;					// what it found, or NULL
	char		image_name[MAX_QPATH];	// image->name at that lookup; it differs once the image is freed or its slot reused
} postimage_t;

typedef struct
{
	int			handle;
	int			stage;
	char		name[KP_POST_NAME];
	char		*fragment;				// the pass prelude and the module's text
	int			(*PassDrawing) (void *user, const kppostframe_t *frame, kppostvalues_t *values);
	void		*user;
	glprog_t	program;				// built at the pass's first run: id 0 until then
	qboolean	removed;				// taken off; freed when the running stage ends
	qboolean	drawing;				// PassDrawing returned nonzero in the running stage
	int			u_area, u_picture_size, u_params;
	float		params[KP_POST_PARAMS][4];	// this frame's kp_Params
	postimage_t	image_slots[KP_POST_IMAGES];
	image_t		*images[KP_POST_IMAGES];	// this frame's kp_Image0 to kp_Image3
} postpass_t;

// A list of pointers, so that an entry stays where it is when the list grows: while a pass's program is bound, the
// program layer keeps a pointer to the entry's glprog_t.
static postpass_t	**post_passes;		// in the order added
static int			post_count, post_max;
static int			post_next_handle = 1;
static qboolean		post_stage_running;
static gltarget_t	post_targets[2];	// window-sized, shared by both stages: the picture goes from one to the other
static int			post_refused_width, post_refused_height;	// the target size GL refused: not asked for again
static int			post_black;			// one opaque black texel, made at the first need (PostImage_Black)

/*
==============================================================================

ADDING AND REMOVING

==============================================================================
*/

// The reason the pass is refused, or NULL. *named is false when its name cannot be printed.
static const char *PostPass_Problem (const kppostpass_t *pass, qboolean *named)
{
	*named = false;
	if (!pass)
		return "none given";
	if (pass->size < (int) REFEX_END (kppostpass_t, PassDrawing))
		return "its size is below what KPPOSTPASS_INIT sets";
	if (!pass->name || !pass->name[0])
		return "it has no name";
	if (!memchr (pass->name, 0, KP_POST_NAME))
		return "its name is longer than KP_POST_NAME - 1 characters";
	*named = true;
	if (pass->stage != KP_POST_VIEW && pass->stage != KP_POST_SCREEN)
		return "its stage is neither KP_POST_VIEW nor KP_POST_SCREEN";
	if (!pass->fragment || !pass->fragment[0])
		return "it has no fragment text";
	if (!pass->PassDrawing)
		return "it has no PassDrawing";
	return NULL;
}

static void PostPass_Free (postpass_t *entry)
{
	GLP_Free (&entry->program);
	free (entry->fragment);
	free (entry);
}

// A new entry for a checked pass, its text joined to the prelude; NULL when there is no memory.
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

// Room for one more entry in the list; false when there is no memory.
static qboolean PostPasses_Grow (void)
{
	postpass_t	**grown;
	int			max;

	if (post_count < post_max)
		return true;
	max = post_max ? post_max * 2 : 8;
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
	qboolean	named;
	const char	*problem = PostPass_Problem (pass, &named);

	if (problem)
	{
		if (named)
			R_Printf (PRINT_ALL, "post pass %s refused: %s\n", pass->name, problem);
		else
			R_Printf (PRINT_ALL, "post pass refused: %s\n", problem);
		return 0;
	}
	entry = PostPasses_Grow () ? PostPass_New (pass, user) : NULL;
	if (!entry)
	{
		R_Printf (PRINT_ALL, "post pass %s refused: no memory for it\n", pass->name);
		return 0;
	}
	entry->handle = post_next_handle++;
	post_passes[post_count++] = entry;
	return entry->handle;
}

// Frees the textures the stages made: the targets and the black texel.
static void PostPasses_FreeTextures (void)
{
	GLT_Free (&post_targets[0]);
	GLT_Free (&post_targets[1]);
	if (post_black)
		GL_DeleteTexture (post_black);
	post_black = 0;
}

// Frees the entries marked removed; the others keep their order. The stages' textures go with the last pass.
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
	if (!post_count)
		PostPasses_FreeTextures ();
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
	post_stage_running = false;		// an engine error raised during a stage jumps out of it with the flag still set
	PostPasses_FreeTextures ();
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

// The area: frame with its rectangle cut to the window; false when nothing of it is left.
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

// Whether the slot must look its name up again: the name changed, the image it found was freed, or it found nothing
// and a registration or a new image since may give one.
static qboolean PostImage_Stale (const postimage_t *slot, const char *name)
{
	if (strcmp (slot->name, name))
		return true;
	if (slot->image)
		return strcmp (slot->image->name, slot->image_name) != 0;
	return slot->registration != registration_sequence || slot->names_changed != image_names_changed;
}

// The image a slot's name gives, from the slot when nothing that could change the answer has happened since its last
// lookup: a name that finds nothing does not search the game folders every frame. A found image is touched, so that a
// registration keeps it. A picture kept in the shared atlas cannot be read and counts as not found.
static image_t *PostImage_Find (postimage_t *slot, const char *name, const char *pass)
{
	char	lookup[MAX_QPATH];		// Draw_FindPic lower-cases its argument, and the module's text is const

	if (!name || !name[0] || !memchr (name, 0, MAX_QPATH))
		return NULL;
	if (PostImage_Stale (slot, name))
	{
		Com_sprintf (slot->name, sizeof (slot->name), "%s", name);
		Com_sprintf (lookup, sizeof (lookup), "%s", name);
		slot->registration = registration_sequence;
		slot->names_changed = image_names_changed;
		slot->image = Draw_FindPic (lookup);
		if (slot->image && slot->image->scrap)
		{
			R_Printf (PRINT_ALL, "post pass %s: %s is a small 8-bit picture kept in the shared atlas; a pass cannot read it\n",
				pass, name);
			slot->image = NULL;
		}
		if (slot->image)
			Com_sprintf (slot->image_name, sizeof (slot->image_name), "%s", slot->image->name);
	}
	if (slot->image)
		slot->image->registration_sequence = registration_sequence;
	return slot->image;
}

// Asks each pass of the stage whether it draws this frame, and keeps its values and the images it names as the call
// returns. A pass added meanwhile first runs at the next stage of its kind. Returns how many draw.
static int PostPasses_Ask (const kppostframe_t *area)
{
	int				count = post_count, drawing = 0, i, k;
	postpass_t		*pass;
	kppostvalues_t	values;

	for (i = 0; i < count; i++)
	{
		pass = post_passes[i];
		pass->drawing = false;
		if (pass->stage != area->stage || pass->removed)
			continue;
		memset (&values, 0, sizeof (values));
		if (!pass->PassDrawing (pass->user, area, &values))
			continue;
		memcpy (pass->params, values.params, sizeof (pass->params));
		for (k = 0; k < KP_POST_IMAGES; k++)
			pass->images[k] = PostImage_Find (&pass->image_slots[k], values.images[k], pass->name);
		pass->drawing = true;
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

	if (program->id)
		return true;
	if (!GLP_Build330 (program, pass->name, glsl_post_pass_vert, pass->fragment, NULL))
		return false;
	pass->u_area = GLP_Uniform (program, "kp_Area");
	pass->u_picture_size = GLP_Uniform (program, "kp_PictureSize");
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
		if (!pass->drawing)
			continue;
		if (PostPass_Build (pass))
		{
			drawing++;
			continue;
		}
		R_Printf (PRINT_ALL, "post pass %s: its program did not build; removed\n", pass->name);
		pass->drawing = false;
		pass->removed = true;
	}
	return drawing;
}

// The targets at the window's size: one when a single pass draws, both when more do. Each is made when first needed
// and again when the size changes. False when GL makes none.
static qboolean PostTargets_Ready (int width, int height, int drawing)
{
	int		needed = drawing > 1 ? 2 : 1, i;

	if (post_targets[0].fbo && (post_targets[0].width != width || post_targets[0].height != height))
	{
		GLT_Free (&post_targets[0]);
		GLT_Free (&post_targets[1]);
	}
	for (i = 0; i < needed; i++)
	{
		if (post_targets[i].fbo)
			continue;
		if (width == post_refused_width && height == post_refused_height)
			return false;
		if (GLT_Make (&post_targets[i], width, height, GLC_RGBA8, GL_LINEAR))
			continue;
		GLT_Free (&post_targets[0]);
		post_refused_width = width;
		post_refused_height = height;
		R_Printf (PRINT_ALL, "post passes: GL made no %d x %d render target; they are not drawn\n", width, height);
		return false;
	}
	return true;
}

// The texture an image slot without an image reads: one opaque black texel, made at the first need. Texture 0 would
// read whatever was last loaded into it, such as a cinematic's frame.
static int PostImage_Black (void)
{
	static const byte	black[4] = { 0, 0, 0, 255 };

	if (post_black)
		return post_black;
	post_black = GL_NewTexture ();
	GL_BindUnit (1, post_black);
	qglTexImage2D (GL_TEXTURE_2D, 0, GLC_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	return post_black;
}

// Draws one pass over the area, reading picture. The caller has bound the framebuffer it draws into.
static void PostPass_Draw (postpass_t *pass, const gltarget_t *picture, const kppostframe_t *area)
{
	glprog_t	*program = &pass->program;
	float		rect[4] = { (float) area->x, (float) area->y, (float) area->width, (float) area->height };
	float		size[2] = { (float) area->window_width, (float) area->window_height };
	int			black = PostImage_Black (), i;

	GL_BindUnit (0, (int) picture->texture);
	for (i = 0; i < KP_POST_IMAGES; i++)
		GL_BindUnit (1 + i, pass->images[i] ? pass->images[i]->texnum : black);
	GLP_Use (program);
	GLP_Set4fv (program, pass->u_area, rect);
	GLP_Set2fv (program, pass->u_picture_size, size);
	GLP_Set4fvN (program, pass->u_params, KP_POST_PARAMS, pass->params[0]);
	GLT_DrawFullScreen ();
}

// Copies the area of the bound framebuffer (the window, or one the view is drawn into) into one target and draws each
// pass from one target into the other, the last back into that framebuffer; then puts back the program, the viewport
// and the texture units as the rest of the frame expects them.
static void PostPasses_Draw (const kppostframe_t *area, int drawing)
{
	gltarget_t	*from = &post_targets[0], *to = &post_targets[1], *swap;
	unsigned	drawn_into = GLT_DrawBound ();
	float		viewport[4];
	int			i, drawn = 0;

	memcpy (viewport, GLF_Frame ()->viewport, sizeof (viewport));
	GLT_PlainState ();
	GLT_Copy (drawn_into, from->fbo, area->x, area->y, area->width, area->height);
	GLF_SetViewport (area->x, area->y, area->width, area->height);
	for (i = 0; i < post_count && drawn < drawing; i++)
	{
		if (!post_passes[i]->drawing)
			continue;
		drawn++;
		GLT_Bind (GLC_FRAMEBUFFER, drawn == drawing ? drawn_into : to->fbo);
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
static void PostPasses_RunStage (const kppostframe_t *area)
{
	int		drawing = PostPasses_Ask (area);

	if (!drawing)
		return;
	drawing = PostPasses_Build ();
	if (!drawing)
		return;
	if (PostTargets_Ready (area->window_width, area->window_height, drawing))
		PostPasses_Draw (area, drawing);
	else
		GLP_Use (NULL);		// a program built this frame is still bound from setting its samplers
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
	if (area.stage == KP_POST_SCREEN)
		area.time = (float) Sys_Seconds ();		// the wall clock, read only when a screen pass exists
	post_stage_running = true;
	PostPasses_RunStage (&area);
	post_stage_running = false;
	PostPasses_Sweep ();
}
