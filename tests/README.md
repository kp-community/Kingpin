# Tests

Two sets of tests, both built with the CMake option `KP_BUILD_TESTS` and run with CTest: on Windows the renderer tests
(below), elsewhere the headless test host (see "The headless test host") and its server scenarios (see "The server
scenarios"). On Windows the option also builds the host's null renderer for the real engine (see "The real engine").

The renderer tests check `ref_gl.dll` through its interface with the engine, without the game, and without game data except in
the retail scenes, which draw your own Kingpin 1.21 data.
`kpreplay` (in `replay/`) loads the renderer as the engine does, plays a recording of an engine's calls into it (a text
file, one call per line, every structure written field by field; `replay/refrec.h` describes it) and hashes the frames
it is asked for. The recordings are written by a scene generator, on maps, models and pictures that are made when the
tests run, so nothing generated is committed. Each scene checks one part of the interface: the list limits, entity
flags, the animation layer, the model formats, the view, the 2D calls, map changes, the damaged files the renderer
refuses and a video restart. The retail scenes name the original game's maps, models and pictures and play only when
the tests are pointed at a Kingpin 1.21 folder (see "The retail scenes").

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
  `r_async` is 0 unless a `--set` says otherwise: a frame must not depend on when the loader thread is done, so the
  images load when they are asked for. `--set r_async 1` plays a scene with the loader thread (`ent_skin_in_game` and
  `ent_skin_replacements` register skins once the map runs; their saved frame is the same either way).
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
builds on Linux for now (`linux-gcc`, `linux-clang`, `linux-asan`, `linux-tsan`).

| Path | What |
|---|---|
| `host/main.c` | the options, the frame loop, the end of a demo; in server mode the wakes (see "The server scenarios") |
| `host/sys_unix.c` | the system layer: the engine's `unix/q_shunix.c` with `Sys_Milliseconds` as the virtual clock; `Sys_RandomBytes` gives a fixed sequence; `Sys_Error` exits with 3; the threads and the TCP connection are the engine's own (`unix/sys_tcp.c`); in server mode the console's input is the scenario's operator lines |
| `host/net_unix.c` | the engine's `unix/net_udp.c` with every datagram between the client and the server passing through one queue in place of its loopback and its sockets; in server mode the scripted clients' datagrams too, each with its client's address |
| `host/client.c` | no window and no input; the null renderer in place of `ref_gl`; the client's configstrings; `host_key C`, a console command that presses and releases the key C, for the scenes |
| `host/clrec.c` | the client-state log (see "The client-state log") |
| `host/ref_null.c` | the null renderer: it registers what the game folder holds, gives a picture its file's size, and writes each frame's calls in the recording's text form (`replay/refrec.h`), hashed by section into the digest. The host loads it through its `GetRefAPIEx`, as the engine loads a renderer; on Windows it is also built as a renderer library for the engine (see "The real engine") |
| `host/snd_null.c` | the null sound device: 16-bit stereo at the rate `s_khz` asks for, a ring of 32768 samples played at the virtual clock's pace, no thread of its own (the sound loader thread, `s_async`, runs) |
| `game/game.c` | the stub game, written from `game/game.h`: clients connect, enter the game, move with the engine's `Pmove` and chat; it sets a status bar. Without a scene the map's door (`*1`) turns and slides, the status bar's numbers change each frame and it centre-prints every two seconds; with one it does what the scene's `sv` lines say (see "The client scenes") |
| `game/gamelib.c` | the stub game as a game library of its own (`kpgame`, for `server.game_library`): its `GetGameAPI`, and a scene without `sv` lines |
| `host/play.py` | plays demos and client scenes in `kphost` and checks them |
| `host/clscenes.py` | the client scenes (see "The client scenes") |
| `host/cldiff.py`, `host/test_cldiff.py` | compares two client-state logs (or two server logs) field by field; its tests |
| `host/hashes/` | the hash files: `generated.clhash`, `scenes/<scene>.clhash` for the client scenes, and `retail/<demo>.clhash` for kp-bench's demos |
| `host/engine.rules` | the sections in which the engine's digest of a demo is known to differ from the host's, with the reason |

`unix/q_shunix.c` and `unix/net_udp.c` are left out of the host's list of engine sources: `sys_unix.c` and
`net_unix.c` include them, with the functions they replace renamed out of the way. `unix/sys_unix.c` and
`unix/sys_signal.c` are left out too: the host has its own system layer (`tests/host/sys_unix.c`) and no signal handling.

```
kphost --home DIR [--msec N] [--frames N] [--configstrings FILE] [--clrec FILE] [--demo NAME | --scene FILE]
       [--at FRAME COMMAND]... [+engine command line]
kphost --home DIR --server FILE [--svrec FILE] [--wake every|events] [--trace on|off] [--game-library FILE]
       [+engine command line]
```

`--server` runs a server scenario (see "The server scenarios"); the rest of this section is about the other runs.

- It runs from the game folder, as the engine does (`basedir` is the current folder: the engine refuses a long
  `basedir` the game library's file names would not hold). The game folder is only read; `--home` is the home folder
  (`HOME`): the engine writes its config, demos and saves to `<home>/.kingpin/main`.
- Each frame moves the clock on by `--msec` milliseconds (10) and runs one engine frame. A run takes at most
  `--frames` frames (100000).
- `--demo NAME` plays `demos/NAME` through the engine's `demomap` and ends the run once the server has read the demo to
  its end. `--scene FILE` plays a client scene (see "The client scenes"). `--at FRAME COMMAND` runs a console command
  before that frame; `quit` ends the run.
- `+set null_digest NAME`: the null renderer writes the digest to `NAME` in the folder the engine writes its own files
  to (`<home>/.kingpin/main`): `refdigest 1`, then a line per frame (each `EndFrame`): `frame <n> world=<RenderFrame
  calls so far>` and, for each section of the frame's calls (`refdef`, `ents`, `dlights`, `particles`, `2d`, `anims`,
  `calls`), the first 8 hex digits of the SHA-256 of its text, `-` when it is empty. `+set null_trace NAME` writes the
  text itself. The entities are written by model, skin and text: the engine sorts them by model and skin with the C
  library's `qsort`, which leaves equal ones in an order of its own.
