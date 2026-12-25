# Credits

Community Kingpin is free software under the GNU General Public License, version 2 or later (see `LICENSE`).
Copyright (C) 2026 The Community Kingpin contributors.

The Community Kingpin contributors are the people whose work is in this repository and its history. The code first
released in the kp-engine and kp-refgl repositories is part of this work.

## Based on

- **Quake II 3.19** by id Software. The engine starts from id Software's Quake II 3.19 engine source (the first commit
  of this repository), released under the GNU General Public License, version 2 or (at your option) any later version.
  Copyright (C) 1997-2001 Id Software, Inc.
- **Kingpin: Life of Crime 1.21** by Xatrix Entertainment. The second commit carries the engine behaviour of Kingpin
  1.21, so that the original game's files, game DLL, servers and renderer interface work with it.
- **kpded2** by MonkeyHarris (MH), the Kingpin dedicated server based on **R1Q2** by R1CH. Community Kingpin 1.22 brings
  its server extensions into `server/` (the download list, game-feature extensions, snap rounding, idle mode, server
  browser information, lag compensation (`sv_antilag`), the variable server frame rate (`sv_fps`) and client update
  rates), with the client behaviour that goes with them. Most of kpded2's source carries id Software's GPL notice
  (version 2 or, at your option, any later version).
  https://github.com/MonkeyHarris/kpded2

## Thanks

- **The Kingpin community patch** by MonkeyHarris, for the conventions and defaults this engine follows (the `hires/`
  folder, the larger network buffers, the fast-download protocol of the community servers) and for the behaviour of
  many of its fixes and features (demos, view, console, effects, downloads and more).
- **FREDZ** (Kingpin community), for the shape of `PM_AirMove` and its vehicle and jetpack movement in `qcommon/pmove.c`.
- **MonkeyHarris**, for kpded2, the server whose extensions 1.22 follows.
- **R1CH**, for R1Q2, the Quake II server that kpded2 grew from.
- **Neil Toronto**, for Unlagged, whose lag compensation (a history of the players' positions, rewound for a shot)
  kpded2 adapted for Kingpin and this engine follows.
- **lordrius** (https://www.moddb.com/members/lordrius), for the artwork of the icon (`win32/kingpin.ico`), used with permission.
- The renderer (`ref_gl/`) has its own credits and licence notes in `ref_gl/CREDITS.md`.

## Third-party code

These files are included unchanged and keep their own licences, which are compatible with the GPL:

| File | Project | Licence |
|---|---|---|
| `client/stb_vorbis.c` | stb_vorbis 1.25, an Ogg Vorbis decoder, by Sean Barrett and contributors | MIT or public domain (your choice) |
| `tests/unit/acutest.h` | Acutest (commit 31751b4, 2024-01-24), a unit test header, by Martin Mitáš and Garrett D'Amore; used by the tests only, not shipped (it carries its own licence text) | MIT |
| `thirdparty/wamr/` | WAMR 2.4.6, the WebAssembly Micro Runtime, by the Bytecode Alliance and its contributors: the runtime the movement modules run in, compiled into the engine (only the files the build uses, unchanged; `thirdparty/wamr/README.md`). Its licence text is `thirdparty/wamr/LICENSE`, and ships beside the engine as `WAMR-LICENSE.txt` | Apache-2.0 with LLVM exception |

The full licence text of the first two is at the end of the file.

`tests/movecode/kmath.c`, the sine, cosine and arc tangent of the test movement module (used by the tests only, not
shipped), is derived from fdlibm: "Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved. Developed at
SunSoft, a Sun Microsystems, Inc. business. Permission to use, copy, modify, and distribute this software is freely
granted, provided that this notice is preserved." The notice is kept in the file.

The source code of this project is licensed under the GNU General Public License, version 2 or later. The engine program
includes WAMR, so it is distributed under version 3 of that licence (`COPYING.GPL3`): Apache-2.0 is compatible with
version 3. The renderer does not include WAMR and is distributed under version 2 or later (`LICENSE`).

## Trademarks

Kingpin: Life of Crime is a trademark of its owners (Interplay Entertainment and Xatrix Entertainment). Quake is a
trademark of id Software. This project is not affiliated with or endorsed by Interplay, Xatrix or id Software. You need
your own copy of the game to use it.
