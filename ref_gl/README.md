# Community Kingpin's OpenGL renderer for Kingpin: Life of Crime

The renderer of Community Kingpin's engine (`ref_kpc.dll`, `ref_kpc64.dll` for x64) for *Kingpin: Life of Crime* (Xatrix, 1999; Quake II engine), under the GNU General Public
License, version 2 or later (`LICENSE`). Based on id Software's Quake II 3.19 renderer; the Kingpin-specific rendering is
written to match the original game's behaviour.

- **The original interface too:** renamed `ref_gl.dll`, the x86 build loads in the retail `kingpin.exe` 1.21 through
  the original interface (`GetRefAPI`); the project's test tools use that.
- **Extras with a newer engine:** an engine that knows the extended interface (`GetRefAPIEx`, `ref_gl/ref_ex.h`)
  enables more (scaled 2D, an animation layer, coloured console text, structured logging).
- Modern features, all optional: glTF and MD3 model replacements, map overlays, hi-res and PNG/JPEG textures, texture clarity,
  per-pixel world lighting, bloom. The defaults keep the look of the original renderer, except that images are uploaded at
  their own size as with the 1.2 community patch (`gl_pow2 1` restores the original rescaling; see
  Players > Settings on the [documentation site](https://kp-community.github.io/kp-docs)).
- **Problem reports:** a crash, a fatal error or an unexpected exit leaves a report folder (`report.txt`, a minidump) on the
  player's computer, and `r_bugreport` makes one on demand. Nothing is sent anywhere.

## Build

Prerequisites (Windows):

- Visual Studio 2022 Build Tools with the C++ x86 compiler (MSVC 14.x; `tools\vc14env.cmd` expects
  14.44.35207 by default). The build uses the x64-hosted x86 compiler (`bin\Hostx64\x86`), so build on 64-bit Windows.
  The CMake and Ninja that come with the Build Tools do the build.
- Windows SDK 10.0.26100.
- SDL3 3.2.12 or later: the development archive for Visual C (`SDL3-devel-<version>-VC.zip`, from the SDL project's
  releases), unpacked into `..\deps\` (one `SDL3-*` folder there), or named with `-DSDL3_ROOT=<folder>`.
  The renderer delay-loads SDL3, under the engine's name for it (`SDL3_kpc.dll`, `SDL3_kpc64.dll`;
  `..\win32\sys_sdldll.c`): it loads without it, and calls it only in an engine that offers its own copy (the original
  `kingpin.exe` never does), so it needs no SDL3 of its own.

The DLL is compiled with `/arch:SSE2`, so it needs a CPU with SSE2 (any x86 CPU from the last twenty years has it).

The renderer is a target of the repository's CMake build (`CMakeLists.txt` here is part of `..\CMakeLists.txt`). In a
Command Prompt, from the repository root:

```
tools\vc14env.cmd
cmake --preset win32-release
cmake --build --preset win32-release --target ref_gl
```

`tools\vc14env.cmd` puts the x86 compiler, the SDK and the Build Tools' CMake and Ninja on that prompt's path. The
result is `build\win32-release\ref_kpc.dll`, beside the engine's `kingpin_kpc.exe` (without `--target ref_gl` both
are built; the preset `win64` makes `ref_kpc64.dll`); see the repository's README for the options and `cmake --install`. A header (`.h`) change rebuilds the objects
that include it, so a plain build is enough after editing one.

Each build also writes `ref_kpc.pdb` (symbols) and `ref_kpc.map` beside the DLL, and records the git commit it was built
from (`build\win32-release\ref_gl\gen\ref_build.h`, with `+` after the commit when tracked files had uncommitted
changes). The commit, the compiler version and the PDB's id appear in the renderer's start-up line and in every problem
report. Builds are reproducible: the same commit with the same compiler gives the same DLL and a matching PDB, so a
report from any clean build can be read by rebuilding its commit.

On Linux (x86-64) the renderer is `ref_kpc64.so`, for the engine of this repository only. Packages and commands are in the
repository's README; `cmake --build --preset linux-gcc --target ref_gl` builds just the renderer, as
`build/linux-gcc/ref_kpc64.so`. It loads the system's OpenGL library through SDL3 (`libSDL3.so.0`, beside it or the system's).

## Problem reports

Players send the report folders described in Players > Problem reports on the [documentation site](https://kp-community.github.io/kp-docs).
The `build` line of `report.txt` names the release, the commit and the PDB id. With a player's `ref_kpc.pdb` beside the DLL, `symbols.txt`
already names the renderer's addresses. Otherwise take the `ref_kpc.dll` and `ref_kpc.pdb` of that build (the release zip,
or `build\win32-release` after building that commit) and open `crash.dmp` in WinDbg or `cdb -z crash.dmp` with that folder on the
symbol path (`.ecxr`, `kv`, `!analyze -v`); an address `ref_kpc.dll+0xOFFSET` from `report.txt` is `ref_kpc+0xOFFSET` there (`ref_kpc64` for x64).

For another installation, set these before running `tools\vc14env.cmd`:

| Variable | Meaning | Default |
|---|---|---|
| `VCT` | MSVC tools folder | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207` |
| `WSDK` | Windows Kits root | `C:\Program Files (x86)\Windows Kits\10` |
| `WV` | SDK version | `10.0.26100.0` |

## Documentation

The documentation is on the kp-docs site, https://kp-community.github.io/kp-docs:

- **Players**: install, requirements, settings, the original look, problem reports, troubleshooting.
- **Modding**: models (glTF, MD3, HD frames), `.props` and `.frames` files, map overlays, textures, console variables.
- **Engine authors**: the engine interface (`GetRefAPI`, `GetRefAPIEx`, `GetRefVersion`).

## Licence

GNU General Public License, version 2 or later (`LICENSE`). Copyright (C) 2026 The Community Kingpin
contributors; Quake II source (C) 1997-2001 id Software. Third-party files keep their own licences: `cgltf.h` (MIT), `stb_image.h` and
`stb_image_write.h` (MIT or public domain), `mikktspace.c/.h` (zlib). See `CREDITS.md`.

Not affiliated with or endorsed by Interplay, Xatrix or id Software. Kingpin: Life of Crime is their trademark. You need
your own copy of the game to run it.
