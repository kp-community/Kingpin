# Credits

kp-engine is free software under the GNU General Public License, version 2 or later (see `LICENSE`).
Copyright (C) 2026 The kp-engine contributors.

## Based on

- **Quake II 3.19** by id Software. kp-engine starts from id Software's Quake II 3.19 engine source (the first commit of
  this repository), released under the GNU General Public License, version 2 or (at your option) any later version.
  Copyright (C) 1997-2001 Id Software, Inc.
- **Kingpin: Life of Crime 1.21** by Xatrix Entertainment. The second commit carries the engine behaviour of Kingpin
  1.21, so that the original game's files, game DLL, servers and renderer interface work with it.

## Thanks

- **The Kingpin community patch** and its author, for the conventions and defaults this engine follows (the `hires/`
  folder, the larger network buffers, the fast-download protocol of the community servers).
- **FREDZ** (Kingpin community), for the shape of `PM_AirMove` and its vehicle and jetpack movement in `qcommon/pmove.c`.
- **kp-refgl**, the renderer (`ref_gl/`, with its own credits and licence notes in `ref_gl/CREDITS.md`).

## Third-party code

These files are included unchanged and keep their own licences, which are compatible with the GPL:

| File | Project | Licence |
|---|---|---|
| `client/stb_vorbis.c` | stb_vorbis 1.25, an Ogg Vorbis decoder, by Sean Barrett and contributors | MIT or public domain (your choice) |

The full licence text is at the end of the file.

## Trademarks

Kingpin: Life of Crime is a trademark of its owners (Interplay Entertainment and Xatrix Entertainment). Quake is a
trademark of id Software. This project is not affiliated with or endorsed by Interplay, Xatrix or id Software. You need
your own copy of the game to use it.
