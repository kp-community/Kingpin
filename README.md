# Kingpin: the engine and renderer of Kingpin: Life of Crime

The Windows engine (`kingpin.exe`, kp-engine) and OpenGL renderer (`ref_gl.dll`, kp-refgl, in `ref_gl/`) of
*Kingpin: Life of Crime* (Xatrix, 1999): the Quake II engine as Kingpin 1.21 shipped it, with modern work on top. Under
the GNU General Public License, version 2 or later (`LICENSE`, `gnu.txt`).

- **Plays the original game:** the game's own files, its game DLL, savegames, demos and servers (protocol 32, the
  version stays 1.21 for servers and server browsers).
- **Windows only** (32-bit x86). The non-Windows platform code of Quake II is not carried.
- Modern work, all optional, with the defaults of the community patch: glTF / MD3 model replacements and an animation
  layer, map overlays, OGG music and sound sets, view-weapon casings, fast downloads, a server browser, structured
  logging, crash reports. `exec retail.cfg` (in `ship/main/`) sets the original 1999 look and feel back. Players' and modders'
  documentation: https://kp-community.github.io/kp-docs

## History

- **First commit** (tag `quake2-3.19`): id Software's Quake II 3.19 source as released under the GPL on December 21,
  2001, unchanged.
- **Second commit** (tag `kingpin-1.21`): the engine behaviour of Kingpin 1.21 on id's file layout, rebuilt for
  compatibility with the original game's files, servers and the original renderer interface. Comparing it with the
  first commit shows what Kingpin changed, file by file. `ref_gl/` is still id's renderer here.
- **The renderer's history** (tags `refgl-v1.1.1` to `refgl-v1.2.0`): kp-refgl, this project's renderer, built on id's
  `ref_gl` and developed first in its own repository, replayed into `ref_gl/`.
- **The engine's modern work** (tag `v1.22.0-rc.1` and later), and everything after.

The software renderer, the game DLL and the non-Windows ports of Quake II are not here. The renderer has its own
README, manual and build in `ref_gl/`; the engine uses its two interface headers (`ref_ex.h`, `ranim.h`). Kingpin's
game DLL (`gamex86.dll`) comes with the game.

## What you need to run it

- Your own copy of *Kingpin: Life of Crime* (the game data, `main/gamex86.dll`, patched to 1.21). No game data is in
  this repository.
- A renderer: `ref_gl.dll` from a release of this project, or built from `ref_gl/` (see its README). The original
  `ref_gl.dll` 1.21 also works, without the modern features.

Copy the built `kingpin.exe` (and `ref_gl.dll`) into the game folder, next to the original `kingpin.exe`; keep a backup
of the original. Do not use the community `wsock32.dll` patch with this engine: it patches the original executable and
does not apply to this one (the features it adds are built in).

## Build

Prerequisites (Windows):

- Visual Studio 2022 Build Tools with the C++ x86 compiler (MSVC 14.x; the scripts expect 14.44.35207 by default). The
  scripts use the x64-hosted x86 compiler (`bin\Hostx64\x86`), so build on 64-bit Windows. The CMake and Ninja that
  come with the Build Tools do the build; nothing else is needed.
- Windows SDK 10.0.26100.

Run `build.cmd`; the result is `build\kingpin.exe` and its symbols, `build\kingpin.pdb`. `build.cmd clean` deletes the
`build` folder. The exe's version resource and start-up log carry the release and the commit it was built from
(`1.22.0-rc.2+<commit>`, with a trailing `+` for uncommitted changes). `build.cmd` runs CMake (`CMakeLists.txt`, preset
`win32-release`, Ninja) through `tools\vc14env.cmd`, which puts the x86 compiler, the SDK, CMake and Ninja on the path;
the build tree is `build\cmake-win32`, and `kingpin.exe` is copied to `build\`. Options go to CMake: `build.cmd -DNAME=VALUE`.
A header change rebuilds the objects that include it. The engine is compiled with `/arch:SSE2`.

The renderer (`ref_gl/`) builds as part of the same CMake build: `ref_gl\build.cmd` builds its target and copies the
result to `ref_gl\build\ref_gl\ref_gl.dll`; `cmake --build --preset win32-release` builds both.

For another installation, set these before running `build.cmd`:

| Variable | Meaning | Default |
|---|---|---|
| `VCT` | MSVC tools folder | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207` |
| `WSDK` | Windows Kits root | `C:\Program Files (x86)\Windows Kits\10` |
| `WV` | SDK version | `10.0.26100.0` |

## Release

A release zip is laid out to be extracted into the Kingpin folder: `kingpin.exe` and `kingpin.pdb`, `ref_gl.dll` and
`ref_gl.pdb` built from `ref_gl/` at the same commit, `main\retail.cfg`, this README, `LICENSE`, `CREDITS.md`, the
renderer's credits and `SOURCE.txt`, which names the place of the complete corresponding source. Both programs are built
from a clean working tree at the release's commit.

## Layout

Quake II's own folders: `client/` (client, menus, sound), `server/`, `qcommon/` (shared engine code), `win32/` (Windows
platform code), `game/` (only the files the engine shares with the game DLL: `q_shared.c/.h`, `game.h`, `m_flash.c`;
the two headers are id's with Kingpin's interface added, so the original `gamex86.dll` works unchanged).
`ship/main/` holds files that go into the game's `main` folder. `ref_gl/` is the renderer (its sources,
`CMakeLists.txt`, `build.cmd`; its documentation is on the kp-docs site).

## Licence

GNU General Public License, version 2 or later (`LICENSE`; `gnu.txt` is the same text as id Software shipped it).
Quake II source (C) 1997-2001 id Software, Inc.; Kingpin changes and later work by the kp-engine and kp-refgl contributors.
Third-party files keep their own licences, see `CREDITS.md`.

Not affiliated with or endorsed by Interplay, Xatrix or id Software. Kingpin: Life of Crime is their trademark. You need
your own copy of the game to run it.
