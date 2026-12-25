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
// sidecar.c's parsers on a file (kploader's `props`, `frames`, `eject` and `sset` loaders), and what it asks of ref.c
#ifndef SIDECAR_H
#define SIDECAR_H

#include <stdio.h>
#include "../../client/snd_set.h"

// a name or message as a result line holds it: no spaces, a byte that is not a letter, a digit or one of _ . / - as %XX, "%" for none
void Side_PutName (FILE *out, const char *s);
void Side_Props (FILE *results, const char *name, const char *text, int kind);
void Side_Frames (FILE *results, const char *name, const char *text, int num_frames, const char *frame_names, int use, int files);
void Side_Eject (FILE *results, const char *name, const unsigned char *text, int len, int files);
void Side_Sset (FILE *results, const char *name, const unsigned char *text, int len, const char *self, int files, int strict);

// ref.c: the case folder's files
int Side_LoadFile (const char *name, void **buf);	// the length, or -1; the file is freed with Side_FreeFile
void Side_FreeFile (void *buf);
int Side_FileExists (const char *name);
int Side_SoundInfo (const char *name, ss_file_t *info);

#endif
