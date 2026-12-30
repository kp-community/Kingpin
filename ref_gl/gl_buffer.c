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
 * gl_buffer.c: static and streamed buffer objects of the shared GL layer (gl_core.h).
 *
 * A stream buffer is a ring. Allocations hand out CPU memory (a shadow block) one after another, and GLB_StreamCommit
 * sends what was allocated since the last commit. No draw issued since the ring last wrapped reads that range, so the
 * commit maps it unsynchronized, which tells the driver not to wait for draws still using the buffer. If the map
 * fails, the bytes go through glBufferSubData instead. Nothing is mapped at allocation time: several allocations
 * before one commit would need several maps of one buffer, which GL forbids.
 * When the ring is full its store is orphaned (glBufferData with NULL): draws already issued keep the old store, and
 * the ring starts again at 0.
 */
#include "gl_local.h"
#include "gl_core.h"

glbstats_t glb_stats;

typedef struct {
	unsigned id;
	byte    *shadow;
	int      size;
	int      stream;
} bufreg_t;

static bufreg_t *reg;
static int       reg_count, reg_max;

static void Reg_Add (const glbuf_t *b, int stream)
{
	if (reg_count == reg_max)
	{
		reg_max = reg_max ? reg_max * 2 : 64;
		reg = (bufreg_t *) R_Realloc (reg, reg_max * sizeof (bufreg_t), "Reg_Add");
	}
	reg[reg_count].id = b->id;
	reg[reg_count].shadow = b->shadow;
	reg[reg_count].size = b->size;
	reg[reg_count].stream = stream;
	reg_count++;
	glb_stats.buffers++;
	if (stream)
		glb_stats.stream_bytes += b->size;
	else
		glb_stats.static_bytes += b->size;
}

static void Reg_Remove (unsigned id)
{
	int i;

	for (i = 0; i < reg_count; i++)
	{
		if (reg[i].id != id)
			continue;
		glb_stats.buffers--;
		if (reg[i].stream)
			glb_stats.stream_bytes -= reg[i].size;
		else
			glb_stats.static_bytes -= reg[i].size;
		free (reg[i].shadow);
		reg[i] = reg[--reg_count];
		return;
	}
}

// a buffer of size bytes from data, with the usage hint usage, registered as one that is not a stream
static void Buf_Create (glbuf_t *b, GLenum target, const void *data, int size, GLenum usage)
{
	memset (b, 0, sizeof (*b));
	b->target = target;
	b->usage = usage;
	b->size = size;
	qglGenBuffers (1, &b->id);
	GLV_BindBuffer (target, b->id);
	qglBufferData (target, size, data, usage);
	Reg_Add (b, 0);
}

void GLB_CreateStatic (glbuf_t *b, GLenum target, const void *data, int size)
{
	Buf_Create (b, target, data, size, GLC_STATIC_DRAW);
}

void GLB_CreateDynamic (glbuf_t *b, GLenum target, const void *data, int size)
{
	Buf_Create (b, target, data, size, GLC_DYNAMIC_DRAW);
}

void GLB_Update (glbuf_t *b, int offset, int bytes, const void *data)
{
	GLV_BindBuffer (b->target, b->id);
	qglBufferSubData (b->target, offset, bytes, data);
}

qboolean GLB_TryCreateStream (glbuf_t *b, GLenum target, int size)
{
	memset (b, 0, sizeof (*b));
	b->shadow = (byte *) malloc (size);
	if (!b->shadow)
		return false;
	b->target = target;
	b->usage = GLC_STREAM_DRAW;
	b->size = size;
	qglGenBuffers (1, &b->id);
	GLV_BindBuffer (target, b->id);
	qglBufferData (target, size, NULL, GLC_STREAM_DRAW);
	Reg_Add (b, 1);
	return true;
}

void GLB_CreateStream (glbuf_t *b, GLenum target, int size)
{
	if (!GLB_TryCreateStream (b, target, size))
		ri.Sys_Error (ERR_FATAL, "GLB_CreateStream: out of memory (%u bytes)", (unsigned)size);
}

void GLB_StreamCommit (glbuf_t *b)
{
	int   bytes = b->head - b->committed;
	void *p;

	if (!b->id || bytes <= 0)
		return;
	GLV_BindBuffer (b->target, b->id);
	p = qglMapBufferRange (b->target, b->committed, bytes, GLC_MAP_WRITE_BIT | GLC_MAP_INVALIDATE_RANGE_BIT | GLC_MAP_UNSYNCHRONIZED_BIT);
	if (p)
	{
		memcpy (p, b->shadow + b->committed, bytes);
		if (!qglUnmapBuffer (b->target))
			p = NULL;		// the store was lost while mapped: send the bytes again
	}
	if (!p)
		qglBufferSubData (b->target, b->committed, bytes, b->shadow + b->committed);
	glb_stats.streamed_bytes += bytes;
	b->committed = b->head;
}

void *GLB_StreamAlloc (glbuf_t *b, int bytes, int align, int *offset)
{
	int start;

	if (!b->id || bytes > b->size || bytes < 0)
		return NULL;
	if (align < 1)
		align = 1;
	start = (b->head + align - 1) / align * align;
	if (start + bytes > b->size)
	{
		// wrap: send what is pending, then orphan so draws already queued keep the old store
		GLB_StreamCommit (b);
		GLV_BindBuffer (b->target, b->id);
		qglBufferData (b->target, b->size, NULL, GLC_STREAM_DRAW);
		glb_stats.orphans++;
		b->head = b->committed = 0;
		start = 0;
	}
	b->head = start + bytes;	// alignment padding before start is part of the next upload (uninitialised, never read)
	*offset = start;
	return b->shadow + start;
}

void GLB_Free (glbuf_t *b)
{
	if (!b->id)
		return;
	qglDeleteBuffers (1, &b->id);
	if (b->target == GLC_ARRAY_BUFFER || b->target == GLC_ELEMENT_ARRAY_BUFFER)
		GLV_Invalidate ();		// a vertex array may still name it, and GL may give the name to the next buffer made
	Reg_Remove (b->id);
	memset (b, 0, sizeof (*b));
}

void GLB_FreeAll (void)
{
	int i;

	GLV_BindBuffer (GLC_ARRAY_BUFFER, 0);
	GLV_BindBuffer (GLC_ELEMENT_ARRAY_BUFFER, 0);
	for (i = 0; i < reg_count; i++)
	{
		qglDeleteBuffers (1, &reg[i].id);
		free (reg[i].shadow);
	}
	reg_count = 0;
	free (reg);
	reg = NULL;
	reg_max = 0;
	memset (&glb_stats, 0, sizeof (glb_stats));
}

void GLB_ResetFrameStats (void)
{
	glb_stats.streamed_bytes = 0;
	glb_stats.orphans = 0;
}
