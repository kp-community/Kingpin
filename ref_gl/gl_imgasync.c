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
gl_imgasync.c: r_async, loading images on a thread (as the community patch does).

Except while a map registers, a .tga that GL_FindImage is asked for (a skin, a model's materials, a sprite frame, an effect,
sky or environment texture; not a picture) is not decoded in the game frame. The call returns the image at once, with the
missing-texture picture in it and the size the file reports (image_t.pending), and the loader thread decodes the file (a PNG,
JPEG or TGA, the hires/ overlay among them). R_BeginFrame uploads what the thread has finished; until then the image draws
as the missing-texture picture. Everything else (the pictures of the menus and the HUD, the images the map registers while it
loads, an image whose .tga is missing or is not one LoadTGA reads) loads when it is asked for, as ever.

What the loader thread may touch: the job it works on, malloc, and its own stack. The main thread reads the files (the
engine's file system is not thread safe, and the renderer has no other way to it: ri.FS_LoadFile) and hands their bytes over
in the job; the thread decodes them (gl_image.c, GL_ImageJobRun) and its console lines go into the job for the main thread
to print. The OpenGL calls, the cvars, image_t and the upload are the main thread's. The images are freed or the renderer is
shut down only after GL_ImageAsyncFlush.

The queue is a ring of 16 slots with three counters: ga_head (the main thread queued up to here), ga_loaded (the thread has
gone through the slots before this one) and ga_done (the main thread has taken them back). The thread runs only while there
is work: GL_ImageAsyncSubmit starts it, and it ends when the queue is empty. One runs at a time: a new one starts only after
the last one has been joined, and GL_ImageAsyncFlush joins the last. A request that finds the queue full loads the
image as before.
*/
#include <stdatomic.h>
#include "gl_local.h"
#include "gl_imgasync.h"

#define	GA_SLOTS	16
#define	GA_MASK		(GA_SLOTS - 1)

cvar_t	*r_async;

static gl_imgjob_t	ga_jobs[GA_SLOTS];
static _Atomic int	ga_head;		// written by the main thread
static _Atomic int	ga_loaded;		// written by the loader thread
static int			ga_done;		// the main thread's
static _Atomic int	ga_running;		// 1: the loader thread runs, or is being started
static void			*ga_thread;
static qboolean		ga_registering = true;	// the renderer starts or a map registers: images load as before

// GL_InitImages and R_BeginRegistration (true), the end of R_Init and of R_EndRegistration (false)
void GL_ImageAsyncRegistering (qboolean on)
{
	ga_registering = on;
}

// is an image to be loaded on the thread? Not while a map registers: the frames that follow draw its images
qboolean GL_ImageAsyncWanted (void)
{
	return r_async && r_async->value && !ga_registering;
}

// loads the queued jobs in order until there are none left
static void GA_Work (void)
{
	int		i;

	while ((i = atomic_load (&ga_loaded)) != atomic_load (&ga_head))
	{
		GL_ImageJobRun (&ga_jobs[i & GA_MASK]);
		atomic_store (&ga_loaded, i + 1);
	}
}

static void GA_Thread (void)
{
	int		idle;

	for (;;)
	{
		GA_Work ();
		atomic_store (&ga_running, 0);
		if (atomic_load (&ga_loaded) == atomic_load (&ga_head))
			return;
		idle = 0;
		if (!atomic_compare_exchange_strong (&ga_running, &idle, 1))
			return;			// a job came in and GL_ImageAsyncSubmit started a new thread for it
	}
}

// a free slot to fill in for a request, NULL when the queue is full (after taking back what the thread has finished)
gl_imgjob_t *GL_ImageAsyncSlot (void)
{
	gl_imgjob_t	*job;

	if (atomic_load (&ga_head) - ga_done >= GA_SLOTS)
		GL_ImageAsyncUpdate ();
	if (atomic_load (&ga_head) - ga_done >= GA_SLOTS)
		return NULL;
	job = &ga_jobs[atomic_load (&ga_head) & GA_MASK];
	GL_ImageJobFree (job);			// the files of a request that stopped before it was queued
	memset (job, 0, sizeof(*job));
	return job;
}

// the slot GL_ImageAsyncSlot gave is filled in: the thread may have it
void GL_ImageAsyncSubmit (void)
{
	int		idle = 0;

	atomic_store (&ga_head, atomic_load (&ga_head) + 1);
	if (atomic_compare_exchange_strong (&ga_running, &idle, 1))
	{
		if (ga_thread)
			GL_ThreadJoin (ga_thread);		// it has stopped looking for work and is returning
		ga_thread = GL_ThreadStart (GA_Thread);
		if (!ga_thread)
		{
			GA_Work ();			// no thread to be had: the job is loaded here
			atomic_store (&ga_running, 0);
		}
	}
}

// uploads the images the thread has finished (R_BeginFrame)
void GL_ImageAsyncUpdate (void)
{
	while (ga_done != atomic_load (&ga_loaded))
		GL_ImageJobDone (&ga_jobs[ga_done++ & GA_MASK]);
}

/*
Takes back every queued job: waits for the thread, then uploads what it loaded (upload) or drops it. Before images are freed
(GL_FreeUnusedImages: the images stay, loaded) and when the renderer shuts down (nothing is uploaded).
*/
void GL_ImageAsyncFlush (qboolean upload)
{
	if (ga_thread)
	{
		GL_ThreadJoin (ga_thread);		// the last thread started: it returns once the queue is empty
		ga_thread = NULL;
	}
	while (ga_done != atomic_load (&ga_head))
	{
		if (upload)
			GL_ImageJobDone (&ga_jobs[ga_done++ & GA_MASK]);
		else
			GL_ImageJobDiscard (&ga_jobs[ga_done++ & GA_MASK]);
	}
	if (!upload)
		GL_ImageJobFree (&ga_jobs[ga_done & GA_MASK]);	// the files of a request that stopped before it was queued
}
