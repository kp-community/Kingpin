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
// gitrace.c: the game-interface trace (tests/README.md, "The server log"): every call across the game interface, in
// both directions, as lines of text handed to write
#ifndef GITRACE_H
#define GITRACE_H

typedef struct game_export_s	*(*gitrace_getapi_t) (struct game_import_s *import);

struct game_export_s	*Gitrace_Wrap (struct game_import_s *import, gitrace_getapi_t get_api, void (*write) (const char *line));

#endif
