# Tests

Two sets of tests, both built with the CMake option `KP_BUILD_TESTS` and run with CTest: on Windows the renderer tests
(below), elsewhere the headless test host (see "The headless test host").

The renderer tests check `ref_gl.dll` through its interface with the engine, without the game, and without game data except in
the retail scenes, which draw your own Kingpin 1.21 data.
`kpreplay` (in `replay/`) loads the renderer as the engine does, plays a recording of an engine's calls into it (a text
file, one call per line, every structure written field by field; `replay/refrec.h` describes it) and hashes the frames
it is asked for. The recordings are written by a scene generator, on maps, models and pictures that are made when the
tests run, so nothing generated is committed. Each scene checks one part of the interface: the list limits, entity
flags, the animation layer, the model formats, the view, the 2D calls, map changes and a video restart. The retail
scenes name the original game's maps, models and pictures and play only when the tests are pointed at a Kingpin 1.21
folder (see "The retail scenes").

| Path | What |
|---|---|
| `replay/*.c`, `replay/*.h` | `kpreplay`, the host; `sys_win.c` is its Windows layer |
| `replay/run.py` | generates the content and the scenes, plays them and checks each scene's expectation |
| `replay/gen/` | the generated game folder (`content.py`) and the recording writer (`scene.py`) |
| `replay/scenes/<group>/<scene>.py` | the scenes, one file each, in a folder per group |
| `replay/scenes/__init__.py` | the runner's side: the scene list, `load()` (finds and imports every scene file) and `build()` |
| `replay/scenes/common.py` | what the scenes share: the `@scene` decorator, the room, the view, captions, flags |
| `replay/scenes/retail/data.txt` | the Kingpin 1.21 files the retail scenes read, with their SHA-256 |
| `replay/hashes/windows/` | the picture scenes' hash files, one per scene, for x86 and x64 |
| `replay/hashes/windows-retail/` | the retail scenes' hash files |
| `host/`, `game/` | the headless test host and its stub game (see "The headless test host") |
| `pyproject.toml` | the settings of the Python checks |

## Building and running

The tests build with the CMake option `KP_BUILD_TESTS` and run with CTest, for the `win32-release` or the `win64`
preset. In a Command Prompt, from the repository's root:

```
tools\vc14env.cmd
cmake --preset win32-release -DKP_BUILD_TESTS=ON -DKP_MESA_DIR=C:\mesa\x86
cmake --build --preset win32-release
ctest --test-dir build\win32-release
```

For `win64`, run `tools\vc14env.cmd x64` and use the `x64` Mesa folder.

- They need Python 3.10 or later (the standard library only), which CMake looks for only when `KP_BUILD_TESTS` is on.
  The option changes nothing in `kingpin.exe` or `ref_gl.dll`, and `cmake --install` leaves the tests out.
- `KP_MESA_DIR` is the folder with `opengl32.dll` and `libgallium_wgl.dll` of Mesa 26.2.4 llvmpipe (LLVM 23.1.2): the
  [mesa-dist-win](https://github.com/pal1000/mesa-dist-win) release 26.2.4, `mesa3d-26.2.4-release-msvc.7z` (SHA-256
  `351FC8C8B695878FFB3EAA044B3EAD08672A48B1A045E3C3E3975811DF0F6695`), its `x86` folder for `win32-release` and its
  `x64` folder for `win64`. The picture hashes hold only on that llvmpipe. x86 and x64 give the same frames on it, so
  one set of hash files serves both. Without `KP_MESA_DIR` the picture scenes show as disabled and the other scenes run
  on the system's OpenGL driver.
- llvmpipe runs with 4 threads, 128-bit vectors and AVX at most (`LP_NUM_THREADS=4`, `LP_NATIVE_VECTOR_WIDTH=128`,
  `GALLIUM_OVERRIDE_CPU_CAPS=avx`), so a CPU with AVX2 or AVX-512 compiles the same code as one with AVX only. A
  variable set in the environment wins.
- CTest first generates the game folder and the recordings (`replay.content`, `replay.scenes`), then runs one test per
  scene (`replay.<scene>`, 120 seconds at most each).
  `ctest --test-dir build\win32-release -R replay.view_areabits --output-on-failure` runs one.
  The files of a play are in `build\<preset>\tests\replay\out\<scene>`: `replay.log` (what the renderer printed, the
  mismatches) and `shots.txt` (the hash lines of the frames).
