# Kingpin: the engine and renderer of Kingpin: Life of Crime

Community Kingpin: the engine (`kingpin_kpc.exe`, `kingpin_kpc64.exe` for x64, `kingpin_kpc64` on Linux) and OpenGL
renderer (`ref_kpc.dll`, `ref_kpc64.dll`, `ref_kpc64.so`; in `ref_gl/`) of *Kingpin: Life of Crime* (Xatrix, 1999): the Quake II engine as Kingpin 1.21 shipped it, with
modern work on top, for Windows and Linux. Under the GNU General Public License, version 2 or later (`LICENSE`,
`gnu.txt`).

- **Plays the original game:** the game's own files, its game DLL, savegames, demos and servers (network
  protocol 32, as in 1.21).
- **Windows** (x86 and x64) **and Linux** (x86-64), all through SDL3. The game's own game DLL (`gamex86.dll`) runs on
  Windows x86 only. Windows x64 and Linux run a 64-bit game library (`gamex86_64.dll`, `gamex86_64.so`), which is not
  in this repository.
- Modern work, all optional, with the defaults of the community patch: glTF / MD3 model replacements and an animation
  layer, map overlays, OGG music and sound sets, view-weapon casings, fast downloads, a server browser, structured
  logging, crash reports. `exec retail.cfg` (in `ship/main/`) sets the original 1999 look and feel back. Players' and modders'
  documentation: https://kp-community.github.io/kp-docs

Report a security problem privately, as [SECURITY.md](SECURITY.md) says; other bugs go to the issues.

Building your own project on this engine: [DOWNSTREAM.md](DOWNSTREAM.md) says what is frozen, what is promised and
how to add your own code.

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
- The renderer and SDL3 built with it: `ref_kpc.dll` and `SDL3_kpc.dll` (`ref_kpc64.dll` and `SDL3_kpc64.dll` for
  x64), from a release of this project or built here.

