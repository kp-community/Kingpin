# kp-refgl: an OpenGL renderer for Kingpin: Life of Crime

A replacement `ref_gl.dll` for *Kingpin: Life of Crime* (Xatrix, 1999; Quake II engine), under the GNU General Public
License, version 2 or later (`LICENSE`). Based on id Software's Quake II 3.19 renderer; the Kingpin-specific rendering is
written to match the original game's behaviour.

- **Drop-in for the retail game:** loads in the retail `kingpin.exe` 1.21 through the original interface (`GetRefAPI`).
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

- Visual Studio 2022 Build Tools with the C++ x86 compiler (MSVC 14.x; the scripts expect 14.44.35207 by default). The
  scripts use the x64-hosted x86 compiler (`bin\Hostx64\x86`), so build on 64-bit Windows. The CMake and Ninja that
  come with the Build Tools do the build; nothing else is needed.
- Windows SDK 10.0.26100.

The DLL is compiled with `/arch:SSE2`, so it needs a CPU with SSE2 (any x86 CPU from the last twenty years has it).

The renderer is a target of the repository's CMake build (`CMakeLists.txt` here is part of `..\CMakeLists.txt`). In a
Command Prompt, from the repository root:

```
tools\vc14env.cmd
cmake --preset win32-release
cmake --build --preset win32-release --target ref_gl
```

`tools\vc14env.cmd` puts the x86 compiler, the SDK and the Build Tools' CMake and Ninja on that prompt's path. The
result is `build\win32-release\ref_gl.dll`, beside the engine's `kingpin.exe` (without `--target ref_gl` both are
built); see the repository's README for the options and `cmake --install`. A header (`.h`) change rebuilds the objects
that include it, so a plain build is enough after editing one.

Each build also writes `ref_gl.pdb` (symbols) and `ref_gl.map` beside the DLL, and records the git commit it was built
from (`build\win32-release\ref_gl\gen\ref_build.h`, with `+` after the commit when tracked files had uncommitted
changes). The commit, the compiler version and the PDB's id appear in the renderer's start-up line and in every problem
report. Builds are reproducible: the same commit with the same compiler gives the same DLL and a matching PDB, so a
report from any clean build can be read by rebuilding its commit.

## Releases and problem reports

`tools\package.cmd URL` (URL: where the release's source is published) makes `dist\kp-refgl-<version>.zip` with the
DLL, `ref_gl.pdb` (so crash reports name functions on the player's computer) and the documents. It needs nothing beyond
Windows (the script runs in the PowerShell that comes with it). It refuses a working tree with uncommitted changes, a DLL
built from another commit or with uncommitted changes, and a PDB that does not belong to the DLL.

Players send the report folders described in Players > Problem reports on the [documentation site](https://kp-community.github.io/kp-docs).
The `build` line of `report.txt` names the release, the commit and the PDB id. With a player's `ref_gl.pdb` beside the DLL, `symbols.txt`
already names the renderer's addresses. Otherwise take the `ref_gl.dll` and `ref_gl.pdb` of that build (the release zip,
or `build\win32-release` after building that commit) and open `crash.dmp` in WinDbg or `cdb -z crash.dmp` with that folder on the
symbol path (`.ecxr`, `kv`, `!analyze -v`); an address `ref_gl.dll+0xOFFSET` from `report.txt` is `ref_gl+0xOFFSET` there.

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

GNU General Public License, version 2 or later (`LICENSE`). Copyright (C) 2026 The kp-refgl
contributors; Quake II source (C) 1997-2001 id Software. Third-party files keep their own licences: `cgltf.h` (MIT), `stb_image.h` and
`stb_image_write.h` (MIT or public domain), `mikktspace.c/.h` (zlib). See `CREDITS.md`.

Not affiliated with or endorsed by Interplay, Xatrix or id Software. Kingpin: Life of Crime is their trademark. You need
your own copy of the game to run it.