- `--configstrings FILE`: the client's configstrings once it is active, one `cs <index> "<string>"` line each.
- `--clrec FILE`: the client-state log.
- Exit codes: 0 the run ended (a `quit`, or the demo played to its end), 1 it did not (the demo stopped before its end,
  no end within `--frames`), 2 usage, 3 `Sys_Error`.
- The host starts the engine with `noudp 1` (no socket), `con_loglevel warn` (the log's records carry real time,
  and the console is drawn), `cl_demowait 0` (a demo ends at its end instead of holding its last frame) and
  `sv_seed 1` (the server's random numbers repeat). A fog colour is written only with a non-zero density: a map without fog leaves it unset.

The tests:

| Test | What |
|---|---|
| `host.content` | writes the generated game folder (the renderer tests' `content`) |
| `host.generated_demo` | records a demo with `record` in a session on the generated map `gen_rooms` (the stub game's server, the client connected through the packet queue), in which the client says a chat line, then checks it. The client draws its HUD in it (the crosshair, which the generated `default.cfg` turns on, the status bar, the centre print and the chat line), so a change to that drawing changes the demo's `2d` digest |
| `host.casepath_threads` | four threads look up names without regard to case (`Sys_CasePath`, as the sound loader thread and the main thread do) in a folder made a moment ago, whose cached listing is read again on every lookup; every answer must be the name on disk. Only the ThreadSanitizer build (`linux-tsan`) reports a lookup without the cache's lock; there the generated demo also checks the sound loader thread |
| `host.cldiff` | `cldiff.py`'s verdicts, keys, rules and hashes on hand-written logs |
| `server.diff` | `cldiff.py`'s server keys, verdicts and hashes on hand-written server logs (see "The server scenarios"); label `server` |
| `server.scenario.<scenario>` | checks one server scenario (see "The server scenarios"); labels `server` and `scenarios` |
| `server.game_library` | checks `join_leave` against the stub game built as a game library of its own (`kphost --game-library`): the same hashes as with the stub game linked in; label `server` |
| `host.scene.<scene>` | checks one client scene (see "The client scenes"); label `scenes` |
| `host.retail_demos` | checks each `.dm2` file of `KP_DEMO_DIR` on the data of `KP_GAME_DIR`; skipped without either |
| `host.engine_demos` | Windows: plays each `.dm2` file of `KP_DEMO_DIR` in `kingpin.exe` and checks its renderer digest against the host's (see "The real engine"); skipped without `KP_GAME_DIR` or `KP_DEMO_DIR` |

A demo's check: it is played twice, each time in a new home folder. Both plays must reach the demo's end and give the
same digest and the same client-state log, the configstrings the client holds once it is active must be those the demo
sets before its first frame, as `play.py` reads them from the file, and the log's hashes must be those of the demo's
hash file (see "The client-state log"). A retail demo whose hash file is for another recording or other data is
skipped. The home folders are new folders in the system's temporary folder, moved to the play's folder afterwards: the
engine cuts its paths at 128 characters, so a home folder deep in the build tree would change which files it finds.

```
cmake --preset linux-gcc -DKP_BUILD_TESTS=ON
cmake --build --preset linux-gcc
ctest --test-dir build/linux-gcc
```

For the retail demos add `-DKP_GAME_DIR=<a Kingpin 1.21 folder> -DKP_DEMO_DIR=<a folder of demos recorded on that
data>`, such as kp-bench's store (`<store>/<suite>/demos`). `ctest --test-dir build/linux-gcc -L retail` plays only
them; the files of each play are in `build/linux-gcc/tests/host/out/<test>/`. Under WSL, copy the game folder (its
`main` folder is enough) and the demos to the Linux file system, and keep the build tree there: the engine looks up
thousands of files as it loads each map, and each lookup under `/mnt` is slow, so a play there takes about 25 times as
long (kp-bench's 23 demos: about a minute against over 20).

`host/play.py` by hand:

| Command | What |
|---|---|
| `generated --kphost EXE --game DIR --out DIR [--hashes DIR [--bless]]` | records the generated demo and checks it |
| `demos --kphost EXE --game DIR --demos DIR --out DIR [--hashes DIR [--bless]]` | checks each demo of a folder |
| `scenes --kphost EXE --game DIR --out DIR [--hashes DIR [--bless]] [--only A,B] [--explain] [--max-seconds S]` | checks the client scenes (see "The client scenes") |
| `scene NAME`, `scene --names` | prints a scene's file, or the scenes' names |
| `explain --kphost EXE --game DIR (--demo FILE \| --scene NAME) --hashes DIR --out DIR [--commit REV] [--rules FILE]` | plays the demo or the scene in `kphost` built at its hash file's commit and in `EXE`, and compares the two logs (`cldiff.py`) |
| `engine --kingpin EXE --renderer DLL --game DIR --demos DIR --out DIR --hashes DIR [--rules FILE] [--generated]` | Windows: checks each demo of a folder in the engine (see "The real engine") |
| `digests A B` | compares two renderer digests of a demo section by section (the host's and the engine's, made on two systems) |
| `configstrings DEMO` | the configstrings a demo sets before its first frame |

Without `--hashes` no hash file is read. `--bless` writes the hash files instead of checking them.

## The client-state log

`kphost --clrec FILE` logs what the client makes of the server's datagrams, field by field: the configstrings, the
entity baselines, each server frame with its player state and entities, the layout and the inventory, what the client
printed while it parsed, the datagrams it read and sent, and after each frame what it computes from them. The host
reads the client's own variables at three points it owns (`host/clrec.c`): when the client asks the packet queue for
its next datagram (the one before is parsed by then), when it sends one, and after each frame. Nothing is added to
the engine.

```
clrec 1
host os=linux arch=x86_64 cc=gcc protocol=32
pkt 57 rel=0 ack=55 relack=1 len=412 dropped=0
print "..."
cs 33 "maps/sy1.bsp"
base 12 modelindex=3 origin=128,64,24
frame 87 delta=86 time=8700 valid=1 nents=41 suppress=0 areabits=0300...
ps origin=8192,4096,1536 gunframe=4
e 12 origin=130,64,24 frame=5
x 14
c 87
out 58 rel=0 ack=87 relack=0 len=25 sha=... cmd msec=10 buttons=0 angles=0,0,0 ...
tick 1234 state=8 time=8755 lerp=0.55 pred_org=... view_org=... view_ang=... refdef=... calls=...
```

- One record per line, fields by name in the renderer recording's text form (`replay/rrtext.h`): floats with `%.9g`,
  which gives their bits back. A reader refuses a first line it does not know.
- `cs`, `base`, `layout`, `inv`, `ps` and `e` lines hold only what changed since the same thing was last written; an
  entity that was not in the last frame gets an `e` line even if none of its fields changed, and `x` names one that
  left. `c` ends a server frame.
- The entity and player-state fields are what the network carries and the model lighting the client takes from it;
  the client's own scratch fields (`flamejunc_head`, `last_time`...) and the server's are left out.
- `pkt` is a datagram the client read (`refused=1` when the netchan's incoming sequence is not the datagram's after it; `pkt oob "..."` for an
  out-of-band one), `out` one it sent: its header, the first 16 hex digits of its SHA-256 and, with a move, the move
  command.
- `tick` follows each frame: the client's time, the interpolation fraction, the predicted origin and angles, the
  prediction error and step, the view, and the null renderer's section hashes of the frame drawn (as in the digest).
  It is what the client computes in floating point from the state.

**The hash file** (`host/hashes/<demo>.clhash`) is what `--bless` writes from the first play's log:

```
clhash 1
recording sha256=<the demo's SHA-256>
data pak0.pak sha256=<the game folder's pak0.pak>      (content generated, for the generated demo)
reference preset=linux-gcc
set msec=10
state frames=60 q=<16 hex> ev=<16 hex> blocks=<4 hex per 10 frames>
digest frames=600 from=22 refdef=<16 hex> ents=<16 hex> dlights=<16 hex> particles=<16 hex> 2d=<16 hex> anims=<16 hex>
raw os=linux arch=x86_64 cc=clang ticks=<16 hex> calls=<16 hex>
raw os=linux arch=x86_64 cc=gcc ticks=<16 hex> calls=<16 hex>
```

- `state` is the check everywhere: `q` hashes every line but the events and the ticks, `ev` the events (`print`,
  `layout`, `inv`), `blocks` the state and events of each ten frames, so a mismatch says where it starts.
- `digest` is the renderer digest: its frame count, the first frame that draws the world, and for each section but
  `calls` the first 16 hex digits of the SHA-256 of the section's hashes from that frame on. Before it the client loads,
  and the console it draws then blinks its cursor on the system's clock. GCC and Clang give the same line, and the
  engine must give it too (see "The real engine").
- `raw` lines hash the tick lines and the digest's `calls` section, one per environment (system, processor, compiler):
  the floating-point results and the renderer calls may differ between compilers. A check compares the line of its own
  environment, and passes with a note when the file has none; a bless keeps the other environments' lines when the state
  and the digest are unchanged, and drops them when they are not.
- Bless on `linux-gcc` and `linux-clang`: `play.py demos ... --hashes tests/host/hashes/retail --bless` (and
  `generated` with `tests/host/hashes`). The pull request shows which hashes changed.

**When a check fails**, `play.py explain` plays the demo in `kphost` built at the commit that last changed its hash
file (with the hash file's preset; the build is kept in `<out>/cache`) and in the build under test, and hands the two
logs to `cldiff.py`:

```
cldiff.py A.clrec B.clrec [--rules FILE] [--limit N]
```

It lines the logs up by server frame and the entities by number, and lists each difference with where it starts and
ends (`DIFFERENT e 12.renderfx2: 0 in A, 4 in B, frames 10..300 (291)`). The verdict is SAME, TINY (only tick lines
differ), EXPECTED (every other difference matches a rule), DIFFERENT or MISSING (a log holds no frames). A rules file
names intended differences, one per line: `KIND KEY # reason`, where KIND is `only-a`, `only-b`, `changed` or `any` and
KEY is a difference's key with `*` and `?` as wildcards (`field e.renderfx2`, `field ps.fov`, `cs 33`, `pkt len`,
`event print`, `tick view_org`). A rule without a reason is refused; one that matches nothing is reported as stale.

## The client scenes

A client scene is a short session on the generated content in which the stub game does what a script says, at the
server frames it says, while the client stays connected through the packet queue: the engine's own server writes the
stream the client reads, and the client-state log records what the client makes of it. Each scene checks one part of
the stream: entities appearing, moving, animating and leaving, the render flags, Kingpin's alpha, scale and model
parts, many entities, baselines, the map's door and its area portal, a map change, configstrings (light styles, names,
models registered in the game, fog, sky, status bar), prints, chat, the layout and the inventory, the view, the view
weapon, the stats, and the player walking, jumping, crouching and turning with prediction. Every message is a
well-formed one the server writes for a normal game, within the documented limits.

The scenes are functions in `host/clscenes.py`; each writes a scene file, which `kphost --scene FILE` plays:

```
# what the scene sends (its function's docstring)
map gen_rooms
frames 250
sv 0 spawn 3 models/gen/box.md2 160 96 0
sv 10 set 3 frame 2
sv 12 glide 3 0 8 0 0 0 0 18
cl 140 +forward
```

- `map NAME`: the map the session starts on; `frames N`: the host frames it lasts (10 milliseconds each), then `quit`.
- `cl FRAME COMMAND`: a console command the client runs before that host frame (`+forward`, `say ...`).
- `sv FRAME VERB ...`: what the stub game does at that server frame of the map (10 per second). Frame 0 is the map's
  spawn, before the client is in, so what it spawns is in the baselines; the client enters the game at frame 3. A
  map's lines go in the order of their frames; `changemap` ends the map and the lines after it belong to the next.
  The verbs: `spawn N MODEL X Y Z`, `remove N`, `set N FIELD VALUE...` (`origin`, `angles`, `model`, `frame`, `skin`,
  `effects`, `renderfx`, `alpha`, `scale`, `part I MODEL SKIN`), `glide N DX DY DZ DPITCH DYAW DROLL FRAMES` (moves
  and turns an entity a step each frame), `cs NAME I STRING` (`name`, `density`, `fogval`, `density2`, `fogval2`, `sky`,
  `statusbar`, `light`, `general`), `model NAME`, `image NAME`, `print LEVEL TEXT`, `cprint TEXT`, `flood SLOT COUNT TEXT` (COUNT, 1 to 200, `cprint` lines to client SLOT in one frame), `center TEXT`,
  `layout TEXT`, `inventory ITEM COUNT...`, `ps FIELD VALUE...` (`origin`, `pm_type normal|spectator|freeze`,
  `gravity`, `fov`, `kick`, `gunoffset`, `gunangles`, `gun`, `gunframe`, `blend`, `rdflags`, `stat I V`), `portal N
  open|closed`, `stuff TEXT` (text for the client's command buffer, as a game's stuffcmd), `player SLOT` (the client
  that `ps`, `cprint`, `center`, `layout`, `inventory`, `stuff` and a unicast `tent` address; 1 until it says
  otherwise), `sound ENT CHANNEL NAME VOLUME ATTENUATION TIMEOFS`, `psound X Y Z CHANNEL NAME VOLUME ATTENUATION`,
  `tent TARGET X Y Z` (an explosion; TARGET is `all`, `phs`, `pvs`, `all_r`, `phs_r`, `pvs_r`, `unicast` or
  `unicast_r`: the suffix `_r` is a reliable message), `damage SLOT AMOUNT BY` (the health goes down; at 0 the client is
  dead, the game prints who was killed by whom, and BY gets a frag), `respawn SLOT` (back at the start, spectating, with
  100 health), `idle` (the game asks to be suspended while the server is empty), `changemap MAP`. Entity numbers start
  at 3 (1 is the client, 2 the map's door, which a scene may move). The game checks each line: a wrong one ends the map
  with a game error naming the line, and the scene fails. The game answers a client's `players` command with a line
  `SLOT NAME` for each client in the game, and the operator's `sv` line with `sv` and its arguments.

A scene may also hold text files of a pak that arrived by download (`Scene.downloaded`): `play.py` writes them as `pak1.pak` in the home folder with the marker the engine writes, so the scene can `exec` them.

A scene's check: it is played twice, each time in a new home folder, with the scene profile (`play.py`'s
`SCENE_PROFILE`: `cl_async 0`, `cl_maxfps 100`, `cl_updaterate 0`, `cl_predict 1`, `cl_nodelta 0`, `cl_footsteps 0`,
whatever the defaults are). Both plays must end without an error with the same digest and the same client-state log,
their console output must hold each line of the scene's `prints` and no line holding text of its `never` list, and the
log's hashes must be those of `host/hashes/scenes/<scene>.clhash`, whose `recording` line is the scene file's SHA-256
and whose `set` line names the frame time and the profile's hash. A play takes about a tenth of a second.

```
python3 tests/host/play.py scenes --kphost build/linux-gcc/tests/host/kphost --game build/linux-gcc/tests/host/game \
  --out /tmp/scenes [--only entity_glide] [--hashes tests/host/hashes/scenes [--bless]]
```

`--explain` explains each failed scene at once (as `play.py explain --scene NAME`): it builds `kphost` at the commit
that last changed the scene's hash file, plays the scene in both and writes the field diff to
`<out>/explain/<scene>.txt`. `ctest -L scenes` runs only the scenes.

Adding a scene: a function in `host/clscenes.py` with the `@scene` decorator, whose docstring says what it sends, then
bless it on `linux-gcc` and on `linux-clang` (each adds its own `raw` line). A scene changes the hash file whenever it
changes. Keep to well-formed messages within the protocol's limits, as a game sends them.

## The server scenarios

`kphost --server FILE` runs the engine's dedicated server, with the stub game, on the virtual clock, and in place of
its sockets a few scripted clients: protocol 32 clients that connect, follow the handshake, send move commands from
an input file and leave, each at an address of its own (`10.0.0.N`, so the server treats them as remote players: it
asks for a challenge and limits their rate). The server log (see "The server log") records the datagrams the server
reads from and sends to each client, what it prints and its state after each server frame, so a change to the server
shows as bytes, fields and console lines that changed. A scenario says what happens and when; a play of it repeats
to the byte.

| Path | What |
|---|---|
| `server/svclient.c`, `server/svclient.h` | the scripted clients, built as the library `kpsvclient`, which `kphost` links. They know nothing of the host: a front end steps them on its clock, hands each the datagrams for it and carries what they send through the engine's `NET_SendPacket` |
| `server/svin.c`, `server/svin.h` | a scripted client's input file |
| `server/svrec.c` | the server log, part of `kphost` |
| `server/gitrace.c`, `server/gitrace.h` | the game-interface trace: a wrapper over every slot of the game's import and export tables, part of `kphost` |
| `server/svscenes.py` | the scenarios (see below) |
| `server/svplay.py` | plays the scenarios in `kphost` and checks, blesses and explains them |
| `server/test_svdiff.py` | `cldiff.py`'s server keys, verdicts and hashes on hand-written server logs |
| `server/hashes/<scenario>.svhash` | the hash files |
| `replay/rrfields.c`, `replay/rrfields.h` | the field tables of the structures the network carries, which the client-state log, the server log and the input files share |

```
kphost --home DIR --server FILE [--svrec FILE] [--wake every|events] [--trace on|off] [--game-library FILE]
       [+engine command line]
```

- The engine starts as a dedicated server (`dedicated 1`) that is not public (`public 0`: no GameSpy socket), with
  `noudp 1`, the scenario's `set` lines and `+map` with its map. The host looks for sockets the process holds every
  second of the virtual clock and at the end, and exits with 1 if it saw one.
- `--wake every` (the default): the server wakes every millisecond, the nearest picture of the dedicated server's own
  loop. `--wake events`: only when a client sends something, an operator's line is due or the next server frame is
  due (the server's `sv.time`). Before each wake the clients send what is due; the server reads it in the wake and its
  answers reach the clients at once, which answer `SVCLIENT_LATENCY` (1) millisecond later.
- `--trace on|off` (after `--server`; on by default): `on` plays the game through the wrapper that writes the
  game-interface trace lines into the server log, `off` plays without it.
- `--game-library FILE` (after `--server`): the server loads that game library (`dlopen`, its `GetGameAPI`) in place of
  the stub game, so a game library for this engine can be played against the scripted clients. A scenario with `sv`
  lines is refused: they drive the stub game.
- `--svrec FILE`: the server log. The run ends at the scenario's `end` line (the operator's `quit`); exit codes as for
  the other runs.

A scenario file:

```
# what the scenario does (its function's docstring)
map gen_rooms
set maxclients 4
end 6000
client 1 10.0.0.1:27901 1001 500 3000 join_leave.1.txt
op 4000 status
sv 0 spawn 6 models/gen/box.md2 160 64 0
expect 1 spawned at 1500
```

- `map NAME`, `set NAME VALUE` (a setting on the engine's command line), `end TIME` (milliseconds of the virtual clock).
- `client N ADDRESS QPORT JOIN LEAVE INPUT [OPTION...]`: scripted client N (from 1) at a numeric address and port, with
  its qport, joining at JOIN and leaving at LEAVE (0: it stays), playing the input file INPUT (in the scenario's
  folder). The options: `challenge=wrong` (it connects with its challenge plus one), `silent` (it leaves without the
  three `disconnect` datagrams), `handshake` (it writes a line `hs` with the reliable datagrams it was sent from its
  `new` to its `precache` and a hash of the configstrings and baselines in them) and `rejoin=T` (after leaving it joins
  again at T, from the same address with the same qport; T is later than LEAVE, which is not 0).
- `op TIME COMMAND`: a line the operator types on the server's console at that time, in the order of their times.
- `sv FRAME VERB ...`: what the stub game does at that server frame of the map, as in the client scenes (see "The client
  scenes"); with four clients the map's door is entity 5 and a scenario's entities start at 6.
- `expect N STATE at TIME`: the server's record of client N is in that state (`free`, `zombie`, `connected`,
  `spawned`) at that time; `svplay.py` checks it (a client that has no record is `free`).
  `expect N sent "TEXT"`: a connectionless datagram to client N starts with TEXT, and `expect con "TEXT"`: a console
  line holds TEXT, both as the log writes them (`\x0a` is a new line). `expect N gaps`: client N is not held to the
  datagram in every ten server frames (see the scenario's check), and `expect N suppressed`: a `cl N` line of the log
  has `suppress` above 0 (the server held back frames to a client whose rate was too low).
- `net KIND DIRECTION CLIENT POSITIONS`: an impairment of the datagrams of scripted client CLIENT in one direction,
  `c2s` (to the server) or `s2c` (to the client), by their position from 1 (connectionless datagrams count). `net drop
  c2s 1 40` loses the 40th, `net drop s2c 2 30..32` the 30th to 32nd, `net dup c2s 1 80` delivers the 80th twice, `net
  swap s2c 2 70 71` holds the 70th until the 71st is sent and delivers it after that, and `net delay c2s 1 120 by 150`
  delivers the 120th 150 ms after it was sent (`by` is 1 to 60000; a range delays each of them). Up to 64 lines; the
  host applies them where it carries a datagram, and under `--wake events` the next held datagram's time is a wake. The
  bytes of a datagram are never changed. The server log writes an `out` line when the server sends, so a lost `s2c`
  datagram leaves its `out` line, and an `in` line when it reads, so a lost `c2s` datagram leaves none; the next
  datagrams then acknowledge older sequences, and a delayed one is read when it is due.
- `file PATH`: a file the play writes under its game folder (`demos/NAME.dm2`, in the home folder's `.kingpin/main`);
  `svplay.py` requires every play to write the same bytes and puts the file's hash in the hash file.

An input file:

```
svin 1
info "\\name\\bot01\\skin\\male_thug/001 001 001\\rate\\25000\\hand\\0\\fov\\90\\ver\\122"
u 20 angles=0,16384,0 forwardmove=40
cmd "say hello"
wait 500
```

- `info`: the first is the userinfo the client connects with, a later one a userinfo change. `u MSEC field=...`: a
  move command lasting MSEC milliseconds (the names of `usercmd_t`; a field it does not name keeps the last value).
  `cmd`: a string command (`say`, `say_team`, `players`, `score`, `info`, `download`, `nextdl`, `download5` or
  `nextdl2`, with its arguments). `wait MSEC`: nothing is sent. A file holds at least one move; at its end the client
  sends its last move again until it leaves.
- A file whose first line is `oob "TEXT"` is a query client's: it holds `oob` and `wait` lines only, at least one
  `oob`. At its join time it sends each text as a connectionless datagram, in order (the first word is `status`,
  `info`, `ping`, `ack` or `rcon`), and it never connects. A player's file has no `oob` line.
- The reader refuses anything else, and strings with a semicolon or a control character, or with a quote (a `cmd` may
  hold quotes in pairs; `$` is allowed): a scripted client sends only what the engine's client writes.

A scripted client asks for a challenge at its join time, connects, and follows the handshake by the command the server
stuffs at the end of each chunk (`cmd configstrings`, `cmd baselines`, `precache`, and on a map change `changing` and
`reconnect`); after `svc_reconnect` (the server was restarted) it starts again from the challenge. Once the first frame
after its `begin` arrives it sends a move command in each datagram with the two before it, as the engine's client
does, and the move checksum, with the engine's own netchan, move writer and checksum. It acknowledges the frame number
that opens a datagram without a reliable part, and keeps the last one otherwise. It leaves with the engine's three
`disconnect` datagrams. As the engine's client does, it asks again for a challenge, or for the connection, every three
seconds until it is answered (the scenarios so far are answered at once, so it never does).

The scenarios are functions in `server/svscenes.py`; each writes a scenario file and its input files:

| Scenario | What |
|---|---|
| `join_leave` | one client asks for a challenge, connects, follows the handshake, stands for two seconds and disconnects; its slot goes through its zombie time |
| `round_4` | four clients join a second apart and move for thirty seconds in both rooms and through the doorway, one with a chat line; the game spawns, moves and removes entities and slides the door; they leave in turn |
| `map_change` | two clients in the game; the operator types `gamemap` (the clients reconnect on the new spawn count), later `map` (the server restarts and they connect again from the challenge) |
| `round_16` | sixteen clients join a quarter of a second apart and move for nine seconds, four ways; the game spawns seventy entities (forty of them after the clients are in, enough to fill some clients' frames to the datagram's limit), kills one client and respawns it, and removes ten entities |
| `refusals` | a server with two places: a third client is refused (full), a fourth with a wrong challenge is refused, a client that connects again 1.5 seconds after it connected is ignored until it asks again, one that comes back after its place is free is let in |
| `queries` | an address that is not a client asks for the server's status and info (right and other protocol version), pings it and acknowledges it, while a player is in the game |
| `rcon` | an address that is not a client sends remote console lines with the right and a wrong password: a status and a say are run and answered, the wrong one is refused, the console records each |
| `configstrings` | the game changes the level name, a light style and the status bar while one client plays, then a general string, a model and a picture a frame apart as a second client connects, and empties the general string |
| `prints_sounds_effects` | two clients stand in different rooms with the doorway's area portal closed; the game prints at each level, centre prints, sends a layout, plays sounds and spawns explosions to everyone, to the clients that can hear or see the point, and to one client, reliably and not |
| `handshake` | two clients join one after the other and each writes a line with the number of reliable datagrams it was sent from its `new` to its `precache` and a hash of the configstrings and baselines in them: its hash file holds the count and the data hash, so a change to how the server paces the handshake shows as a count and not as other data |
| `userinfo_commands` | one client changes its name, its skin and its rate, says a line to all and to its team, and sends the commands players, score and info; the game stuffs a line into its command buffer |
| `command_text` | a client's command with quotes and `$`: the game is handed the words as the server splits them |
| `console` | the operator runs serverinfo, dumpuser, say, set, sv, heartbeat and kick; the kicked client's place goes through its zombie time |
| `idle` | the game suspends itself on a server with no client; a client connects later, the game wakes and the client plays |
| `serverrecord` | the operator starts a server demo with two clients in the game and stops it later while the game spawns and slides entities and sends an explosion; the demo's hash is in the hash file |
| `downloads` | a client downloads a file a block at a time with `download` and `nextdl`, asks for a name the server refuses and one that is not there, and downloads another file with `download5` and `nextdl2` |
| `loss` | two clients walk while datagrams are lost, repeated, swapped and delayed in both directions, and all the server's datagrams to one client are lost for three seconds, more than the frames the server keeps, while the game changes a configstring |
| `timeout` | the operator sets the timeout to four seconds; one client stops sending, one leaves without a word, one stays; the server drops the first two as timed out |
| `rate` | one client has a rate of 1000 and one the default, both in the near room among twenty moving entities; the server suppresses frames to the first |
| `reliable_overflow` | the game prints forty long lines to one client in one frame, more than a reliable message holds; the server drops it |

## The server log

```
svrec 1
host os=linux arch=x86_64 cc=gcc protocol=32 game=stub wake=every
wake 502 msec=1
oob in 1 "getchallenge\x0a"
oob out 1 "challenge 541333562"
in 1 seq=6 rel=0 ack=5 relack=0 qport=1001 len=25 sha=... move sum=58 last=8 msec=20 buttons=0 ... hex=...
out 1 seq=6 rel=0 ack=10 relack=0 len=36 sha=... hex=...
con "bot01 entered the game\x0a"
frame 9 time=900 realtime=800
version "1.22 x86-64 Sep  5 1999 Linux"
sv state=2 spawncount=42 name="gen_rooms" serverinfo="..."
cs 33 "maps/gen_rooms.bsp"
base 5 modelindex=2 solid=31
e 1 origin=128,128,32 | ed.linkcount=6 ed.areanum=1
x 7
ps 1 pm_type=6 origin=1024,1024,256
cl 1 state=spawned name="bot01" client=1 lastframe=8 ping=1 rate=15000 in=10 out=7
c 9
```

- In the client-state log's form: one record per line, fields by name, floats with `%.9g`; a reader refuses a first
  line it does not know. Lines come in the order things happen.
- `wake`: the virtual time of a wake, written before the first line it causes. The diff and the hashes leave it out:
  the wake schedule decides it.
- The wire: `oob in|out N "text"`, a connectionless datagram from or to client N; `in N`, a datagram the server read
  (its header, its qport, its length, the first 16 hex digits of its SHA-256, the commands it carries: `str=` a string
  command, `info=` a userinfo, `move` the checksum, the acknowledged frame and the newest move command), and its bytes
  in hex; `out N`, a datagram the server sent, the same without the commands.
- `con`: what the server printed, with the home folder written as `~` as in the trace lines, so a path on the console is
  the same in every play.
- `version`: the version in the serverinfo, when it changes. Like the `host` line it is in no hash, so a release does
  not move the hash files; the diff reports it when it differs between the two logs, and `svplay.py` checks that it is
  the version of the tree's `KP_RELEASE`. The `sv` line's serverinfo leaves it out.
- The state, after each wake in which a server frame ran, read from the server's own variables (`sv`, `svs`, the
  game's edicts); each line holds only what changed: `frame` the server frame, its time and the server's clock, `sv`
  the server's state, spawn count, map and serverinfo, `cs` a configstring (its own slot), `base` a baseline, `e` an
  entity in use (its state, then after `|` what the engine keeps on the edict: link count, clusters, areas, bounds,
  solid, named `ed.*`; one that was not in use before is written even if nothing changed), `x` one no longer in use,
  `ps` the player state of a client in the game, `cl` the server's record of a client (its state, name, the scripted
  client at its address, acknowledged frame, ping, rate, suppressed frames, move time left, the netchan's sequences,
  lost datagrams and reliable backlog). Slots count from 1, as the player entities do. `c` ends the frame.
- The game-interface trace, with `--trace on`: `ge NAME fields` a call into the game, written when it is made (a second
  `ge NAME -> fields` line for the exports that return something), and `gi NAME fields [-> fields]` a call the game
  made, written when it returns, with its result after `->`. Every call of both tables is written, with the same
  field names as the log's other lines (`gi trace start= mins= maxs= end= pass= mask= -> frac= endpos= ...`).
  Entities are their numbers (`-` for none), allocations running numbers (`block=#3`), the home folder `~`; never an
  address. Lines before the first wake follow the header.

**The hash file** (`server/hashes/<scenario>.svhash`):

```
svhash 1
scenario sha256=<the scenario file and its input files>
content generated
game stub
reference preset=linux-gcc
set profile=<16 hex> wake=any
wire clients=1 ticks=61 all=<16 hex> per=1:<16 hex> blocks=<4 hex per 10 frames>
state ticks=61 q=<16 hex> ev=<16 hex> blocks=<4 hex per 10 frames>
trace ticks=61 calls=<trace lines> ge=<16 hex> gi=<16 hex> blocks=<4 hex per 10 frames>
file demos/rigdemo.dm2 sha256=<16 hex>
```

- `wire` hashes the datagram lines: all of them, each client's, and those of each ten server frames, so a mismatch
  says where it starts. It is the check that what the clients receive did not change. A datagram that holds the
  server's version text (a status reply) is hashed with `<version>` in its place, so a release or another platform does
  not move it.
- `state`: `q` the state lines, `ev` the console lines, `blocks` both per ten frames.
- `file PATH sha256=`: one line for each `file` line of the scenario (a `serverrecord` scenario has one), the first 16
  hex digits of the SHA-256 of the file every play wrote.
- `trace` hashes the game-interface trace: `calls` the number of its lines, `ge` the calls into the game, `gi` the
  calls the game made, `blocks` all of them per ten frames. GCC and Clang give the same.
- `set` names the server profile (`svplay.py`'s `SERVER_PROFILE`: `sv_uptime 0`, the timeouts, `sv_reconnect_limit`,
  `sv_enforcetime`, whatever the defaults are), and `wake=any`: both wake schedules give these hashes. GCC and Clang
  give the same file; there are no `raw` lines.

The numbers that are random in a real server repeat in a play: the spawn count comes from the server's generator,
which the host seeds with `sv_seed 1`, and the challenges from the system's random source, which the host's system
layer gives as a fixed sequence.

A scenario's check: it is played twice under `--wake every`, once under `--wake events` and once more under
`--wake every` with `--trace off`, each time in a new home folder. Every play must end without an error and meet the
scenario's `expect` lines; the two plays under the same schedule must give the same log; each client in the game must
have been sent a datagram in every ten server frames (but a client with an `expect N gaps` line); the two schedules must give the same hashes; the play without
the trace must hold no trace line and give the same `wire` and `state` lines as the others (the trace changes nothing
the server does); and the hashes must be the hash file's. A scenario plays in well under a
second.

```
python3 tests/server/svplay.py scenarios --kphost build/linux-gcc/tests/host/kphost \
  --game build/linux-gcc/tests/host/game --out /tmp/scenarios [--only round_4] [--hashes tests/server/hashes [--bless]]
```

| Command | What |
|---|---|
| `scenarios --kphost EXE --game DIR --out DIR [--hashes DIR [--bless]] [--only A,B] [--explain] [--max-seconds S] [--game-library FILE]` | checks the scenarios; `--bless` writes the hash files once the checks above hold; `--game-library` plays them against that game library (`kphost --game-library`) |
| `scenario NAME`, `scenario --names` | prints a scenario's files, or the scenarios' names |
| `explain --kphost EXE --game DIR --scenario NAME --hashes DIR --out DIR [--wake every\|events] [--commit REV] [--rules FILE] [--normalise]` | plays the scenario in `kphost` built at its hash file's commit and in `EXE`, and compares the two server logs (`cldiff.py`), normalised with `--normalise` |
| `wakes --kphost EXE --game DIR --out DIR [--only A,B]` | plays each scenario under both wake schedules and compares the two logs |
| `hashes LOG... [--normalise]` | prints the `wire` and `state` lines of server logs, normalised with `--normalise` |

`cldiff.py` compares two server logs as it compares two client-state logs, with these keys: `field cl.rate`, `field
ps.origin`, `field sv.spawncount`, `event con`, and for the datagrams `in hex`, `out len`, `oob out text` (the report
names the client, `out 2.len`, and for the bytes the first that differs, `byte 11: 3a in A, byte 11: ed in B`). Its
verdict ENCODING means that datagrams differ while the state and the console do not: the server said the same thing
another way. Like DIFFERENT, it fails `explain` and `wakes`.

A change that moves only the challenges or the spawn counts (another seed, another random source) changes the wire
wherever they appear: the challenge reply, the `connect` line that gives it back, `svc_serverdata`, the commands with
the spawn count that the server stuffs and the clients send back, and each move's checksum byte, which the client
computes from the datagram's sequence number and its challenge. `cldiff.py A B --normalise` (and `--normalise` of
`explain` and `hashes`) compares the logs with the challenges and the spawn counts replaced by symbols (`<c1>`, `<s1>`,
numbered in the order they appear) and each move's checksum byte by `<sum>` where it is the byte the client's challenge
gives; lengths and hashes are those of the bytes with the symbols. Two such logs are SAME normalised.

Adding a scenario: a function in `server/svscenes.py` with the `@scenario` decorator, whose docstring says what it
does, then bless it on `linux-gcc` and check it on `linux-clang`. A scenario has `maxclients` (the door is entity
`door`, the first entity it spawns `first`), `set (name, value)` for the server's settings, `file (path)` for a file the play writes, and its clients from
`client (join, leave, options=(...), query=False, rate=...)`: the options are the client line's (`challenge=wrong`,
`rejoin=T`, `silent`, `handshake`), a query client's file holds `oob (text)` and `wait (msec)` lines only, and a
player's holds `move`, `cmd` and `wait`. A pull request that changes a hash file says which
keys changed and why, from `svplay.py explain`. `ctest -L server` runs the scenarios and the diff's tests.

## The real engine

The host compiles the engine's sources with its own system files; `host.engine_demos` checks that the engine itself,
`kingpin.exe`, makes the same renderer calls for the same demo. On Windows `KP_BUILD_TESTS` builds the null renderer
as a library, `ref_null.dll`, and `play.py engine` plays each demo in `kingpin.exe` with it in place of `ref_gl.dll`:

- from a new folder in the system's temporary folder, which holds a copy of `kingpin.exe` with its `SDL3.dll`, the
  null renderer as `ref_gl.dll` (the engine always loads that name) and the demo; the engine's `basedir` is that folder (it writes its
  config and the digest to its `main` folder), and `cddir` is `KP_GAME_DIR`;
- with the host's frame time (`fixedtime 10`: each frame is 10 milliseconds of game time, however long it takes), no
  frame rate limit (`r_maxfps 0`), no sound or CD device (`s_initsound 0`, `cd_nocd 1`), no socket (`noudp 1`), the log
  off the console as in the host (`con_loglevel warn`), the console log written as it goes (`logfile 2`), the demo
  ending at its end as in the host (`cl_demowait 0`), and `null_digest digest.txt`; `play.cfg` runs `demomap`, then
  sets `nextserver quit`, so the engine quits at the demo's end as the host does. The null renderer accepts the
  engine's SDL3 window offer (`REFEX_HOST_SDL`) and opens no window.

A demo passes when two plays reach its end (the engine's exit code is 0) with the same digest from the first frame that
draws the world, and that digest is the hash file's `digest` line (made by the host) in every field, but for the fields
`host/engine.rules` names for the demo, one line each: `DEMO FIELD... # reason`. A rule that a play does not need is
reported as stale. The `calls` section is not compared: it carries the client's floating-point results, which may
differ between compilers; the report says which host environments' `calls` hash the engine's equals. The engine's own clock is the system's, so what the client times by it
can differ from the host's too: the console's cursor before the first world frame (which the digest leaves out), and in
a demo with printed messages, how many frames a notify line stays (`con_notifytime`). `KP_GAME_DIR` must be a short path
without spaces or characters outside ASCII (the engine refuses a `cddir` of more than 112 characters, and its command
line splits at spaces). The console log of each play is in
`build\<preset>\tests\host\out\engine\<demo>\play<n>\console.log`. A play that is not over after ten minutes (an error
box waits for an answer) is ended; CTest gives the whole test an hour.

```
cmake --preset win64 -DKP_BUILD_TESTS=ON -DKP_GAME_DIR=D:\Kingpin -DKP_DEMO_DIR=<the folder of kp-bench's demos>
cmake --build --preset win64
ctest --test-dir build\win64 -R host.engine_demos --output-on-failure
```

The hash files are made by the host on Linux. To compare one demo's digests in full, play it in both and hand the two
digest files to `play.py digests A B`; it lists, for each section, the frames that differ. The generated demo is checked
the same way: copy it from a Linux build (`tests/host/out/generated/record/home/.kingpin/main/demos/generated.dm2`),
write the generated content with `tests\replay\run.py content DIR`, and run `play.py engine --generated --game DIR
--demos <the demo's folder> --hashes tests\host\hashes`.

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

The two Windows jobs of `.github/workflows/build.yml` (`win32-release`, `win64`) configure with
`-DKP_BUILD_TESTS=ON`, download the Mesa release above (checked against its SHA-256 and kept in the Actions cache) and
run `ctest` after the build; a failed test prints its output, with the runner's CPU line. They have no game data, so the
retail scenes and `host.engine_demos` show as skipped there. The four Linux jobs (`linux-gcc`, `linux-clang`,
`linux-asan`, `linux-tsan`) configure with `-DKP_BUILD_TESTS=ON` and run `ctest` after the build: the headless test
host's generated demo (with its hash file), the client scenes, the server scenarios, `host.casepath_threads`
and `cldiff.py`'s tests; the retail demos show as skipped. The two sanitizer jobs first limit the kernel's mmap
randomisation to 28 bits, which their runtimes need. When a test fails in `linux-gcc`, the job plays the client scenes
again with `--explain` (it checks out the whole history for that) and attaches the field diffs of the failed ones as the
artifact `client-scene-field-diffs`, and does the same for the server scenarios (`server-scenario-field-diffs`). The
`Python (tests)` job runs the three Python checks on Linux.
