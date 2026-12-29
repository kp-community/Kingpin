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
// kpframes.h: the parser of the model sidecar X.frames (kpframes.c), shared source that the engine and the renderer both compile.
// It reads the animation declaration (state, states, blend, blendmode, layer, event, mute and use lines) and the range
// lines, and says which state holds a frame and which blend a transition uses. It does no I/O and allocates nothing:
// the caller gives it the memory it works in and the reader of the files a `use` line names, and checks the sound
// names it returns.
#ifndef KPFRAMES_H
#define KPFRAMES_H

#include <stddef.h>
#include "../ref_gl/ranim.h"

#define FRM_MAX_TEXT	65536	// the largest .frames text: the file, a used file, extras.kingpin.frames (bytes)
#define FRM_MAX_RANGES	1024	// range lines in one text
#define FRM_MAX_SOUNDS	(RANIM_MAX_EVENTS + RANIM_MAX_MUTES)

typedef struct
{
	int		first, count;
	char	clip[32];
	float	t0, t1;
} frm_range_t;

// reads the used file path into buf: its length (at most bufsize), or -1
typedef int (*frm_read_t) (void *ctx, const char *path, char *buf, int bufsize);

typedef struct
{
	const char	*text;			// NUL-terminated
	int			num_frames;		// the model's frames, 0 to RANIM_MAX_FRAMES
	const char	*frame_names;	// num_frames names of 16 bytes, or NULL (`states auto` is then refused)
	frm_read_t	read;			// NULL: a `use` line is refused
	void		*ctx;
} frm_input_t;

// a sound name the text gives, for the caller to check
typedef struct
{
	int		mute;						// 0: an event's sound, 1: a mute line's
	int		line;
	char	label[RANIM_MAX_SOUND];		// "sidecar", or the path the `use` line gave
	char	name[RANIM_MAX_SOUND];		// below sound/
} frm_sound_t;

typedef struct
{
	int			count;
	frm_sound_t	list[FRM_MAX_SOUNDS];	// in the order the lines name them, up to the end of the text or the first error
} frm_sounds_t;

typedef struct frm_work_s frm_work_t;	// the parser's memory: FRM_WorkSize () bytes from the caller

size_t		FRM_WorkSize (void);

// 1: declared; 0: declares nothing (msg ""); -1: refused (msg). A name in sounds that does not exist is the caller's refusal,
// and comes before a refusal of the parser, as the lines come in the text.
int			FRM_Parse (frm_work_t *w, const frm_input_t *in, frm_sounds_t *sounds, char *msg, int msgsize);

// after FRM_Parse returned 1: the declaration in one block of FRM_DefSize bytes from the caller (every byte written; max_samples
// and eject are left 0 and "" for the caller to set)
size_t		FRM_DefSize (const frm_work_t *w);
ranim_def_t	*FRM_DefWrite (const frm_work_t *w, void *mem);

// "LABEL line N: event: sound/NAME does not exist" (or "mute sound: ...")
void		FRM_SoundMissing (const frm_sound_t *s, char *msg, int msgsize);

// the range lines of a text (the declaration's lines are skipped): 1, else 0 and msg
int			FRM_ParseRanges (const char *text, frm_range_t *ranges, int *count, char *msg, int msgsize);

// the declared state that holds frame, or -1 (def NULL: -1)
int			FRM_StateOf (const ranim_def_t *def, int frame);
// the blend line that applies from state from to state to: the most specific one, of equals the later; none: 0.1 s linear
void		FRM_BlendFor (const ranim_def_t *def, int from, int to, float *seconds, int *curve);

#endif	// KPFRAMES_H
