# Kingpin: the engine and renderer of Kingpin: Life of Crime

Community Kingpin: the engine (`kingpin.exe`; `kingpin` on Linux) and OpenGL renderer (`ref_gl.dll`; `ref_gl.so` on
Linux; in `ref_gl/`) of *Kingpin: Life of Crime* (Xatrix, 1999): the Quake II engine as Kingpin 1.21 shipped it, with
modern work on top, for Windows and Linux. Under the GNU General Public License, version 2 or later (`LICENSE`,
`gnu.txt`).

- **Plays the original game:** the game's own files, its game DLL, savegames, demos and servers (network
  protocol 32, as in 1.21).
- **Windows** (x64) **and Linux** (x86-64), all through SDL3. Version 2.0 has no 32-bit engine or renderer. On
  Windows the game's own game DLL (`gamex86.dll`, a 32-bit library) runs in `kpgamehost.exe`, a small 32-bit program
  that comes with the engine; a 64-bit game library (`gamex86_64.dll`, `gamex86_64.so`) is loaded directly and is the
  only kind on Linux. Neither is in this repository.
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
README and credits in `ref_gl/` and is a target of the same build; the engine uses its two interface headers
(`ref_ex.h`, `ranim.h`). Kingpin's game DLL (`gamex86.dll`) comes with the game.

## What you need to run it

- Your own copy of *Kingpin: Life of Crime* (the game data, `main/gamex86.dll`, patched to 1.21). No game data is in
  this repository.
- A renderer: `ref_gl.dll` from a release of this project, or built from `ref_gl/` (see its README). The 2.0 engine
  needs the 64-bit `ref_gl.dll` of the same release; the original 32-bit `ref_gl.dll` 1.21 works only with the
  original 32-bit `kingpin.exe`.

