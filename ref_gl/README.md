# kp-refgl: an OpenGL renderer for Kingpin: Life of Crime

A replacement `ref_gl.dll` for *Kingpin: Life of Crime* (Xatrix, 1999; Quake II engine), under the GNU General Public
License, version 2 or later (`LICENSE`). Based on id Software's Quake II 3.19 renderer; the Kingpin-specific rendering is
written to match the original game's behaviour.

- **Drop-in for the retail game:** loads in the retail `kingpin.exe` 1.21 through the original interface (`GetRefAPI`).
- **Extras with a newer engine:** an engine that knows the extended interface (`GetRefAPIEx`, `ref_gl/ref_ex.h`)
  enables more (scaled 2D, an animation layer, coloured console text, structured logging).
- Modern features, all optional: glTF and MD3 model replacements, map overlays, hi-res and PNG/JPEG textures, texture clarity,
  per-pixel world lighting, bloom. The defaults keep the look of the original renderer (see `manual/user-guide.md`).

## Build

Prerequisites (Windows):

- Visual Studio 2022 Build Tools with the C++ x86 compiler (MSVC 14.x; the scripts expect 14.44.35207 by default). The
  scripts use the x64-hosted x86 compiler (`bin\Hostx64\x86`), so build on 64-bit Windows. `nmake` comes with the
  Build Tools; nothing else is needed.
- Windows SDK 10.0.26100.

The DLL is compiled with `/arch:SSE2`, so it needs a CPU with SSE2 (any x86 CPU from the last twenty years has it).

Run `build.cmd`; the result is `build\ref_gl\ref_gl.dll`. `build.cmd clean` deletes the `build` folder. `build.cmd`
runs `nmake` on `refgl.mak` through `tools\vc14env.cmd`, which puts the x86 compiler and the SDK on the path.

The makefile does not track header files: after changing a `.h` file, run `build.cmd clean` and then `build.cmd`, or
some objects keep the old header.

For another installation, set these before running `build.cmd`:

| Variable | Meaning | Default |
|---|---|---|
| `VCT` | MSVC tools folder | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207` |
| `WSDK` | Windows Kits root | `C:\Program Files (x86)\Windows Kits\10` |
| `WV` | SDK version | `10.0.26100.0` |

## Documentation

- `manual/user-guide.md`: install, requirements, settings, troubleshooting.
- `manual/modding.md`: model replacements, `.props` and `.frames` files, map overlays, texture replacements.
- `manual/engine-interface.md`: the engine interface (`GetRefAPI`, `GetRefAPIEx`, `GetRefVersion`).

## Licence

GNU General Public License, version 2 or later (`LICENSE`). Copyright (C) 2026 The kp-refgl
contributors; Quake II source (C) 1997-2001 id Software. Third-party files keep their own licences: `cgltf.h` (MIT), `stb_image.h` and
`stb_image_write.h` (MIT or public domain), `mikktspace.c/.h` (zlib). See `CREDITS.md`.

Not affiliated with or endorsed by Interplay, Xatrix or id Software. Kingpin: Life of Crime is their trademark. You need
your own copy of the game to run it.