- `KP_GAME_DIR` is a Kingpin 1.21 folder (the one with `main\pak0.pak`) for the retail scenes; without it they show
  as skipped.
- The renderer tests build on Windows only for now. Elsewhere the option builds the headless test host instead.

## The retail scenes

The scenes in `replay/scenes/retail/` draw the original game's data: maps (kpdm1, sy1, sr1), characters with their parts
and skins, view weapons, props, sprite effects, the HUD and the console pictures, and one scene through the original
engine's interface. Their recordings name the files; the data itself comes from your own install when the tests run,
and nothing of it is committed. Point CMake at the game's folder:

```
cmake --preset win32-release -DKP_BUILD_TESTS=ON -DKP_MESA_DIR=C:\mesa\x86 -DKP_GAME_DIR=D:\Kingpin
```

and `ctest` plays them too (`ctest --test-dir build\win32-release -L retail` plays only them). Without `KP_GAME_DIR`
they show as skipped, as they do in CI, which has no game data.

- A Kingpin 1.21 install is one whose `main\pak0.pak` is the 1.21 one (SHA-256
  `3624DED71D7ACF9A6B7670C38E4898D05700B03046D0EA20CC94BC860A49AC43`), with no other `pak1.pak`..`pak9.pak`. The
  models and textures the scenes read as loose files under `main` must be the 1.21 ones too; other loose files (maps,
  mods, community content) do not matter unless the renderer reads them.
- Each retail recording lists that data (`data` lines, from `replay/scenes/retail/data.txt`). `kpreplay` checks the
  paks before the scene and each loose file the renderer reads during it, and when the folder holds other data it
  lists the files (`data: <file> differs from the recording's`, `is not in the recording's data`, `is missing`) and the
  scene is reported as skipped, not failed: the hashes are only good for that data.
- `run.py play --data any` plays them on whatever data the folder holds (the pictures then tell you nothing about the
  renderer). `kpreplay --data any` does the same for one recording.
- A scene with `api="retail"` (`retail_original_interface`) stands for the original `kingpin.exe`: `kpreplay` connects
  through `GetRefAPI` with the tables by value on x86 and at retail level through `GetRefAPIEx` on x64 (no capability,
  the retail table sizes, `refdef_t` without `gun_fov_y`), and plays it with `--guard`: the `refdef_t` and the entities
  end where a no-access page starts, and the entities' `anim` bytes are set to `0xFFFF`, so a renderer that reads past
  the original interface faults or draws wrong.
- `run.py play` takes the folder as `--retail-game DIR` and the hash files as `--retail-hashes DIR`
  (`tests\replay\hashes\windows-retail`).