Copy the built engine, renderer and SDL3 into the game folder (or install them there, see [Build](#build)). Their names
differ from the original game's `kingpin.exe` and `ref_gl.dll`, and the x86 and x64 builds differ from each other, so
all of them sit side by side and the player starts the one they want; nothing of the original is replaced. They share
the game's settings (`main\config.cfg`). The community `wsock32.dll` patch can stay in the folder for the original
executable: this engine never loads it (the features it adds are built in).

## Build

Prerequisites (Windows):

- Visual Studio 2022 Build Tools with the C++ x86 compiler (MSVC 14.x; `tools\vc14env.cmd` expects
  14.44.35207 by default). The build uses the x64-hosted x86 compiler (`bin\Hostx64\x86`), so build on 64-bit Windows.
  The CMake and Ninja that come with the Build Tools do the build.
- Windows SDK 10.0.26100.
- SDL3 3.2.12 or later: the development archive for Visual C (`SDL3-devel-<version>-VC.zip`, from the SDL project's
  releases), unpacked into `deps\` (one `SDL3-*` folder there), or named with `-DSDL3_ROOT=<folder>`.

Movement modules run in WAMR, the WebAssembly runtime: its source is in the repository (`thirdparty/wamr/`) and the
build compiles it into the engine, so nothing needs to be installed for it, on Windows or on Linux.

In a Command Prompt, from the repository root:

```
tools\vc14env.cmd
cmake --preset win32-release
cmake --build --preset win32-release
```

`tools\vc14env.cmd` puts the x86 compiler, the SDK and the Build Tools' CMake and Ninja on that prompt's path. In
PowerShell, run the three in one `cmd /c "tools\vc14env.cmd && cmake --preset ... && cmake --build --preset ..."`.

The build tree is `build\win32-release`. `kingpin_kpc.exe` and the renderer `ref_kpc.dll` (`ref_gl/`, a target of the
same build) are at its top, side by side as in the game folder, each with its symbols (`.pdb`) and map file, and
`SDL3_kpc.dll` (SDL's `SDL3.dll`, renamed; the engine and the renderer load it by that name).
`--target kingpin` or `--target ref_gl` builds one of them. Options go to the configure step:
`cmake --preset win32-release -DNAME=VALUE`. To start over, delete `build\win32-release`. A header change rebuilds the
objects that include it. Both are compiled with `/arch:SSE2`.

The exe's version resource and start-up log carry the release and the commit it was built from (`1.23.1+<commit>`,
with a trailing `+` for uncommitted changes). `-DKP_BUILDID_OVERRIDE=<text>` writes `<text>` instead, for that configure
only, to compare two builds file for file.

`cmake --install build\win32-release --prefix <game folder>` copies what a player needs into a Kingpin folder:
`kingpin_kpc.exe`, `ref_kpc.dll`, `SDL3_kpc.dll` with its licence, `COPYING.GPL3` (the GPL, version 3, under which the
engine is distributed), `WAMR-LICENSE.txt` (the licence of the WebAssembly runtime in the engine) and `main\retail.cfg`.
It replaces none of the
original game's files.

For Windows x64, run `tools\vc14env.cmd x64` instead and use the preset `win64` (build tree `build\win64`, with
`kingpin_kpc64.exe`, `ref_kpc64.dll` and `SDL3_kpc64.dll`). That engine loads a 64-bit game library, `main\gamex86_64.dll` (or `<mod>\gamex86_64.dll` for a mod), which is not part of
this repository; the original game's `gamex86.dll` needs the x86 build.

For another installation, set these before running `tools\vc14env.cmd`:

| Variable | Meaning | Default |
|---|---|---|
| `VCT` | MSVC tools folder | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207` |
| `WSDK` | Windows Kits root | `C:\Program Files (x86)\Windows Kits\10` |
| `WV` | SDK version | `10.0.26100.0` |

If the build stops:

- **`cmake` is not recognized, or CMake finds no C compiler:** the prompt is not set up. Run `tools\vc14env.cmd` in it first.
- **`vc14env: no compiler under ...`:** the MSVC folder is somewhere else. Install MSVC 14.44 x86, or set `VCT`.
- **`cmake` or `ninja` is missing:** add "C++ CMake tools for Windows" to the Build Tools.
- **`windows.h` or a library is not found:** install Windows SDK 10.0.26100, or set `WSDK` and `WV`.
- **It behaves oddly after a compiler update:** delete `build\win32-release` and build again.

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
`build/<preset>` has `kingpin_kpc64`, `ref_kpc64.so` and the SDL3 library both load (`libSDL3.so.0`, a copy of the system's) at its
top. The three belong side by side in the game folder; the install step copies them there, with `main/retail.cfg`.

Start `./kingpin_kpc64` from the game folder, a copy of the Windows game's data (names are matched without regard to case).
The game library is `main/gamex86_64.so`, or `<mod>/gamex86_64.so` for a mod: it is not part of this repository and is
never loaded from the home folder. Configs, saves, downloads, screenshots, logs and crash reports are written to
`~/.kingpin`.

### Downstream builds

Another project can build its own code into both programs without editing this repository's files. The configure
option `KP_DOWNSTREAM_DIRS` names its folders, in order (relative to this repository's root, or absolute):

```
cmake --preset win32-release "-DKP_DOWNSTREAM_DIRS=../mymod;../mymod-extra"
```

Each folder holds a `kp-downstream.cmake` that calls `kp_downstream_module()` once: the module's name, its source files
for the engine (`ENGINE`) and for the renderer (`RENDERER`), and for each program the name of a constant of the calls
it provides (`ENGINE_CALLS`, a `kpmodule_t`; `RENDERER_CALLS`, a `refmodule_t`; both in `qcommon/kpmodule.h`, which
says when each call is made, and set up with `KPMODULE_INIT` / `REFMODULE_INIT`). `INCLUDE_DIRS`, `DEFINITIONS` and
`LIBRARIES` apply to the module's own files in both programs, and `ENGINE_...` / `RENDERER_...` versions of each to one
program only. `DEFAULTS` names a configuration file of the module's starting values, which the engine runs after
`default.cfg` and before the player's `config.cfg`.

The build generates the list of those constants in the order of the folders and calls each module through it. The engine
part gets `Startup` (before the configuration files run), `RendererLoaded` (after each load of the renderer, the first
included), `GameFolderChanged`, `MapRegistering` (in each map's registration, before what was not registered again is
freed) and `Shutdown` (on quit, in reverse order). The renderer part gets `Startup` and `Shutdown` with the renderer,
`AssetSourcesChanged` (its view of a game-folder change, before the engine part's call) and `MapRegistering`. With the
option empty, which is the default, nothing is added and no call is made.

One folder may also call `kp_downstream_identity()` with the build's `NAME` (required), an `ICON` (`.ico`, Windows), a
`WINDOW_TITLE` (the name if not given), a `VERSION_SUFFIX` of up to 24 characters and a `FILE_TAG`. The first four show
on the start-up line, the window, the programs' version resources, and after the release on the console and in the
menus, so players can tell whose build they run. The file tag (up to 8 lower-case letters and digits) replaces this
project's `kpc` in the file names (`kingpin_<tag>`, `ref_<tag>`, `SDL3_<tag>`), so both builds can share a game folder.
The `version` cvar and the `ver` userinfo key stay this project's.

The rules are KP-RFC 0001 (`rfc/kp-rfc-0001-downstream-interface.txt`, a draft). `tests/downstream/` holds an example
downstream and its tests (`tests/downstream/README.md`). The build input, the build file's name and the two build
functions and the calls in `qcommon/kpmodule.h` (`kpmodule_t`, `refmodule_t`, `KPMODULE_INIT`, `REFMODULE_INIT`) are
source-stable: a change comes with an entry in the change section of `DOWNSTREAM.md`. A module's files and icon lie
inside its folder; its include folders may lie anywhere.

### The KPNP library

The configure option `KP_KPNP_DIR` names a checkout of libkpnp, the library of the Kingpin Network Protocol
(KP-RFC 0003), and builds it into the engine and the test host. libkpnp is published at
https://github.com/kp-community/kp-network-protocol; the engine is pinned to the release tag that `KPNP_REF` in
`.github/workflows/build.yml` names, which CI checks out; `.github/workflows/release.yml` builds the installer's two
engines with the same tag (it reads the tag from `build.yml`), and `tools/linux/package.sh` builds the Linux package's
engine with the same tag. The option is empty by default, and the engine is then built without it: the player of a
single-player game and a listen server's own player then play over protocol 32. With the library they play over KPNP
through an in-memory loopback, whatever `sv_kpnp` and `maxclients` say; `cl_kpnp 0` keeps them on protocol 32. The
library takes the engine's code generation flags, and builds with the compiler's default warnings.
The engine is built and tested with that release (`KPNP_API_VERSION` 1, `KPNP_API_REVISION` 3), and refuses to
compile against a library before 0.4.1, the first to send an entity that comes back into a client's view whole when
its class has a fresh field, as kp.entity's old origin is. At start-up it checks that the library has the same
interface version and the same revision or a later one, and leaves KPNP off with a console line when it has not.

## Release

The Windows installer, `community-kingpin.msi`, holds both Windows builds and installs them into the player's Kingpin
folder beside the original game, with optional desktop and Start menu shortcuts; uninstalling removes only its own
files. Its name carries no version, so `releases/latest/download/community-kingpin.msi` always fetches the latest
release's. A version tag (`v*`) builds it in CI (`.github/workflows/release.yml`) and attaches it to that tag's draft
release. To build it locally, after building both presets (WiX 5: `dotnet tool install --global wix --version 5.0.2`
and `wix extension add -g WixToolset.UI.wixext/5.0.2`):

```
powershell -File installer\build-msi.ps1 -Version <major.minor.patch>
```

It writes `dist\community-kingpin.msi` from `build\win32-release` and `build\win64` (`installer\community-kingpin.wxs`).
The installer finds the Kingpin folder with its own custom actions (`installer\kpc_setup.c`, built by the x86 preset as
`kpc_setup.dll`); its pictures, `installer\banner.bmp` and `installer\dialog.bmp`, are drawn by
`installer\make-branding.ps1`.

The Windows release zips, `kingpin-<version>-windows-x86.zip` and `kingpin-<version>-windows-x64.zip`, are laid out to
be extracted into the Kingpin folder: the engine and its `.pdb`, the renderer and its `.pdb` built from `ref_gl/` at the
same commit, the SDL3 DLL with `SDL3-LICENSE.txt`, `COPYING.GPL3`, `WAMR-LICENSE.txt`, `main\retail.cfg`, this README,
`LICENSE`, `CREDITS.md`, the renderer's credits (`ref_gl-CREDITS.md`, a copy of `ref_gl/CREDITS.md`) and `SOURCE.txt`,
which names the place of the complete corresponding source. Both programs are built from a clean working tree at the
release's commit.

The Linux package, `kingpin-<version>-linux-x86_64.tar.gz`, has the same layout: `kingpin_kpc64` and `ref_kpc64.so`, each with
its symbols (`.debug`), `libSDL3.so.0` with `SDL3-LICENSE.txt`, `COPYING.GPL3`, `WAMR-LICENSE.txt`, and the same documents. Its SDL3 is built from SDL's
release and loads the window and sound systems only when they are used, so a dedicated server needs no X11 or sound
libraries. `tools/linux/package.sh` builds it from the last commit into `dist/`, in a container (it needs Docker), with
libkpnp at the tag `KPNP_REF` names, and the same commit gives the same file. It runs on distributions with glibc 2.31
or later, which is most of them since 2020.

## Layout

Quake II's own folders: `client/` (client, menus, sound), `server/`, `qcommon/` (shared engine code; `qfiles.h` is the
one header of the file formats), `win32/` (Windows platform code), `unix/` (Linux platform code), `sdl/` (window, input
and sound through SDL3), `game/` (only the files the engine shares with the game DLL: `q_shared.c/.h`, `game.h`,
`m_flash.c`; the two headers are id's with Kingpin's interface added, so the original `gamex86.dll` works unchanged).
`ship/main/` holds files that go into the game's `main` folder. `ref_gl/` is the renderer (its sources,
`CMakeLists.txt`; its documentation is on the kp-docs site). The renderer also compiles `game/q_shared.c`,
`qcommon/kpframes.c` (the parser of a model's `.frames` file, which the engine compiles too) and the platform file
`win32/q_shwin.c` or `unix/q_shunix.c` (beside its own `q_shwin.c` or `q_shunix.c`: the hunk, the clock in seconds and
the loader thread), and includes `game/q_shared.h` and `qcommon/qfiles.h`. `thirdparty/wamr/` is WAMR, the WebAssembly
runtime the movement modules run in: the files of its release that the build uses, unchanged (its README says which
release and how to update it).

## Licence

The source code is under the GNU General Public License, version 2 or later (`LICENSE`; `gnu.txt` is the same text as id
Software shipped it). Quake II source (C) 1997-2001 id Software, Inc.; Kingpin changes and later work by the Community
Kingpin contributors. Third-party files keep their own licences, see `CREDITS.md`.

The engine program includes WAMR (`thirdparty/wamr/`, Apache-2.0 with the LLVM exception), so it is distributed under
the GPL, version 3 (`COPYING.GPL3`). The renderer is distributed under version 2 or later.

Not affiliated with or endorsed by Interplay, Xatrix or id Software. Kingpin: Life of Crime is their trademark. You need
your own copy of the game to run it.
