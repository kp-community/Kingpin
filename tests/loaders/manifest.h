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
// the lines of the loader tests' manifest (run.py cases), as the loader programs read them
#ifndef KP_MANIFEST_H
#define KP_MANIFEST_H

// the value of the word "key=value" of a manifest line, in a static buffer the next call reuses; NULL when the line has
// no such word
const char *Manifest_Field (const char *line, const char *key);

#endif