- A new retail scene goes in `replay/scenes/retail/` with `game="retail"` in its `@scene`. When it reads a loose file
  the list does not hold, `kpreplay` names it (`is not in the recording's data`): add its SHA-256 and name to
  `data.txt` (`sha256sum`'s format) once you have checked it is the 1.21 file. Its hash file is blessed as any other,
  with `--retail-game` and `--retail-hashes`.

## What each scene expects

| Expectation | Passes when |
|---|---|
| picture | the scene gives the frames its hash file holds, each with exactly the hash the file holds |
| survive | the scene plays to the end with exit code 0 (the picture is not compared) |
| refuse | the renderer prints the documented refusal and the scene goes on |
| drop | the renderer ends a call with the recorded `ERR_DROP` and the scene goes on |

`kpreplay` also compares each return value with the recorded one: a difference fails the scene whatever it expects.

A hash file is `refhash 1`, the header of the play that blessed it (see "kpreplay") and one line per saved frame:
`shot <n> <w>x<h> frame=<the first 16 hex digits of the SHA-256 of its RGB rows> tiles=<4 hex digits per 32x32 tile>`
(the tiles' 16-bit FNV-1a, rows from the bottom). A hash file without frames fails.

A frame that differs is reported with the number of 32x32 tiles that differ. When the play's environment (GL renderer
and version, llvmpipe settings) is not the hash file's, both are printed too; a play starts with a line that names the
CPU and its features that change the code llvmpipe compiles.

## run.py by hand

`replay/run.py` is what CTest runs; its commands also work by hand (`python tests\replay\run.py ...`):

| Command | What |
|---|---|
| `content DIR` | writes the generated game folder (`DIR\main`) |
| `scenes OUTDIR` | writes the recordings (`OUTDIR\<scene>.refrec`, `.refrec.blob`, `.shots`) |
| `play --kpreplay EXE --renderer DLL --game DIR --scenes OUTDIR --hashes DIR [--out DIR] [--only A,B] [--gl-driver DLL] [--set NAME VALUE]... [--pictures] [--show-window] [--bless] [--retail-game DIR --retail-hashes DIR [--data any]]` | plays the scenes and checks them |
| `list [--names]` | the scenes, their expectations and what each sends (`--names`: name, expectation and data, `generated` or `retail`) |

`play` exits with 0 when every scene passed or was skipped, 77 (CTest's `SKIP_RETURN_CODE`) when every one was skipped
and 1 when one failed.

For example, to look at one scene of a `win32-release` build (CTest has made the game folder and the recordings):

```
set B=build\win32-release
python tests\replay\run.py play --kpreplay %B%\tests\kpreplay.exe --renderer %B%\ref_gl.dll --game %B%\tests\replay\game ^
  --scenes %B%\tests\replay\scenes --hashes tests\replay\hashes\windows --gl-driver C:\mesa\x86\opengl32.dll ^
  --only view_areabits --pictures
```

`--pictures` also writes the saved frames as `kpshot_<n>.tga` beside `shots.txt` (`<out>\<scene>`, by default
`replay-out\<scene>`). `--set NAME VALUE` gives a cvar another value than the recording's. `--gl-driver` is the OpenGL
library the renderer loads; its folder goes on `PATH` for the libraries beside it.

The renderer's window stays hidden and takes no focus, so the tests can run while you work: `kpreplay` points the
renderer's imports of `CreateWindowExA` (without `WS_VISIBLE`), `ShowWindow`, `SetForegroundWindow` and `SetFocus` at
its own versions, as it does for the clock, and `replay.log` lists each patch. `--show-window` shows the window as the
engine would, to watch a scene; the frames are the same either way.

## kpreplay

`run.py play` runs `kpreplay` for each scene (three times for a bless); it also runs on its own:

```
kpreplay --renderer LIB --recording FILE --game DIR --out DIR [--frames N,N...] [--count-all] [--pictures]
         [--set NAME VALUE]... [--gl-driver LIB] [--show-window] [--guard] [--data any] [--mark-undrawn]
```

- `--frames` are the frames to save: world frames, counted from 1 after each `BeginRegistration`, or with
  `--count-all` every `EndFrame` from the start. Their hash lines go to `<out>\shots.txt`, after a header that says what
  they are valid for: the recording's SHA-256, the system, GL renderer and version and llvmpipe settings (the `env`
  line), and the `--set` values.
- Files come from `<game>\main` as the engine searches them: `pak9.pak` to `pak0.pak`, then loose files. Each file read
  is checked against its recorded size and SHA-256.
- Cvars answer with the values the engine returned; `--set` overrides one (the last `--set` of a name wins).
  `--pictures`, `--gl-driver`, `--show-window`, `--guard` and `--data any` are as for `run.py play`.
- `--mark-undrawn` fills the screen with magenta before each `BeginFrame` (the bless's third play, see "When a picture
  changes"): a pixel the renderer does not draw in a frame shows magenta in it.
- `<out>` also gets `replay.log` (what the renderer printed, the mismatches) and `gamedir\` (the renderer's
  `FS_Gamedir`).
- Exit codes: 0 played as recorded, 1 a return value or a file differs from the recording's, 2 usage, 3 a fatal
  `Sys_Error`, 4 an `ERR_DROP` the recording does not have, 5 the renderer's `Init` failed, 6 a fault, 7 skipped (the
  game folder holds other data).

## When a picture changes

A change that alters a picture on purpose comes with new hash files. `play --bless` (the command above without
`--only`, or with the scenes that changed) writes a scene's hash file only when:

- the play gives every frame the scene asks for;
- no frame is one colour over more than 98% of the picture (a broken picture is not blessed);
- a second play, in a fresh process, gives the same frames;
- a third play with `--mark-undrawn` (the screen filled with magenta before each frame) gives the same frames too, so
  the renderer draws every pixel of each frame: none is left from an earlier frame or from a fresh buffer, whose
  contents differ between builds. A scene whose view does not cover the screen draws a full-screen picture first.

Otherwise the scene fails and its hash file stays as it was. A bless also writes the frames of its first play as
pictures (`kpshot_<n>.tga`), to look at before committing. Each picture scene writes a short caption in its frames, at
the top (at the bottom in the 2D scenes), saying what the picture must show. Bless on `win32-release` and on `win64`:
both must write the same files. The pull request then shows which pictures changed.

## Adding a scene

Drop a file named as its function into a group folder: `replay/scenes/<group>/<scene>.py`, holding one function
`<scene>` with the `@scene` decorator of `replay/scenes/common.py` (its expectation and the frames to save); its
docstring says what it sends. The file's name is the scene's name, unique over all groups: its CTest test is
`replay.<scene>` and its hash file `<scene>.refhash`. A new group is a new folder with an `__init__.py` (the licence
header). The scenes run by group, then by name. A new picture scene needs a bless.

A scene calls `gen/scene.py`'s `Scene` in the order an engine would: `start()`, registration, frames. The engine side is
fixed: 640x480 (`gl_mode 0`), windowed, the clock from the frame times (`timeGetTime` and the performance counter fed
per frame, `r_sfx_gametime 1`), all areas visible, all light styles at 1 unless the scene changes them. The generated
maps are two box rooms (`gen/bsp.py`): room A (x 0..256) and room B (x 256..512, sky ceiling, water at z 24) share a
wall with a doorway and a window, and the door is the inline model `*1`; y and z run 0..256 and 0..128.

The next build picks the scene up (CMake configures again and makes its test); `ctest` alone does not. `run.py` refuses
a scene file it cannot load as a scene: one directly in `replay/scenes/` or deeper than a group folder, one in a folder
without `__init__.py`, one without a `@scene` function of its name, or one whose name another scene has.

## The headless test host

`kphost` (in `host/`) is the engine's client and server in one program, with no window, no sound device and no network,
on a clock that moves only when the host says so, so two runs are the same. It compiles the engine's own sources (the
`KP_ENGINE_SOURCES` list of the top-level `CMakeLists.txt`) with its own system files in place of the platform's. It
builds on Linux for now (`linux-gcc`, `linux-clang`, `linux-asan`).

| Path | What |
|---|---|
| `host/main.c` | the options, the frame loop, the end of a demo |
| `host/sys_unix.c` | the system layer: the engine's `unix/q_shunix.c` with `Sys_Milliseconds` as the virtual clock; `Sys_Error` exits with 3; no thread and no TCP connection starts |
| `host/net_unix.c` | the engine's `unix/net_udp.c` with every datagram between the client and the server passing through one queue in place of its loopback and its sockets |
| `host/client.c` | no window and no input; the null renderer in place of `ref_gl`; the client's configstrings |
| `host/ref_null.c` | the null renderer: it registers what the game folder holds, gives a picture its file's size, and writes each frame's calls in the recording's text form (`replay/refrec.h`), hashed by section into the digest |
| `host/snd_null.c` | the null sound device: 16-bit stereo at the rate `s_khz` asks for, a ring of 32768 samples played at the virtual clock's pace, no thread |
| `game/game.c` | the stub game, written from `game/game.h`: clients connect, enter the game, move with the engine's `Pmove` and chat; the map's door (`*1`) turns and slides |
| `host/play.py` | plays demos in `kphost` and checks them |

`unix/q_shunix.c` and `unix/net_udp.c` are left out of the host's list of engine sources: `sys_unix.c` and
`net_unix.c` include them, with the functions they replace renamed out of the way.

```
kphost --home DIR [--msec N] [--frames N] [--digest FILE] [--trace FILE] [--configstrings FILE] [--demo NAME]
       [--at FRAME COMMAND]... [+engine command line]
```

- It runs from the game folder, as the engine does (`basedir` is the current folder: the engine refuses a long
  `basedir` the game library's file names would not hold). The game folder is only read; `--home` is the home folder
  (`HOME`): the engine writes its config, demos and saves to `<home>/.kingpin/main`.
- Each frame moves the clock on by `--msec` milliseconds (10) and runs one engine frame. A run takes at most
  `--frames` frames (100000).
- `--demo NAME` plays `demos/NAME` through the engine's `demomap` and ends the run once the server has read the demo to
  its end. `--at FRAME COMMAND` runs a console command before that frame; `quit` ends the run.
- `--digest FILE`: `refdigest 1`, then a line per frame (each `EndFrame`): `frame <n> world=<RenderFrame calls so far>`
  and, for each section of the frame's calls (`refdef`, `ents`, `dlights`, `particles`, `2d`, `anims`, `calls`), the
  first 8 hex digits of the SHA-256 of its text, `-` when it is empty. `--trace FILE` writes the text itself.
- `--configstrings FILE`: the client's configstrings once it is active, one `cs <index> "<string>"` line each.
- Exit codes: 0 the run ended (a `quit`, or the demo played to its end), 1 it did not (the demo stopped before its end,
  no end within `--frames`), 2 usage, 3 `Sys_Error`.
- The host starts the engine with `noudp 1` (no socket) and `con_loglevel warn` (the log's records carry real time,
  and the console is drawn). A fog colour is written only with a non-zero density: a map without fog leaves it unset.

The tests:

| Test | What |
|---|---|
| `host.content` | writes the generated game folder (the renderer tests' `content`) |
| `host.generated_demo` | records a demo with `record` in a session on the generated map `gen_rooms` (the stub game's server, the client connected through the packet queue), then checks it |
| `host.retail_demos` | checks each `.dm2` file of `KP_DEMO_DIR` on the data of `KP_GAME_DIR`; skipped without either |

A demo's check: it is played twice, each time in a new home folder. Both plays must reach the demo's end and give the
same digest, and the configstrings the client holds once it is active must be those the demo sets before its first
frame, as `play.py` reads them from the file.

```
cmake --preset linux-gcc -DKP_BUILD_TESTS=ON
cmake --build --preset linux-gcc
ctest --test-dir build/linux-gcc
```

For the retail demos add `-DKP_GAME_DIR=<a Kingpin 1.21 folder> -DKP_DEMO_DIR=<a folder of demos recorded on that
data>`, such as kp-bench's store (`<store>/<suite>/demos`). `ctest --test-dir build/linux-gcc -L retail` plays only
them; the files of each play are in `build/linux-gcc/tests/host/out/<test>/`. Under WSL, a build tree and a copy of the
game folder on the Linux file system run much faster than ones under `/mnt`.

`host/play.py` by hand:

| Command | What |
|---|---|
| `generated --kphost EXE --game DIR --out DIR` | records the generated demo and checks it |
| `demos --kphost EXE --game DIR --demos DIR --out DIR` | checks each demo of a folder |
| `configstrings DEMO` | the configstrings a demo sets before its first frame |

## Python checks

The test scripts are checked with [ruff](https://docs.astral.sh/ruff/) (lint and format) and
[mypy](https://mypy.readthedocs.io/) in strict mode, with the settings in `pyproject.toml`. With
[uv](https://docs.astral.sh/uv/) installed, from the repository's root:

```
uvx ruff@0.17.6 check tests
uvx ruff@0.17.6 format --check tests
uvx mypy@2.4.1 --config-file tests/pyproject.toml
```

`uvx ruff@0.17.6 format tests` rewrites the files in the formatter's layout. A change to the scripts passes all three.

## CI

Both Windows jobs of `.github/workflows/build.yml` (`win32-release`, `win64`) configure with `-DKP_BUILD_TESTS=ON`,
download the Mesa release above (checked against its SHA-256 and kept in the Actions cache) and run `ctest` after the
build; a failed test prints its output, with the runner's CPU line. They have no game data, so the retail scenes show as
skipped there. The three Linux jobs (`linux-gcc`, `linux-clang`, `linux-asan`) configure with `-DKP_BUILD_TESTS=ON` and
run `ctest` after the build: the headless test host's generated demo; the retail demos show as skipped. The
`Python (tests)` job runs the three Python checks on Linux.