Copy the built `kingpin.exe`, `ref_gl.dll` and `SDL3.dll` into the game folder, next to the original `kingpin.exe` (or
install them there, see [Build](#build)); keep a backup of the original. Do not use the community `wsock32.dll` patch
with this engine: it patches the original executable and does not apply to this one (the features it adds are built in).

## Build

Prerequisites (Windows):

- Visual Studio 2022 Build Tools with the C++ x64 and x86 compilers (MSVC 14.x; `tools\vc14env.cmd` expects
  14.44.35207 by default). The engine and renderer are built with the x64 compiler, `kpgamehost.exe` with the x64-hosted
  x86 compiler (`bin\Hostx64\x86`), so build on 64-bit Windows. The CMake and Ninja that come with the Build Tools do
  the build.
- Windows SDK 10.0.26100.
- SDL3 3.2.12 or later: the development archive for Visual C (`SDL3-devel-<version>-VC.zip`, from the SDL project's
  releases), unpacked into `deps\` (one `SDL3-*` folder there), or named with `-DSDL3_ROOT=<folder>`.

In a Command Prompt, from the repository root:

```
tools\vc14env.cmd x64
cmake --preset win64
cmake --build --preset win64
```

`tools\vc14env.cmd x64` puts the x64 compiler, the SDK and the Build Tools' CMake and Ninja on that prompt's path. In
PowerShell, run the three in one `cmd /c "tools\vc14env.cmd x64 && cmake --preset ... && cmake --build --preset ..."`.

The build tree is `build\win64`. `kingpin.exe` and the renderer `ref_gl.dll` (`ref_gl/`, a target of the same
build) are at its top, side by side as in the game folder, each with its symbols (`.pdb`) and map file, and `SDL3.dll`.
`--target kingpin` or `--target ref_gl` builds one of them. Options go to the configure step:
`cmake --preset win64 -DNAME=VALUE`. To start over, delete `build\win64`. A header change rebuilds the
objects that include it.

The original game's library, `gamex86.dll`, is 32-bit, and a 64-bit program cannot load it: the engine starts
`kpgamehost.exe` beside it and the game runs there. That program is built with the x86 compiler, on its own:

```
tools\vc14env.cmd
cmake --preset win32-gamehost
cmake --build --preset win32-gamehost
```

Its build tree is `build\win32-gamehost`, with `kpgamehost.exe` at its top. Without it the engine still loads a 64-bit
game library, `main\gamex86_64.dll` (or `<mod>\gamex86_64.dll` for a mod), which is not part of this repository.
The preset `win32-release` builds the 32-bit engine and renderer for the tests only (see `tests/README.md`); nothing
of it is installed or released.

The exe's version resource and start-up log carry the release and the commit it was built from (`2.0.0-alpha.1+<commit>`,
with a trailing `+` for uncommitted changes). `-DKP_BUILDID_OVERRIDE=<text>` writes `<text>` instead, for that configure
only, to compare two builds file for file.

`cmake --install build\win64 --prefix <game folder>` copies what a player needs into a Kingpin folder:
`kingpin.exe`, `ref_gl.dll`, `SDL3.dll` with its licence, and `main\retail.cfg`, and
`cmake --install build\win32-gamehost --prefix <game folder>` adds `kpgamehost.exe`. Keep a backup of the original
`kingpin.exe` and `ref_gl.dll` first.

For another installation, set these before running `tools\vc14env.cmd`:

| Variable | Meaning | Default |
|---|---|---|
| `VCT` | MSVC tools folder | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207` |
| `WSDK` | Windows Kits root | `C:\Program Files (x86)\Windows Kits\10` |
| `WV` | SDK version | `10.0.26100.0` |

If the build stops:

- **`cmake` is not recognized, or CMake finds no C compiler:** the prompt is not set up. Run `tools\vc14env.cmd` in it first.
- **`vc14env: no compiler under ...`:** the MSVC folder is somewhere else. Install MSVC 14.44 (x64 and x86), or set `VCT`.
- **`cmake` or `ninja` is missing:** add "C++ CMake tools for Windows" to the Build Tools.
- **`windows.h` or a library is not found:** install Windows SDK 10.0.26100, or set `WSDK` and `WV`.
- **It behaves oddly after a compiler update:** delete `build\win64` and build again.

### Linux

Prerequisites: GCC or Clang, CMake 3.28 or later, Ninja, git, SDL3 3.2.12 or later and the OpenGL headers, for x86-64. On
Debian and Ubuntu (a release that has SDL3):

```
apt install gcc cmake ninja-build git libsdl3-dev libgl-dev
```

From the repository root:

```
cmake --preset linux-gcc
cmake --build --preset linux-gcc
cmake --install build/linux-gcc --prefix <game folder>
```

`linux-clang` builds with Clang (package `clang`), `linux-asan` with Clang, AddressSanitizer and UBSan. The build tree
`build/<preset>` has `kingpin`, `ref_gl.so` and the SDL3 library both load (`libSDL3.so.0`, a copy of the system's) at its
top. The three belong side by side in the game folder; the install step copies them there, with `main/retail.cfg`.

Start `./kingpin` from the game folder, a copy of the Windows game's data (names are matched without regard to case).
The game library is `main/gamex86_64.so`, or `<mod>/gamex86_64.so` for a mod: it is not part of this repository and is
never loaded from the home folder. Configs, saves, downloads, screenshots, logs and crash reports are written to
`~/.kingpin`.

## Release

The Windows release zip, `kingpin-<version>-windows-x64.zip`, is laid out to be extracted into the Kingpin folder:
`kingpin.exe` and `kingpin.pdb`, `ref_gl.dll` and `ref_gl.pdb` built from `ref_gl/` at the same commit, `SDL3.dll`
with `SDL3-LICENSE.txt`, `kpgamehost.exe` and `kpgamehost.pdb` (the 32-bit program that runs the original game's
`gamex86.dll`), `main\retail.cfg`, this README, `LICENSE`, `CREDITS.md`, the renderer's credits (`ref_gl-CREDITS.md`, a
copy of `ref_gl/CREDITS.md`) and `SOURCE.txt`, which names the place of the complete corresponding source. The programs
are built from a clean working tree at the release's commit. There is no 32-bit `kingpin.exe` or `ref_gl.dll` in
version 2.0.

The Linux package, `kingpin-<version>-linux-x86_64.tar.gz`, has the same layout: `kingpin` and `ref_gl.so`, each with
its symbols (`.debug`), `libSDL3.so.0` with `SDL3-LICENSE.txt`, and the same documents. Its SDL3 is built from SDL's
release and loads the window and sound systems only when they are used, so a dedicated server needs no X11 or sound
libraries. `tools/linux/package.sh` builds it from the last commit into `dist/`, in a container (it needs Docker), and
the same commit gives the same file. It runs on distributions with glibc 2.31 or later, which is most of them since
2020.

## Layout

Quake II's own folders: `client/` (client, menus, sound), `server/`, `qcommon/` (shared engine code), `win32/` (Windows
platform code), `unix/` (Linux platform code), `sdl/` (window, input and sound through SDL3), `game/` (only the files
the engine shares with the game DLL: `q_shared.c/.h`, `game.h`, `m_flash.c`; the two headers are id's with Kingpin's
interface added, so the original `gamex86.dll` works unchanged).
`ship/main/` holds files that go into the game's `main` folder. `ref_gl/` is the renderer (its sources,
`CMakeLists.txt`; its documentation is on the kp-docs site).

## Licence

GNU General Public License, version 2 or later (`LICENSE`; `gnu.txt` is the same text as id Software shipped it).
Quake II source (C) 1997-2001 id Software, Inc.; Kingpin changes and later work by the Community Kingpin contributors.
Third-party files keep their own licences, see `CREDITS.md`.

Not affiliated with or endorsed by Interplay, Xatrix or id Software. Kingpin: Life of Crime is their trademark. You need
your own copy of the game to run it.
