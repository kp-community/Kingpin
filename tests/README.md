# Tests

Two sets of tests, both built with the CMake option `KP_BUILD_TESTS` and run with CTest: on Windows the renderer tests
(below), elsewhere the headless test host (see "The headless test host") and its server scenarios (see "The server
scenarios"). On Windows the option also builds the host's null renderer for the real engine (see "The real engine"), and
the host itself, which plays the server scenarios there on the x86 build with an x86 game library (see "On Windows x86").

The renderer tests check the renderer (`ref_kpc.dll`, `ref_kpc64.dll` on x64) through its interface with the engine, without the game, and without game data except in
the retail scenes, which draw your own Kingpin 1.21 data.
`kpreplay` (in `replay/`) loads the renderer as the engine does, plays a recording of an engine's calls into it (a text
file, one call per line, every structure written field by field; `replay/refrec.h` describes it) and hashes the frames
it is asked for. The recordings are written by a scene generator, on maps, models and pictures that are made when the
tests run, so nothing generated is committed. Each scene checks one part of the interface: the list limits, entity
flags, the animation layer, the model formats, the view, the 2D calls, map changes, the damaged files the renderer
refuses, a video restart, map overlays and image uploads. The retail scenes name the original game's maps, models and pictures and play only when
the tests are pointed at a Kingpin 1.21 folder (see "The retail scenes").

| Path | What |
|---|---|
| `replay/*.c`, `replay/*.h` | `kpreplay`, the host; `sys_win.c` is its Windows layer |
| `replay/run.py` | generates the content and the scenes, plays them and checks each scene's expectation |
| `replay/gen/` | the generated game folder (`content.py`) and the recording writer (`scene.py`); `tiles.py`, `limits.py`, `visgrid.py` and `glassroom.py` make the maps of the `world` group, `lightsroom.py` the map and helpers of the `lights` group |
| `replay/test_bsp.py` | the generator's trigger models (`two_rooms(triggers=, entities=)`) read back from the file (CTest `replay.bsp`, label `selftest`) |
| `replay/drawpaths_check.py`, `replay/refsource.py`, `replay/test_drawpaths.py` | the draw-path map's check against the renderer's sources, and its tests (see "The draw-path map") |
| `replay/scenes/<group>/<scene>.py` | the scenes, one file each, in a folder per group |
| `replay/scenes/__init__.py` | the runner's side: the scene list, `load()` (finds and imports every scene file) and `build()` |
| `replay/scenes/common.py` | what the scenes share: the `@scene` decorator, the room, the view, captions, flags |
| `replay/scenes/retail/data.txt` | the Kingpin 1.21 files the retail scenes read, with their SHA-256 |
| `replay/hashes/windows/` | the picture scenes' hash files, one per scene, for x86 and x64 |
| `replay/hashes/windows-retail/` | the retail scenes' hash files |
| `host/`, `game/` | the headless test host and its stub game (see "The headless test host") |
| `unit/` | the unit tests, one program per unit, with Acutest (see "Unit tests") |
| `downstream/` | the build entry for downstream projects and its example downstream (`downstream/README.md`) |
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

- They need Python 3.10 or later (the standard library only, except for the loader tests: see "The loader tests"),
  which CMake looks for only when `KP_BUILD_TESTS` is on.
  The option changes nothing in the engine or the renderer, and `cmake --install` leaves the tests out.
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
- The renderer tests build on Windows only for now. Elsewhere the option builds the headless test host and all its
  tests instead (on Windows x86 it builds the host for the server scenarios only).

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
- `retail_tommy_flash` draws the tommy gun's firing frame eight times: each muzzle flash picks its type at random, so
  the flash's picture differs between frames.
- `retail_gun_dlight` lights kpdm1's view weapon (the tommy gun, `RF2_DIR_LIGHTS`, `r_directional_lighting 1`) with a
  warm dynamic light on its right, then on its left.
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

A picture scene can also name pairs of shots that must be equal (`same=`) or must differ (`differ=`), in the whole frame
or in a region (see "Adding a scene"). They are checked before its hashes are compared or written, so a picture that
should change and does not cannot be blessed: a failing `differ` refuses the bless.

`kpreplay` also compares each return value with the recorded one: a difference fails the scene whatever it expects.
The entity pose calls are the exception: what `ModelPosePoints` and `SetModelPoseBinding` give is the renderer's and is
not in the recording, so `kpreplay` writes it as `result` lines instead (below).

A hash file is `refhash 1`, the header of the play that blessed it (see "kpreplay") and one line per saved frame:
`shot <n> <w>x<h> frame=<the first 16 hex digits of the SHA-256 of its RGB rows> tiles=<4 hex digits per 32x32 tile>`
(the tiles' 16-bit FNV-1a, rows from the bottom). A hash file without frames fails.

A hash file (and a play's `shots.txt`) may also hold `result` lines, one for each entity pose call that gives a result,
in the order of the calls: `result ModelPosePoints <model> frame=<frame>,<oldframe>,<backlerp> with=<models> -> <0|1>`
with, when it gave the points, their handle (`first`, `same` or `new` against the model's last query), count, pieces,
frames, joins, box and points per piece; then `result join <i> a= b= pairs= centre=` for each join (centres with three
decimals, so that x86 and x64 write the same file); and `result SetModelPoseBinding <model> <handle> <points> <rule> ->
<0|1>`. `run.py` compares the play's list with the hash file's, in order: any difference fails the scene. A bless
writes them as the renderer gave them, so read them before committing a hash file.

A frame that differs is reported with the number of 32x32 tiles that differ. When the play's environment (GL renderer
and version, llvmpipe settings) is not the hash file's, both are printed too; a play starts with a line that names the
CPU and its features that change the code llvmpipe compiles.

## run.py by hand

`replay/run.py` is what CTest runs; its commands also work by hand (`python tests\replay\run.py ...`):

| Command | What |
|---|---|
| `content DIR` | writes the generated game folder (`DIR\main`) |
| `scenes OUTDIR` | writes the recordings (`OUTDIR\<scene>.refrec`, `.refrec.blob`, `.shots`) |
| `play --kpreplay EXE --renderer DLL --game DIR --scenes OUTDIR --hashes DIR [--out DIR] [--only A,B] [--gl-driver DLL] [--set NAME VALUE]... [--pictures] [--show-window] [--bless] [--gl-audit] [--gl-core] [--retail-game DIR --retail-hashes DIR [--data any]]` | plays the scenes and checks them |
| `list [--names]` | the scenes, their expectations and what each sends (`--names`: name, expectation and data, `generated` or `retail`) |

`play` exits with 0 when every scene passed or was skipped, 77 (CTest's `SKIP_RETURN_CODE`) when every one was skipped
and 1 when one failed.

For example, to look at one scene of a `win32-release` build (CTest has made the game folder and the recordings):

```
set B=build\win32-release
python tests\replay\run.py play --kpreplay %B%\tests\kpreplay.exe --renderer %B%\ref_kpc.dll --game %B%\tests\replay\game ^
  --scenes %B%\tests\replay\scenes --hashes tests\replay\hashes\windows --gl-driver C:\mesa\x86\opengl32.dll ^
  --only view_areabits --pictures
```

`--pictures` also writes the saved frames as `kpshot_<n>.tga` beside `shots.txt` (`<out>\<scene>`, by default
`replay-out\<scene>`). `--set NAME VALUE` gives a cvar another value than the recording's. `--gl-driver` is the OpenGL
library the renderer loads; its folder goes on `PATH` for the libraries beside it.

A scene plays in `<out>\<scene>`. The renderer's files are written below it (`gamedir\scrnshot\kingpin000.tga`, the frame
trace), and the renderer cuts a path at 127 characters, so a scene whose path would be longer plays in a folder with a short
path under the temporary folder instead; with `--pictures` or `--bless` its folders are copied back to `<out>\<scene>`, and
the others are removed when the scene has passed.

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
- A saved frame is taken by the renderer's own `screenshot` command, which `kpreplay` keeps when the renderer registers
  it: `screenshot_format` is `tga`, `screenshot_quality` 0 and `screenshot_name` 0 whatever the recording holds, so the
  command writes `<out>\gamedir\scrnshot\kingpin000.tga`. `kpreplay` hashes the picture in the file, deletes the file
  (the command stops at 1,000 names) and, with `--pictures`, writes it as `kpshot_<n>.tga`. The frame is what the
  command reads, so the command's own read is tested too.
- `--mark-undrawn` fills the screen with magenta before each `BeginFrame` (the bless's third play, see "When a picture
  changes"): a pixel the renderer does not draw in a frame shows magenta in it. The colour mask, clear colour, draw
  buffer and scissor test are put back as they were.
- `<out>` also gets `replay.log` (what the renderer printed, the mismatches) and `gamedir\` (the renderer's
  `FS_Gamedir`).
- Exit codes: 0 played as recorded, 1 a return value or a file differs from the recording's, 2 usage, 3 a fatal
  `Sys_Error`, 4 an `ERR_DROP` the recording does not have, 5 the renderer's `Init` failed, 6 a fault, 7 skipped (the
  game folder holds other data).

## The GL checks build

The renderer's test-only GL state checks are in a build of their own, never shipped: the CMake
option `KP_GL_CHECKS` (OFF by default), set by the presets `win32-glchecks` and `linux-gcc-glchecks`; it defines
`KP_GL_CHECKS` for `ref_gl` only. Its renderer logs `...gl checks build, context: core|compatibility` when it starts, and
`run.py` refuses to run `--gl-audit` or `--gl-core` with a renderer that does not.

- `play --gl-audit` plays the scenes as usual and fails one whose log has a `gl audit:` line (the renderer's state checks and
  the report of a fixed-function call made outside a legacy bracket). Hashes are compared as usual.
- `play --gl-core` plays them with `KP_GL_CORE=1`, which makes the window adapters ask for an OpenGL 3.3 core context with the
  debug flag; every driver error is logged as `gl debug: type=error ...`. `replay/gl-core-clean.txt` lists the scenes that
  draw with no GL error in it, one name a line: such a scene fails on a GL error or when its play exits with an error; any other
  scene is reported with its count of error lines and never fails. A clean picture scene's tiles that differ from its hash
  file are reported too (`tiles changed: N of M`, summed in the `gl core:` line at the end of the run), also without failing: the core
  profile's pictures have no hash files of their own. Neither flag blesses.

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

A picture scene fails when its replay log says the renderer did not use a file or a line of one (an overlay or a
replacement refused, a .props file or key rejected or ignored; `REFUSAL` in `run.py` lists the wordings): the picture
would show the fallback, and its hash would prove nothing. A scene that draws a fallback on purpose names the refusal
as the log says it, `refuses="hires/models/gen/hiresbad.mdx rejected"`; any other refusal still fails it.

A picture scene can also check what the renderer says about the frames, besides their pictures: `counts={FRAME: {NAME:
VALUE}}` the renderer's frame-trace counters of a world frame (FRAME counts world frames from 1 after each
`BeginRegistration`, as `shots` does; the names are `COUNTERS` in `run.py`: `batched`, `draws`, `immediate`, `style`,
`uploads`, `shader`, `shader_entity`, `overlay`, `light_passes`, `light_cells`, `sprites`), `logs=[TEXT, ...]` lines that the replay log must hold, in this order,
`same=[(A, B), ...]` pairs of shots whose pictures must be equal, and `differ=[(A, B), ...]` pairs that must differ.
Either takes a region as a third item, `(A, B, (x0, y0, x1, y1))` in pixels from the top left: `same` then holds when
every whole 32 x 32 tile inside it is equal, `differ` when at least one is not. A region is for a frame in which
something else moves; otherwise the pair compares whole frames. A `differ` pair with a public issue number as its fourth
item, `(A, B, region or None, "#123")`, is a known failure: it passes while the two are equal, and fails with "fixed:
remove the issue mark #123" once they differ. The tile hash is 16 bits, so a region `same` misses a real difference in
one tile once in 65,536. The counts are written in the scene as numbers
worked out from what the map holds and the rule of the renderer the scene is about, with the working in its docstring; a
scene whose counts are not worked out says nothing about the renderer. A scene with `counts` makes the renderer write its
frame trace (`r_frametrace`, set in the recording before the first frame, and it only reads); the renderer cuts a path at
127 characters, so a scene with `counts` whose output folder's path is long plays in a folder with a short path in the
temporary folder (`kpr<number>\<scene>`) instead.

A scene with `game="effects"` plays on a second generated game folder, a copy of the first with a
`sprites/effects.props`. The renderer reads that file at `SetEnvironmentMap`, which the engine sends for every map, so
in the first folder it would change the effects of every scene that sends it.

A scene calls `gen/scene.py`'s `Scene` in the order an engine would: `start()`, registration, frames. The engine side is
fixed: 640x480 (`gl_mode 0`), windowed, the clock from the frame times (`timeGetTime` and the performance counter fed
per frame, `r_sfx_gametime 1`), all areas visible, all light styles at 1 unless the scene changes them. The generated
maps are two box rooms (`gen/bsp.py`): room A (x 0..256) and room B (x 256..512, sky ceiling, water at z 24) share a
wall with a doorway and a window, and the door is the inline model `*1`; y and z run 0..256 and 0..128.
`two_rooms(triggers=[(mins, maxs), ...], entities=text)` adds one face-less inline model per box after the door (`*2`, `*3`, ...; with
`padding=n` the door is `*(1+n)` and they follow it), for a game library's trigger entities: its head node leads only to an
empty leaf, and `entities` is appended to the entity lump, where the caller names the models (`"model" "*2"`). A box outside
the rooms or over the door (x 248..264, y 96..160) raises `ValueError`; with neither argument the map is unchanged.

The entity pose calls (`ref_gl/rpose.h`): `frame(..., poses=(poses, references))` sends `SetEntityPoses` before the
frame (`Scene.entity_poses`; the `pose`, `pp` and `pref` lines are its poses, pieces and references), and an entity
follows reference k with `anim = RPOSE_HANDLE + k`. `pose_points(model, frame, ..., with_=[...])` sends
`ModelPosePoints`, and `pose_binding(model, rule, handle=, points=)` sends `SetModelPoseBinding` built from the model's
last query: the handle and point count are numbers, or `@` (what the query gave) and `@+1` (one more, to be refused);
the rule is `own`, `zblend` or `null`. Both write `result` lines into the hash file. The `pose` group holds these
scenes. A scene whose picture must be another's (a refused pose draws as unposed) names it with
`same_as="<scene>"`: the other scene sorts before it, and `run.py` fails a play or a bless whose frames differ from that
scene's (its play in the same run, else its hash file).

The next build picks the scene up (CMake configures again and makes its test); `ctest` alone does not. `run.py` refuses
a scene file it cannot load as a scene: one directly in `replay/scenes/` or deeper than a group folder, one in a folder
without `__init__.py`, one without a `@scene` function of its name, or one whose name another scene has.

## The draw-path map

The renderer draws a face by one of several paths, chosen by its surface flags, by the entity that draws it and by
settings: the opaque pass with two texture units, alpha-tested fences, the translucent chain, warped faces, the world
shader. A picture scene only pins what it draws. A path that no scene reaches is not tested, and a picture that should
change between two shots, but does not, can still be blessed. The draw-path map
(`replay/gen/drawpaths.py`) names the paths and holds each one to an assertion:

- `KINDS`: every surface kind, each a panel of a 7 x 4 grid on a wall (`gen_kinds`, made by `gen/kindwall.py`), still
  or animated through two pictures of different colours. A face's pictures follow the world's frame (twice the time) or
  its entity's frame; Quake II's translucent faces keep their first picture, and `SURF_FLOWING` scrolls warped faces
  only. Two kinds of the translucent chain reflect the sky (`trans33_reflect`, `fence_border_reflect`): the window
  reflection is drawn first and the face over it at the same depth; if the reflection hid the face, the panel would
  not change with its dynamic light and that `differ` pair would fail. On the board the same kinds draw no
  reflection, because only the world walk lists the faces that reflect.
- `DRAWERS`: the world, the board (inline model `*1`, the same panels drawn as an entity: plain, `RF_TRANSLUCENT` and
  `RF2_SURF_ALPHA`) and four alias models (`ALIAS_MODELS`: opaque, translucent, alpha-tested, lerping) over a floor
  patch with light style 1.
- `SETTINGS`: one factor against the defaults each (fog, `r_worldshader 1`, a map overlay, bloom, `gl_monolightmap L`),
  each with what proves it acted in its scene: a log line, a frame-trace counter, or a toggle shot that must differ.
  `gl_monolightmap` is set before the renderer restarts and loads the map, because the lightmap pages take their
  format when the map loads. A setting says why it leaves out a drawer or the dynamic lights.
- The scenes `drawpaths_<setting>` (`replay/scenes/drawpaths/`) play each drawer's shots: a warm-up, then one change at a
  time (the animation's frame, the time, light style 1, a dynamic light in front of each panel). `drawpaths.plan()`
  gives the shots and `drawpaths.assertions()` the `differ` and `same` of every panel between two shots: a panel must
  change when what changed alters it, and must not otherwise.
- `drawpaths_switches` proves the renderer's picture cvars (`gen/drawcvars.py`). For each base of `SWITCH_BASES` (the
  wall; the wall with the frame cleared first; the wall with bloom; the alias models; the lit alias models; the wall
  under a screen blend and a 2D picture) it plays the base's shot, then one shot per cvar with that cvar alone changed,
  which must differ from the base's, then the base's shot again, which must equal it.
- `KNOWN`, and a cvar row's issue: a failure that has a public issue. Its pairs are expected to be equal until the issue
  is fixed, and the scene fails once they differ (see "Adding a scene").

Each cvar the renderer registers has a row in `gen/drawcvars.py` with one role: `picture` (it changes what a frame
draws; a shot of `drawpaths_switches` or a scene that sets it proves it), `setting` (a row of `SETTINGS`), `load` (read
only when a map, model or image loads or the video restarts; not asserted), `outside` (it changes the picture only with
content the generated maps lack; not asserted), `output`, `diagnostic`, `unused` or `engine`.

`python tests\replay\drawpaths_check.py check` (CTest `replay.drawpaths`) holds the map against the renderer's sources,
read as text (`replay/refsource.py`), and fails when:

| Failure | What to do |
|---|---|
| a `SURF_` flag that a `ref_gl/*.c` file reads is in no kind and no `FLAG_ROLES` row | add a kind to `KINDS`, or a row that says why no panel is needed and which scene draws it |
| an `RF_` / `RF2_` flag that is read is in no drawer and no `ENTITY_FLAG_ROLES` row | the same, with `DRAWERS`, `ALIAS_MODELS` or `ENTITY_FLAG_ROLES` |
| a face's picture is taken without the animation | add the function to `PICTURE_PICKS` with the reason, or draw through `R_TextureAnimation` |
| a cvar the renderer registers has no row in `drawcvars.CVARS`, two of its registrations disagree, or its row's default is not the registered one | give it its role and the registered default |
| a `picture` cvar has no proof, or its proof scene is missing, has no `differ` or does not set it | add a shot to `drawpaths_switches` or name the scene that sets it |
| a `setting` cvar that no `SETTINGS` row sets, or a setting's cvar whose role is not `setting` | make the role and the table agree |
| "review the draw-path map's setting": a setting's cvar is gone, its default changed, or a value it sets changes nothing | check that the setting still means what its scene draws, then update the rows |
| a setting without a proof, or whose `proof.toggle` is not one of its toggles | give it a log line, a counter or a toggle |
| a `drawpaths_*` scene does not declare what `drawpaths.assertions()` and `drawpaths.proof()` give it, or is no setting's | make the scene take them, or add its setting |
| an issue mark is not filed (`#?`) or not `#<number>` | file the issue and put its number in the row or in `KNOWN` |
| a row names a flag, cvar, function or scene that is gone | remove the row |

A composite define (`SURF_SEE_THROUGH`, `SURF_HIDDEN`, `RF_SHELL_MASK`) counts as a read of its members; a kind covers
a flag by name (the map's texinfo flags that `ref_gl/gl_model.h` defines are listed in `RENDERER_TEXINFO_FLAGS`).
`python tests\replay\drawpaths_check.py table` prints the map: each cell (subject, drawer, setting, change) with its
scene, shots and status: asserted, known (with its issue), drawn (its hash alone holds it, with the reason) or n/a
(with the reason); then the flag roles, the picture picks and the cvar rows. `replay/test_drawpaths.py` (CTest
`replay.drawpaths_selftest`) tests the check's rules, and that every setting, drawer and subject has a cell or a reason.

A new kind, drawer, setting or switch changes the drawpaths scenes' frames: bless them (see "When a picture changes").
The map does not see a path chosen by something other than a flag, a cvar or a picture pick (a property of a picture, a
`.props` key, a model format), pairs of non-default settings, chains of more than two pictures, real drivers, or
sprites, beams, particles and 2D, which have their own scenes.

## The world limits

The scenes of the group `world` put the renderer's world tables at, and past, the limits the original game and this
renderer once had, and pin what it does there; the tables are now sized from the map, so each of those maps loads and
draws whole: the lightmap pages (126 to 130 pages in a map, and 300 with a model and a picture registered after the map
and drawn again on the next map, `world_pages_300`; the widest and the tallest lightmap 1.21's page takes; two lightmaps larger
than its page and light block, on a page the map sizes, `world_lightmap_large`; a map overlay whose
pages make 128 or 129), the buckets of a draw set (2,047 to 8,193 pairs of texture and lightmap page, on the
page program (r_worldshader 0), the world shader's two sets and a brush entity), buckets of 4 MB and 8 MB of indices
and just over (up to 699,051 triangles, each bucket one draw from the index buffers made when the map loads), inline model 1,023 and `*1024`, and 65,536 leaves and clusters (the visibility rows the
renderer decompresses and merges). The maps at the limits the QBSP layout lifts (`gen/content.py`'s `LIMIT_MAPS`: `gen_chain`, a node chain
1,506 deep; `gen_deep`, 131,078 deep; `gen_areas`, 3,001 areas in the QBSP layout; `gen_areas_i`, 301 areas, and
`gen_areas_o`, 130 areas with 256 area portal records, in the IBSP layout; `gen_polys`, a 200-edge sky face and warped face;
`gen_luxels_i` and `gen_luxels_o`, in the IBSP layout, one lit face of 31 x 28 luxels, one more than the original game's renderer holds, and one of 51 x 17, the most it holds;
`gen_models300` (`ROOMS`: the two-room map with 299 empty inline models before the door, which is `*300`, and a second brush
entity of class `gen_brush` on `*254`, which has the door's faces too: past protocol 32's 256 models, for wide tables; the generated names of `_many` go with it: `models/gen/many/c000.md2` to `c599.md2`,
`sound/gen/many/w000.wav` to `w499.wav`, 500 silent 8-bit WAVs, more than the 383 sounds protocol 32 holds, and
`pics/gen/many/p000.tga` to `p899.tga`);
`gen_wide`, a corridor 80,000 units long in the QBSP layout, x from -40,000 to 40,000, 256 wide and high under a sky,
with a pillar against its y = 0 wall every 2,048 units, for wide movement; `gen_farwater`, a room at x = 30,000 with a
warped water floor) have the scenes `world_chain`, `world_deep`, `world_areas` and `world_polys`; `world_far_corridor`
looks along `gen_wide` to its far end wall, 79,000 units away (the far plane and the sky box follow the map's size), and
`world_far_water` at `gen_farwater`'s water (a warped face's range follows the map's bounds); `world_zline` walks a line light along `gen_chain`'s 1,500 planes, and
`world_areabytes` gives the renderer the area bits' length the four ways `ref_ex.h` allows (one byte, two; 0, the
original 32; below 0, none). The map's hunk is sized from the map's counts: `loader.worst.map_hunk` loads 51 MB of
polygons. `world_modulate_huge` draws a floor lit white at `gl_modulate` 1e5, 1e8 and 1e12: all three frames are
fully bright and the same (a lightmap's combined light stops at 2^24). `gen_warpsky`, `gen_warpsky_sky`,
`gen_warpsky_far`, `gen_warpsky_all` and `gen_warpsky_ovl` (`plate_map`: one room whose faces are axial plates, on its
walls or free inside it) are `world_warp_sky`'s: water with `.props`, a reflecting warped floor, translucent warped
faces, moved brush entities with warped tops, the sky box from inside, water far from the origin in fog, a room of
warped faces only, and translucent brush entities under an overlay's water. `world_overlay_entity_order` puts
translucent entities about the same overlay water, across the edge between its two triangles, and `gen_warpsky_ovl2`
(the same room, its overlay with a still water layer over half of the water) holds one between the two layers.
`world_overlay_sloped_water` puts a translucent slab under each of the two sloped water sheets of `gen_ovl_slope`'s
overlay (`gen/ovlslope.py`). The overlay loader gives the sheets' triangles slightly different planes, and the overlay
has a thin layer 1/8 unit over the first sheet. The generator computes the sort keys as the renderer does and refuses
to make the content if a view would not show the fault it tests for.

`gen/tiles.py` makes the maps: up to three walls (planes at x = d, 2d and 4d, the camera at the origin looking at them),
each a grid of cells, a tile (a face) in a cell; a tile's lightmap has the size of its kind (30 x 16 luxels: 32 to a
page, 15 x 16: 64, 15 x 8: 128, 2 x 2: 4,032) wherever the tile is, and one of 17 flat colours, so that a tile on the
wrong page or at the wrong place on it shows another tile's colour. Tiles are queued in node order (the nearest wall
first), then in face order, and the lightmap pages fill in face order: the order of the walls and of the faces in the
lump are chosen separately. `gen/limits.py` lists the maps; the counts in a scene follow from what it says there.
`gen/visgrid.py` makes the maps of 65,536 leaves: the leaves are the cells of a 256 x 256 grid, a few bars on the top node
are each listed by one leaf, and which bars a frame shows is which leaves the row of its cluster, merged with its probe's,
makes visible.

Things to know when reading a count: the first frame of a map in which a surface is drawn rebuilds its lightmap and
draws it one at a time (a frame of `immediate` and `style`); on the world shader a surface whose style the shader has
not brought up to date (the shader path never does) is taken by the shader every frame, so a map with an overlay, which
forces the world shader, has no plain frame; a style changed on the page program (r_worldshader 0) rebuilds each tile's
own part of its page (`uploads`) and draws the tile one at a time; a bucket is one draw (`draws`), whatever its size:
its surfaces' triangles are runs of the index buffers made when the map loads. A scene whose frames could leave pixels
undrawn sets `gl_clear`, so that they show the clear colour, which a bless requires of every pixel.

The scene builder's `frame()` takes `areabytes` (the length the host gives, when it is not that of `areabits`) and
`kp_ext` (the dynamic lights' `kp_ext`, in their order; a light without one has 0, as before). A map that the driver
cannot give video memory for is refused (`loader.ref.bsp_render`, `bsp.vram.*`: `kploader`'s OpenGL reports
`GL_OUT_OF_MEMORY` from a case's `vram` texture image on, or from its `vrambuf` buffer store on), and the same map then
loads.

## The BSPX light grid

A map compiler can write a light grid in the BSPX directory after a map's lumps (the lump `LIGHTGRID_OCTREE`,
`ref_gl/gl_bspx.h`): the map's light at the points of a 3D grid, which the renderer lights models by instead of the
lightmap under them. `gen/bspxlight.py` encodes the lump (`lightgrid_octree()`, the one encoder, which the loader cases
use too) and makes the maps of the scene `world_lightgrid` (`maps()`, which `gen/content.py` writes): the two-room map
lit dark (40) with no water or sky, so that nothing in view changes with the time, with a grid bright at the model
(`gen_lgrid`), the same with the model's block occluded (`gen_lgrid_occl`), a grid of a blue and a red row 128 units
apart (`gen_lgrid_mix`), and no grid (`gen_lgrid_none`). Its frames: the model bright with the grid, with
`r_directional_lighting` 0 and 2 (the floor term); dark without it, at 0 and 2; dark with the occluded grid, which must
give the frame of the map without one (`same=`); and three models, at the red row, halfway (lit by the mix of the two)
and at the blue row. The lump's checks, its layout and the lookup are tested on their own (`unit/test_bspx.c`); the
loader cases are `BSP-BSPX-01` (`cases/bsp_render.py`, with the reference decoder `formats/bspx.py`, see "The loader
tests").

## BSPX fine lightmaps

A map compiler can also write a second, finer lightmap for each face (the lump `DECOUPLED_LM`, `ref_gl/gl_bspx.h`: a
record for each face with its size in luxels, the offset of its samples in the lighting and two rows that place it on
the face). A face whose record fits draws its fine lightmap in place of its 16-unit one, through the same frame: the
face's `texturemins`, `extents` and `samples` become the fine lightmap's, and its axes come from `R_LightmapVecs`
(`ref_gl/gl_model.h`), so every reader of the frame (the polygon's lightmap coordinates, the world shader's axes,
dynamic lights, light paint and the light point under a model) reads the fine lightmap. `r_finelightmaps 0`, or a map
overlay, keeps every 16-unit lightmap. `gen/bspxlight.py` encodes the lump (`decoupled_lm()`) and makes the maps of the
scene `world_finelightmaps` (`fine_maps()`, a box room whose wall in front of the view and floor have lightmaps of
their own, the other faces flat grey): `gen_finelm`, the wall's fine lightmap a checkerboard of 4-unit luxels and the
floor's red and blue halves of 8-unit luxels, on world axes as a compiler lays them out, over grey 16-unit lightmaps;
`gen_finelm_none`, the same file without the lump; and the twins, `gen_finelm_twin_a` (16-unit lightmaps of a pattern,
no lump) and `gen_finelm_twin_b` (grey 16-unit lightmaps and fine lightmaps of twin a's samples at 16 units a luxel on
the texture's axes). Its 22 frames, each with a model on each half of the floor and each on the page program
and on the world shader (`r_worldshader` 0 and 1): `gen_finelm` (the models take the colour under them: the light
point reads the fine lightmap); `r_finelightmaps 0` and the map loaded again, all grey, which must give the frames of
`gen_finelm_none` (`same=`, two pairs); `gen_finelm` with a dynamic light and with a light-paint stroke, which must lie
on the fine luxels; and each twin plain, with the light and with the stroke, where twin b must give twin a's frames
exactly (`same=`, six pairs): every reader of the frame gives the same numbers through `R_LightmapVecs` as through the
texture's axes. The records' checks are tested on their own (`unit/test_bspx.c`); the loader cases are `BSP-BSPX-02`
(`cases/bsp_render.py`, `fine_lightmap_cases()`, with the reference `formats/bspx.py` `fine_face()`): a good lump on
two faces, a lump one byte short or long, each way a record does not fit (on each face, or on one for the large
ones: past the lighting, a size of 0, wider than a page, a row that is not a number, a vertex a luxel and a bit off,
an offset of -1, a sky face), the widest lightmap a page holds, a count of luxels past an int, a coarse lightmap of
32-unit luxels smaller than the 16-unit one (a reader left on the 16-unit size reads past it), `r_finelightmaps 0`, a
light grid beside it, and a map overlay on the QBSP twin. kploader's map report has no field of its own for them: a
face that takes its fine lightmap reports the fine lightmap's offset, `texturemins` and `extents`.

## The translucent faces and the lightmap page formats

`gen/glassroom.py` makes `gen_glass`, a room near the origin that the scenes look into along +x. On one plane it has a
row of lit faces of the translucent chain that reflect the sky (a trans33 and a trans66 pane, a blended face, a fence
with a transparent border and one whose `.props` sets its cutoff) and, below them, a row of opaque lit panels (four
textures, a panel for a dynamic light and one with light style 32). The far wall has a sky window. Inline model `*1` is
a glass box whose face towards -x is a translucent sky face; `*2` is a plain lit box. `world_alpha_reflect` draws the
reflecting faces at the defaults and with one change each: a dynamic light, light style 32 off, `gl_lightmap 1`,
`gl_saturatelighting 1`, `r_fullbright 1` (each pane must differ) and real fog (the frame must differ), with translucent
models in front of and behind a pane and `*1` translucent and turned. `world_reflect_behind` puts `*2` behind the
trans33 pane, behind the fence and beside the panes: the window reflection must not hide what is behind a pane.
`world_monolightmap_pages` draws the room with each `gl_monolightmap` format (`0`, `L`, `I`, `A`, `C`, the renderer
restarted before each but the first) and `*2` translucent in front of the sky window: as it is, with a dynamic light,
with light style 32 off, with `gl_lightmap 1` and with `gl_saturatelighting 1` (`*2` left out of both); format `A`,
whose pages read black, also with `gl_lightmap 1` and `*2`, and format `I` with `gl_saturatelighting 1` and `*2`.

## The scene lights' hall

`gen/lightsroom.py` makes `gen_lights`, the dim hall of the `lights` group (the scenes that show and check the scene
lights, `SetLights`): a pillar, a fence, a glass pane, a floor patch with a second light style, a panel whose texture's
`.props` asks for a highlight, and the brush entities `*1` (glass) and `*2` (opaque). Its baked light is low, so a scene
light is what shows. `enter ()` registers it and ends with one frame that is not saved, because a map's first frame
draws every face one at a time, a level apart in some pixels from the later ones: a scene's `same` pairs and `counts`
use frame numbers one past the numbers in its docstring. `light_passes` and `light_cells` count the frame's scene light
passes and shadow cells, and a pass is prepared for each light whose box is in view, not by its reach.

## The headless test host

`kphost` (in `host/`) is the engine's client and server in one program, with no window, no sound device and no network,
on a clock that moves only when the host says so, so two runs are the same. It compiles the engine's own sources (the
`KP_ENGINE_SOURCES` list of the top-level `CMakeLists.txt`) with its own system files in place of the platform's, and
with a fixed release, `KP_TEST_RELEASE` (1.99.0, set in `tests/host/CMakeLists.txt`) in place of `qcommon/qcommon.h`'s,
so that nothing it records (the version, the userinfo `ver`, the KPNP HELLO's software text) follows the real release.
It builds on Linux (`linux-gcc`, `linux-clang`, `linux-asan`, `linux-tsan`), where all of its tests run, and on Windows
(`win32-release`), where it plays the server scenarios (see "On Windows x86").

| Path | What |
|---|---|
| `host/main.c` | the options, the frame loop, the end of a demo; in server mode the wakes (see "The server scenarios"); `host_stall MS`, which moves the next frame's clock MS milliseconds (1 to 600000) on besides the frame's own, as a process blocked that long finds when it runs again (registered in `Run`, beside the clock it moves) |
| `host/sys_host.c` | the system layer every system shares: `Sys_Milliseconds` as the virtual clock; `Sys_RandomBytes` gives a fixed sequence; `Sys_Error` exits with 3; in server mode the console's input is the scenario's operator lines |
| `host/sys_unix.c`, `host/sys_win.c` | the system's own part: the engine's `unix/q_shunix.c` or `win32/q_shwin.c` with the functions the host replaces renamed out of the way; the home folder (on Windows from `HOME`, as on Linux: the engine on Windows has none); the game library (`dlopen`, `LoadLibrary`), and without one the stub game linked in, which gets the server's `GetExtension` as a game library's `SetGameExtensions` would (KP-RFC 0002); the sockets the process holds; the threads and the TCP connection are the engine's own (`unix/sys_tcp.c`, `win32/sys_tcp.c`) |
| `host/net_queue.c` | every datagram between the client and the server passing through one queue in place of the engine's loopback and its sockets; in server mode the scripted clients' datagrams too, each with its client's address |
| `host/net_unix.c`, `host/net_win.c` | the engine's `unix/net_udp.c` or `win32/net_wins.c`, with the functions `net_queue.c` replaces renamed out of the way |
| `host/client.c` | no window and no input; the null renderer in place of `ref_gl`; the client's configstrings; `host_key C`, a console command that presses and releases the key C, for the scenes; `host_spoof ADDRESS WORD TEXT`, which puts a connectionless datagram `WORD`, new line, `TEXT`, new line in the client's queue as if from ADDRESS; `host_netdrop MS`, which loses every datagram the server sends the client for the next MS milliseconds (1 to 60000) of the virtual clock (`net_queue.c`), what the client sends still arriving; `host_parts N`, which prints at the next scene one line `host_parts N part P angles PITCH,YAW,ROLL frame F` for each scene entry of the server entity N, in the scene's order (P the part's number, -1 for a whole model; the angles in tenths from -180 to 180), then `host_parts N end`; `host_parts N origin` prints the same lines with ` origin X,Y,Z` (the entry's origin, in tenths) after the part's number |
| `host/clrec.c` | the client-state log (see "The client-state log") |
| `host/frameevents.c` | the console command `host_frameevents`: two recording observers of the client's frame events (`client/kpframe.h`), for the frame event scenes; `host_hudreassemble` asks for a reassembly of the asset sources from the next `HudDrawing` |
| `loaders/assets.c` | the host's asset sources (`qcommon/kpassets.h`): a registration of its own and a memory source of named assets, which the loader cases lay over a case's folder (`assets=SPEC`, see "The loader tests") and a server scenario's `assets` line lays before the server starts |
| `host/ref_null.c` | the null renderer: it registers what the game folder holds, gives a picture its file's size, and writes each frame's calls in the recording's text form (`replay/refrec.h`), hashed by section into the digest. The host loads it through its `GetRefAPIEx`, as the engine loads a renderer; on Windows it is also built as a renderer library for the engine (see "The real engine") |
| `host/snd_null.c` | the null sound device: 16-bit stereo at the rate `s_khz` asks for, a ring of 32768 samples played at the virtual clock's pace, no thread of its own (the sound loader thread, `s_async`, runs) |
| `game/game.c` | the stub game, written from `game/game.h`: clients connect (but one named `refused`, which it refuses with a `rejmsg`), enter the game, move with the engine's `Pmove` and chat; it sets a status bar. Without a scene the map's door (`*1`) turns and slides, the status bar's numbers change each frame and it centre-prints every two seconds; with one it does what the scene's `sv` lines say (see "The client scenes") |
| `game/gamelib.c` | the stub game as a game library of its own (`kpgame`, for `server.game_library` and `host.dedicated_console`): its `GetGameAPI`, a scene without `sv` lines unless `KP_GAME_SCENE` holds the text of one (its `sv` lines played, frame 0's while the level loads: `host.kpnp_download`), and a `SetGameExtensions` that is the module's side of the extension interface's probe (KP-RFC 0002): it checks the lookups through the server's `GetExtension`, and its `Init` ends the scenario if one gave a wrong answer or no call of `SetGameExtensions` came before it. With `KP_EXTPROBE` set to `none` it expects no test extension (the engine's own program does not register it: `host.dedicated_console`) |
| `host/play.py` | plays demos and client scenes in `kphost` and checks them |
| `host/clscenes.py` | the client scenes (see "The client scenes") |
| `host/dedicated.py` | runs the engine's own program as a dedicated server and checks its console (`host.dedicated_console`) |
| `host/cldiff.py`, `host/test_cldiff.py` | compares two client-state logs (or two server logs) field by field; its tests |
| `host/kpnp.rules` | the intended differences between a KPNP scene's client-state log and its protocol 32 twin's (see "The KPNP scenes") |
| `host/kpnpdemo.rules` | the intended differences between a KPNP demo's client-state log played back and the connection's it recorded (see `host.kpnp_demo`) |
| `host/kpnpdemo.py`, `host/kpnppeer.py` | the runners of `host.kpnp_demo` and `host.kpnp_peer`; each exits 77 (skipped) when it cannot run |
| `host/twinstats.py`, `host/test_twinstats.py` | the numbers of a KPNP scene's play and its protocol 32 twin, side by side (see "The KPNP scenes"); its tests |
| `host/kpnptables.c` | in a build with libkpnp, the tables the server declares as the host has them: `host_kpnp_widen "NAME ENTRIES"` widens one (the scene `kpnp_table_bound`, which widens `kp.lightstyles`); `host_kpnp_late "NAME ENTRIES"` makes the server declare a further table of that name with that many entries, once, after the tick that follows the setting, which reaches a client after READY (the scene `kpnp_tables_late`); `host_kpnp_nomarks 1` gives the library each tick without the rows the server marked afresh (the scene `kpnp_beam_retaken_nomarks`); `host_kpnp_every N` makes a snapshot due for the client only in a server frame whose number N divides (the scenes `kpnp_beam_retaken` and `kpnp_beam_retaken_nomarks`); `host_kpnp_part "N [M]"` makes the server declare `parts.wide` from its next level on and give part 0 of every entity row the model index N, which no honest server sends past its table (the scenes `kpnp_part_past_table` and `kpnp_part_int_max`), and M, when given, stands in for the players' model 255, which a level that declares fewer than 256 models has no entry for (the scene `kpnp_part_past_declared`); and the loaded map's area count as the host states it: `host_areas N` makes it N, set after the server has sized its frames (the scene `kpnp_vis_long`); `host_kpnp_far N` adds N eighths to the x of every player row the server writes, a classic level's row beyond 16 bits that no server sends (the scene `kpnp_wide_classic_range`); `host_kpnp_movement NAME` names the server's levels' movement NAME with no identity (the scene `kpnp_wide_none`); `host_kpnp_nostate 1` makes the server declare none of the player's movement state words from its next level on, while its movement module still keeps the record (the scene `kpnp_vehicle_withheld`); `host_kpnp_dirreal 1` makes each level declared after it declare `KP_direction.y` and `.x` as reals, as a server may, and stage 1e30, 400 and -400 in turn in both angles of every entity row with the direction set, values no angle holds (the scene `kpnp_direction_hostile`); `host_kpnp_shapereal 1` makes each level declared after it declare the shape's twelve lengths as reals and stage in turn a box of 1e30, a box of 5000, a ball whose cube has unequal sides, a box with no thickness in z, kind 9, a capsule whose margins differ and a capsule whose ends lie closer than 1/8 on every axis (the scene `kpnp_shape_hostile`), and `host_kpnp_shapereal 2` declares `KP_shape.kind` as a real and stages 300 in it while the setting is 2 (the scene `kpnp_shape_hostile_kind`); `host_kpnp_layout 1` makes the server send a layout whose first group's fixed frame is 1 to 8 as a text no client may take, the kind the frame names (1 upper case, 2 a length of 127 bytes, 3 a factor that is not a number, 4 two groups that hold one part, 5 turn 2, 6 frame rule 2, 7 a factor of 17, 8 a minimum above its maximum; the scene `kpnp_part_layout_hostile`); `host_kpnp_sound "START LOWPASS DRY FLAGS"` gives every sound event those `KP_sound` values, out of range as no honest server sends them (the scene `kpnp_sound_bounds`); `host_kpnp_light 1` sends light number 2's entry of `KP_lights` with its first letter in upper case, which no client takes (the scene `kpnp_entity_light_refused`). Each does nothing when unset |
| `host/hashes/` | the hash files: `generated.clhash`, `scenes/<scene>.clhash` for the client scenes, and `retail/<demo>.clhash` for kp-bench's demos |
| `host/engine.rules` | the sections in which the engine's digest of a demo is known to differ from the host's, with the reason |

`unix/q_shunix.c` and `unix/net_udp.c` are left out of the host's list of engine sources: `sys_unix.c` and
`net_unix.c` include them, with the functions they replace renamed out of the way. `unix/sys_unix.c` and
`unix/sys_signal.c` are left out too: the host has its own system layer (`sys_host.c`, `sys_unix.c`) and no signal
handling. On Windows the same holds for `win32/q_shwin.c` and `win32/net_wins.c` (`sys_win.c`, `net_win.c`), and
`win32/sys_win.c`, `conproc.c`, `sys_crash.c`, `sys_sdldll.c`, `win_focus.c`, `in_joy.c` (`unix/in_joy_null.c` in its
place) and the version resource are left out.

```
kphost --home DIR [--msec N] [--frames N] [--configstrings FILE] [--clrec FILE] [--demo NAME | --scene FILE]
       [--at FRAME COMMAND]... [+engine command line]
kphost --home DIR --server FILE [--svrec FILE] [--wake every|events] [--trace on|off] [--game-library FILE]
       [+engine command line]
kphost --home DIR --loader-cases FILE --loader-out FILE [--loader-group NAME] [--loader-only CASE]
```

`--server` runs a server scenario (see "The server scenarios"), `--loader-cases` the engine's loaders on generated files (see "The loader tests"); the rest of this section is about the other runs.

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
- `+set null_width N`, `+set null_height N`: the null renderer's screen size, read when it starts (640x480 when unset; a
  value outside 320 to 7680 by 240 to 4320 is reported and the default is used).
- `--configstrings FILE`: the client's configstrings once it is active, one `cs <index> "<string>"` line each.
- `--clrec FILE`: the client-state log.
- Exit codes: 0 the run ended (a `quit`, or the demo played to its end), 1 it did not (the demo stopped before its end,
  no end within `--frames`), 2 usage, 3 `Sys_Error`.
- The host starts the engine with `noudp 1` (no socket), `con_loglevel warn` (the log's records carry real time,
  and the console is drawn), `cl_demowait 0` (a demo ends at its end instead of holding its last frame),
  `sv_seed 1` (the server's random numbers repeat), and `cl_master ""` and `cl_serverlist ""` (the join-server menu
  asks no master server and reads no server list, so no host outside the machine is looked up). A fog colour is written only with a non-zero density: a map without fog leaves it unset.

The tests:

| Test | What |
|---|---|
| `host.content` | writes the generated game folder (the renderer tests' `content`) |
| `host.generated_demo` | records a demo with `record` in a session on the generated map `gen_rooms` (the stub game's server, the client connected through the packet queue), in which the client says a chat line, then checks it. The client draws its HUD in it (the crosshair, which the generated `default.cfg` turns on, the status bar, the centre print and the chat line), so a change to that drawing changes the demo's `2d` digest |
| `host.casepath_threads` | four threads look up names without regard to case (`Sys_CasePath`, as the sound loader thread and the main thread do) in a folder made a moment ago, whose cached listing is read again on every lookup; every answer must be the name on disk. Only the ThreadSanitizer build (`linux-tsan`) reports a lookup without the cache's lock; there the generated demo also checks the sound loader thread |
| `host.cldiff` | `cldiff.py`'s verdicts, keys, rules and hashes on hand-written logs; label `selftest` |
| `host.dedicated_console` | Linux: the engine's own program (`kingpin_kpc64`) as a dedicated server on the generated content, the stub game its game library (`gamex86_64.so`), `status`, `map`, `status`, `serverinfo` and `quit` piped to its standard input a line at a time, each line sent once the one before has shown its text (after `map`, `status` is asked again until the server answers it: lines read in the same frame as `map` wait for a client to enter the game), then, in a program of its own, the `error` command (the message on standard error, its crash report, exit status 1), in a third a SIGSEGV sent to it (the crash report with the signal, the call stack and the log ring, the program ending by the signal; a sanitizer build keeps the crash signals, so only the ending is checked there), and in a fourth the `crash` command of a program started with `+set sys_testcrash 1` (the same ending, the fault at address 0; in the first program, whose `default.cfg` sets the cvar, the cfg's `set` is refused and `crash` is an unknown command) (`dedicated.py`); it starts with `noudp 1`, `ip 127.0.0.1` and `public 0` (no GameSpy socket, no master server looked up); each program's output is in `out/dedicated/` |
| `host.crash_report` | Windows: the crash report (`win32/sys_crash.c`): the engine (`kingpin_kpc.exe`) with the null renderer, started with `+set sys_testcrash 1 +crash` (the command that writes through a null pointer; it exists only when the cvar is set on the command line, and `Cmd_LocalOnly` refuses it as server text), on the generated content; the exit code is the access violation's and `crash/kingpin-*.log` has the exception, the call stack and the log ring (`crash.py`); no retail data |
| `server.diff` | `cldiff.py`'s server keys, verdicts and hashes on hand-written server logs (see "The server scenarios"); labels `server` and `selftest` |
| `server.scenario.<scenario>` | checks one server scenario (see "The server scenarios"); labels `server` and `scenarios` |
| `server.game_library` | checks `join_leave` against the stub game built as a game library of its own (`kphost --game-library`): the same hashes as with the stub game linked in; label `server`. The library exports `SetGameExtensions`, so this is also the extension interface's probe: `kphost` registers the extension `KPTEST_DRAFT_PROBE_1`, and the library's `Init` ends the scenario if its lookups gave a wrong answer |
| `host.scene.<scene>` | checks one client scene (see "The client scenes"); label `scenes`; skipped (77) when the scene links to a file the system does not have (`/dev/full` outside Linux) |
| `host.retail_demos` | checks each `.dm2` file of `KP_DEMO_DIR` on the data of `KP_GAME_DIR`; skipped without either |
| `host.engine_demos` | Windows: plays each `.dm2` file of `KP_DEMO_DIR` in the engine (`kingpin_kpc.exe`) and checks its renderer digest against the host's (see "The real engine"); skipped without `KP_GAME_DIR` or `KP_DEMO_DIR` |
| `host.engine_download_loss` | Windows: a map download in which the datagram with the file's last chunk is lost (see "The download test"); skipped without `KP_GAME_DIR` |
| `host.kpnp_download` | Linux, in a build with libkpnp: the two-engine fetch test over KPNP on generated content (see "The KPNP fetch test"); labels `host` and `generated` |
| `host.game_words` | Linux, in a build with libkpnp (`host/gamewords.py`, labels `host` and `generated`): a real client with the null renderer against a dedicated server with the stub game library, over KPNP and over protocol 32, sent the words of `kpnp_game_text` in one `beginstuff` message: the expected answers print in both runs, in the same order, and the client ends on `error kptest_end`; 77 (skipped) on Windows |
| `host.engine_kpnp_download` | Windows, in a build with libkpnp: the same on the retail game (see "The KPNP fetch test"); skipped without `KP_GAME_DIR` |
| `host.kpnp_demo` | in a build with libkpnp: a KPNP connection recorded into a `.kpnp` demo and the demo played back by the engine (`host/kpnpdemo.py`); labels `host` and `generated`; its client-state logs are compared with `host/kpnpdemo.rules` |
| `host.local_twin` | in a build with libkpnp: `play.py localtwin`: every classic scene whose `Scene.localtwin` is true is played twice with its settings and `net_origin_offset 0`, `net_compress 0`, with `cl_kpnp 0` and `cl_kpnp 1`; the KPNP play must have spoken KPNP; the two client-state logs are compared with `host/kpnp.rules` and `host/localtwin.rules` (protocol 32's scale byte and its gun offset and angles, sent only with a new gun frame), and the prints apart, in order, whatever their frames (the server's text comes with its answer over KPNP and with the next frame over protocol 32; the KPNP play may hold more at its end, and a restart's "Server restarted", which a KPNP close does not carry, is left out). Not twinned, each with its reason in `clscenes.py`: the scenes that record and play a `.dm2`, `qbsp_areas_walk` (255 bytes of area bits over protocol 32, 376 over KPNP), the scenes with a level change (protocol 32 reconnects at it), protocol 32's handshake scenes, and the menu scenes that send more than seven arrow keys in a frame (protocol 32's server runs seven client commands of a packet). Labels `host`, `generated`, `twin` and `prerelease`: before a release; 77 (skipped) where the engine has no KPNP |
| `host.local_twin_pr` | the same for the scenes of `play.py`'s `LOCALTWIN_PR` (`play.py localtwin --pr`); labels `host`, `generated` and `scenes`: every pull request |
| `host.kpnp_peer` | in a build with libkpnp and `KP_KPNP_PEER` (a built kpnp-peer from libkpnp's tests): the engine and the peer talk to each other (`host/kpnppeer.py`); labels `host`, `generated` and `peer`; not registered without `KP_KPNP_PEER` |
| `host.engine_saves` | Windows, in a build with libkpnp: saves, a level change and loads in the engine on the retail game (see "The save test"); skipped without `KP_GAME_DIR`; also loads a save made by Kingpin 1.21 when `KP_SAVE121_DIR` names one |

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
  command. In what the client sends (`out` and `out oob`) the digits of the userinfo `ver` (the client's release,
  `\ver\122`) are `#`s, so a release or a branch with another release number gives the same log.
- `kpkt in` and `kpkt out` are the datagrams of a KPNP connection in place of `pkt` and `out`: the length and a hash of
  the flags byte and the sequence (the connection identifier between them is random). They are kept with the
  datagrams, in no state hash (see "The KPNP scenes").
- A `frame` line ends with `pmw=X,Y,Z`, the player's position in eighths, when it is beyond 16 bits (a wide level, past
  4,096 units); otherwise the position is the `ps` line's.
- An `e` line ends with `dir=1,PITCH,YAW` when the entity's direction (KPNP's `KP_direction` fields, which the client
  keeps by entity) is not the one last written for it, and `dir=-` when it went to none; an entity that never had one
  writes none. Protocol 32 frames carry no direction.
- An `e` line ends with `shape=KIND,MINX,MINY,MINZ,MAXX,MAXY,MAXZ` when the entity's own collision shape (KPNP's
  `KP_shape` fields, which the client keeps with each entity of the frame, `cl_parse_shapes`) is not the one last written
  for it (compared by `CM_EntityShapesEqual`), and `shape=-` when it went to none; a capsule (kind 3) adds its ends,
  `,AX,AY,AZ,BX,BY,BZ`; an entity that never had one writes none. Protocol 32 frames carry no shape.
- `hud ID kind= anchor= x= y= w= h= depth= colour= align= scale= flags= picture= [cols=X:A,...]`, `hudslot ID N
  source= number= text="..."` and `hudgone ID` are the client's HUD elements (`game/kp_hud.h`): an element as the client
  keeps it (a TABLE's `cols=` its eight column stops and alignments), a slot of it, and an element it removed (also
  written before an element that was removed and set again since the last frame, whose slots start empty). Each is
  written after the layout and inventory lines of a frame, and only when it changed since it was last written, so a log
  in which the server sets no element has none of them. `cldiff.py` compares them field by field.
- `tick` follows each frame: the client's time, the interpolation fraction, the predicted origin and angles, the
  prediction error and step, the view, a `hudstat=STAT,VALUE,LEVEL` for each status-bar stat a binding gives in that
  frame (`game/kp_hud.h`, Bind; in stat order, before the section hashes: the stat, the value the layout reads for it
  and its level, -1 for a number), and the null renderer's section hashes of the frame drawn (as in the digest).
  It is what the client computes in floating point from the state. The null renderer writes the release the client
  draws (`v` and `KP_RELEASE`: the console's bottom right while it loads, the menus' bottom left) as one line
  `release Y` in place of its characters, so the `2d` section is the same for every release.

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
  The verbs: `spawn N MODEL X Y Z`, `remove N`, `set N FIELD VALUE...` (`origin`, `old_origin` (for that frame),
  `angles`, `model` (a name, or `255`: drawn as a custom player), `frame`, `skin`, `effects`, `renderfx`, `renderfx2`,
  `alpha`, `scale`, `sound` (its loop sound), `part I MODEL SKIN`, `lighting [I [J [K]]]` (the indexes of its
  directional lights, 0 to 1022; none for no lights)),
  `glide N DX DY DZ DPITCH DYAW DROLL
  FRAMES` (moves and turns an entity a step each frame), `cs NAME I STRING` (`name`, `density`, `fogval`, `density2`,
  `fogval2`, `sky`, `statusbar`, `light`, `sound`, `lightflare`, `junior`, `general`; for `statusbar`, I 0 to 21 is
  slots 7 to 28: slot 7 takes up to 1357 characters (the longest status bar the server sets), so a scene can end it on
  a later slot's first byte; every other slot takes 63), `model NAME`, `image NAME`, `print LEVEL TEXT`, `cprint TEXT`,
  `cprint_u TEXT` (an unreliable print, the text as given), `flood SLOT COUNT TEXT` (COUNT, 1 to 200, `cprint` lines to
  client SLOT in one frame), `center TEXT`, `layout TEXT`, `layout_u TEXT` (the layout, unreliably),
  `inventory ITEM COUNT...`, `ps FIELD VALUE...` (`origin`, `pm_type normal|spectator|freeze|N` (N a movement type,
  0 to 255: from 16 on, a movement module's own), `pm_flags` (the chase camera and no-prediction flags), `gravity`,
  `fov`, `kick`, `gunoffset`, `gunangles`, `gun`, `gunframe`, `blend`, `rdflags`, `stat I V`, `entpart I MODEL SKIN`:
  a model part of the player's entity, as `set`'s `part`), `portal N open|closed`, `stuff TEXT` (text for the client's
  command buffer, as a game's stuffcmd), `beginstuff TEXT` (text the
  game stuffs, reliably, to each client as it enters the game, before its "entered the game" print, from then on; `""`
  for none), `player SLOT` (the client that `ps`, `cprint`, `cprint_u`, `center`, `layout`, `layout_u`, `inventory`,
  `stuff` and a unicast `tent`, `te`, `msg` or `mflash` address; 1 until it says otherwise), `sound ENT CHANNEL NAME
  VOLUME ATTENUATION TIMEOFS`, `psound X Y Z CHANNEL NAME VOLUME ATTENUATION`, `tent TARGET X Y Z` (an explosion; TARGET
  is `all`, `phs`, `pvs`, `all_r`, `phs_r`, `pvs_r`, `unicast` or `unicast_r`: the suffix `_r` is a reliable message),
  `te TARGET LAYOUT VALUE...` (any temporary entity: after the message number, one field for each letter of LAYOUT, from
  the words that follow: `b` a byte, `s` a short, `p` a position of three words, `d` an index of the normal table, `a`
  an angle in degrees, `z` one word written as a string; the first letter is a `b`, the type; a multicast is sent from
  the first `p`, or from the player without one), `msg TARGET LAYOUT VALUE...` (any message, as `te` without the
  temporary entity's number: the first letter is a `b`, the message's number), `mflash TARGET KIND ENT WEAPON` (a
  muzzle flash: KIND 1, 2 or 3 is `svc_muzzleflash`, `svc_muzzleflash2` or `svc_muzzleflash3`, sent from the entity's
  origin, or the player's for a number past the game's entities), `damage SLOT AMOUNT BY` (the health goes down; at 0
  the client is dead, the game prints who was killed by whom, and BY gets a frag), `respawn SLOT` (back at the start,
  spectating, with 100 health), `idle` (the game asks to be suspended while the server is empty), `guns 0|1` (while 1,
  a command whose attack button goes down fires a shot: a point trace that players stop (`MASK_SHOT`) from the
  client's eye along its view, 8192 units, printed on the server's console as `shot SHOOTER HIT X Y Z`, the entity
  numbers, HIT 0 for the world or nothing, and the end rounded; 0 until a line says otherwise), `teleport X Y Z` (the
  player to that origin, as `ps origin`, with a teleport event), `event N EV` (entity N is in use from then on and has
  event EV, 1 to 23 (`EV_ITEM_RESPAWN` to `EV_OTHER_TELEPORT`), for that frame; without a model, effect or sound the
  event is all a client is sent of it), `rates` (with the game feature `GMF_VARIABLE_FPS`, see "The server
  scenarios": a line `framerate ENT N` on the server's console for each client in the game, its entity number and the
  frames a second the server wrote that it sends it; nothing without it), `features N` (a line of frame 0 only, read
  when the game starts rather than at its frame: the game feature bits the game sets in its `Init`, of which only
  `GMF_VARIABLE_FPS`, 2048, is allowed), `bounds FILE...` (`gi.GetObjectBounds` on each MDX file into a part of its
  own, then a line `bounds FILE slots=A,B frames=X,Y` on the server's console: the slots the server set in the part
  and the frame count its object bounds extension, `game/kp_object_bounds.h`, gives for each; `-` for none, or
  without the extension), `boundsframes SLOT...` (a line `boundsframes SLOT=N ...` with the extension's count for each
  slot), `boundsclear` (`gi.ClearObjectBoundsCached`, and the game's bounds array is empty again), `shape ENT KIND X Y Z
  YAW *1` or `shape ENT KIND X Y Z YAW MINS MAXS` (the entity in use, solid as KIND says: `not`, `trigger`, `bbox` or
  `bsp`, shaped by the map's inline model `*1` or by the box, turned by the yaw, and linked), `dead ENT` (it is a dead
  body: `SVF_DEADMONSTER`), `solid ENT N` (its solid becomes N, 0 to 3, and it is not linked again, as a game may do), `unlink ENT`,
  `traceent ENT MASK START END [HALF]` (the server's collision extension,
  `game/kp_collision.h`, sweeps a point, or a cube HALF units each way, through entity ENT alone; then a line
  `traceent ENT mask=MASK status=S ...` with the whole result), `trace MASK START END` (`gi.trace` of a point, then
  `trace mask=MASK fraction=F entity=E end=X,Y,Z`), `tracebad ENT` (the extension with each argument it refuses, then a
  line of their statuses, whether each left a clear trace, whether NULL mins and maxs sweep as a box of zeros, and
  whether a sweep given the last result's endpos as start and that result as out goes as one from a copy), `fileload
  PATH...` (the server's file service, `game/kp_file.h`, loads each path; then a line `fileload [PATH] status=S size=N
  zero=Z text=T`: the zero byte after the bytes and the first 24 of them, `.` for one that is not printable; the buffer
  is given back), `filekeep PATH` (loaded and kept: the server releases it when the game ends), `filesource PATH SIZE`
  (the service's Source into SIZE bytes; a line `filesource [PATH] size=SIZE status=S name=NAME beyond=B`, B 1 when
  nothing past SIZE was written), `filebad` (Load and Source with each NULL argument, and Free of NULL and of a pointer
  never given), `soundext` (the game looks up the sound extension, `game/kp_sound.h`, then a line `soundext table=T
  start=S`: T 1 when the server has the table, S 1 when Start is in it; a level declares `kp.sound`'s `KP_sound` fields
  only when the game looked the name up before the level's classes, so only this line and `soundprobe` look it up),
  `soundprobe LABEL SIZE ENT CHANNEL SOUND VOLUME ATTEN TIMEOFS POSITIONED X Y Z FLAGS START_MS LOWPASS DRY` (the
  extension's Start with that record, every value as given, SOUND a name or a number for that index, SIZE the record's
  size up to 64 bytes past the game's own, which are zero; then a line `soundprobe LABEL status=S`, or `soundprobe
  LABEL: no table`),
  `wide MINX MINY MINZ MAXX MAXY MAXZ` (wide movement, the wide calls of `game/kp_move.h`:
  the next level the game spawns is declared wide with these bounds in units, a line of frame 0 declaring the map it
  belongs to; the game first makes two declarations the extension refuses, mins equal to maxs and a bound out of range,
  and prints `wide declare EQUAL RANGE STATUS`, the three answers; on a wide level the clients move through
  `WidePmove`; `ClientBegin`, `teleport` and `ps origin` give the server the client's position with `WideSetPos`,
  each printing `wide setpos SLOT STATUS`, and a move the extension refuses leaves the player where it was),
  `wideprobe` (the wide calls' probe checklist from a server frame, for the player: one line `wideprobe CHECK STATUS ok`
  for each check, `FAIL` in place of `ok` when the status is not the one the extension's rules give; on a classic level
  `WideDeclareLevel`'s `BAD_TIME`, then `WideSetPos` and `WidePmove` answering `NOT_WIDE`),
  `moverun` (`game/kp_move.h`'s `ModuleRuns` for the types -1, 0, 9, 10, 15, 16, 17, 18, 255 and 256: one line
  `moverun frame=N TYPE=ANSWER ...`, the answer 1 for a type the server's movement module runs, 0 for one the engine
  moves, and `!` with the status when the call refuses; `moverun: no table` when the server does not offer the
  extension),
  `tables M S I` (wide tables, `game/kp_tables.h`: a line of frame 0 makes the game declare tables of M models, S sounds
  and I images for the map it belongs to, at the start of that map's SpawnEntities, before it registers a name and after
  three declarations the extension refuses (a sound table below its classic size, a model table one below what the map's
  brush models take, a sum one past the bound); it prints `tables declare STATUS M S I`, and when its own is accepted a
  `tablesprobe declare_*` line for each refusal and for a second declaration with fewer models, which is refused too; a
  `tables` line of a later frame declares the next level that spawns with no `tables` line of its own, such as the one a
  load spawns), `declaretables M S I` (a line of frame 0: the game declares wide tables of M models, S sounds and I
  images as a `tables` line does, refused declarations and a second with fewer models included, but at its place among
  the map's frame-0 lines, after what the lines above it set, and prints `declaretables STATUS M S I`; `declaretables:
  no table` without the table), `register models|sounds|images N` (the game registers the first N generated names of the
  kind, `models/gen/many/cNNN.md2`, `gen/many/wNNN.wav` and `/pics/gen/many/pNNN.tga`: models print `register models
  INDEX NAME`
  for each index above 250, so the reserved index 255 is seen to be skipped; sounds and images print `register KIND
  first=I last=J`), `tablesprobe` (the extension's probe checklist from a server frame: one line `tablesprobe CHECK STATUS
  ok` for each check, `FAIL` in place of `ok` when the answer is not the one the extension's rules give; on a level with
  wide tables the argument checks of `SizesGet`, `EntrySet` and `EntryGet`, a model at the reserved index, an
  entry written and read back, a buffer too small; on a classic level `SizesDeclare`'s `BAD_TIME` and the entries
  answering `NOT_WIDE`), `enttable` (the level looks up `KP_DRAFT_ENTITY_1`, the server's entity extension,
  `game/kp_entity.h`: a line of frame 0 runs as the map spawns, before the server declares the level, so the level
  declares every group's fields, the direction's, the shape's and then the part layout's; on a later frame the table is
  there at once and the fields come from the next level on; a level without the line has no table, and the verbs that
  call it print `VERB: no table`), `dir ENT YAW PITCH` or `dir ENT clear` (the table's DirectionSet or DirectionClear of
  entity ENT, a client or not, whose own checks decide; then a line `dir ENT STATUS`), `dirprobe ENT OTHER` (the
  direction calls' probe checklist: one line `dirprobe CHECK STATUS ok` for each check in the order of their rules,
  `FAIL` in place of `ok` when the status is not the one the rules give: DirectionSet of the world, of -1, of
  `num_edicts` and of the first entity not in use, DirectionSet of ENT with a NaN or an infinity in either angle, then
  with 30 10 and with 725 -370 (ENT keeps 5 -10), DirectionClear of the entity not in use and of OTHER; ENT and OTHER
  are in use), `eshape ENT box MINX MINY MINZ MAXX MAXY MAXZ`, `eshape ENT ball CX CY CZ R`, `eshape ENT capsule AX AY
  AZ BX BY BZ R` or `eshape ENT clear` (the table's ShapeSetBox, ShapeSetBall, ShapeSetCapsule or ShapeClear; a line
  `eshape ENT STATUS`), `touching A B` (ShapeTouching; a line
  `touching A B STATUS VALUE`), `sweepent ENT EX EY EZ MASK` (ShapeSweep; a line `sweepent ENT mask=MASK status=S ...`
  in `traceent`'s form), `shapeprobe ENT OTHER BSP` (the shape calls' checklist: one line `shapeprobe CHECK STATUS ok`
  for each check in the order of the header's rules, `FAIL` in place of `ok` when the status or a refusal's output is
  not the one the rules give; ENT and OTHER are entities in use that are not SOLID_BSP, BSP a SOLID_BSP one; ENT ends
  with no shape), `capprobe ENT` (ShapeSetCapsule's checklist, a verb of its own: one line `capprobe CHECK STATUS ok`
  for each check in the order of the header's rules, `FAIL` otherwise: `setcapsule_entity` (entity 0, -1, `num_edicts`
  and the first entity not in use), `setcapsule_value` (a NULL `a`, a NULL `b`, a NaN in `a`, an infinity in `b`, a
  length past 4096, a radius that is NaN, a radius that rounds to 0 and an end whose radius takes it past 4096),
  `setcapsule_ok`, `setcapsule_ball` (ends that meet once rounded: OK) and `clear_ok`; ENT, an entity in use, ends with
  no shape), `partlayout L PARTS TURN YF PF YMIN YMAX PMIN PMAX PX PY PZ OX OY OZ FRULE FRAME` (a group appended to
  the game's list of layout L, PARTS decimal or hexadecimal after `0x`, then LayoutDefine of the list; a line
  `partlayout L STATUS`; a refused call leaves the list as it was; only within the map's spawn, so a frame-0 line) and
  `partlayout L clear` (LayoutDefine of no groups; the list emptied), `elayout ENT L` (LayoutSet; a line `elayout ENT
  STATUS`), `layoutprobe ENT` (frame 0, on a level whose lines define no layout before it: the layout calls' checklist,
  one line `layoutprobe CHECK STATUS ok` per check in the order of the header's rules, `FAIL` otherwise; the room checks
  expect NO_ROOM where the level's tables leave too few entries, as wide tables declared at the bound by a `tables` line
  do; ENT, an entity in use, ends with no number and the level with no layout) and `layoutprobe ENT late` (a later
  frame: LayoutDefine refused with BAD_TIME before its other checks, LayoutSet still OK), `lightdef N "TEXT"`
  (LightDefine of light number N with TEXT, each `'` in it read as `"`; a line `lightdef STATUS`; only within the map's
  spawn, so a frame-0 line), `lightset ENT N` (LightSet; a line `lightset STATUS`), `lightprobe ENT` (frame 0, before
  any light or layout is defined: the light calls' checklist, one line `lightprobe CHECK STATUS ok` per check in the
  order of the header's rules, `FAIL` otherwise; ENT ends with no number and the level with no light) and `lightprobe
  ENT late` (a later frame: LightDefine refused with BAD_TIME before its other checks), `trigger ENT` (from the next
  frame, each player in the game against trigger ENT as a game finds its triggers' touches: `gi.BoxEdicts` of the
  player's bounds, a line `touchbox T P` or `untouchbox T P` as the answer changes, then with the table ShapeTouching of
  the player and the trigger, `touch T P` or `untouch T P`; up to four triggers, reset at each level), `pangles P Y R`
  (the angles of the player's own entity, of the client the `player` line names), `spawntext` (a line `spawntext
  LENGTH HASH`: the length and 32-bit FNV-1a hash of the entity text the level's SpawnEntities was given), `hudtable`
  (a line of frame 0, before the level's classes are declared: the game looks up the HUD extension, `game/kp_hud.h`,
  as it looks up the others when a verb needs them; without it the game never asks, and the server declares none of
  the HUD's classes), the HUD verbs, each printing its line as the scene gave it, a `hudtext`'s TEXT as its length in
  bytes, then the extension's status as a number (`-` without the table, when the verb calls nothing), on the server's
  console (a print with no client, so the client scenes' console output holds it too): `hudshown SLOT KIND`, `hudset
  SLOT ID KIND ANCHOR X Y W H DEPTH COLOUR ALIGN SCALE FLAGS PICTURE [X:ALIGN ...]` (the element, its size set; the
  pairs are the table's column stops and alignments, in order), `hudtext SLOT ID N TEXT`, `hudvalue SLOT ID N SOURCE
  NUMBER` (N is the element's slot; SLOT is the client, as in the other verbs), `hudremove SLOT ID`, `hudclear SLOT`,
  `hudfill SLOT COUNT BYTES` (COUNT hidden TEXT elements, `KP_HUD_FLAG_HIDDEN`: kept and sent, never drawn, from id 0
  up, each with one slot of BYTES bytes; one line with the first status that is not OK, or OK) and `hudbind BINDING
  STAT MODE SOURCE INDEX KIND FACTOR BASE LEVELS LIMIT HOLD` (the level's stat binding; the floats as decimals; a
  binding belongs to the level, so there is no SLOT) or `hudbind BINDING -` (NULL: the binding is emptied; a table
  without `Bind` answers `UNAVAILABLE`), `changemap MAP`, `load NAME` (the command `load NAME`, a save the operator
  made: as `changemap`, the lines after it are the loaded level's, from its frame 0). A scene word cannot hold a
  backslash (`clscenes.py` refuses one): in a quoted word `\n` is a new line and `\"` a double quote.
  A map whose entity string has a `gen_brush` entity (`"model" "*N"`) has a
  second brush entity, spawned beside the door on that inline model at its `origin`.
  Entity numbers start at 3 (1 is the client, 2 the map's door, which a scene may move). The game checks each line: a
  wrong one ends the map with a game error naming the line, and the scene fails. The game answers a client's `players`
  command with a line `SLOT NAME` for each client in the game, and the operator's `sv` line with `sv` and its
  arguments. A command whose first word starts with `kpcheck` or with byte 127 is answered `check name=[NAME]
  args=[ARGS]`, every byte below 32 and byte 127 shown as `?`.

A scene may also hold text files of a pak that arrived by download (`Scene.downloaded`): `play.py` writes them as `pak1.pak` in the home folder with the marker the engine writes, so the scene can `exec` them.
The files of `Scene.home_files` are written to the home folder's `main` folder (a `maps.lst` for the start-server menu, a
demo the scene builds).
`Scene.home_links` makes symbolic links there (a path under `main` -> the link's target). They stay links when the home
folder is copied to the play's folder: a link's target is never read. A scene that links to a file the system does not
have is skipped: `play.py` prints `skip: ...` for it, and exits with 77 (CTest's `SKIP_RETURN_CODE`) when it skipped
every scene it was asked for.

Scenes that each check one fix:

- `demo_write_error` (Linux only): the client records to `demos/full.dm2`, a link to `/dev/full`, where every write
  fails. It records long enough for the C library to write its buffer to the file. The client then ends the recording
  with `The recording ended: <path> could not be written`, and the `stop` after it finds no recording. The line is
  checked in the structured log, because its path is the home folder's.
- `demo_entity_count`: a protocol 32 demo the scene builds. Each frame carries over the entity states of the frame
  before and adds 400 records of one entity number; the client refuses the sixth frame at its 2049th entity state
  (`CL_FrameState: more than 2048 entity states in a frame`), and the demo stops.
- `stuff_diagnostics_refused`: the server sends the 14 diagnostics that end the game or write report folders,
  screenshots and logs (`r_crashtest`, `r_bugreport`, `r_shot`, `r_framecap`, `r_sample`, `r_frametrace`, `r_lagdump`,
  `cl_lagtrace`, `cl_lagdump`, `gl_selftest`, `log_private`, `log_level`, `log_flush`, `log_keep`): each is refused by
  name (the null renderer's are not registered, and are refused all the same), and the engine's own cvars keep their
  values.
- `stuff_alias_loop`: the server has the client define an alias that calls itself, and run it. The alias runs 16 times,
  the client prints `ALIAS_LOOP_COUNT`, and it goes on. The alias is defined in a downloaded pak's config, because a
  scene's words cannot hold the quotes of its body. The structured log counts the runs: one `print` line and a
  `log.repeats` line of 15.
- `layout_bad_index`: the server's layout gives `leader`, `client`, `ctf`, `anum` and each of the two words of
  `stat_string` an index out of range (client 300, or a stat that holds -1). Nothing is drawn for a bad index (`anum`
  still draws its count), and the `string` after each is drawn; the client stays in the game and prints what the server
  sends after the layout.

Scenes that pin a fix:

- `casings_pause_demo`: a recording with casings in the air is played back, paused and resumed; `cl_casinglist`
  before, during and after the pause.
- `entity_part_lerp`: a figure that changes a part's skin keeps blending its frame and position over that snapshot;
  one whose part changes model starts again from its new frame.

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

The console command `host_frameevents` (`host/frameevents.c`) is the host's own: `on` registers two observers of the client's
frame events (`client/kpframe.h`) that count the events (SceneAssembling, SceneAssembled, HudDrawing, and FrameDrawn, which
only the second observer has) and check their order, `off` removes the first, and with no argument it prints what they saw
since the last print (the scenes `frame_events`, `frame_events_demo`, `frame_events_demo_rewind`, `frame_events_hud`
and `casings_pause` use it; `draw` instead of `on` has each observer also draw a fill in HudDrawing, as `frame_events_hud` does,
once without and once with `cl_stereo`; `scene` instead has them read and change the scene's entries, as
`frame_events_scene_entries` does: it lists the entries and their sources, hides and changes some, adds some, and compares
the renderer's list with what the registrants left); no scene registers them otherwise, and the command is not in the game
itself. `host_scenelights on` (same file) registers an observer whose SceneAssembled adds 65 lights, more than the client
keeps in one block of its list, writes through the pointer to its first light after adding the others, hides its second
and reads its third back; `host_scenelights` prints what it found in the last scene and removes it (`frame_events_lights`).

**The QBSP scenes.** `map_areaportal_q` and `player_walk_q` play `map_areaportal` and `player_walk` on `gen_rooms_q`,
`gen_rooms` in the QBSP layout (`Scene.like` names the scene repeated). Their check plays the original scene too and
compares the two: the client-state logs may differ only as `host/qbsp.rules` allows (the map's name and checksum, the
level's name and its print, and the length of the datagrams that carry them; `cldiff.py`'s verdicts SAME, TINY and
EXPECTED pass), and the digests in no frame outside the `calls` section, but for the 2D section before the first frame
that draws the world (the console, which shows the level's name). `qbsp_deep_walk` walks the player along and across
`gen_deep` while a box glides down the chain; `qbsp_areas_walk` and `qbsp_areas_ibsp_walk` walk through the rooms of
`gen_areas` (3,001 areas: each frame carries the 255 bytes a protocol 32 frame holds) and `gen_areas_i` (301 areas, 38
bytes) while an area portal opens and closes. `Scene.frame_text` is text every `frame` line of the client-state log must
hold (` areabytes=255`, ` areabytes=38`); the null renderer's digest has the length (` areabytes=N`, and that many
bytes) because `kphost`'s host has `REFEX_HOST_AREABYTES`, as the engine does. `replay/run.py play --qbsp-twins
--retail-game DIR --out DIR` plays the retail scenes on the QBSP twins of their maps, written into a `pak1.pak` in a
copy of the game folder under `--out` (never into DIR), and fails a scene whose log shows no twins' pak.

`sound_table_grows` sends `play` lines with 1,600 new sound names, which take four of the sound table's blocks of 512,
then changes ten sound configstrings to new names and changes the map to one with a sound of its own: every name is
registered (none of the files exists, so each is listed as not loaded by `soundlist`), the game goes on, and no line says
the table is full or out of memory.

The console command `host_pose` (`host/posetest.c`) is the host's own pose registrant for the entity pose data
(`client/kppose.h`): `one` registers a registrant that adds a pose of two pieces in every SceneAssembled and makes the first
server entity the scene spawns follow it (number 3 on: the map's door, 2, is a brush model and is left out), `shared`
has every such entity follow the one pose (the first from its first piece, the others from the second), `bad` also adds a pose in SceneAssembling and makes the calls the header refuses (no pose, a bad size, no pieces, too
many pieces, no piece array, an undefined flag, an entry, pose or first piece that is not there), `unpose` sets the posed entry's anim back to 0, `light` gives the pose a lighting origin, `off`
removes the registrant, and `noslot` and `slot` take `SetEntityPoses` out of the renderer's table and put it back. With no
argument it prints what happened since the last print (scenes, second eyes, poses added, entries posed, calls refused as they
must be, calls that did not do what they must, and calls made from outside the scene events, by the command itself and by the
registrant in each FrameDrawn, which must all be refused). The null renderer writes `SetEntityPoses` into the `anims` section
(each piece, pose and reference as a `pp`, `pose` or `pref` line of its own fields, as a recording names them), so a scene's hash
covers what the client sends; its `SetModelPoseBinding` and `ModelPosePoints` write their calls into `calls` and answer for one
fixed model of two pieces, four points, two frames and one join (with models it cannot use give the points and no joins, as the
renderer does). The scenes `pose_server_entity`, `pose_shared`, `pose_refusals`, `pose_paused`, `pose_stereo`, `pose_anim_zero`
and `pose_no_slot` use them.

### The KPNP scenes

The `kpnp_*` scenes play the engine's own client against its own server over KPNP (KP-RFC 0003) in one process; they
are registered only in a build with libkpnp. Each is played with two client slots, `deathmatch 1`, `sv_kpnp 1`,
`net_origin_offset 0` (whole coordinates, so that protocol 32's origins are KPNP's), `net_compress 0` (so that the
protocol 32 sign-on prints no note of compressed spawn data) and `cl_kpnp 1` (`play.py`'s
`KPNP_SERVER`; these and `perf_window` are run from a file in the play's home folder, `kpnp_scene.cfg`), and fails unless its client-state log holds a `kpkt` line (a KPNP datagram) and no netchan datagram:
the connection really was KPNP. Unless a scene says otherwise (`Scene.twin`), it is played once more with `cl_kpnp 0`,
its protocol 32 twin, and the two logs are compared with `cldiff.py` and `host/kpnp.rules`, the intended differences
(A is the twin, B the KPNP play): the netchan's datagrams, KPNP's `kpkt` lines, the frame delta, the baselines, and
three fields protocol 32 sends in coarser steps (the scale and an entity's angles within a step, the angles modulo 360;
the view offset, which protocol 32's first frame also shows before the game's first think). Any other difference fails
the scene. A `kpkt` line is a datagram line, in no state hash: its length follows the software text the connection's
first datagram carries, so a release, a downstream build's name or a libkpnp pin that changes only sizes moves no hash.
`play.py explain --scene kpnp_...` compares the KPNP play with the protocol 32 play of the build at the hash file's
commit, so the rules above apply to its report too.

What the two protocols carried and cost is reported beside the comparison, never checked (`host/twinstats.py`): from
each play's structured log (`last-run.log`, in its home folder), the client's close line (`client.disconnect` over
protocol 32, `kpnp.closed` over KPNP) gives the bytes and datagrams each way (on both protocols without the
connectionless handshake, which they share), and `client.disconnect` the frames taken in; the server's close line
(`client.closed`, `kpnp.closed`) gives its time sending to the client and its round trip, and its `perf.window` lines
its protocol's send time (`send_p32_sum_ms`, `send_kpnp_sum_ms`) and the seconds they cover. A KPNP scene's plays use
`perf_window 0.1`, which moves no hash while the console shows no info lines, as in every KPNP scene (a scene that set
`con_loglevel info` would draw the windows' times). The windows are of real time and a play takes a fraction of a
second, so a scene has one window or none (`-`): the play-test is where they count. The close lines' send time leaves
out KPNP's tick, which all its connections share, and so does the windows' `send_kpnp_sum_ms`: the tick's time is the
windows' `kpnp_tick_sum_ms`, so the two protocols compare in the windows' send time per second with the tick added to
KPNP's; protocol 32's round trip is the server's ping (from a frame to the command that acknowledges it), KPNP's the
transport's, so they do not make a ratio.
The table is printed and written to the scene's output folder as `twinstats.txt`; `play.py twins --out DIR` prints
those of an earlier run. A value the log does not have is `-`. KPNP's own counts are rows of it too: the server's
snapshots sent and dropped, its paced and window-stalled time, and the client's snapshots missed (a protocol 32 close
line has none, `-`).

Some scenes check more than the console and the frame lines (`Scene` in `clscenes.py`; each check is empty unless the
scene fills it): `log`, `log_never` and `log_count` are regular expressions over the events of the play's structured
log (`last-run.log`, which holds the `kpnp.level` and `kpnp.closed` events of both sides: the client's close line starts
`ev=kpnp.closed server=`, the server's `ev=kpnp.closed conn=... client=`), each matched, none matched, or matched so many
times; `state_count`, regular expressions over the lines of the client-state log, each matched so many times;
`every_frame`, a frame line for every server frame from the first; `once`, console lines that appear exactly once;
`last_frame_text`, text the last frame line must hold; `hudstat_runs`, `hudstat_end`, `hudstat_levels` and
`hudstat_stat`, how many runs of consecutive ticks hold a `hudstat=` of that stat, whether the last tick does, and how
many different levels (for a number, values) it shows at least; `state` and `state_never`, text some line of the
client-state log must hold, and text none may hold; and `gap_ticks`, a stretch of at least that many ticks without a
frame line, all in
the game with entities drawn (a starved link). A scene's `start_settings` go on the command line after the scene profile
(the null renderer's size, which it
reads when it starts; `layout_classic_1080` and `layout_hud_1080` play at 1920x1080 with `hudsize -1` and 5). A KPNP
scene's `settings` follow `KPNP_SERVER`'s on the command line and can replace them, and `p32_accepts`
counts the protocol 32 accepts a KPNP scene's client takes (a cinematic, a level the library refuses): its netchan datagrams are taken only on those connections, and on no other. `report_twin` shows a scene's differences from its twin without failing on them. Every play, of every scene and
twin, fails if its client-state log holds a wall-clock figure (a close line's or a `perf.window`'s time, `play.py`'s
`WALL_CLOCK`): the logs that are hashed hold none, and the same check runs on the server scenarios' `svrec.txt`.

| Scene | What |
|---|---|
| `kpnp_entities` | entities: spawned with the map and in the game, moving, turning and animating, a model and a skin that change, fading and growing, removed and spawned again under the same number, model parts, directional lights |
| `kpnp_player` | the player walks, jumps, crouches and turns; the client's prediction misses nothing on a level floor |
| `kpnp_effects` | sounds from an entity, from the player and at a position; a temporary entity; muzzle flashes |
| `kpnp_hud` | prints of each level, centre prints, the layout, the inventory, the stats, the status bar, a chat line, configuration strings set during the level |
| `kpnp_stuff` | a stuffed message, run as over protocol 32: the say comes back as chat, the bind is in the list of binds as the server's, the exec's file runs and the sound is registered (twin) |
| `kpnp_stuff_bind`, `kpnp_stuff_bind_restore`, `kpnp_exec_downloaded`, `kpnp_exec_server_files`, `kpnp_stuff_crash_refused` | the protocol 32 scenes of a server's stuffed text of those names played over KPNP (`over_kpnp`), each with its twin: the same prints |
| `kpnp_stuff_refused` | `stuff_refused` over KPNP with its twin, the player's reads of the cvars two server frames apart (asked closer, the server's answers come in one frame over KPNP, whose commands reach it a frame sooner, and in two over protocol 32) |
| `kpnp_stuff_kpnp_refused` | the server's `set cl_kpnp 7` and `cl_kpnp 7` are refused by name, as the other settings only the player may change, and `cl_kpnp` keeps the value the play started with (1; 0 in the twin); `stuff_kpnp_refused` is the same over protocol 32 alone |
| `kpnp_game_text` | what a game stuffs runs as over protocol 32 (twin): a check word stuffed from ClientBegin, before the client's first snapshot, is forwarded to the game, which answers it; then twice in the level, check words with cvars expanded, kpded2's patch word (never acted on or forwarded), an exec of a file that sets cvars, the settings a game changes (`fov`, `sensitivity`, `m_pitch`, `m_yaw`, `gl_polyblend`, `cl_nodelta`), a `cmd`, a bind shown as the server's, a sound, an `unbind` refused by name and a command split over two messages, which does not join (the command buffer ends a line at the end of each message of server text, on both protocols); a pass forwards seven commands, as many as protocol 32's server runs of one packet; the stub game's answers show the values the words gave (`game_text_words`, which `host.game_words` sends too, in one message, where the split command joins and a `wait` holds the commands past the seventh for a frame) |
| `kpnp_stuff_signon` | protocol 32's sign-on words stuffed in the level (`changing`, `precache`, `precache 1`, `cmd new`): the client stays in the game with no loading plaque (a debug line says each word is protocol 32's sign-on and not run), enters the game once, and the server counts the forwarded `new` in `signon_ignored` (no twin: protocol 32 changes level on these words) |
| `kpnp_stuff_reconnect` | the game stuffs `reconnect`: the client closes with the reason `finished`, connects again over KPNP and is in the game at the end (no twin) |
| `kpnp_game_sound` | a game's own sound message (message 11) to the player three times, reliable and not, with and without the volume and the attenuation: the server carries each as a `kp.sound` event, and the client's state is the twin's (the server scenario `kpnp_game_units` checks each event's values) |
| `kpnp_game_tail` | the status bar padded to 128 bytes, so that its ending zero is slot 9's first byte, then the game's own write of slot 9: the server sends entry 7 again, the bar and the tail, and the client's status bar is both together, as the twin's |
| `kpnp_kingpin` | Kingpin's own state: the level's two fogs, a light flare and junior lights (configuration strings), an entity lit by the junior lights, second render flags, a light flare set in the level; as the protocol 32 twin draws them |
| `kpnp_junior_unset` | an entity lit by a junior light that is never set and then by one that is: the list ends only past the entries the level declared for `kp.juniors`, so the second light is kept; as the protocol 32 twin draws it |
| `kpnp_flare_again` | two light flares, the first set again in the level: both stay, as KPNP can set an entry again (no twin: protocol 32's list ends at the flare set last) |
| `kpnp_old_origin` | old origins: a beam's (its other end) moved each frame, an entity that teleports with its event, one moved more than 512 units, one spawned in the level and the player's teleport, each as the protocol 32 twin draws it (a KPNP record carries an entity's old origin, a fresh field, only when it starts afresh, such as for an entity new to the client and for a beam whose far end moved, whose row the server marks) |
| `kpnp_beam` | beams: one whose far end (its old origin) moves each frame, an entity that becomes a beam while it stays and whose far end then moves, and a beam spawned in the level whose far end moves; the server marks each row afresh, and the client draws each far end as the protocol 32 twin does |
| `kpnp_beam_retaken`, `kpnp_beam_retaken_nomarks` | a beam's number freed and taken by a new beam with another far end, five times, while the client is sent a snapshot in one server frame of four (`host_kpnp_every 4`): four of the beams are away for one server frame, between two snapshots, and the fifth over a snapshot. With the server's marks the client's state shows each new far end (protocol 32 sends a beam's old origin in every frame; no twin: its client is sent every frame); `_nomarks` leaves the marks out (`host_kpnp_nomarks 1`) and must show the break they prevent: the four keep the far end the client held, and the fifth, sent whole by libkpnp's rule for an entity a snapshot after the client's base did not hold, shows its own |
| `kpnp_stuff_macro` | a stuffed `cmd` with cvar macros: the client fills them in (the player's value is said) and refuses a private cvar, as the protocol 32 client does (twin) |
| `kpnp_print_spoof` | a refusal print from another address while the client connects (`host_spoof`): the text is shown and the client enters the game over KPNP (no twin: such a print in the frame the client enters comes before the server's over protocol 32 and after it over KPNP) |
| `kpnp_rcon` | an rcon command on a KPNP connection reaches the server and its output comes back |
| `kpnp_table_bound` | the client's bound on a server's table: from the second level on the server declares `kp.lightstyles`, a table that cannot pass protocol 32's size, wider than the client holds (`host_kpnp_widen`); the client refuses the level with a line and leaves (no twin) |
| `kpnp_sound_pitch` | the client's bound on a sound's pitch: a voice sound of a few samples with the time offset -0.00001 (`voice_test`) is played unpitched |
| `kpnp_sound_bounds` | the client's bounds on a sound's `KP_sound` fields: on a level that declares them (the second: the stub game's `soundext` looks the extension up on the first) the server gives three sounds a start of 4,000,000,000 ms, a low-pass of 20,001 Hz, a dry share of 300 and flags with every bit the header does not define (`host_kpnp_sound`): the client plays them without those values, prints one console line for the level, keeps the connection and plays on (no twin) |
| `kpnp_qbsp_areas` | gen_areas (3,001 areas) over KPNP: every frame line and the renderer get the whole 376 bytes of area bits, where protocol 32 holds 255; the client is not dropped (no twin) |
| `kpnp_qbsp_rooms` | gen_rooms_q, a QBSP map protocol 32 clients can't play, over KPNP while an area portal opens and closes; its twin is the local protocol 32 client, which the server still admits |
| `kpnp_level_change` | two `gamemap`s, from gen_rooms (one byte of area bits) to gen_areas (376), the second while the client hears nothing (`host_netdrop`), so that it reads the third level's LEVEL before it can enter the second: the connection stays, the replaced level's entry is no error, the client loads the new map, carries the 376 bytes and its prediction misses nothing (no twin; in the AddressSanitizer set by its name) |
| `kpnp_starved` | nothing the server sends reaches the client for four seconds (`host_netdrop`): the client still draws the last frame's entities, stays connected, takes frames again after, and its close line counts the snapshots it missed (no twin) |
| `kpnp_stuff_begin` | the game stuffs `cmd begin`: the client forwards it, the server ignores it (one ClientBegin) and counts it in its close line's `signon_ignored` (no twin) |
| `kpnp_crowd` | 150 entities glide in one room, each changing in every snapshot; the twin's differences are shown, not failed on. The client is the server's local one, whose rate the library does not apply, so nothing is held back: that is the twin runs' and the play-test's to show |
| `kpnp_vis_long` | the client counts 8 areas in gen_areas (`host_areas`), as a client whose map has fewer areas than the server's: it closes at its first snapshot with "the snapshot's area bits are 376 bytes, the map has 8 areas" (no twin; in the AddressSanitizer set by its name) |
| `kpnp_wide_walk` | the player walks along gen_wide's corridor from x = 3,950 past 4,096 units, where protocol 32's 16-bit position ends: the server moves it through the extension, the snapshots carry the position whole, and the client predicts each command with the wide move and misses no more than over kp.pmove (kpnp_player): nothing on a level floor |
| `kpnp_wide_view` | the view at x = 30,000 of gen_wide, with a box in front of the player: the player's position in the frames (pmw=), the view's origin and the box are where the server put them, not cut to 16 bits |
| `kpnp_wide_tent` | two temporary entities near x = 20,000 of gen_wide, beside the player: the server sends the game's messages as GAMEDATA (the items of its write calls) and the client reads each position whole, where protocol 32's short would wrap |
| `kpnp_wide_none` | a level whose movement the client does not know (host_kpnp_movement: the server names kp.pmove.test, with no identity): the client stays connected and does not predict; the player walks by the server's frames alone |
| `kpnp_wide_listen` | a listen server with sv_kpnp 0 (a deathmatch for two) starts a wide level: the server object serves the local client alone, the console says that the local client plays the level over KPNP and that only the host can join, and the host's player joins over KPNP through the in-memory loopback and is in the game at the end |
| `kpnp_wide_classic_range` | a classic level's player row with a position beyond 16 bits (host_kpnp_far: the server adds 300,000 eighths to the x it writes): the client cannot hold it on a level of kp.pmove, closes the connection with CANNOT_HOLD and a line naming the position, and takes nothing of the snapshot |
| `kpnp_wide_single` | a single player game (maxclients 1, sv_kpnp 0) that goes from a classic level to a wide one over KPNP from the first level, on one connection until the load: the host's player joins gen_rooms over KPNP through the in-memory loopback, a pause and its end, then gamemap to gen_wide, which is declared wide: no reconnect (the game hears neither ClientDisconnect nor a second ClientConnect; the client reads the wide level's LEVEL on the same connection); a save and a load of the wide level, which closes the connection as a restart, and the client joins the loaded level on a new one (no twin) |
| `kpnp_tables_level` | a level with wide tables over KPNP: gen_models300 declares 1,000 models, 600 sounds and 400 pictures, with 300 brush models (the door is `*300`, a second brush entity is on `*254`); the client holds the tables at the level's sizes: the door and the second brush entity are drawn and solid as brush models (not as the player's model, index 255), an entity whose model is 400 and a part whose model is 500 are drawn, a sound of index 450 is played and an ammo icon of index 300 is on the status bar; a video restart and a sound restart in the middle of the level register every entry again (no twin) |
| `kpnp_tables_demo` | the same level, recorded and played as a KPNP demo (see "The KPNP demo and peer tests"): the demo records the tables at their declared sizes, and its play shows what the live play showed (no twin) |
| `kpnp_tables_single` | a single player game (maxclients 1, sv_kpnp 0) through gen_rooms, gen_models300 with wide tables, gen_rooms and gen_models300 again over KPNP from the first level, on one connection until the load (no reconnect at the change to the level with wide tables); a model registered in play on the last level is set after the level began (a table entry past the classic range, sent as TABLE_SET), a save and a load give the level back with that entry, and the client is in the game at the end; every level starts from the classic table sizes (no twin) |
| `kpnp_tables_late` | the server declares `kp.models` again with more entries after the level is loaded (`host_kpnp_late`): the table would grow and move the client's model tables under the level, so the client closes the connection with reason 2 and a line naming the table, joins its own server again and plays the level on (no twin) |
| `kpnp_part_past_table` | from the second level on the server declares `parts.wide` and gives part 0 of every entity row the model index 256, one past the client's model table (`host_kpnp_part`): the client refuses the snapshot with reason 1 and a line, and joins its own server again, which sends the same rows (no twin) |
| `kpnp_part_int_max` | the same with the model index 2,147,483,647, the largest `parts.wide` carries (no twin) |
| `kpnp_part_past_declared` | a second level that declares `kp.models` with 200 entries (`host_kpnp_widen`) and gives part 0 of every entity row the model index 220, inside the client's table of 256: the client holds a part to the entries the level declares, and refuses the snapshot with reason 1 and a line |
| `kpnp_direction` | an entity's direction (the stub game's `enttable`, so the level declares the fields): a second player's entity, drawn as a custom player (model 255) with a money bag and a server model in part 7 and turned to 45 degrees, is given the direction yaw 90, pitch 30 (`dir`) and turned to 50 degrees; `host_parts` lists its scene entries before, with the direction and after `dir ... clear`: the money bag, which the own parts' angles turn (the generated data has no player model, so the own parts draw nothing), at the direction's yaw and a third of its pitch while it has one, part 7 at the entity's angles throughout; a plain model given the same direction is drawn at the entity's angles throughout (no twin: protocol 32 sends no direction) |
| `p32_player_server_part` | `kpnp_direction`'s level played by a protocol 32 client: the custom player with a money bag and a server model in part 7 is drawn by its own models alone, as protocol 32 always drew it, so `host_parts` lists the bag at the entity's angles and no part 7 (no twin: over KPNP part 7 is drawn and the direction turns the bag) |
| `kpnp_direction_hostile` | `kpnp_direction`'s first level, then one whose server declares `KP_direction.y` and `.x` as reals and stages 1e30, 400 and -400 in them in turn (`host_kpnp_dirreal`): the client reads each as no direction, the money bag stays at the entity's angles, and the connection stays (no twin) |
| `kpnp_entity_shape` | an entity's own shape (the stub game's `enttable`, so the level declares the fields, and `eshape`): the client walks the engine's Pmove into four shaped entities and predicts with the shapes the snapshot carries. A box rolled 30.1 degrees (a visible model, drawn rolled the same way) whose shape is off-centre (y 0 to 32 in its own frame) stops the player's head at its lowered end and lets it by on its raised side, where an unrolled, centred or wrong-way box would block; a ball lets the player by under its rounded side where its box would stop the head, and stops it head on; a box turned 45 degrees about the vertical slides the player along its face into the side wall. Every trip's view is pinned, and the client predicts without a miss (no twin: protocol 32 predicts the upright box) |
| `p32_entity_shape` | a protocol 32 client on `kpnp_entity_shape`'s level: it is sent each entity's upright box and predicts with it; walking into the lowered end and along the turned box, it is corrected by the server's snapshots, and the structured log holds the prediction misses (the expected behaviour). It is sent only what a level without shapes sends it |
| `kpnp_entity_capsule` | an entity's own capsule (`eshape ENT capsule`; the level declares the shape's thirteen fields): a capsule lying across the client's lane, rolled 90 degrees so that it runs from a raised end to a lowered one; the client walks the engine's Pmove past the lowered end's rounded side, where the capsule's bounds would stop its head, and head on under that end, whose underside stops it, and into the sloping side beside it, which turns it aside; each pinned view is worked out from the capsule, the client's shape line holds kind 3 with its ends, and it predicts without a miss (no twin: protocol 32 predicts the upright box) |
| `kpnp_shape_hostile` | a server that declares the shape's twelve lengths as reals (`host_kpnp_shapereal 1`) and stages in turn a box of 1e30, a box of 5000, a ball whose cube has unequal sides, a box with no thickness in z, kind 9, a capsule whose margins differ and a capsule whose ends lie closer than 1/8 on every axis: the client takes none of them as a shape, predicts the packed box (the player stops at its face), misses nothing, and the connection stays (no twin) |
| `kpnp_shape_hostile_kind` | a server that declares `KP_shape.kind` as a real (`host_kpnp_shapereal 2`) and stages 300 in it: the client closes the connection with reason 7 (cannot hold), never reason 1, with its line for a value it cannot hold; after the setting is changed back the client joins its own server again and is in the game at the end (no twin) |
| `kpnp_part_layout` | an entity's part layout (the stub game's `enttable`, `partlayout`, `elayout`, so the level declares the table and the field): a custom player with a money bag and server models in parts 0, 2 and 7 whose layout has three groups (part 2 as the entity, part 7 as the entity at a fixed frame, parts 0, 1, 3 and the attached model turned by the direction about a pivot, each offset), a plain model whose own model keeps the entity's angles and whose part 0 turns about a pivot, and a custom player whose layout holds part 7 alone, so that its bag and other parts are the client's own drawing. `host_parts N origin` lists each one's entries before the direction, with it, with a yaw that the clamp holds, and (the first one) after `elayout N 0`; the expected origins, angles and frames are worked out in `clscenes.py` from the groups (`Body.draw`). On a second level with no layout and no direction, the money bag's origin while the yaw lerps is the offset along the entity's state angles, not the lerped angles (no twin: protocol 32 sends no layout) |
| `kpnp_part_layout_tilt` | a turn by the direction on a tilted entity (pitch 20, roll 30): a plain model's group has its forward axis on the direction (pitch 30, yaw 90) with the roll its local turn leaves, and a custom player with a direction and no layout is drawn by the client's own turn in the entity's frame (no twin) |
| `kpnp_part_layout_own` | the client's own entity drawn by a layout in the chase camera of the example movement module's second type, the game giving it the direction yaw 90: the client turns its own entity by its predicted view instead, so with the view level and straight ahead the direction group's angles equal the entity's, at rest the origin is the offset ahead of the placement, and the prediction misses nothing (no twin) |
| `kpnp_part_layout_hostile` | eight layout texts no client may take (`host_kpnp_layout`: upper case, 127 bytes, a NaN word, two groups holding one part, turn 2, frame rule 2, a factor of 17, a minimum above its maximum), each drawn as the client's own, a ninth sent as it is and drawn by its layout; then a level declaring `KP_part_layouts` with 300 entries (`host_kpnp_widen`): left unbound with a line, no layouts, the connection stays (no twin) |
| `kpnp_entity_light` | an entity's lights (the stub game's `enttable`, `lightdef`, `lightset`): number 1 (a point light, a spot with a cookie aimed along the entity's direction, a point light past a wall, which stops short of it), number 2 (a spot with a flare converging on where the entity's direction meets the map, whose cookie is missing) and number 3 on the client's own entity (a spot in the view's frame converging on where the view looks); numbers changed, taken away and given to an entity that is then removed. Each scene's lights are in the replay record (no twin: protocol 32 sends no lights) |
| `kpnp_entity_light_wide` | a second level whose server declares `KP_lights` with 300 entries (`host_kpnp_widen`), more than the client's 256: the table is left unbound with a line, no entity's lights are drawn, and the connection stays |
| `kpnp_entity_light_refused` | a second level whose light number 2's entry has an upper case letter (`host_kpnp_light`), which no client takes: entity 4 keeps number 1's lights, entity 5 on number 2 has none, and entity 4 moved to number 2 loses its lights; the connection stays |
| `map_lights` | a map's own `kp_light` entities on the generated rooms: a point light, a spot whose style pulses, a spot aimed at a target in the other room, and one refused with its line (`Map entity 6 is not used as a kp_light: range`) |
| `kpnp_local_single` | single player (maxclients 1, sv_kpnp 0) over KPNP from the first frame: a stuffed `set` runs; a pause holds the player where it was put (a mark while paused shows that place on the client and the server) and it walks once the pause ends; `timescale 2` for a second; a save; `gamemap` to gen_rooms2 on the same connection; a cinematic with gen_rooms after it, which the client plays over protocol 32 (the one protocol 32 accept: no game library runs a cinematic) and then joins gen_rooms over KPNP again; the load of the save closes that connection as a restart and the client joins the loaded level on a third (no twin) |
| `kpnp_local_listen` | a listen server for two (deathmatch 1) with sv_kpnp 0: the host's player plays over KPNP all the same, from the first level, and the console does not say that only the host can join; the key's absence from the server information is `unit.svkpnp`'s (no twin) |
| `kpnp_local_refused` | single player: the library refuses the second level's declaration (`host_kpnp_widen` gives `kp.lightstyles` one entry more than any client can state); the server says KPNP is off for that level and closes the connection as a restart, keeping the slot: the client's next accept is protocol 32's and it plays no protocol 32 datagram before it, the game hears no ClientDisconnect, and the player plays gen_rooms2 over protocol 32 (no twin) |
| `kpnp_local_stall` | single player through three stalls of the whole process longer than KPNP's thirty seconds of silence (`host_stall`: 31 s as the first level loads, 32 s at a `gamemap`, 33 s at a load): no connection is closed for silence; the level change keeps the connection and the load restarts it (no twin) |
| `kpnp_local_demo` | single player: `record` writes a KPNP demo (`demos/kld.kpnp`) and prints the two lines that say the original game cannot play it and how to get a `.dm2`; `stop` ends it; `host.kpnp_demo` plays a recording of it against the live play (no twin) |
| `kpnp_vehicle` | the example vehicle module's car (movement type 16, see "The movement module tests") where `kpnp_player` stands: the player drives within the room (throttle, a turn to each side, the brake, reverse); each snapshot's player row carries the module's state words, the client predicts with the module from them and misses nothing; its twin is the local protocol 32 client, whose frames take the record the server kept with the last frame it sent |
| `kpnp_vehicle_withheld` | the same drive on a second level on which the server declares none of the state words while its module keeps the record (`host_kpnp_nostate`): the client predicts from zeros and misses (no twin) |
| `kpnp_wide_vehicle` | the car on gen_wide from x = 3,950 past 4,096 units (`kp.movecode.wide`): the prediction misses nothing and the last frame holds the position past 16 bits |
| `kpnp_vehicle_bike` | as `kpnp_vehicle` on the module's bike (movement type 17), whose record holds its lean too |
| `kpnp_vehicle_bike_chase` | as `kpnp_vehicle_bike` in the chase camera: the camera follows the predicted origin, and the player's own model is drawn there, turned to the predicted view's yaw |
| `kpnp_vehicle_oriented` | the bike on gen_ramp (`gen/ramp.py`: a floor, a ramp rising 64 units over x 256 to 512 whose crest meets the side of a separate platform brush, walls): it drives up the ramp, over the crest onto the platform and through a turn to the left into the wall, its body swept as a box turned with it (`kp_trace_oriented`); the client predicts every command through the oriented sweeps of its own world and misses nothing, and the prints pin where the view is on the platform and at the wall; its twin is the local protocol 32 client, which predicts with the module too |
| `kpnp_vehicle_sphere` | the bike on gen_kerb (`gen/kerb.py`: a floor, a kerb 6 units high across the path, a deck 6 high ending in a ledge, a beam whose underside is above the body's box and below the rider's head, the end wall): at full throttle over the kerb (lower than the wheels' radius, whose spheres roll over it), up onto the deck, off its ledge and into the beam, where the head's sphere meets the beam's face at speed and the module crashes the bike short of it, where the body alone would have passed under, and holds it for a second, still while back is held, then lets it reverse; the server and the client set the crash on the same command, and the client predicts every command through its own world's sphere sweeps without a miss; `viewpos` at the foot, on the deck, past the ledge, stopped short of the beam, during the hold (at the stop) and after it (reversed); its twin is the local protocol 32 client |
| `kpnp_vehicle_shape` | the example vehicle module against shapes: on the first level the bike rides past a box rolled 30 degrees, off-centre, hanging above the lane: the body passes under the shape's lowered end and the rider's head meets its end face, where the module crashes the bike and holds it (its upright box beside the lane is never in the way); on the second the bike rides into a plate lying on its side, turned 30 degrees and rolled 90, slides along its face and stops at the end wall, where its small upright box would have let it through. The client predicts with the module through the shapes and misses nothing (no twin) |
| `kpnp_hud_text` | a game's HUD elements (`hudtable`, `game/kp_hud.h`): `hudshown` answers OK; a TEXT element at the top right with three lines set as the player enters, one changed later, one emptied and one coloured, drawn in every frame with no layout or inventory showing, and over the scoreboard's layout while it shows; an element with `HIDE_LAYOUT` hidden while it shows; removed at the end. The client log's `hud` lines follow each change (no twin: a protocol 32 client draws no elements) |
| `kpnp_hud_table` | a TABLE of eight rows, as a race's standings (position, name, laps and a right-aligned time), the viewer's row coloured, its rows changed one at a time: each cell at its column's stop; `hudclear` at the end removes it (the log's `hudgone 1`) (no twin) |
| `kpnp_hud_layout` | a LAYOUT element of three slots, each run on its own: a program that draws; one with an open quote, which draws nothing after it while the next slot still draws; one with `client 0 0 0 300 0 0 0`, which is skipped while the rest of that program draws and the client stays; a program whose tokens are separated by new lines and whose `cstring` has a line break, both kept. `STAT_HIDE_HUD` hides the layer for some frames, and drawing the layer does not shorten the status bar's own wait before it shows again (no twin) |
| `kpnp_hud_level` | elements set, 20 more of 1,000 bytes each filled a frame before `changemap`, most of their text still unsent at the change: the client's set is empty on the new level until the game sets it again, the server sends nothing of the old level's, and its close line counts no record unsent (no twin) |
| `kpnp_hud_room` | the game fills the client's 256 elements: the next `hudset` answers `NO_ROOM`; a text that fills the client's text room to the last byte is OK and one byte more answers `NO_ROOM`; after removals the same `hudset` is OK in the next frame (no twin) |
| `kpnp_hud_scale` | at 1920x1080, the layer at the status bar's scale: 1080 / 840 at hudsize 5, 1 at hudsize 0, then larger again at hudsize 5; `scr_hud 0` draws nothing, and the layer draws again at `scr_hud 2` (no twin) |
| `hud_p32` | over protocol 32 (`hudtable`): `hudshown`, `hudset`, `hudtext` and `hudclear` answer `NOT_SHOWN` and nothing is drawn; the client log has no `hud` line |
| `kpnp_vehicle_stat` | the example bike's grip meter as a stat binding (`hudtable`, then `hudbind` of stat 15 to the bike's record word 12 as 64 pictures, a limit picture and a hold): the status bar shows stat 15 as a picture (`pic 15`) and the server's stat 15 is the game's icon, but the layout takes the picture the client works out from the bike's lean after every predicted step, so each tick holds `hudstat=15,VALUE,LEVEL` in one run, at seven levels or more (0 to 5 and the limit picture), and the prediction misses nothing (no twin: protocol 32 has no bindings) |
| `kpnp_vehicle_stat_unpredicted` | the same meter where the prediction is off: the layout shows the server's icon while `PMF_NO_PREDICTION` is set (server frames 21 to 23) and after `cl_predict 0`; the ticks hold `hudstat=` in two runs and not on the last tick (no twin) |
| `kpnp_vehicle_stat_demo` | `kpnp_vehicle_stat` recorded and played as a KPNP demo (`host.kpnp_demo`): the live play's ticks hold `hudstat=`, the demo's play does not predict and its layout shows the server's stat (no twin) |
| `kpnp_hud_bind_speed` | a classic level (no movement module): stat 15 bound in the normal movement type to the speed across the ground as a number (`num 3 15`, beside a HUD TEXT element), the server's stat 15 being 777; the player stands, walks forward and is left to stop: the ticks hold `hudstat=15,SPEED,-1` in one run, rising to the walking speed of 160 and back to 0, and the status bar never shows 777 (no twin) |
| `hud_bind_p32` | the speed binding with a protocol 32 client (`hudtable`): `hudbind` answers `OK` (a binding belongs to the level), a protocol 32 client is sent none: no tick holds `hudstat=`, and the status bar shows the server's stat while the player walks |

The `kpnp_vehicle` scenes run the example vehicle module (`tests/movecode/vehicle/`, `modfile.vehicle_bytes()`), whose
body sweeps are oriented (`kp_trace_oriented`) and whose wheels and rider's head are spheres (`kp_trace_sphere`), so
its server admits only clients that take up the oriented trace's and the sphere trace's extensions: its file is a home
file, `movecode/vehicle.wasm`, and `sv_movement` names it among the scene's `settings`, which the server reads before
the game starts. Each scene's prints hold the server's line for the module it loaded (its length and
SHA-256), and its `never` list movelevel's line for a step that failed and the client's for a level it does not
predict. The structured log holds the console's prints too, as `ev=print msg=...` records: `kpnp_vehicle_withheld`
finds the line `cl_showmiss` prints there, since a scene's `prints` are whole lines.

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

- `map NAME` (`Scenario.map`: `gen_rooms` unless the scenario names another), `set NAME VALUE` (a setting on the engine's
  command line; `set sv_kpnp 1` in the `kpnp_*` scenarios), `end TIME` (milliseconds of the virtual clock).
- `client N ADDRESS QPORT JOIN LEAVE INPUT [OPTION...]`: scripted client N (from 1) at a numeric address and port, with
  its qport, joining at JOIN and leaving at LEAVE (0: it stays), playing the input file INPUT (in the scenario's
  folder). The options: `challenge=wrong` (it connects with its challenge plus one), `silent` (it leaves without the
  three `disconnect` datagrams), `handshake` (it writes a line `hs` with the reliable datagrams it was sent from its
  `new` to its `precache` and a hash of the configstrings and baselines in them), `rejoin=T` (after leaving it joins
  again at T, from the same address with the same qport; T is later than LEAVE, which is not 0), `cmp` (it adds the
  connect word `cmp=1`), `fps` and `fps=N` (it adds kpded2's connect word `fps`, and when the server stuffs its rate,
  `\x7Fp fps R`, it asks with its next datagram for N updates a second, or for R with `fps` or an N above R, by the
  string command `\x7fp upd N`, as the engine's client does) and `kpnp` (it asks for KPNP, KP-RFC 0003, with its connect
  word, through libkpnp's client; refused by a host built without libkpnp, see below). With `kpnp`, also: `table_entries=N` (it states that it holds N table entries in all, up to 4294967295, in place of 65536), `view=N` (it
  states that it holds N entities, up to 4294967295), `rate=N` (it states a rate of N bytes a second, up to 4294967295,
  in place of 25000), `idle` (it sends no command), `garble` (the first INPUT it sends carries a count of commands the
  protocol does not allow), `signon` (its input file's `say signon` sends protocol 32's twelve sign-on and download
  commands, two forms of `begin` with a byte 0xFF and a chat line with one, which no input file can hold), `marks` (its
  input file's `say marks` sends marks no input file can hold: control and 8-bit bytes in the text, a lone quote inside a
  word, 1,000 characters of text, and the command in capitals), `late=MS` (it
  sends nothing until MS milliseconds after the server's answer, so it is accepted but has not said hello; the library
  ends such a connection after five seconds), `word=TEXT` (its connect request carries TEXT as its connect word,
  which libkpnp's client would not write), `movecode` (it offers the two extensions a client built before the
  declaring movement modules offers with movement modules on, wide movement's and `KP_DRAFT_MOVECODE_1`:
  `Netkpnp_Extensions`), `modes` (with `movecode`, it offers the third too, `KP_DRAFT_MOVE_MODES_1`, as a client built
  before the oriented trace does), `oriented` (with `movecode` and `modes`, it offers the fourth too,
  `KP_DRAFT_MOVE_ORIENTED_1`, as the engine's client does when its movement modules answer the oriented trace),
  `sphere` (with `movecode`, it offers `KP_DRAFT_MOVE_SPHERE_1` too, as the engine's client does when its movement
  modules answer the sphere trace), `later` (its first connection is protocol 32's; it asks for KPNP after the server
  sends `svc_reconnect`), `wide` (it offers only `KP_DRAFT_MOVE_WIDE_1`, as the engine's client does with movement
  modules off) and `hud` (it offers `KP_DRAFT_HUD_1` with the room the engine's client offers, after wide movement's
  extension, as a client that draws a game's HUD elements). ADDRESS may be `local`: the server's local client, its
  datagrams from the loopback (one per scenario).
  With `kpnp`, a level's file list (KP-RFC 0003 section 12): `files` (each manifest entry and its answer are lines of the
  log), `fetch=TEXT` and `skip=TEXT` (an entry whose path holds TEXT, `*` for every one, is fetched or skipped; any
  other is held; fetched content is kept in memory for the process, so a later connection resumes or holds it),
  `stop=N` (it closes once N bytes of a fetch are held), `alter=TEXT` (it appends a byte to the server's file of the
  first entry that matches, as the server's disk changing under the list) and `damage` (it flips a held byte before a
  resume's bytes are given back). With `files`, the entry whose hash is the level's movement identity (the movement
  module's SHA-256) also gets a line `file marked` with its whole hash.
- `op TIME COMMAND`: a line the operator types on the server's console at that time, in the order of their times.
- `sv FRAME VERB ...`: what the stub game does at that server frame of the map, as in the client scenes (see "The client
  scenes"); with four clients the map's door is entity 5 and a scenario's entities start at 6. The stub game counts
  the two frames the server runs as a map settles, so its frame F is the server's F - 2, and on a server at 40 frames
  a second (`set sv_fps 40`) its frames are 25 ms apart (`svscenes.py`'s `at` gives the frame at a 10 Hz frame's time).
- The stub game sets the game features of the scenario's line `sv 0 features N` (none without one): the bits of N
  that the server offers in `sv_features` go into `g_features` (kpded2's) in its `Init`. With `GMF_VARIABLE_FPS`
  (2048) it follows `sv_fps`, and prints `framerate ENT N` when a client enters the game (ENT its entity number, N the
  frames a second the server wrote in its `gclient_s.framerate`) and for each client at a `rates` line. Its clients'
  `gclient_s` hold kpded2's fields after `ping` (pov, team, noents, framerate), 16 bytes after `gclient_s`, the size
  the blessed traces hold.
- The stub game sets its entity limit (`max_edicts`) in its first `Init` from the scenario's line `sv 0 edicts N`
  (`MAX_EDICTS`, 2048, without one, and when the game starts again).
- `expect N STATE at TIME`: the server's record of client N is in that state (`free`, `zombie`, `connected`,
  `spawned`) at that time; `svplay.py` checks it (a client that has no record is `free`).
  `expect N sent "TEXT"`: a connectionless datagram to client N starts with TEXT, `expect N repeated "TEXT"`: more
  than one does and they are all the same (an answer sent again), `expect N kpnp "TEXT"`: a `kpnp N` line of the log
  starts with TEXT, `expect N nokpnp "TEXT"`: none does, `expect N kpnp_count "TEXT" C`: exactly C
  do, `expect N kpnp_order "TEXT"...`: lines start with each TEXT in that order (others may lie between), `expect N
  kpnp_reach E X`: a snapshot client N read lists entity E at x >= X, `expect N
  kpnp_ticks S`: each snapshot client N read is of the tick S after the one before (its `snap` lines' `tick=`), `expect con
  "TEXT"...`: a console line holds every TEXT, `expect nocon "TEXT"...`: none does, `expect log "TEXT"...` and
  `expect nolog "TEXT"...`: the same of the events of the structured log the play left (`last-run.log`, each event
  from its name on: the server's `kpnp.closed` is there and never on the console), `expect log_count C
  "TEXT"...`: exactly C events hold every TEXT, `expect file "TEXT"...`: a `file` line of the server's record holds
  every TEXT, `expect no_file "TEXT"...`: none does, `expect file_count C "TEXT"...`: exactly C do, `expect file_order
  "TEXT"...`: lines hold each TEXT in that order, and `expect N conn "TEXT"...`: for each KPNP connection the server
  accepted for client N (the `cid=` of its answers), an event holds `conn=` with that identifier and every TEXT, all
  as the log writes them (`\x0a` is a new line). `expect N sent_ends "TEXT"`: a connectionless datagram to client N
  ends with TEXT, `expect N nosent "TEXT"`: none starts with it; `expect N got "TEXT"` and `expect N nogot "TEXT"`: a
  datagram of protocol 32 client N's connection (not a connectionless one) holds TEXT (as ASCII), or none does; `expect ge_count C
  "TEXT"...`: exactly C calls into the game (the game-interface trace's `ge` lines) hold every TEXT, `expect ge_levels C
  FIRST LAST "TEXT"...`: the same among the calls of the levels FIRST to LAST the game started (from 1; a level runs
  from one SpawnEntities to the next); `expect N status_ping "NAME" LEAST MOST`: the last status reply to query client N
  lists NAME with a ping from LEAST to MOST milliseconds, `expect N status_rtt "NAME" WITHIN`: within WITHIN
  milliseconds of the round trip in the server's `kpnp.closed` for NAME. A client with the
  option `kpnp` that is never accepted as a KPNP client fails the scenario unless it says `expect N nokpnp
  "accepted"`. `expect N gaps`: client N is not held to the datagram in every
  ten server frames (see the scenario's check), and `expect N suppressed`: a `cl N` line of the log has `suppress`
  above 0 (the server held back frames to a client whose rate was too low), and `expect N rate R at TIME`: the
  server's rate for client N (the `cl` lines' `rate`) is R at that time.
- `net KIND DIRECTION CLIENT POSITIONS`: an impairment of the datagrams of scripted client CLIENT in one direction,
  `c2s` (to the server) or `s2c` (to the client), by their position from 1 (connectionless datagrams count). `net drop
  c2s 1 40` loses the 40th, `net drop s2c 2 30..32` the 30th to 32nd, `net dup c2s 1 80` delivers the 80th twice, `net
  swap s2c 2 70 71` holds the 70th until the 71st is sent and delivers it after that, and `net delay c2s 1 120 by 150`
  delivers the 120th 150 ms after it was sent (`by` is 1 to 60000; a range delays each of them). The host
  applies them where it carries a datagram, and under `--wake events` the next held datagram's time is a wake. The bytes
  of a datagram are never changed. The server log writes an `out` line when the server sends, so a lost `s2c`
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

- `info`: the first is the userinfo the client connects with, a later one a userinfo change. `u MSEC field=...`: a move
  command lasting MSEC milliseconds (the names of `usercmd_t`; a field it does not name keeps the last value). `cmd`: a
  string command (`say`, `say_team`, `players`, `score`, `info`, `download`, `nextdl`, `download5`, `nextdl2`, and the
  item and weapon commands `kill`, `use`, `drop`, `give`, `inven`, `invnext`, `invprev`, `invuse`, `invdrop`, `weapnext`
  or `weapprev`, or `mark`, with its arguments). `gamecmd "WORD ARGS"`: a command whose word is the game library's own
  (lower case letters, digits and `_`, at most 31, none of `cmd`'s words or the sign-on words the server answers), sent
  as a client's forwarded command, over KPNP and protocol 32 alike; a typo in a `cmd` word is still refused. `wait
  MSEC`: nothing is sent. A file holds at least one move; at its end the client sends its last move again until it
  leaves.
- A file whose first line is `oob "TEXT"` is a query client's: it holds `oob` and `wait` lines only, at least one
  `oob`. At its join time it sends each text as a connectionless datagram, in order (the first word is `status`,
  `info`, `ping`, `ack` or `rcon`), and it never connects. A player's file has no `oob` line.
- The reader refuses anything else, and strings with a semicolon or a control character, or with a quote (a `cmd` may
  hold quotes in pairs; `$` is allowed): a scripted client sends only what the engine's client writes.

A scripted client asks for a challenge at its join time, connects, and follows the handshake by the command the server
stuffs at the end of each chunk (`cmd spawnack`, `precache`, and on a map change `changing` and `reconnect`); after
`svc_reconnect` (the server was restarted) it starts again from the challenge. Once the first frame after its `begin`
arrives it sends a move command in each datagram with the two before it, as the engine's client does, and the move
checksum, with the engine's own netchan, move writer and checksum. It acknowledges the frame number that opens a
datagram without a reliable part, and keeps the last one otherwise. It leaves with the engine's three `disconnect`
datagrams. As the engine's client does, it asks again for a challenge, or for the connection, every three seconds until
it is answered (the scenarios so far are answered at once, so it never does).

A client with the option `kpnp` (`server/svkpnp.c`) adds the connect word libkpnp's client gives it to its connect
request and hands the answer to the library: accepted as a KPNP client, its datagrams both ways are the library's from
then on (`kin` and `kout` lines of the log). It binds the engine's four classes, enters each level it is sent, and once
in the game sends its input file's moves as commands and its console and userinfo lines; it leaves with its CLOSE. It
reads every snapshot, event and unit of game bytes, and each thing its library tells it is a `kpnp` line of the log:
`accepted`, `connected`, `ext` (an extension active on the connection), `level` (with the level's `open` bit),
`movement` (the level's movement and its identity in hex, when it is not `kp.pmove`), `class`, `class prefixed`
(after a class line, the class's fields under the project's prefix `KP_`, each placed from the class's end,
`end-3=NAME:FORM.ENC.PARAM`; none for a class without such fields), `table`, `tableset`,
`ready`, `entered` (a level it entered), `stale ready` (a READY of a level a later LEVEL replaced before it was
entered), `vis bytes` (the length of a snapshot's area bits, when it is not the last one's), `signon sent`, `snap` (the
tick, the newest command the server applied, the entities and the player's origin), `stats`, `seen` and `gone` (an
entity entering or leaving its snapshots), `dir` (an entity's direction as its row holds it, `dir e=N set=S x=PITCH
y=YAW`, when it differs from the entity's last `dir` line: all 0 before the first, kept across absences and levels),
`shape` (an entity's shape as its row holds it, `shape e=N kind=K mins=X,Y,Z maxs=X,Y,Z`, with ` a=X,Y,Z b=X,Y,Z` after
them for kind 3, when it differs from the entity's last `shape` line, ends included, kept as the `dir` line's),
`layouts L TEXT` or `layouts L empty` (an entry of `KP_part_layouts`, in place of its `tableset` line),
`layout e=N layout=L` (when an entity's `KP_part_layout` changes, kept as the `dir` line's), `wide model` and
`wide part` (an entity that appears whose model, or a part's model, is above 255), a `fault` for a part whose model is
not an entry of `kp.models`, `event sound`, `legacy` (a unit of protocol 32 messages), `gamedata ITEM...
len=N` (a GAMEDATA unit: b byte, s short, l long, f float bits, t string, p position in eighths, d direction, a angle),
`diag`, `kpnp_stats` (its connection's counters and diagnostics, at the end), `closed` with the reason, and `fault`
(something the server sent that it should not have). A `gamemap` sends it the new level on its connection; a server
closing with "connect again" (a `map`, or a change of game folder) sends it back to the challenge. The host and
`kpsvclient` are built with libkpnp when the build names one (`KP_KPNP_DIR`, see the README); without it
`server/svkpnp_null.c` refuses the option, and the scenarios that play a KPNP client or a level only one can play
(`kpnp_*`, `wide_*`, `tables_*`, `entity_shape`, `entity_shape_p32`, `entity_shape_capsule` and the six
`entity_shape_antilag*`) are not registered with CTest.

The scenarios are functions in `server/svscenes.py`; each writes a scenario file and its input files:

| Scenario | What |
|---|---|
| `join_leave` | one client asks for a challenge, connects, follows the handshake, stands for two seconds and disconnects; its slot goes through its zombie time |
| `long_scenario` | more lines of each kind than the host once took (20 `set`, 301 `op`, 70 `net` and 8,302 `sv` lines, and an `sv` line of more than 256 characters and 100 words), which kphost and the stub game size from the file; one client plays through it |
| `round_4` | four clients join a second apart and move for thirty seconds in both rooms and through the doorway, one with a chat line; the game spawns, moves and removes entities and slides the door; they leave in turn |
| `map_change` | two clients in the game; the operator types `gamemap` (the clients reconnect on the new spawn count), later `map` (the server restarts and they connect again from the challenge) |
| `round_16` | sixteen clients join a quarter of a second apart and move for nine seconds, four ways; the game spawns seventy entities (forty of them after the clients are in, enough to fill some clients' frames to the datagram's limit), kills one client and respawns it, and removes ten entities |
| `refusals` | a server with two places: a third client is refused (full), a fourth with a wrong challenge is refused, a client that connects again 1.5 seconds after it connected is ignored until it asks again, one that comes back after its place is free is let in |
| `queries` | an address that is not a client asks for the server's status and info (right and other protocol version), pings it and acknowledges it, while a player is in the game |
| `rcon` | an address that is not a client sends remote console lines with the right and a wrong password: a status and a say are run and answered, the wrong one is refused, the console records each |
| `configstrings` | the game changes the level name, a light style and the status bar while one client plays, then a general string, a model and a picture a frame apart as a second client connects, and empties the general string |
| `prints_sounds_effects` | two clients stand in different rooms with the doorway's area portal closed; the game prints at each level, centre prints, sends a layout, plays sounds and spawns explosions to everyone, to the clients that can hear or see the point, and to one client, reliably and not |
| `game_units` | the game writes messages itself to the first of two clients (`game_units_play`): three sound messages (reliable and not, one with the volume and the attenuation), one of a negative entity, `svc_nop`, message 22 and a sound followed by a print in one message; the second client gets none (the protocol 32 twin of `kpnp_game_units`) |
| `handshake` | two clients join one after the other and each writes a line with the number of reliable datagrams it was sent from its `new` to its `precache` and a hash of the configstrings and baselines in them: its hash file holds the count and the data hash, so a change to how the server paces the handshake shows as a count and not as other data |
| `userinfo_commands` | one client changes its name, its skin and its rate, says a line to all and to its team, and sends the commands players, score and info; the game stuffs a line into its command buffer |
| `command_text` | a client's command with quotes and `$`: the game is handed the words as the server splits them |
| `game_words` | a protocol 32 client sends words only a game library knows (`gamecmd "boost 3"`, `gamecmd "wavehand"`): the server hands each to the game as a client's forwarded command, with its arguments (the protocol 32 twin of `kpnp_game_words`) |
| `kpnp_game_words` | a KPNP client walks and sends the same two words (`gamecmd`) as a console command: each reaches the game as a protocol 32 client's does, with its arguments, and the stub game's `Unknown command` answer comes back as a print; the client is held to the rule that it is sent a datagram in every ten server frames (no `expect N gaps`: the rule counts a KPNP client's `kout` lines) |
| `console` | the operator reads back the five settings the server was started with, then runs serverinfo, dumpuser, say, set, sv, heartbeat and kick; the kicked client's place goes through its zombie time |
| `file_service` | the game reads files with the server's file service (`game/kp_file.h`) and asks where each is (`home:main/-`, `install:main/pak9.pak`, `mount:maps/-`, `link:-/-`, `module:-/-`): loose files of the home folder, one empty and one named in other letter case, a home file that hides the installation's pak file's, a pak file's file behind a home folder of the same name, a file of a folder an asset source mounted, a file a link names, a module source's asset and one it cannot give, a folder, a missing file, the names it refuses, source names that do not fit their buffer, NULL arguments, and a buffer the game keeps |
| `idle` | the game suspends itself on a server with no client; a client connects later, the game wakes and the client plays |
| `entity_collision` | the game sweeps points and boxes through single entities with the server's collision extension (`game/kp_collision.h`) and compares some sweeps with `gi.trace`: the map's door (a point and a cube) and a turned copy of it, a box (a hit, a miss, a start inside, a cube wholly inside, a sweep that does not move), a box with a yaw, which is not turned, a box under the world's floor, which `gi.trace` stops at, trigger volumes of the door's model, turned and not, and of a model that is not the map's (its box), which `gi.trace` passes through, a dead body, which `gi.trace` leaves out, the entities that cannot be hit (not in use, unlinked, made `SOLID_NOT` while linked, `SOLID_BSP` with no model, the world), every argument the extension refuses, and a sweep that goes on from the last one's end in the same result |
| `object_bounds` | the game loads the part boxes of three MDX models and a missing one (`gi.GetObjectBounds`) and asks the server's object bounds extension (`game/kp_object_bounds.h`) for each block's frame count; a second load of one model gives the same blocks, slots that hold no block give 0, and a block loaded after the game clears the server's cache gives its own count |
| `serverrecord` | the operator starts a server demo with two clients in the game and stops it later while the game spawns and slides entities and sends an explosion; the demo's hash is in the hash file |
| `downloads` | a client downloads a file a block at a time with `download` and `nextdl`, asks for a name the server refuses and one that is not there, and downloads another file with `download5` and `nextdl2` |
| `loss` | two clients walk while datagrams are lost, repeated, swapped and delayed in both directions, and all the server's datagrams to one client are lost for three seconds, more than the frames the server keeps, while the game changes a configstring |
| `timeout` | the operator sets the timeout to four seconds; one client stops sending, one leaves without a word, one stays; the server drops the first two as timed out |
| `rate` | one client has a rate of 1000 and one the default, both in the near room among twenty moving entities; the server suppresses frames to the first |
| `reliable_overflow` | the game prints forty long lines to one client in one frame, more than a reliable message holds; the server drops it |
| `antilag_hit` | lag compensation (`sv_antilag`): a shooter who sees the server 200 ms late fires where he sees a target that has since stepped out of the line of fire; the server puts the target back for the shot and it hits (`shot 1 2`) |
| `antilag_off` | the same shot with `sv_antilag 0`: it misses (`shot 1 0`) |
| `antilag_cap` | a shooter 800 ms late: the server reaches back only the default 500 ms, where the target already stood clear, and the shot misses |
| `antilag_cap_raised` | the same shot with `sv_antilag 1000`: the server reaches back the whole 800 ms and it hits |
| `antilag_teleport` | the shot of `antilag_hit`, but the target teleports out of the line of fire: no shot reaches back past a teleport, and it misses |
| `antilag_inside` | the shooter stands inside the target's box as he sees it, not its box now, and fires away from it: the target stays where it is now for the shot, which misses |
| `edicts_over_limit` | the stub game allows one entity more than `MAX_EDICTS` (`edicts 2049`): the server refuses the game when it loads, with the error that names both numbers; the operator starts the map again, the game allows `MAX_EDICTS` this time, and a client joins |
| `closed_level_refusal` | a protocol 32 client asks for a level on `gen_rooms_q`, a map the original game cannot load: after its challenge it is refused with the print that names the map, and the console says that no client can join |
| `closed_level_by_areas` | the same on `gen_areas_i`, a map of the original layout with 301 areas |
| `closed_level_by_lightmap` | the same on `gen_luxels_i`, a map of the original layout with a lit face of 31 by 28 luxels (868, one more than the original game's renderer takes) |
| `closed_level_short_request` | a client with a short userinfo asks for a closed level: the answer is the print, its text cut from the end to the request's length, line feed kept |
| `closed_level_change` | one client is in the game when the operator changes to `gen_rooms_q` (`gamemap`): the server drops it with the print and the disconnect; back on `gen_rooms` (`map`) a client that asks is let in |
| `closed_level_change_quiet` | the client in the game asked for chat only (`msg 3`) when the operator changes to `gen_rooms_q`: it still gets the print that says why, before the disconnect |
| `too_many_inline_models` | one client is in the game when the operator starts `gen_t3_inline1024`, a map of 1,024 models, more than the protocol's 256 model numbers: the server refuses it with the error that names the limit ("... for a game that does not declare wide tables") and the client is dropped; back on `gen_rooms` (`map`) a client that asks is let in |
| `open_level_by_lightmap` | a protocol 32 client joins and walks on `gen_luxels_o`, a map of the original layout with a lit face of 51 by 17 luxels (867, the most the original game's renderer takes): the level is open |
| `open_level_by_areas` | a protocol 32 client joins and walks on `gen_areas_o`, a map of the original layout with 130 areas and 256 area portal records, the most the original game takes: the level is open and each frame carries the 32 bytes of area bits the protocol holds |
| `antilag_hit_40` | the shot of `antilag_hit` on a server at 40 frames a second (`sv_fps 40`, `features 2048`), the shooter sent 10 frames a second: it hits |
| `antilag_hit_40_fps` | the same, the shooter with the option `fps`, sent 40 frames a second: it hits |
| `antilag_cap_40` | the shot of `antilag_cap` on a server at 40 frames a second: the server reaches back only the default 500 ms of the 800 ms, and it misses |
| `fps_refused` | `sv_fps 30`, not a rate the server runs at: the console says so (`sv_fps 30 is not a rate`), it runs at 10 and the client plays |
| `fps_unsupported` | `sv_fps 40` for a game without `GMF_VARIABLE_FPS`: the console says `the game does not support it`, the server runs at 10 |
| `fps_legacy` | a server at 40 frames a second and a client without the connect word `fps`: the game is told 10 (`framerate 1 10`), and it walks, sent frames 100 ms apart |
| `fps_client` | the same with a client with the option `fps`: told the server's rate, it asks for it (`framerate 1 40`) |
| `fps_request` | a client that asks for 30 updates a second (`fps=30`) on a server at 40: it gets 20 (`framerate 1 20`) |
| `fps_slow_rate` | a client with the option `fps` and a rate of 5000, below 15000: held at 10 (`framerate 1 10`) |
| `fps_rate_lowered` | a client sent 40 frames a second lowers its rate to 5000 in the game: it is moved to 10 (`framerate 1 40`, then `framerate 1 10`) |
| `fps_stale_acks` | a client sent 40 frames a second whose datagrams arrive 900 ms late acknowledges frames the server no longer keeps: it is lowered a step at a time, to 10 (`framerate 1 10`), and stays |
| `fps_map_change` | `gamemap` on a server at 40 frames a second: the client sent 40 frames a second keeps its rate and is in the game on the new map |
| `fps_events` | a client sent 10 frames a second on a server at 40; in frames it is not sent the game teleports the player and gives an entity with no model, effect or sound an event: both events reach the client in its next frame (the wire log) |
| `fps_mixed_ring` | eight places, six clients sent 40 frames a second and one sent 10 whose datagrams arrive 900 ms late, among 48 entities: no delta base was overwritten in the entity states the frames share (`expect nocon "delta base for"`), every client stays |
| `fps_serverrecord` | `serverrecord` on a server at 40 frames a second: the demo holds every server frame, the server's rate first; its hash is in the hash file |
| `kpnp_fps40` | a server at 40 frames a second (`sv_fps 40`, `features 2048`), two KPNP clients and a protocol 32 client that asks for 20 updates a second (`fps=20`): each KPNP client is sent a snapshot in every server frame (`expect N kpnp_ticks 1`) and the game is told 40 (`framerate 1 40`, `framerate 2 40`); the protocol 32 client is sent every second frame (`framerate 3 20`) |
| `kpnp_antilag_hit` | the shot of `antilag_hit` by a KPNP shooter: the server puts the target back to the tick of the snapshot the shooter held when it sent the command (the INPUT's `acked_tick`), and it hits (`shot 1 2`) |
| `kpnp_antilag_hit_40` | the same on a server at 40 frames a second, where the KPNP shooter is sent a snapshot every tick: it hits |
| `kpnp_antilag_cap_raised` | the shot of `antilag_cap_raised` by a KPNP shooter 800 ms late, with `sv_antilag 1000`: the target left the line of fire some 600 ms before the shot, so only a rewind to the acknowledged tick finds it, and it hits |
| `kpnp_antilag_hit_local` | `kpnp_antilag_hit` with the KPNP shooter as the server's local client (address `local`): the same rewind, and it hits |
| `kpnp_join` | with `sv_kpnp 1` a client asks for KPNP and is accepted, says hello, is sent the level, enters it and is spawned, beside a protocol 32 client; it leaves with its CLOSE and its slot is free at once |
| `kpnp_loss` | a KPNP client's first datagram is lost, and some of the server's to it are lost, repeated and swapped; it still reaches the level |
| `kpnp_kick` | the operator kicks a KPNP client: its connection is closed as removed, with the kick's text |
| `kpnp_map_change` | KPNP clients through `gamemap`s and a `map`: a `gamemap` keeps the connection and sends the new level (serial 2), also to a client that had not said hello at the change; of two `gamemap`s at once, the KPNP clients are begun only on the last (the second waits for the protocol 32 client's begin on the first, as in Quake II); one ClientBegin per client on each level it enters, no ClientConnect or ClientDisconnect at a `gamemap`; `map` closes with "connect again" and the clients connect again from the challenge |
| `kpnp_timeout` | with the timeout at four seconds, a KPNP client that sends no commands stays for eight |
| `kpnp_lost_answer` | the answer to a KPNP client's connect request is lost; asked again inside the reconnect limit, the server answers with the same identifier |
| `kpnp_never_heard` | none of an accepted KPNP client's datagrams arrives: after five seconds the connection is given up and the slot freed |
| `kpnp_repeat` | every answer to a KPNP client is lost and it keeps asking: each repeat gets the same answer, but its HELLO is due ten seconds after the first, when the slot is freed |
| `kpnp_refused` | the library accepts a KPNP client and the game refuses it: the connection is cancelled and the client is sent the game's reason |
| `kpnp_play` | a KPNP client and a protocol 32 client play together: the KPNP client sees the other player, the door and the entities, hears the sounds, reads the prints, the status bar's entry and the stats, and leaves with its CLOSE; the server's `kpnp.closed` event has the reason `finished` and no dropped snapshot, held class or fault, and its `kpnp.open` and `kpnp.level` events (the first snapshot reached) name the connection the server's answer gave |
| `kpnp_input` | a KPNP client sends ten commands with an impulse each among moves, while datagrams are lost, repeated and swapped: each is applied once and in order, and the newest applied command a snapshot carries never goes back |
| `kpnp_configstring` | a model, a sound and configuration strings the game uses after the client entered reach it as table entries before the snapshot or sound that uses them; a string changed twice arrives twice, in order |
| `kpnp_sound_start` | a game's sounds through `KP_DRAFT_SOUND_1` (`game/kp_sound.h`), with a KPNP and a protocol 32 client: the first level declares `kp.sound` before the game looks the extension up (`soundext`), so without its `KP_sound` fields (10 fields); Start answers each refusal in the header's order (`soundprobe`), and two sounds with every addition, one of them in a record 4 bytes longer, reach the KPNP client without them; after a `gamemap`, the level declares the four fields (14) and a third such sound carries start 300, lowpass 2000, dry 128 and `play_flags` 4; the protocol 32 client is sent each sound as `gi.sound` would send it (the hash pins the bytes) |
| `kpnp_game_units` | `game_units`' messages to the first of two KPNP clients: each sound message, one in a unit, reaches it as a `kp.sound` event with the values protocol 32's client reads from the bytes; the negative entity's sound and the sound followed by a print are not sent and counted (`game_sounds_unsent=2`, beside `game_sounds`), `svc_nop` and message 22 go to the library, which refuses them (`UNIT_REFUSED=2`); after a `gamemap` to a wide level, a sound at x = 20,000 written as GAMEDATA reaches the client with its position whole; the second client is sent none |
| `kpnp_signon_cmd` | a KPNP client's protocol 32 sign-on and download commands are ignored and counted (`signon_ignored=13`); its commands are cut at a byte 0xFF, where protocol 32's reader ends a string, so neither the game, the console nor a protocol 32 client sees the byte or what follows it; the server answers `players` |
| `kpnp_view_cut` | a KPNP client that holds 64 entities is sent none numbered 64 or above, nor a sound from one, and stays; another client is sent both |
| `kpnp_garbled` | a KPNP client's first INPUT carries a count of commands the protocol does not allow: the connection is closed as a protocol error, the server runs on |
| `kpnp_overflow` | the game sends a KPNP client more reliable text in one frame than its queue holds: the server drops it, as it does a protocol 32 client, and plays on |
| `kpnp_hud_flow` | two KPNP clients, one with the option `hud`: the server's HELLO lists `KP_DRAFT_HUD_1` for that one only; the game fills 40 HUD elements of 1,000 bytes of text each for it in one frame (`hudfill`) and prints a reliable line to both clients in every frame of the fill; the records reach it over the following frames within half its stated rate and at most 2,048 bytes at once, every print arrives, neither client is dropped, and its `kpnp.closed` counts the records with `hud_unsent=0`; the other client is sent none |
| `kpnp_hud_bind` | stat bindings (`game/kp_hud.h`, `Bind`) on a level with no movement module: the game binds stat 15 to the player's speed as the map spawns and the client is sent the table `KP_hud_binding` of 1,024 entries and entry 0 with the level; a binding made at frame 30 is one more entry as it is made; a duplicate of a stat and movement type (`BAD_VALUE`) and a record source (`NO_MODULE`) are refused and send nothing; a second client that joins later is sent the held entries with the level; `hudbind 1 -` sends the entry again, empty; the next level starts with no bindings, so the old stat and movement type can be bound again and only that entry is sent; neither client is dropped |
| `kpnp_closed_join` | on gen_rooms_q, which protocol 32 clients can't play, a KPNP client joins (LEVEL's open bit clear), walks, sees the box and leaves with its CLOSE; a protocol 32 client is refused with the sentence and ` (kpnp=1)` and holds no slot |
| `kpnp_closed_areas` | on gen_areas (3,001 areas) every snapshot carries the 376 bytes of area bits, and the connection ends only with the client's CLOSE |
| `kpnp_closed_refusals` | the KPNP twins of the `closed_level_*` refusals: the sentence with ` (kpnp=1)`, a short request's sentence cut from its end with the ending kept; requests with the words `kpnp=x` and `kpnp=999` are refused by the library before the slot search, with the ending, and the game hears of no connection |
| `kpnp_closed_change` | `gamemap` to gen_rooms_q: the protocol 32 client gets the in-game sentence (no ` (kpnp=1)`) and is disconnected, the KPNP client stays (serial 2, open bit clear) and plays; one that asks then is refused with the ending; `gamemap` back: serial 3, and a protocol 32 client is let in |
| `kpnp_ping` | with the server's datagrams to a KPNP client delayed by 150 ms, the status reply's ping for it is its connection's round trip, within 30 ms of the server's close line |
| `kpnp_limits_high` | clients stating 4,294,967,295 and 100,000 entities are held to the server's `MAX_EDICTS`, play and are sent entity 2,047 and a sound from it |
| `kpnp_files_manifest` | the level's file list: the map first, needed and in-band, then the model, its skin, a model that is only a `.glb` with its `.frames` and `.eject`, and the sounds, each with its length and hash; no file beside the model's original (a server never offers a replacement), nothing out of a pak, no player model, no empty file; the sound with a space and the 64-byte path are left out and counted |
| `kpnp_files_fetch` | a client fetches the map, the model and the `.glb`-only model with its sidecars, in the server's order, before it enters; a second client later holds all of them and fetches none |
| `kpnp_files_resume` | a client leaves with 6,000 bytes of the map held; the next gives them back when the library asks (FILE_RESUME), is sent the rest and enters |
| `kpnp_files_resume_damaged` | the same with the held bytes damaged: the library's check fails the entry, the map is needed, so the connection is closed with reason 5; a third client fetches the map from its first byte and enters |
| `kpnp_files_offer` | with `allow_download_maps 0` the map is listed but not in-band: a client that asks for it is closed with reason 5 before it enters |
| `kpnp_files_offer_models` | with `allow_download_models 0` no model, sidecar or skin is listed; the sounds and the map are |
| `kpnp_files_withdrawn` | `allow_download_sounds 0` after the list was made: the sound stays listed but its bytes are refused; it is not needed, so the client enters |
| `kpnp_files_altered` | a file changes on the server's disk after the list was made: its fetch fails at the server on the length; not needed, so the client enters |
| `kpnp_files_level_change` | a `gamemap` during a fetch: the fetch ends with the level, the client is sent the next level's list and enters that level |
| `kpnp_files_ready_window` | while the client holds its READY for a fetch, a table entry and a sound on a reliable channel reach it (the entry first); a print to everyone is not sent before it enters |
| `p32_download_models` | the server's side of protocol 32's model downloads: `download` of a `.glb`, `.md3`, `.frames` and `.eject` file is answered; with `allow_download_models 0` it is refused; a second client that says it is Kingpin 1.21 (`ver 121`) is sent none of them |
| `kpnp_movecode` | the server runs the test movement module (`sv_movement`, see "The movement module tests") and says so, and that a KPNP client joins only with movement modules on; a KPNP client that offers the movement modules' extension has it active, is sent the level (not open to protocol 32) with `kp.movecode` and the module's SHA-256 and one entry whose hash is that identity, under the path the hash names, in-band and not needed, fetches it and enters; one that does not offer it is closed at its HELLO with reason 3 and the sentence that says what to use; a protocol 32 client is refused with the same sentence and is sent nothing of the module |
| `kpnp_module_door` | the server runs the example vehicle module, which declares its movement types and a state record and imports the oriented trace (`kp_trace_oriented`) and the sphere trace (`kp_trace_sphere`): a KPNP client with `movecode`, `modes`, `oriented` and `sphere` has five extensions active, is sent the level (`kp.movecode` and the module's SHA-256), fetches the module and enters; the others are closed at their HELLO with reason 3, naming every extension each lacks in the order of the gates: without `sphere` (extension `KP_DRAFT_MOVE_SPHERE_1`, with "This server's movement module needs a newer Community Kingpin client."), without `oriented` too (extensions `KP_DRAFT_MOVE_ORIENTED_1`, `KP_DRAFT_MOVE_SPHERE_1`), `movecode` alone, as a client built before declaring modules (`KP_DRAFT_MOVE_MODES_1` and the two after it, the same sentence), wide movement only (all four, `KP_DRAFT_MOVECODE_1` first, with the movement modules' own sentence); none is sent a level, answers a file, enters or has a slot after |
| `kpnp_move_module` | the server runs the example vehicle module, which declares 16 and 17: the stub game asks which movement types it runs and what it declares (`KP_DRAFT_MOVE_1`'s `ModuleRuns` and `ModuleDeclares`) inside SpawnEntities, before any player, and again at frame 60 after a KPNP client entered and moved; both times 16 and 17 run in the module, every other type from 0 to 255 is the engine's, -1 and 256 are refused (`BAD_VALUE`), and the counts are 3 values, 15 float words and 2 integer words (a NULL count refused) |
| `wide_movecode` | a movement module runs on a wide level: the server runs the test movement module and the stub game declares its level wide, which is accepted; the level's LEVEL names the module (`kp.movecode.wide` and its SHA-256), the file list marks the module's entry, and a KPNP client with movement modules on fetches it, enters and moves |
| `wide_declared` | the stub game declares gen_wide wide while it spawns its entities on a dedicated server with sv_kpnp 1: its declarations with equal bounds and with a bound out of range are refused (BAD_VALUE), its own is accepted (OK), and the console's line names wide movement, which only KPNP clients can play |
| `wide_unavailable` | a dedicated server with sv_kpnp 0 cannot serve a wide level (no client could join it): the stub game's declaration of gen_rooms is answered UNAVAILABLE, the level stays open, and a protocol 32 client joins and walks |
| `wide_p32_remote` | on a wide level a protocol 32 client from another machine is refused after its challenge with the sentence and KPNP's ending, has no slot, and the game hears of no connection |
| `wide_local_p32` | on a wide level the server's local client asks to join over protocol 32: it is refused with the print that says how it gets in (set cl_kpnp 1 and connect again), and has no slot |
| `wide_change_local` | the server's local client plays an open level over protocol 32 when the operator changes to a wide one (gamemap): the game hears ClientDisconnect for it, the client is sent the print and svc_reconnect, connects again with its KPNP connect word, offering wide movement, and the game hears ClientConnect; it is sent the wide level, enters it and is spawned |
| `wide_serverrecord` | on a wide level the operator asks for a server demo: serverrecord refuses with a line (the demo is written in protocol 32, which cannot hold the level) and writes no file |
| `wide_probe` | a KPNP client that offers wide movement is in the game on a wide level when the stub game runs the extension's probe checklist (wideprobe): every check answers as the extension's rules say |
| `kpnp_wide_level` | a KPNP client that offers wide movement joins a wide level: its LEVEL has the open bit clear and names the movement kp.pmove.wide with the identity KP_DRAFT_MOVE_WIDE_1; it enters, walks along the corridor and leaves with its CLOSE, with nothing its library could not hold |
| `kpnp_wide_noext` | a KPNP client that does not offer wide movement asks to join a wide level: it is accepted and says hello, and the server closes its connection with reason 3 (a needed extension is not active) and a text that names the extension, before any LEVEL; its slot is free |
| `kpnp_wide_gamedata` | a KPNP client that offers wide movement is in the game on a wide level when the stub game sends an explosion at x = 20,000, past protocol 32's 4,096: it arrives as GAMEDATA, its position whole (160,000 eighths) |
| `kpnp_wide_walk` | a KPNP client that offers wide movement walks along gen_wide's corridor from its start at x = 128 to past x = 12,000, three times protocol 32's reach: the server moves it with the stub game's wide moves and its snapshots show it there |
| `kpnp_wide_sound` | a KPNP client that offers wide movement is in the game on a wide level when the stub game starts a sound at x = 20,000, past protocol 32's 4,096, with no attenuation (sent to everyone): its kp.sound event carries the origin whole, 20000,128,64 |
| `wide_serverrecord_change` | the operator starts a server demo with a client in the game on an open level, then changes to a wide one (gamemap): the recording ends at the change, with a line, and the demo holds the open level only, the same bytes in every play |
| `kpnp_wide_change_noext` | a KPNP client that does not offer wide movement plays an open level when the operator changes to a wide one (gamemap): the server closes its connection with reason 3 before it sends the new level, and its slot is free; a KPNP client that offers it is sent the wide level on its connection and plays on |
| `wide_to_classic_local` | the server's local client plays a wide level over KPNP when the operator changes to an open level (gamemap): it is not reconnected; the game hears no ClientDisconnect; the client is sent the open level on its connection, with the classic movement (no movement line), enters it and plays on |
| `mark_forms` | a client sends a mark in each form (a number and text, the text quoted as the engine's client sends it, no number, a number past the largest int, the largest int, quotes inside a word, a number and no text, nothing, 190 characters): the game is given each as `mark`, the number and the text, in one form (`<n> "<text>"`), the quotes inside the word left out and the long text cut to 120; the server's `mark` event of each names the player and the level and says when a character was left out (`cut=1`) |
| `mark_flood` | a client sends six marks in one datagram and six in the next, then one more a second later: the game is given all thirteen; the server writes the first one's `mark` event, not the eleven after it in the same quarter of a second, and the one a second later says `skipped=11` |
| `mark_levels` | the server's levels are numbered from 1 for the process, one more at each map load: the game reads `sv_lev` 1 on the first level and 2 after the operator's `map`, as the server's `mark` and `move.level` events say (`movement=kp.pmove`, `game_frame_offset=2`) |
| `kpnp_mark_bytes` | a KPNP client sends marks no input file holds (the option `marks`): the game is given each in the one form, the text of printable characters only and cut to 120, and the server's event of the first says a character was left out |
| `kpnp_mark_trail` | the server runs the test movement module with `log_level "info,move=debug"`; a KPNP client walks forward and to the left with heading 90 and the attack button down, and marks: the `mark` event is followed by the player's `move.trail` (`why=mark`), whose entries carry the command's heading, keys and buttons (`90,FL,1`) |
| `tables_declared` | the stub game declares wide tables (1,000 models, 600 sounds, 400 images) while it spawns its entities on a dedicated server with sv_kpnp 1: its declarations of a sound table below its classic size, of models below what the map's brush models take and of a sum past the bound, and its shrinking second one, are refused (BAD_VALUE), its own is accepted (OK), the names it registers fill every table past its classic size, and the console's line names wide tables, which only KPNP clients can play |
| `tables_unavailable` | a dedicated server with sv_kpnp 0 cannot serve wide tables (no client could join): the operator changes from gen_rooms to `gen_models300`, a map of 301 models whose game declares wide tables, which is answered UNAVAILABLE, and the level ends with an error that says the server cannot serve wide tables, as the game's first model is registered; a client that joins when the operator starts the first map again is let in |
| `tables_unavailable_classic` | a dedicated server with sv_kpnp 0 on a map that fits protocol 32's tables, whose game declares wide tables: the declaration is answered UNAVAILABLE, and the level is played as one without them, by a protocol 32 client |
| `tables_undeclared` | the game changes from gen_rooms to `gen_models300`, where it registers a model and declares no wide tables: the level ends with an error that says the game does not declare wide tables, as that model is registered (not the index overflow error); a client that joins when the operator starts the first map again is let in |
| `tables_reserved` | the stub game declares 600 models and registers 260 names: the name that would have taken index 255, protocol 32's player-model marker, gets 256, and no name gets 255 |
| `tables_max` | the stub game declares tables whose entries in all, 65,536, are the most the extension takes (20,000 models, 12,000 sounds, 11,584 images): the declaration is accepted, and a KPNP client that states the default limits is sent the level and enters it |
| `tables_p32_remote` | on a level with wide tables a protocol 32 client from another machine is refused after its challenge with the sentence and KPNP's ending, has no slot, and the game hears of no connection |
| `tables_local_p32` | on a level with wide tables the server's local client asks to join over protocol 32: it is refused with the print that says how it gets in (set cl_kpnp 1 and connect again), and has no slot |
| `tables_change_local` | the server's local client plays an open level over protocol 32 when the game changes to a level with wide tables: the game hears ClientDisconnect for it, the client is sent the print and svc_reconnect, connects again with its KPNP connect word and the game hears ClientConnect; it is sent the level, enters it and is spawned |
| `tables_serverrecord` | on a level with wide tables the operator asks for a server demo: serverrecord refuses with a line (the demo is written in protocol 32, which cannot hold the level) and writes no file |
| `tables_probe` | a KPNP client is in the game on a level with wide tables when the stub game runs the extension's probe checklist (tablesprobe): every check answers as the extension's rules say |
| `kpnp_entity_direction` | a KPNP client and a protocol 32 client play three levels. On the first the stub game has not looked up the entity extension: the entity class has no field under the project's prefix, and its `dir` and `dirprobe` lines print that there is no table. The second level's game looks it up as the map spawns (`enttable`): the entity class ends with the direction's fields, `KP_direction.y`, `.x` and `.set`, then the shape's and the part layout's; every check of `dirprobe` answers as the rules say; the KPNP client is sent each direction the game sets (the probe's 725 reads 5 within one 16-bit step), its change and its clear, and an entity freed and spawned again in the next frame has none. On the third the fields are still declared and no entity keeps a direction |
| `kpnp_entity_direction_none` | the same play without the game's direction lines: the KPNP client is sent no field under the prefix and no direction. The protocol 32 client's value of its wire line (`per=2:`) is `kpnp_entity_direction`'s: protocol 32 is sent nothing new |
| `entity_shape` | a KPNP client plays three levels. On the first the stub game has not looked up the entity extension: the entity class has no field under the project's prefix, and its `eshape`, `shapeprobe`, `touching` and `sweepent` lines print that there is no table. The second level's game looks it up as the map spawns (`enttable`): the entity class ends with the direction's fields, then the shape's, `KP_shape.kind`, `.mins`, `.maxs`, `.a` and `.b`, then the part layout's; every check of `shapeprobe` answers as the header's rules say; a box turned by yaw 45 and roll 30 is hit by a shot that misses its upright box and missed by one that crosses it, through `gi.trace` and TraceEntity alike; a ball is hit off its upright box; ShapeTouching and ShapeSweep answer for shapes, boxes and a trigger of the map's model; `gi.BoxEdicts` finds a turned trigger by its turned bounds, and ShapeTouching decides whether the player is in it (`trigger`). The KPNP client is sent each shape the game sets on a solid box, its change and its clear, none for a SOLID_NOT entity or a trigger, and none for an entity the game frees and spawns again. On the third the fields are still declared and no entity keeps a shape |
| `entity_shape_p32`, `entity_shape_p32_off` | a protocol 32 client on a level whose game sets, changes and clears shapes while it plays, with a KPNP client in the game (`sv_kpnp 1`), and the same play with KPNP off (a protocol 32 client in its place): compare the two plays' `svrec.txt` at every bless: the protocol 32 client's datagrams out (`out 2`) and its entity lines are the same in both, so it is sent what it is sent without KPNP. Its wire line's `per=2:` value differs: the challenge it is sent comes from the server's random sequence, which a KPNP connection advances otherwise, and its move checksums follow it |
| `entity_shape_antilag`, `entity_shape_antilag_upright`, `entity_shape_antilag_inside`, `entity_shape_antilag_none`, `entity_shape_antilag_capsule`, `entity_shape_antilag_capsule_bounds` | `kpnp_antilag_hit`'s shot at a target the game laid on its side with a shape (`pangles`, `eshape`): it is hit where its shape was as the shooter saw it, the hit carried onto the body where it is now; missed at a height where only its upright box would have crossed the line of fire; not put back when the shot starts inside its turned shape (but not its upright box) as the shooter saw it; and without a shape, on a level whose game looked the table up, as `kpnp_antilag_hit`; and with a capsule for its shape (`entity_shape_antilag_capsule`, `_capsule_bounds`): hit on the rounded end that crosses the line of fire, the hit carried onto the body where it is now, and missed by a shot that passes inside the capsule's bounds, clear of that end |
| `entity_shape_capsule` | a KPNP client plays the stub game's capsules: `capprobe`'s lines (every status of ShapeSetCapsule in the header's order, a capsule whose ends meet once rounded answered OK); a capsule turned by pitch 30 and yaw 45 is hit by a shot at its rounded end and missed by one its bounds would take (`gi.trace` and TraceEntity); a point inside its rounded end, by a zero-length `gi.trace` and TraceEntity (the stub game has no pointcontents verb); ShapeTouching of a capsule against a ball, a box and a capsule; ShapeSweep of a capsule against the world and a box; the shape line the client is sent (kind 3 with its bounds and ends; a ball for ends that meet) |
| `part_layout` | a KPNP client plays five levels of the stub game: no field or table until its `enttable`; the field without the table, with `layoutprobe` and `layoutprobe ENT late`; two layouts' entries bit for bit and every number given, changed, taken away, freed, and one whose entry is empty; a level change; wide tables at the bound, where LayoutDefine answers NO_ROOM |
| `part_layout_tables` | SizesDeclare (`declaretables`) after a layout: refused at the bound with the layouts' entries counted, accepted one model below |
| `part_layout_load` | a coop save and load (`load`), whose SpawnEntities defines layouts again: a KPNP client that joins the loaded level is sent its layouts and numbers alone |
| `part_layout_p32`, `part_layout_p32_off` | a protocol 32 client is sent the same with KPNP on and off: compare client 2's datagrams out at every bless |
| `entity_light` | a KPNP client plays five levels of the stub game: no field or table until its `enttable`; the field without the table, with `lightprobe` and `lightprobe ENT late`; three light numbers' entries bit for bit (one of the largest entry this server sends, 32,512 bytes with libkpnp 0.4, and one light more refused with NO_ROOM) and every number given, changed, taken away and freed; a level with no light; wide tables at the bound, where LightDefine answers NO_ROOM |
| `entity_light_queue` | a KPNP client joins a level whose stub game defines eight light numbers of the largest entry this server sends: the eighth would take the level's declarations past what libkpnp 0.4 queues for a client, and LightDefine answers NO_ROOM; the seven taken are sent bit for bit and the client stays |
| `map_light_text` | a map with `kp_light` entities among its own: the game's SpawnEntities is given the map's entity lump byte for byte (`spawntext`: its length and hash) |
| `kpnp_tables_level` | a KPNP client joins `gen_models300` (301 models), whose game declares 1,000 models, 600 sounds and 400 images and registers 300, 500 and 300 names: its LEVEL has the open bit clear, `kp.models` has 1,000 entries, the entries of the door `*300` (302) and of the second brush entity's `*254` (256) and those after are set, entry 255 never is, and the snapshot holds an entity whose model is 400 and a part whose model is 500 |
| `kpnp_tables_limits` | a KPNP client that states it holds 4,000 table entries in all (`table_entries=4000`; more than a level without wide tables needs, 3,104) joins a level whose tables need 4,952: the server closes its connection with reason 2 and the library's text before any LEVEL is sent |
| `kpnp_tables_gamedata` | a KPNP client is in the game on a level with wide tables when the stub game sends an explosion: it arrives as GAMEDATA, as on every level beyond protocol 32 |

### The twin runs

`server/svtwin.py` plays one seeded script at N clients over protocol 32 and over KPNP, and says what each cost. For
each client count it builds the script (the clients' joins a quarter of a second apart and their moves, the game's
entities and sounds) in memory with `svscenes.py`'s helpers, writes it to the output folder, and plays it with all
clients over KPNP and all over protocol 32 (`--repeats` times each), and once with half of each. None is a registered
scenario and none has a hash. From each play's logs (`svrec.txt`, the server's `kpnp.closed` and `client.closed`, its
`perf.window` lines) it reads the bytes and datagrams each way, the server's send time by phase (the KPNP tick,
`kpnp_tick_sum_ms`; the snapshots' send, `send_kpnp_sum_ms` and `send_p32_sum_ms`) and the scene's statistics, and
writes one `kpnp-lab/1` file (the schema is libkpnp's `tests/perf/lab/results-schema.md`, side `engine`) and a text
table. A figure a play does not give is left out of the file, never written as 0; a pair whose scene statistics differ by
more than 5 % is marked. The byte, datagram and scene figures are the first play's (every play of one script gives the
same datagrams); only the phases' times are of real time, and are taken over every repeat. The protocol 32 plays have no
visible entities or events per snapshot of their own yet.

`svtwin.py` takes `--scene walk|fight` (walk, the default, is the script above; fight puts every client and 200 movers in one
room, each client shooting every 500 ms: a temporary entity, a sound and a projectile that glides for a second),
`--limits lab|engine` (engine: every KPNP client states the engine's limits, a rate of 40000 as the engine's client does
while `rate` is at its default, an MTU of 1200 and 32 parts, and every protocol 32 client asks for 25000; lab: libkpnp's lab
scene's) and `--stepbacks`, off by default and left off in a timed run, which has each scripted KPNP client
count the step-backs and gaps it sees: an entity a snapshot shows at its base's row (the whole row) while the snapshot
before showed another row, and one the previous snapshot showed that is absent now and shown again later. This count also
takes in an entity that was held back and catches up to a newer base, so it can only be higher than the engine's own
(`stepbacks` below). The client logs a line for each and a total at its end, with the distance (origin units), the
snapshots it lasted, and whether the entity is a player.

The scene's statistics (`visible_per_snapshot`, `changes_per_frame`, `events_per_snapshot`) are read from the server's
view of the world, the same for both protocols, so that the lab's `join` pairs the cases; the fight's cases are named
`fight-engine` or `fight` after the limits (the names libkpnp's lab files use), and the half and half play, which no case
pairs with, is written to `twin-mixed.json`, apart from `twin.json`. The snapshot spacing written is the server's frame
spacing. Beside the figures `twin.txt` gives, for each case, each client's bytes a second against its stated rate and what
the server held back (KPNP: time paced; protocol 32: frames suppressed by the rate and messages that overflowed), and says
when the hold-back was not exercised; `stepbacks.txt` (with `--stepbacks`) and `extra.json` hold the counts. `--requiet N`
records the share of the machine other work takes beside each play and runs a play again, up to N times, when it is
over 5 %.

CTest's `server.twin` (label `twin` only, so a `server|scenes` run never includes it; built only with libkpnp) runs it at
two clients and one repeat. The full run is `svtwin.py --kphost KPHOST --game GAME --out DIR --clients 1,4,16
--repeats 5`.

### The local twin

CTest's `server.local_twin` (`server/svlocaltwin.py`, labels `server` and `generated`, built only with libkpnp: every pull request) plays four scripts (a walk, a fight, a level change, a walk on the test movement module) with one KPNP client local (address `local`) and then remote, on a dedicated server with `sv_kpnp 1`, and compares the server logs with `cldiff.py` under `server/localtwin.rules` (the address the game is handed in the userinfo); the connection identifier and the acknowledgement delay of a header are symbols, since the library paces only the remote connection. The scripts do not reach the exceptions the door makes for a local client: the door cases of `unit.svkpnp` and `host.movecode_local`'s KPNP run cover those. The client states a rate that nothing after the first burst is paced at. Exit 77 without libkpnp.

## The KPNP log events the tests read

The engine's structured log (`last-run.log`) holds, besides the events named above:

- `kpnp.closed`, each side's close line. Before its last counts it has `hud_records=N hud_unsent=N`: the HUD element and
  slot records the server's library took, or the client kept, and the server's changes left unsent when a client's
  elements stopped for a level (0 on the client's line). Its counts end with `stepbacks=N gaps=N cut_entities=N`, always
  printed:
  `stepbacks` is the client's count of entities a snapshot showed at its base's origin after a newer snapshot showed them
  elsewhere, leaving out an entity that was held back and catches up to a newer base, and counted only while the frames it
  needs are still held (0 on the server's line); `gaps` the client's count of entities a snapshot showed that the snapshot
  read before it left out and the one before that showed (0 on the server's line); and `cut_entities` the server's count
  of entities left out of snapshots at the client's `max_entities` (0 on the client's line). After `sound_events`, the
  server's line counts the units of a game's own sound message the library took as `kp.sound` events (`game_sounds`)
  and those not sent (`game_sounds_unsent`); 0 on the client's line.
- `kpnp.server`, one for the server as a whole, for each level when the next begins and for the last at the server's end:
  `level=<serial> events_drain_max=<n> events_dropped=<sum>`, the most library events one drain took during that level
  and the events the connections dropped since the server started; `events_drain_max` is the ring's occupancy while
  `events_dropped` is 0.
- `demo.record` and `demo.play`, one for each KPNP recording and each KPNP demo's play (`host.kpnp_demo`).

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
  in hex; `out N`, a datagram the server sent, the same without the commands. A client accepted as a KPNP client has
  `kin N` and `kout N` lines instead (its length, the hash and its bytes: the server does not read KPNP's datagrams
  itself), and `kpnp N "text"` lines for what its library told it, which the diff counts with the console lines.
- `con`: what the server printed, with the home folder written as `~` as in the trace lines, so a path on the console is
  the same in every play.
- `version`: the version in the serverinfo, when it changes. Like the `host` line it is in no hash, so a release does
  not move the hash files; the diff reports it when it differs between the two logs, and `svplay.py` checks that it is
  the version of kphost's `KP_TEST_RELEASE`. The `sv` line's serverinfo leaves it out.
- The state, after each wake in which a server frame ran, read from the server's own variables (`sv`, `svs`, the
  game's edicts); each line holds only what changed: `frame` the server frame, its time and the server's clock, `sv`
  the server's state, spawn count, map and serverinfo, `cs` a configstring (its own slot), `base` a baseline, `e` an
  entity in use (its state, then after `|` what the engine keeps on the edict: link count, clusters, areas, bounds,
  solid, named `ed.*`; one that was not in use before is written even if nothing changed), `x` one no longer in use,
  `ps` the player state of a client in the game, `cl` the server's record of a client (its state, name, the scripted
  client at its address, acknowledged frame, ping, rate, suppressed frames, move time left, the netchan's sequences,
  lost datagrams and reliable backlog, and for a KPNP client `file=`, the entry of the level's file list its slot holds,
  plus one). Slots count from 1, as the player entities do. `files entries=N` and `file INDEX path= len= hash= flags=`
  (the first 8 hex digits of the SHA-256; flags 1 needed, 2 in-band) are the server's list of the level's files, written
  when it changes: the server's own list, before the paths the protocol refuses are left out, so a `file` line's index
  can differ from the entry a client is sent. `c` ends the frame.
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
  not move it; kphost's release is a fixed one (see "The headless test host").
- `state`: `q` the state lines, `ev` the console lines, `blocks` both per ten frames. A console line that holds the
  version text (the output of `serverinfo`) is hashed with `<version>` in its place, as a datagram is.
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
have been sent a datagram in every ten server frames (a KPNP client's `kout` lines count too; but a client with an
`expect N gaps` line); the two schedules must give the same hashes; the play without the trace must hold no trace line
and give the same `wire` and `state` lines as the others (the trace changes nothing the server does); and the hashes
must be the hash file's. A scenario plays in well under a second.

```
python3 tests/server/svplay.py scenarios --kphost build/linux-gcc/tests/host/kphost \
  --game build/linux-gcc/tests/host/game --out /tmp/scenarios [--only round_4] [--hashes tests/server/hashes [--bless]]
```

| Command | What |
|---|---|
| `scenarios --kphost EXE --game DIR --out DIR [--hashes DIR [--bless \| --no-trace-hash]] [--only A,B] [--explain] [--max-seconds S] [--game-library FILE] [--set NAME VALUE]... [--drop-kpnp]` | checks the scenarios; `--bless` writes the hash files once the checks above hold; `--game-library` plays them against that game library (`kphost --game-library`); `--set` plays them with a further setting, written to the new home folder's `config.cfg` (the command line has no room for more in some scenarios): with `--set sv_kpnp 1` every scenario must give its hashes but where a status reply carries the key `kpnp` (CTest's runs with it leave out the `closed_level_*` scenarios, whose refusal and console line name KPNP then, and which have KPNP twins, and the `kpnp_*`, `wide_*`, `tables_*` and `entity_shape*` scenarios, which set `sv_kpnp` themselves); `--drop-kpnp` leaves that key out of the plays' logs, so that they meet the hashes of the plays without (it cannot bless); `--no-trace-hash` leaves the hash files' `trace` line out of the check (see "On Windows x86") |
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
`rejoin=T`, `silent`, `handshake`, `cmp`, `fps`, `fps=N`), `fast ()` puts the server at 40 frames a second with a game
that follows it, a query client's file holds `oob (text)` and `wait (msec)` lines only, and a
player's holds `move` (with `buttons` for the attack), `cmd` and `wait`. A pull request that changes a hash file says which
keys changed and why, from `svplay.py explain`. `ctest -L server` runs the scenarios and the diff's tests.

### On Windows x86

On Windows `KP_BUILD_TESTS` builds `kphost.exe` with the x86 compiler the engine ships with (`win32-release`; not
`win64`), and the stub game as an x86 game library (`kpgame.dll`, exporting `GetGameAPI` and `SetGameExtensions`), so the scenarios play
with the 32-bit layouts of `game.h` against a 32-bit game library, such as a game project's own `gamex86.dll`. The
command line is the one above. As on Linux the home folder is `HOME`'s `.kingpin` (the engine on Windows has none: the
host gives it one, so a play writes its files where the checks look for them), the host opens no socket (it counts
the process's rows in the system's UDP and TCP tables, which hold every socket bound to an address), and a game library
that cannot be loaded ends the play with `LoadLibrary`'s error code, with no dialog box.

The hash files are those blessed on Linux (x86-64). Measured on every scenario (2026-12-25): the `handshake`, `wire`,
`state` and `file` lines are the same on Windows x86; the `trace` line is not, because the trace holds the sizes the
stub game allocates for its edicts and clients (`gi TagMalloc`), which follow the pointer size. So the Windows tests run
`svplay.py` with `--no-trace-hash`: the trace is still written, the plays are still compared with each other and with
the play without the trace, and the hash files' other lines are checked; `--bless` with it is refused, so hash files
are blessed on Linux only. A game project that keeps its own hash files checks its x86 build the same way, against the
files blessed with its 64-bit build.

| Test | On Windows |
|---|---|
| `host.content` | the generated game folder |
| `server.game_library` | `join_leave` against `kpgame.dll`, the x86 game library: every pull request |
| `server.scenario.<name>` | every scenario, label `prerelease`: before a release (about a minute at `-j 4`); in a build with libkpnp also the scenarios that need it (see "The server scenarios" above) and the `.sv_kpnp` plays |
| `server.twin` | in a build with libkpnp, labels `twin` and `prerelease` |
| `server.local_twin` | in a build with libkpnp: every pull request |
| `server.diff` | as on Linux |

The host's other tests (the client scenes, the demos, the loader cases) run on Linux only; `--casepath-test` fails on
Windows, which matches names without regard to case itself.

A game project runs its x86 game library in it, from a build of this repository at the commit its hash files name, in
a Developer Command Prompt for x86 (`tools\vc14env.cmd`), with the Python of `requirements.txt` (see "The loader tests"):

```
cmake --preset win32-release -B build\win32-tests -DKP_BUILD_TESTS=ON -DPython3_EXECUTABLE=<venv>\Scripts\python.exe
cmake --build build\win32-tests --target kphost kpgame
ctest --test-dir build\win32-tests -R "^(host\.content|server\.game_library)$"
python tests\server\svplay.py scenarios --kphost build\win32-tests\tests\host\kphost.exe ^
  --game build\win32-tests\tests\host\game --out %TEMP%\scenarios --game-library <its build>\gamex86.dll --only join_leave
```

`host.content` writes the generated game folder (`build\win32-tests\tests\host\game`); `server.game_library` checks
the host with the stub game. A game project that checks the scenarios against hash files of its own, blessed with its
64-bit build, passes them to `svplay.py` with `--hashes` and `--no-trace-hash`.

## The real engine

The host compiles the engine's sources with its own system files; `host.engine_demos` checks that the engine itself,
`kingpin_kpc.exe`, makes the same renderer calls for the same demo. On Windows `KP_BUILD_TESTS` builds the null
renderer as a library named as the engine loads its renderer (`ref_kpc.dll`, in `tests\host`), and `play.py engine`
plays each demo in the engine with it in place of the renderer:

- from a new folder in the system's temporary folder, which holds a copy of the engine with its SDL3 DLL, the null
  renderer and the demo; the engine's `basedir` is that folder (it writes its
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

## The download test

`host.engine_download_loss` (`host/dlloss.py`, Windows, retail data) is a map download that loses one datagram. A listen server (the engine with
the null renderer, the retail game) runs a deathmatch on a copy, under another name, of the retail map kpdm1, which the test takes out of
`Pak0.pak` (a map in a pak is not sent; the copy lies in the server's own `main/maps`). The client has not got it and connects through
`host/udprelay.py`, a relay on 127.0.0.1 that drops the one datagram from the server that carries the last 1 KB chunk of the file (a
`svc_pushdownload` message), once. The client asks for the chunk again (`nextdl2 N`, after the scheduler's
timeout, `client/cl_dlsched.c`) and must end with the whole file, byte for byte: the test compares its SHA-256 with the pak's. It fails when the
file stays a `.tm2` file for the 90 seconds it may take. Both engines run in new folders with the game folder as `cddir`; the server's port and the
relay's are ports the system picks, free when the test starts.

## The KPNP fetch test

`host/kpnpdl.py` starts two engine programs on 127.0.0.1, each in new folders: a server, on a port the system picks (free
when the test starts, so tests run at once on one machine do not meet), and a client whose renderer library is the null
renderer (on Linux with SDL's `dummy` video and audio drivers, `in_script 1`). Two ctest names run it:

- `host.kpnp_download` (labels `host` and `generated`, Linux): `--generated`, a dedicated server with the stub game library
  on the content of `host/kpnpcontent.py`. Its configuration strings are named by a scene the stub game reads from the
  environment variable `KP_GAME_SCENE` (frame 0's `sv` lines, as in the scene files).
- `host.engine_kpnp_download` (labels `host` and `retail`, Windows): `--retail`, a listen server with the retail game on a
  copy of kpdm1 under another name. It exits 77 (skipped) without the retail game.

The runs; each one runs whatever the others found, and every failure is reported:

| Run | What it shows |
|---|---|
| fetch | the map, a model and a model that is only a `.glb` with its `.frames` and `.eject` are fetched into the game folder the client writes to, in the list's order; the game folders gain exactly the files fetched, each the server's. A `.glb` beside a model's original is never offered (a server never sends a replacement), nor taken for a model whose original the client has; (generated) the client's own sound, of other bytes than the server's and under another letter case, is kept, and no second file of that name appears. The 64-byte path is left out and counted (`left_out=`), and an empty file is not listed. The client's HELLO states 40000 (the server's `kpnp.open`), and its `kpnp.rate` lines are a higher rate for the fetch, then 40000 again |
| again | nothing is fetched (`held_installed=`), and the client reads the map fetched and (generated) its own sound; `rate 10000` during play gives one `kpnp.rate` line with that rate; a new program from the same folders then plays a local game on that map from the map fetched |
| resume | a client stopped part way through the map leaves only the map's partial file (`<map>.bsp.tmp`), and the next connection resumes it (`resumed=1`) |
| resume-damaged | a damaged partial map fails the entry and closes the connection (`reason=file`); the next connection fetches it from 0 |
| stale-partial | a partial map of other bytes, shorter than the map: the same as resume-damaged |
| differs | (generated) a client that has played its own map of the server's map's name in a local game is closed with reason `file` and the redownload line; `redownload` keeps its map as `.bak`, and the client fetches the server's map and plays |
| hostile | a file changed in place fails (generated); a file over the 1 GiB total is skipped (generated); a client without the map, with `allow_download_maps 0`, leaves with reason `file`; (generated) one with its own other map of that name leaves with reason `file` and no redownload line, and a `redownload` leaves its map where it is |
| many | (generated) 240 sounds are fetched; `kpnp.files` counts in `answers_waited=` the answers that waited for the library's room (a list of this size does not fill it, so the count is not checked) |
| p32 | (generated, `cl_kpnp 0`) protocol 32: the map goes into the game folder; a model named as `.glb` that the client has no original of arrives with its `.frames` and `.eject`, an `.md3` with the images it names (a name without a type asked for as `.tga`); a `.glb` named for a model the client has is not asked for |

The logs go to `--out`. Some commands must wait for something only the client's log shows (it is in the level, its
connection closed). That client's script ends in `kpstep`, which runs `kpstep.cfg` once a frame, and the test writes the
commands into that file when the log shows the event. The resume runs slow their first fetch with `max_download_rate`
(`kpnpcontent.RATE`, 25,000 bytes a second), so that it is still running when the test stops the client, once 32 KiB of
the map have arrived (two of the 16 KiB pieces a resumed fetch gives its held bytes back in).

## The KPNP demo and peer tests

`host/kpnpdemo.py` (`host.kpnp_demo`, labels `host` and `generated`, Linux with libkpnp) records KPNP connections in kphost
with `record kpd` and plays each recording in a second kphost run with `demomap kpd.kpnp` and `set nextserver quit` (no
server runs). The runs:

| Run | What it shows |
|---|---|
| same as live | the scenes `kpnp_entities`, `kpnp_effects`, `kpnp_hud`, `kpnp_hud_text` (a game's HUD elements, recorded as the events they arrive in), `kpnp_level_change`, `kpnp_crowd`, `kpnp_wide_walk` (a wide level past 4,096 units), `kpnp_wide_tent` (GAMEDATA), `kpnp_tables_demo` (wide tables), `kpnp_game_text` (a game's stuffed text: a demo runs only `play` of it, so none of the live play's answers and bind lines, which the rules leave out with every print), `kpnp_game_sound` (a game's own sound message, a `kp.sound` event of the recording), `kpnp_vehicle_stat_demo` (a bound stat: the live play predicts it and its ticks hold `hudstat=`, the demo's play does not predict and its ticks hold none) and `kpnp_local_demo` (a local single player game, recorded after its own `record` and `stop`): the demo's client-state log is the live play's from the demo's second frame to its last (`kpnp_local_demo` from its third: a demo's first frame takes its entities' old origins from the level's baselines, which the second corrects, and its box moves before the recording), but for `host/kpnpdemo.rules` (no datagrams, no prints of a datagram's parse); the frames in which a level's declarations arrive are left out of both |
| damaged | copies of a recording cut at a third and inside a record header, with a byte changed in the signature, in a record header and in a body, and with the first two records swapped: each ends play with one line and its cause, never an error, and `nextserver` runs |
| chain | two demos chained by `nextserver` play in order; `disconnect` during play neither runs nor clears it |
| refused | `record` while a demo plays; `demomap x.kpnp` on a dedicated server |
| speed | the wheel's speed, stop and step, read from `demo.play`; `timedemo 1` draws one frame for each snapshot |
| fetched | a recording of the engine's dedicated server on `host/kpnpcontent.py`'s content, whose map the client (with no map of that name) fetched into its game folder: it plays to its end from that folder; with another map of that name in its place it ends play with the line that the demo needs the map and no redownload line, and the client's map is left as it is, also by a `redownload` after the play |

`host/kpnppeer.py` (`host.kpnp_peer`, labels `host`, `generated` and `peer`; registered only when `KP_KPNP_PEER` names a
built kpnp-peer, libkpnp's test peer) runs the engine against an independent client and server written on the library
alone: the engine's dedicated server with one peer, with a level change, with four peers, with a peer that states a low
rate (the server holds entities back: `paced_ms` above 0); a peer's recording played by the engine's client, which ends
cleanly whatever it refuses; and the
engine's client against the peer as a server, which must end cleanly whatever it refuses. The docstrings of both scripts
say what each run checks.

## The save test

`host.engine_saves` (`host/saveplay.py`, Windows, retail data) plays the retail game in the engine with the null
renderer as its renderer, the way `host.engine_demos` does (`play.py`'s `run_engine`), but from a console script:
`in_script 1` and `fixedtime 10`, so a held key lasts a counted number of frames and a play repeats to the byte. A session
is one run of the engine in a new folder; the next session starts with the save folders of the one before (`main/save`).
What a session shows is the player's place (`viewpos`, read from the console log at the script's `echo @name` markers)
and the null renderer's digest of the entities for the last 50 frames of the session (`ents`: the section that does not
depend on the time a process has run). The sessions, on the hub of sr1 and sr2 (sr1 opens with a scene, so the script
waits 4100 frames first):

| Session | What |
|---|---|
| `new` | `map sr1`, walk, `save s1`, `gamemap sr2`, `save s2` (sr1's state is in that save), `gamemap sr1` |
| `load_level` | a new process: `load s1`, the player is where it was saved and walks on |
| `load_hub` | a new process: `load s2`, then `gamemap sr1`: the same place on arrival as without the restart |
| `new_noreload`, `load_hub_noreload` | the same with `sv_noreload 1`, which stops the server reading a level's saved state back: the entities in sr1 on the way back must differ from the sessions above, with and without a restart, so a lost state would be seen |
| `load_original` | a new process loads a save made by Kingpin 1.21 itself (only with `KP_SAVE121_DIR`): the player is where it was saved and walks on |

sr2 also opens with a scene, still running when `s2` is saved, so the place in sr2 is the scene's camera. A load puts the
camera about one 40-frame step (10 units) further along its path than play without the restart, so `load_hub` checks
the place only to within 20 units; the hash file holds it exactly.

Each session is played twice and must show the same both times. The places and the entity digests are in
`host/hashes/retail/saves.txt`; `--bless` rewrites the lines of the sessions it played.

The test is registered only in a build with libkpnp: the hash file holds the local game's plays over KPNP, and an engine without KPNP plays protocol 32, whose sign-on reaches each level's ClientBegin at other server frames, so sr2's camera and the frame count differ. The local game plays over KPNP (`cl_kpnp 1`, the default), so a session's KPNP connections are checked for loss on the loopback: for each, the datagrams the server sent (its `kpnp.closed` event) and those the client received (its own) may differ by `IN_FLIGHT` (3) at most, the server's three CLOSE copies, none of which the client reads at the quit, where it closes in the same frame; a connection only one side logged fails. Each session prints each connection's difference. Each session prints its connections and its `client.begin` events (the level, the server frame and the protocol of each ClientBegin, with the level's `game_frame_offset` from `move.level`), and every run writes the sessions' hash lines to `OUT/sessions.txt`. A session also fails when its two plays' ClientBegins came at different server frames (the local game's KPNP clocks count the frames' game time under `fixedtime`, so the sign-on takes the same frames whatever the machine's load). `--p32` plays every session with `cl_kpnp 0`, neither checking nor blessing the hash file (`--p32 --bless` is refused), so that the two protocols' `sessions.txt` and begin lines can be compared; the other checks still run.

The save made by Kingpin 1.21 is retail data and is not in the repository. It is made once with `host/mksave121.py` and
kept: point `KP_SAVE121_DIR` at the folder it writes (`save/orig1` and `place.txt`). The helper runs Kingpin 1.21's
`kingpin.exe` and `gamex86.dll` from the retail folder (only as the `cddir`, so the folder stays as it is) in a folder of
its own, plays sr1 as `new` does and saves. The stock renderer does not start on a current OpenGL library, so it uses
this tree's renderer, as `ref_gl.dll`, on Mesa's software OpenGL (with the replay tests' llvmpipe settings). It relies on our
renderer loading in Kingpin 1.21's `kingpin.exe`, which the renderer keeps doing for the project's own test tools only
(it is not supported for players). It opens a window on the desktop for about a minute, and 1.21 takes keyboard input
from that window, so do not type in it while it plays; the mouse is not started (`in_initmouse 0`), so the desktop's
mouse does not turn the player. Nothing in the build or CI runs it.

## The loader tests

Unit tests for the loaders (maps, models, pictures, sounds, paks and the rest), on files made when the tests run: the
real loader functions get one crafted input each and the test says what they must make of it.

**Construct.** The files are described, built and parsed with [Construct](https://construct.readthedocs.io/) (MIT) and
its type stubs `construct-typing`: the one dependency beyond the standard library in `tests/`, and only `tests/loaders`
imports it (the replay, host and server scripts stay standard-library only). The packages, with their SHA-256 hashes,
are in `requirements.txt`; install them into a virtual environment, never into the system's Python:

```
python -m venv ~/kp-loader-venv
~/kp-loader-venv/bin/python -m pip install --require-hashes -r tests/requirements.txt
cmake --preset linux-gcc -DKP_BUILD_TESTS=ON -DPython3_EXECUTABLE=$HOME/kp-loader-venv/bin/python
```

(on Windows the interpreter is `Scripts\python.exe`). Configuring with `KP_BUILD_TESTS` checks that
`import construct` works in that interpreter and names `requirements.txt` when it does not. CI does the same in every
Windows and Linux job, and the `Python (tests)` job gives mypy the same packages. The pins are the latest releases that
install on Python 3.10; to change one, make the new `requirements.txt` with `uv pip compile --python-version 3.10
--generate-hashes` from the two package names.

**The formats** are `loaders/formats/<format>.py`. A module holds the format's records as Construct structs named as the
C structs and their fields (`bsp.py`: the header, the 19 lumps and each lump's record, from `qcommon/qfiles.h`), a
container with one list per lump, a builder, a parser, a small valid file and the values a loader computes from a file.
The builder lays the file out from the container (`Layout`: the order of the lumps, their alignment, gaps before them,
lumps that share bytes, trailing bytes) and can write header offsets and lengths over the valid ones
(`Bsp.build(fileofs=..., filelen=...)`), so a damaged file is a one-line change of a valid one. `bsp.minimal()` is the
smallest map both loaders take; `bsp.parse()` reads any map file back into the container. A map's lumps are read and
written with struct formats made from their Construct records (`bsp.Codec`): the same bytes, many times faster on the
maps of tens of thousands of records. The derived values
(`Bsp.count()`, `face_extents()` in the renderer's float arithmetic, `face_lightmap_bytes()`) are what a case compares
a loader's answer with. `loaders/formats/common.py` holds what the formats share: the layout engine and the engine's
block checksum (MD4, its four words exclusive-ored).

**`loaders/run.py selftest`** (CTest `loader.selftest`, labels `loader` and `selftest`) checks the formats: the MD4
test vectors of RFC 1320; `build(parse(file))` is the file for `bsp.minimal()`, for it laid out in other ways (lumps reversed, unaligned,
with gaps, with trailing bytes, with two lumps sharing bytes) and for every map `replay/run.py content` writes (two
of those are damaged so that the format cannot describe them, and must be refused). `ctest -L loader` runs the loader
tests; there is no loader and no game data in this one. It needs the cases (`loader.cases`): it reads their valid maps.

**The QBSP map layout** (32-bit fields, which other Quake II engines and compilers use) has the header and the 19 lumps
of IBSP with the ident `QBSP`, and wider records in seven lumps: nodes, leafs, faces, edges, brush sides, leaf faces and
leaf brushes. `bsp.py` has those records (`QNode`, `QLeaf`, `QFace`, `QEdge`, `QBrushside`, with the field names of the
IBSP ones), and `parse()` reads a `QBSP` file with them; a container's `records` names the set it holds, apart from its
`ident`, so that a damaged map can carry any ident. `widen()` makes an IBSP map's twin in the QBSP layout (the same
values in the same layout: lump order, alignment, gaps and trailing bytes, but for a BSPX directory in the trailing
bytes as `bspx_directory()` writes it, which is written again after the wider lumps so that its offsets are the twin's;
a map with a widened lump that is not whole records, or with lumps that share bytes, has none) and `twin()` does it to a file; `narrow()` is the way back and
refuses, naming the field, a value the IBSP field cannot hold. `lossless(ibsp, qbsp)` lists what keeps a file from being
a map's lossless twin: every value of the seven lumps, read from both files with the struct formats of `WIDENED` rather
than the Construct records, and `narrow()` of it, which must build the map byte for byte. The replay generator writes
the two-room maps (`gen/content.py`, `ROOMS`) in the QBSP layout too, with its own writer (`two_rooms(qbsp=True)`). The
selftest checks that the twins of the minimal maps, its layouts, `extremes()` (a map with the boundary values of every
narrower field) and every generated map are lossless; that `widen()` gives the generator's QBSP file for each two-room
map, so that each writer checks the other (the overlay maps are copies of a two-room map; the damaged ones, `gen_bad_*`,
are bytes changed after packing, which the generator has no QBSP form of); that the twin of each light-grid map
(`gen/bspxlight.py`) is the generator's QBSP form of it, and that the reference decoder takes each of their grids and gives each face of the fine-lightmap maps whose record has a fine lightmap that lightmap; that the records of the seven lumps, in both
layouts, have the sizes and the field widths, signs and order of `WIDENED`; that `lossless()` reports every one-byte
change of a twin; that `narrow()` refuses each field out of range; and that the twins of the valid map cases (maps a
loader takes) up to 16 KiB are lossless (`selftest --cases DIR` reads them from the folder `loader.cases` wrote, as the
CTest test does; without it they are made for the run). `loaders/run.py twins DIR` writes the twin of every valid map case, of any
size, as `DIR/<case>.qbsp.bsp`, and checks each (a few minutes: the larger cases are the maps at the count limits). The
selftest checks the maps of `LIMIT_MAPS` in up to four worker processes (`WORKERS`), each against its builder's QBSP
form, and leaves them out of the twin round trip. The workers come from `WorkerPool` (`loaders/pool.py`), which ends
them when the program that started them ends, even when it is killed (a CTest timeout, a stopped run). `loader.pool`
(`loaders/test_pool.py`, labels `loader` and `selftest`) kills a program in the middle of a worker's job and checks that
the worker stops.

**`loader.qbsp_twins`** (`run.py twins-compare --dir DIR --ref-exe kploader --cm-exe kpcmodel`; labels `loader`, `unit`
and `generated`) loads each valid map case up to 16 KiB and its QBSP twin in both loaders, the collision query cases with
their answers, and compares the results with the file's path and name, the words IBSP and QBSP and the file checksums
taken out: a difference is a FAIL line with the case's name. It writes its own cases into `DIR`. `twins-compare --all`
takes the maps of any size, the counts at their limits included: that is `loader.qbsp_twins_all`, label `prerelease`
(see "CI").

**`loader.bspfacts`** (labels `loader`, `unit` and `generated`; needs the cases) runs `kpbspfacts`, a program built from
`qcommon/bsplump.c` (the header and lump table both map loaders read), on every `.bsp` of the cases folder and prints,
for each file and for each of the two layouts, the facts it reports: the result, the ident and version, and for each of the
19 lumps its offset, length, record size, whole records, inside and whole. `run.py bspfacts --exe PROGRAM --cases DIR`
checks them against its own arithmetic from the header as `bsp.py` parses it, with unbounded integers (so a sum that
wraps in 32 bits is a real check), and then for the twin of every valid map case that the lump counts, `inside` and `whole`
of the twin read as QBSP are those of the original read as IBSP. `--all` takes the twins of any size (a few minutes). The
test stops on any undefined behaviour a sanitizer finds.

**The cases.** A case (`loaders/cases/<group>.py`, a `cases()` function that yields them) is one generated file and what
the loader must make of it: its name (`format.area.what`), the id of the partition it covers (`BSP-LUMP-02`), a line
that says what the input is, the file's bytes, the expectation (`Ok`: the loader takes the file, with the values it must
report; `Drop`: it refuses with an error whose text matches a regular expression), and `was`: what Kingpin 1.21 does with
the file (`accept`, `accept-unsafe`, `hang`, `drop`, `fatal`, `n/a`, `?`). A file that 1.21 accepts and this loader
refuses names why (`why=`), or the id of the known difference: `open=D-n` expects 1.21's behaviour until the loader
changes (a mismatch is reported as `KNOWN D-n`, a match as `FIXED D-n: remove the mark`, which fails), `known=D-n`
expects the behaviour as it is today and lists it. A map is built from a `Bsp` container (`formats/bsp.py`), and an `Ok`
case built from one is compared with the values the container says the loader reports (`Bsp.render_fields()`), so a case
states what it changes in the file and not every number that follows.

The known differences from Kingpin 1.21 that cases mark (each is the behaviour today, kept until it is decided):

| Id | The file |
|---|---|
| D-3 | a map lump of no bytes whose offset is past the end of the file |
| D-4 | counts above Quake II's limits in the lumps only the renderer reads |
| D-5 | a WAV with no samples |
| D-10 | a WAV whose `fmt` chunk, block alignment, rate or data length the 1999 reader ignored |
| D-11 | a TGA wider or taller than 8192 |
| D-12 | a pak whose directory is not a whole number of entries, or has an entry outside the file |
| D-13 | a sprite of no frames |

`loaders/run.py` has the commands: `cases DIR` writes `DIR/game/main/<folder>/c<number>.<ext>` for each case and the
manifest `DIR/cases.txt`, with `DIR/files.json` (each case's file) and `DIR/index.json` (the partition ids and the
names of the valid map cases, which `coverage`, `bspfacts` and `selftest` read rather than make every case again); `check` reads the first two and makes only its group's
cases; `check --cases DIR --group G --side ref|engine --exe EXE [--timeout S]` runs the program on a group and compares
its results with the cases (each program writes its own `results-PROGRAM-GROUP.txt` in the cases folder; without `--exe`
it compares the results of an earlier run of the side's own program, `kploader` or `kphost`), printing `FAIL`, `KNOWN` and
`FIXED` lines; a program stopped at `--timeout` leaves the cases after the one it was on without a result, and a group
with no case for the side exits with 77, which CTest reports as skipped (the tests give the loader 300 seconds); `list [--names]` lists the groups; `coverage [--cases DIR]` fails when a partition id the cases declare
(`cases/__init__.py`, `DECLARED_PARTS`: the partition ids of every format's table) has no case (with `--cases`, from
`DIR/index.json`);
`seeds DIR [--cases DIR]` writes the case files as inputs for a fuzzer, a folder for each harness (`wav`, `ogg`, `image`,
`rimage`, `cmap`, `rmap`, `rmodel`, `mdx`, `md3`, `gltf`, `props`, `frames`, `kpframes`, `sndset`, `casing`), each file in the framing its
harness reads and named by a digest of its bytes, so a second run adds nothing that is there. It writes only files the cases
already hold.

**`kploader`** (`loaders/ref.c`, built on every platform) runs the renderer's own map loader on the cases: the
renderer's sources (all of `ref_gl`'s but its window and GL binding) compiled into one program, on an OpenGL in which
every entry point is an empty function (`refgl.c`; the entry points beyond OpenGL 1.1 are generated from the renderer's
declarations by `glstubs.py` at build time, and a few answer what the renderer asks: a 3.3 compatibility context with
GLSL 3.30 and `GL_ARB_multitexture`, shaders that compile, buffers that map to memory). With multitexture, a map loads
as it does in the game by default: the world shader's light style pages are built too. The renderer starts as the engine starts
it (`GetRefAPIEx`, `Init`) with an import table that gives files from the case folder only: the case's own file in a
block of exactly its size, so that a read past its end is a finding of the sanitizers. `Sys_Error` with `ERR_DROP`
leaves the load with a `longjmp`; the next `R_BeginRegistration` frees what the refused load left. The manifest, one
line for each case and side (`ref` here; the engine's loaders come later):

```
loadercases 1
case bsp.lump.faces_one_byte_over side=ref loader=map file=maps/c0087.bsp group=bsp_header
```

and the results, one line for each case that ran (values are text without spaces; lists are joined with commas, a
message is quoted):

```
result bsp.lump.faces_one_byte_over verdict=drop level=1 msg="MOD_LoadBmodel: funny lump size in maps/c0087.bsp"
result bsp.hdr.valid verdict=ok numvertexes=4 numedges=5 ... samples=0 texturemins=0:-64 extents=64:64 numframes=1
```

`kploader --cases DIR [--group G] [--only CASE] [--out FILE]`. The `map` loader loads the map the way the client does
(`R_BeginRegistration`, `R_RegisterModel` of the world) and reports the counts of the lumps it reads, the sizes of the
lighting and visibility, and a list for each kind of item: for each face its lighting offset (`-`: no samples),
`texturemins`, `extents` (a face that takes its fine lightmap, those of the fine lightmap), `styles` and plane; for each texinfo its number of frames, flags and world material; the
pictures the texinfo asked for (`textures`); each plane's values; each leaf's cluster, area and faces; each node's
plane and faces; each model's head node and faces; the marksurfaces and each cluster's visibility offsets; and the
light grid it keeps (`lightgrid=`: `-` when the map has none or the renderer ignores it, else
`NODES:LEAFS:POINTS:ROOT`, ROOT `o` for an occluded block, `l` for a leaf, `n` for a node). A case
that sets renderer variables (`cvars`, `gl_test_specular`, `r_finelightmaps`) has them set while its map loads (the manifest line
carries `cvars=name:value,...`). An `ERR_FATAL` ends the program after writing the case's line, so the cases after
it do not run: a case that expects one runs alone (`--only`).

The renderer-only map cases (`cases/bsp_render.py`) are one map for each partition of the renderer's lumps, made from
the small valid map with the builders of `formats/bsp.py` (`add_quad` is a face whose lightmap has a chosen size in
luxels, `add_texinfo` and the texinfo chains, `visibility`, `node_chain`, `pack_lighting`), at the boundary of each
value. The values the loader must report come from the container, so the limits (`MAX_MAP_*`, the original game's lightmap
page and the most luxels its light map builder holds, which the renderer no longer has but the network test keeps, and the
largest texture of the test's OpenGL) are named once, in `formats/bsp.py`. The collision loader is not
run on them.

The `draw` loader draws a map: the renderer is started again (as `vid_restart` starts it) with the case's variables,
which matters for those it reads only when it starts, the map is loaded as the `map` loader loads it with its inline
models registered, and one frame is drawn from above the floor (z = 0), looking down, with each inline model at the
origin, every light style at full and no dynamic light. The result is `verdict=ok` when nothing refused the frame; after
the case the renderer is started again with the variables restored. `cases/bsp_draw.py` draws an inline model with a
lit face and a sky face, which has no lightmap, with `gl_ext_multitexture` 1 and 0 (the variable does not change this
renderer, so each pair draws the same; the pairs keep Kingpin 1.21's answers, which differed): a sky face a lightmap
page holds, one 2048 luxels wide whose T axis is out of range, and one wider and one taller than 1.21's page; and one
with a lit face of 300 by 40 luxels, on lightmap pages of 512 by 128.

**The engine's loaders** run in the headless test host, outside Windows (`loaders/engine.c`, part of `kphost`):

```
kphost --home DIR --loader-cases FILE --loader-out FILE [--loader-group G] [--loader-only CASE]
```

started in the case folder's `game` folder, with no sockets, like the other host tests. The engine starts as for any
host test (`Qcommon_Init`), then the lines of side `engine` of the manifest run instead of the frames, and the results
file has the same form as `kploader`'s. A refused load leaves through the engine's own `abortframe` (an `ERR_DROP`) and
the line carries the error's text; an `ERR_FATAL` ends the host, so the cases after it do not run. The loaders:

- `cmap`: `CM_LoadMap` with `flushmap 1`, then the counts of the collision map (`numtexinfo`, `numplanes`,
  `numbrushsides`, `numbrushes`, `numleafbrushes`, `numareaportals`, `numareas`, `numvisibility`, `numleafs`,
  `numclusters`, `numnodes`, `numcmodels`), the checksum it returns (compared with the block checksum the Python side
  computes from the file), the entity string as a length and the start of its SHA-256, and the contents of the points
  one unit above and below the origin found through the world's head node (`contents_above`, `contents_below`: the leaf
  in front of and behind a head node that splits on `z = 0`, as the generated maps' do).
- `cmap_cache`: the map, then the same name with `flushmap 0` after the program has moved the file aside (the loaded
  map answers, with the same checksum), then with `flushmap 1` (the file is read again and is not there); then the file
  is put back. The tests that read that file (`loader.bspfacts` and each program's run of `bsp_header`) hold a CTest
  resource lock, so none of them runs while it is away.
- `cmap_link`: the same with the command `link` from the map's name to the `alt` file, then the link taken away.
- `cmap_server`: a local server (the server state set) holds the map with area portal 0 open, then the command `link` to
  the `alt` file, then a client load of the name (the server's map and its open portal stay), then a server load (the
  linked file).
- `cmap_gamedir`: the map, then `FS_SetGamedir` to a folder that holds another map of the same name (the case's `alt` file),
  the name loaded again with `flushmap 0` (the new folder's file: `checksum_again`), then `FS_SetGamedir ("")` and the
  name loaded again (the first file: `checksum_back`).
- `ctrace`: the collision queries of the queries file beside the map, an `answer` line each before the case's result
  line (see "The collision answers" below).
- `names`: `FS_NameInGameUnder ("env/", name)` on the name the case's file holds (a sky's name; the file may be empty),
  with what it prints captured (`Com_BeginRedirect`). The result is `verdict=ok` with `console=""` for a name that
  stays inside the game folders, `verdict=none` and `msg=` the line it printed for one that does not (`Refuse` in a
  case). No game data is read.
- `nameingame`, `nameunder`, `namedl`: the other file name rules on the name the case's file holds. `FS_NameInGame` (the
  names of commands), `FS_NameInGameUnder` with the folder the case's `prefix=` gives (`env/` when it gives none), and
  `FS_DownloadAllowed` (the names a server may send; it prints nothing, so a refusal is `verdict=none msg=""`).
- `pak`: a pak and the files beside it, mounted the way the engine mounts a game folder. The case's file is a pak (its
  leaf is the pak's name, `pak0.pak` unless the case says), and the case's `files` are the others in the same folder:
  more paks, loose files, and `look.txt`, the names to look up, one a line. `marker=` names the paks that are marked as
  downloaded (`FS_MarkDownloadedPak`, which writes the marker file beside the pak, in the case's own folder of the
  build). The folder is mounted with `FS_AddGameDirectory` (a refused pak says so on the console), each name is looked
  up through the search path, and `FS_SetGamedir ("")` takes the folder away. The result: `files`, each file `FS_LoadFile`
  finds as `name=length:sha8` (the first eight digits of the SHA-256 of its bytes); `exec`, the names only `exec` finds
  (a downloaded pak's config files, `FS_LoadExecFile`); `ignored` and `of`, the numbers a downloaded pak prints
  ("N of M files ignored"); `refused`, the number of paks the console said are not used; `console`, the rest of what
  was printed. `verdict=none` and the console line when a pak was refused and nothing was found. Names with a `..` in
  them are never looked up (a lookup of one would leave the case's folder); that a downloaded pak ignores them shows in
  the count.
- `config`: config text run through `exec`, in a game folder of its own as for `pak`. The case's file is the text (a loose
  file), or a pak that holds it (the entry is the name `exec=` gives), or a downloaded pak (`marker=pak0.pak`, whose
  files run as the server's text). `exec=NAME` is the name the command line `exec NAME` gets, `from=server` runs
  that line as the server's text, `then=WORDS` (a `+` for each space) is a command line the player's text runs after it
  (`thenfrom=server`: the server's), and the buffer is run until it is empty (`wait` leaves the rest for the next run).
  The test command `kprec` records each call as `source[rest](arguments)`, the source `L` (the player's text) or `S`
  (the server's), the text after the command's name and each argument written with every character outside letters,
  digits and `_./$:=@+*-` as `%XX` (`formats/text.py` writes the same). The result: `calls`, `console` (what was printed),
  `executes` (how many times the buffer was run) and `after` (the text's source when it ended: `L`). Aliases, cvars and
  keys stay set from case to case, so each case names its own.

- `vfs`, `assetopen`, `assetgame`, `sound_async` and the `assets=` argument of `pak`, `vfs` and `config`: the asset sources
  (`qcommon/kpassets.h`), laid by the host's own registration (`loaders/assets.c`). `assets=SPEC` puts a memory source of
  named assets, folders and paks inserted as a module inserts them, and moves, over the case's folder after it is mounted
  (the words of a spec are in `loaders/formats/memsource.py`, whose helpers the cases use; the paths of a spec are below the
  case's folder, and below `main` for `sound_async`). The result then also has `asm`, `has`, `load`, `release` (the
  assemblies and the calls of the memory source; `release` is the number of `Release` calls), `thread` (the calls from a
  thread that is not the main thread: always 0), `reentry` (the answer of an engine lookup made while a source or the
  assembly runs: -1, the lookup finds nothing) and `failed` (the words of the spec that were refused), and `built` (what the
  assembly printed). `pak` and `vfs` add `looked` (what the lookups printed) and `path=1` the lines of the `path` command that
  name the case's folder, a module source or the base marker (`path`). `vfs` with `lengthonly=1` asks `FS_LoadFile` for the
  length alone. `assetopen` asks the streamed open (`FS_FOpenFile`, which does not ask module sources) and `FS_LoadFile` for
  each name of `look.txt` (`streamed`, `loaded`). `assetgame` changes the game folder to `game=` (a folder beside `main`, the
  case's `beside` files) and looks the names up before and after, with `game` the folder the last assembly saw.
  `sound_async` loads the sound `sound=` twice: through the sound loader thread's own function on a thread of its own
  (`how`: `onmain` when the walk met a module source before a hit and the thread's load is dropped, else `loaded`; `tlength`,
  `tloop`, `tlog` what it made and kept to print) and through the queue and `S_AsyncUpdate` as a sound played in a game is
  (`length`, `loopstart`, `speed`, `width`, and `console`, what was printed). A server scenario with an `assets` line (a spec)
  has the same registration lay the sources before the server starts (`Scenario.sources` in `server/svscenes.py`).
  `vfs` with `then=SPEC` makes SPEC the host's spec after the first lookups, calls `KP_AssetSourcesReassemble` (`returned`,
  `reassembled`: what it printed; `events`: the names of the log's events it made, in order; `sources`: the fields of its
  `fs.sources` events but the times (`quit=1` makes it as the quit has begun, so it is refused); `stale`: the collision map is marked to
  read its file again; `held`: with `closes=FILE`, whether that file was held open before and after the call) and asks the names
  again (`then`); `later=SPEC` does it once more (`later`, `laterreturned`, `laterheld`). `sound_model` has the player's model sound
  looked for (`S_RegisterSexedSound`), reassembles with a source that brings it, and looks again (`before`, `after`: the names of
  the sounds, the existence cache having been cleared). `sound_reassemble` registers the sound `sound=`, loads it
  under `assets=`, calls the reassembly under `then=` (with `map=1` a map is in play) and says what the sound holds before,
  right after and once started (`before`, `after`, `started`, `refused`, `same`: the handle is the one it had).
  `cmap_reassemble` loads the map, has the memory source supply the case's alt file under its name, reassembles, and loads the
  name again (`checksum_again`).

**The collision answers** (`ctrace` cases, `cases/cm_*.py`) pin what `qcommon/cmodel.c` answers, whatever it does
today: a case is a map and a queries file beside it (`cmquery.c` describes the language: traces, point contents, leaves,
visibility rows, areas, the portal state, the box hull), run in order after the map's load, one answer line each.
Floats in an answer are the eight hex digits of the IEEE single, so a change of one bit shows; integers are decimal,
contents and flags hex. Each query states the fields of its answer a person worked out (`Query(line, hand)`), or near
which real numbers they are and how near (`near=`, where the engine's own rounding moves a bit: a slanted plane, a
turned model), or why it has neither (`golden=`); the whole line is also pinned in `loaders/answers/GROUP.txt`, one line
`CASE N answer` for each query. Inputs are decimals that are exactly floats (`formats/cmquery.py` checks it), so every C
library reads them the same.

An answer is worked out by hand from the map's description: a sweep from a multiple of 1/32 whose distances to a face
differ by a power of two stops at a fraction that is a whole number over a power of two (`fr(2047, 8192)`), and the end
point is the decimal it is. The maps are built in Python (`loaders/formats/cmworld.py`, whose docstrings describe each):
`cmw_room` (a room in a shell, seven brushes along an axis, a door and a cube as models), `cmw_wedge` (a slanted face,
with and without the plane that keeps a box off its corner), `cmw_split` (brushes that share a leaf or sit in two,
overlapping brushes), `cmw_quirk` (leaves and brushes that disagree, node planes whose type is not their normal's axis),
`cmw_many` (1,100 leaves in a row), `cmw_octants` and `cmw_edge` (slanted node planes of every sign), `cmw_ramp` (a
wedge whose slope rises 3 in 4 to a separate platform brush; the crest is an edge of both), `cmw_course` (a floor of
two brushes sharing their top plane, a step and the step turned 30 and 45 degrees, a beam, a thin wall, a wall with an
outer corner, a ceiling), `cmv_*` (rows of
leaves in clusters, with the visibility lump's own bytes) and `cma_*` (area graphs).

| Group | Asks |
|---|---|
| `cm_api` | one query of each kind on the smallest map |
| `cm_trace` | `CM_BoxTrace` and `CM_PointContents` on the room: positions, sweeps, boxes, masks, contents, surfaces, the world's, a model's and the box hull's head nodes |
| `cm_trace2` | the wedge's slanted face, brushes that share leaves, leaves that disagree with their brushes, node plane types, the 1,024-leaf limit |
| `cm_transform` | `CM_TransformedBoxTrace` and `CM_TransformedPointContents`: moved and turned models |
| `cm_space` | `CM_PointLeafnum` and `CM_BoxLeafnums`, down to a rounding step from a slanted plane |
| `cm_otrace` | `CM_ShapeTrace` and `CM_TransformedShapeTrace` for a turned box: every trace of `cm_trace` with the frame's axes (its pinned answers, bit for bit), quarter turns, a box resting and sliding on a slope, the ramp's crest, an edge's and a skew edge's separating plane, start solid and a start inside by the brush's planes alone, position tests, the box hull, the turned door, masks, boxes of no size |
| `cm_otrace_random` | 320 seeded random turned boxes and sweeps on the room, the wedges, the ramp and the box hull, within tolerance of `formats/cmoracle.py`'s `otrace` (never less contact), which sweeps a box with axes of its own through each brush's own planes and every plane that can separate the box from it (its axes, and each axis crossed with a brush edge; corners from every three of the brush's planes) |
| `cm_strace` | `CM_ShapeTrace` and `CM_TransformedShapeTrace` for a sphere: radius 0 as the point trace (`cm_trace`'s pinned answers, bit for bit), axial faces as the cube of the radius (bit for bit), a slope's face, the ramp's crest, a step's top edge 0.1 r to 0.9 r below the centre, square and turned 30 and 45 degrees, and its corner (the normal at asin (h / R) from the level, R = r + 1/32, endpos - R normal on the edge), the head's sweeps (radii 8, 12 and 16 over 64 and 512 units: a wall head on and at 30 and 60 degrees, a ceiling, a beam's edge, an outer corner and just clear of it, grazing a wall, a thin wall), chained sweeps from the skin across a coplanar seam, starts just in front of and behind the moved plane and in its overshoot beside a corner, under a beam moving away, position tests, coordinates near ±4000, radii 1/64 and 4096, a bevel side, the box hull, the door with and without angles, masks, a brush with no sides; edges and corners checked against `formats/cmoracle.py`'s `strace` when the cases are made |
| `cm_strace_random` | 320 seeded random spheres and sweeps on the room, the wedges, the ramp, the box hull and the course, within tolerance of `formats/cmoracle.py`'s `strace` (never less contact; the oracle never gives more contact than the planes moved out by the radius), which follows the true distance from the centre to each brush (its faces, edges and corners) along the sweep and bisects where it first comes down to the radius and 1/32 |
| `cm_etrace` | `CM_EntityShapeTrace` on the room (`etrace`): a point against an unturned box worked out by hand, where the plane's type and sign bits are a map plane's (`cm.etrace.unturned`); each mover (a point, an upright box, a turned box, a sphere) against a box and a ball, unturned, turned in yaw, pitch and roll alone and all three ways: faces, edges, corners, a clear pass, a start inside, a position test, a sweep far away; masks; `cm.trace.box_hull`'s sweeps for `kp-ctest -TimeLoader` (`cm.etrace.timing`). Each answer is worked out by `formats/cmoracle.py` when the case is made, and a query is left out when a shape 1/4 unit smaller or larger gives another verdict |
| `cm_vis` | visibility rows (PVS and PHS), `CM_HeadnodeVisible`, leaf clusters and areas, inline models, counts, surfaces |
| `cm_areas` | area portals, the flood, area bit rows, the portal state |
| `cm_state` | what answers depend on besides the map: the shared box hull, the row buffers, a map loaded again or replaced, the empty map (which a refused load leaves) |
| `cm_nomap` | the engine before any map was loaded (a group of its own, so that nothing runs before it) |
| `cm_limits` | `CM_LoadMap`'s refusals, and the box hull where a map's arrays are full |

The cases run in `kphost` (Linux) and in `kpcmodel` (`loaders/cmrun.c`), a program of its own on every platform and
compiler: the engine's `cmodel.c`, `cmbsp.c`, `bsplump.c`, `md4.c`, `sha256.c` and `game/q_shared.c` as they are
compiled for the engine (MSVC x86, MSVC x64, GCC, Clang), with `cmfakes.c` for the files, variables and errors of the
rest of the engine. CTest has `loader.cmodel.GROUP` for each `cm_*` group, and for `bsp_header`, `bsp_collision` and
`entities`, whose `cmap` and `cmap_cache` cases `kpcmodel` runs as `kphost` does (`loaders/cmapcase.c`). Every platform
must give the group's pinned lines, and today every platform gives the same bits. Where a platform's arithmetic would
give other bits, its own line is kept after the common one as `CASE N@PLATFORM answer` (for example `@msvc-x86`), and
that platform is held to it.

`check` fails on a hand value that is not the answer's (with the decimals beside the bits), on a changed or missing
pinned line, and on a pinned line no query makes. `check --bless --exe PROGRAM` writes the group's file, only when every
hand value holds and a second run gives the same lines; it keeps the platform lines already there. `check --bless
--variants`, run with a platform's `kpcmodel`, writes only that platform's lines where it differs from the common one.
`cases --hand-only` writes each collision case's queries file with only the queries that have a hand value (and the
actions they need), to see what the hand-worked answers alone reach; their numbers then no longer match the pinned file.

**The collision answers on the original game's maps** (`loaders/retail.py`; CTest `loader.retail.ctrace` with `kpcmodel`
on every platform and, outside Windows, `loader.retail.ctrace.engine` with `kphost`; labels `loader` and `retail`) run a
fixed set of queries over kpdm1, sr1, sy1 and ty1 of Kingpin 1.21's `pak0.pak` (`retail.py survey --game DIR` lists what
each map of the pak has: brushes, area portals, water, ladders, models, slanted brush sides, areas, clusters). The maps
are read from the pak; the maps and the queries are written to the test's folder in the build tree, and nothing is
written to the game folder. The test is skipped (exit 77) without `KP_GAME_DIR` or when the pak is not the 1.21 one
(the SHA-256 above), as it is in CI. A generator of its own (xorshift32) makes, for each map:

- sweeps of a point and of the standing, crouching and projectile boxes under four masks (solid, player solid, shot,
  water) between random points, most of them starting in the open, and position tests and point contents at random
  points;
- sweeps aimed at what movement meets: into slanted sides of solid brushes along their normal, a standing box dropped
  onto those that face up, into the top of water under the water mask and through it to what is below, a standing box
  walked into ladders, with the contents 1/8 either side of each face;
- each inline model where the game puts it: where it spawns, a door, button or platform also where it has moved to, a
  rotating door also at its open angle and half way there, a rotating model also turned about its axis and about all
  three; four sweeps through its centre, two near it and three points each;
- every cluster's visibility and hearing rows and whether each sees itself (`selfvis`);
- the connections and bit rows of the areas with the portals closed, each opened alone, all open, all open but each in
  turn, and closed again, opening and closing from one state to the next only the portals that differ.

The answer lines are compared as digests of blocks of 64 lines with `answers/retail/MAP.txt` (`BLOCK SHA`), so none of
the game's data is in the repository; every platform gives the same answers today. A block that differs is named with
its first query; every query and its answer are in `OUT/MAP.answers.txt` (`--out`, in CTest
`build/<preset>/tests/loaders/retail`), to compare with the answers of a build that passes.

`retail.py check --twins` runs the same queries on each map's QBSP twin and holds its answers to the same digests, the
twin's file checksum in a load's answer taken as its original's (give it an `--out` of its own). `--time N` also reports how long one run of each map's queries takes inside the program, in
milliseconds: `kpcmodel --repeat N` runs each `ctrace` case's queries N times more, timed and not answered, and its
result line carries `repeat=N seconds=S`. The time is a report, not a check. `cmquery.c`'s `wportal` and `rportal`
write and read the portal state block a save holds (the map's count of portals, at least 1,024 words: `words=W` after
the answer when there are not 1,024).

`retail.py bless --game DIR --exe PROGRAM --out DIR` writes the digests. Where a platform's arithmetic would give other
bits, `bless --variants` run with its `kpcmodel` writes only its own blocks, `BLOCK@PLATFORM SHA` after the common one,
and that platform is held to them. It refuses to bless when a check finds something: a second run of the program gives
other answers; an answer breaks a property it must have (the end point is the start plus the fraction of the way, the
plane of a hit is one of the map's unless the model is turned and its contents are in the mask, a point 1/8 back from
the hit of a point sweep from the open is in no brush of the mask, a point sweep from the open that starts solid starts
in a brush of the mask, a cluster sees itself, a connection is the same each way and is what the area's bit row says,
the connections with every portal closed again are those before any opened); or a sweep, of the world or of a model
taken into its own frame, disagrees with `formats/cmoracle.py`, which clips each brush the model's tree reaches against
the sweep directly, without a tree, in the fraction, the start in a brush, the contents of a hit and its normal (the
clip's turned back into the world for a turned model). It explains a difference in the fraction or the start only by
what the engine's way of looking at a brush does: a brush listed in leaves of other contents than its own is not seen
through them, a start exactly on a brush's face may be put in the neighbouring leaf, a box that starts touching a brush
is stopped by the first the walk finds, a sweep that only grazes a brush within the 1/32 the engine stops short by, and
a sweep along a face that the engine's single-precision arithmetic puts inside the brush (the brush with its planes
1/1024 further out gives the engine's answer). It prints how many sweeps gave each kind of answer (a wall, a floor, a
slope, water, a ladder, a model, a turned model) with one of each for a person to read, also in `OUT/MAP.sample.txt`.

`Bsp.cm_fields()` is the oracle of a `cmap` result. A case has an expectation for each side it is run on (`ref=`,
`engine=`); `was_engine` says what 1.21 does where it differs from the renderer's.

CTest: `loader.cases` writes the cases into `build/<preset>/tests/loaders/cases`, then `loader.ref.<group>` runs
`kploader` on a group and compares and, outside Windows, `loader.engine.<group>` runs `kphost` on it (one test of each
kind for each `cases/<group>.py`, label `unit`; `loader.cmodel.<group>` runs `kpcmodel` on each `cm_*` group and on
`bsp_header`, `bsp_collision` and `entities`, on every platform), `loader.bspfacts` checks the header and lump facts of
every map case (above), and `loader.coverage` checks the declared partitions (label `selftest`; it needs the cases too). `bsp_header` has
the map's header and the places of its lumps, on both loaders: each loader refuses a damaged lump it reads and ignores
one it does not (the renderer reads 12 of the 19 lumps, the collision loader 12, 6 of them the same), the checksum, and
loading a map again. `bsp_collision` has every lump of the collision map at the boundaries of its values (the counts at
the format's limits and at the room the box hull needs, brushes and their sides, brush side planes and texinfo, areas
and area portals, the contents bits, leaf 0 and the empty leaf, leaf brushes, then nodes, visibility and models);
`entities` the entity string (content the engine never reads, bytes it does not look at, the size at the limit);
`names` the file name rules: the sky's name (`names` loader), the names of commands, the other folders a name is read
under and the length of the joined path, and the names a server may send as downloads; `pak` the pak file: the header,
the directory (0 to 4096 files, one more, a length that is not a whole number of entries, a directory outside the file),
the entries (names in every folder and in upper case, a name that fills its field, a file outside the pak), a pak that
arrived by download (each type of file in each of its folders is kept, what only `exec` may read is kept for it, programs
and names that leave the game folders are ignored) and the order the search path reads paks and loose files in (`pak9`
first, then down to `pak0`, then the loose files). A refusal of the pak as a whole when one entry is outside it, or when
the directory is not a whole number of entries, is the known difference `D-12`.
`config` the config text the command buffer runs: the line ends (LF, CR LF, a semicolon, one in quotes, a comment that
does not hide the next command, a zero byte), the length of a line and of a file (1023 characters and 1024, the words of a
line, a line made longer by its macros, a file at the size of the buffer), the tokenizer (quoted words, a word of 128
characters, a quote that is never closed, macros), the commands a file holds (`set`, `alias` and how often one may
run in a pass of the command buffer: 1,024 times in the player's text and 16 in the server's
(`cfg.cmd.alias_loop_server`), each counted on its own (`cfg.cmd.alias_loop_budgets`); nested `exec`, the names `exec` refuses, `bind`) and where the text comes from: a loose file, a pak, a
downloaded pak, whose files run as the server's text, which may not use `unbind`, `map` and the other commands
only the player may, and an asset a source supplies with each origin.
`assets` the asset sources through the file system's lookups (order, rank, length, the origin an asset declares and the filter
of a server's, a source that does not do what it said, folders and paks a module inserts and moves, the streamed open, a
change of game folder, the list assembled again at a module's request, a read of the sources after a source, and the sound loader thread with a source in the list). These groups run on the engine's loaders only, so on Windows their `loader.ref.<group>` tests have no case to run. A case can carry `files` (more files for its
folder) and `args` (`key=value` words the manifest line hands the loader; `vram:N` has `kploader`'s OpenGL report
`GL_OUT_OF_MEMORY` from the case's Nth texture image on; `vrambuf:N`, from its Nth buffer store on).

**Models and sprites** (`formats/alias.py`, `formats/sp2.py`). `alias.py` holds the MD2 (IDP2, version 8) and MDX (IDPX,
version 4) headers and records as `qcommon/qfiles.h` has them, and an `Alias` container with a list for each section
(the skins as 64-byte fields, the sections of an MDX's effects and boxes, the command list as 32-bit words).
`Alias.build(layout, header)` lays the sections out (`Layout`: order, alignment, gaps, overlaps) and writes the counts
and offsets the lists and the layout give; `header` writes values over them, so a damaged header is one value. `parse()`
reads a file back into a container whose `build()` gives the file (`loader.selftest` does this for every model and
sprite the replay tests generate). `render_fields()` is the oracle: the render vertices a command list welds (a vertex
of the model with an `s` and `t`), the triangles of its strips and fans, the runs of one sub-object, the skin names and
the pictures asked for, the effects that stay, the notes the loader makes, and the first frame of an HD model.
`sp2.py` is the same for a sprite.

The `model` loader of `kploader` registers the file as the client does (`R_RegisterModel`) and reports the model's
counts, the names of its frames and skins, the pictures asked for, the welded vertices, the indexes and meshes, the
effects, the vertex info and the notes (`RM_NOTE_*`), or the sprite's frames. `cases/alias.py` has a case for each
partition of the model tables (the file's length, ident and version, the vertex, triangle, frame and skin counts, the
frame size and the HD form, the skin names and the player and actor body parts whose skins the game supplies, the
command list, the offsets of the sections and the file's `ofs_end`, the effects and sub-objects of an MDX); a file
whose sections are outside the file is checked on the values it reports (`Ok(derive=False)`), as the loader reads
zeros there. `cases/sp2.py` has the sprite's header, frame count and frame names. A case with a `leaf` is written
as `<folder>/c<number>/<leaf>`, for the loader that looks at a model's name.

**Pictures** (`formats/pcx.py`, `tga.py`, `wal.py`, `png.py`). Each format module builds files (the PCX run-length packer, the
TGA raw and run-length packers, the WAL header with its four mip levels, PNGs of every colour type and depth with the
standard library's `zlib`, a baseline JPEG of flat grey blocks written from its bytes) and has a decoder, `pcx.decode()`
and `tga.decode()`, that states what the loader must make of a file (a refusal, or the pixels); `loader.selftest` checks
the decoders against the pictures the replay tests generate. A picture is compared as its size and a 64-bit hash of its
pixels (`pixel_hash()`, FNV-1a; kploader writes the same). There is no JPEG encoder: the JPEG cases are the decoder's
refusals and the flat grey files, and real JPEG decoding is left to fuzzing.

`kploader` has five image loaders: `pcx` (`LoadPCX`: size, pixel and palette hashes, or the line it printed), `tga`
(`LoadTGA`; for a skin part `removed` says whether the loader removed the file, which kploader put in the home folder of
the case first: HOME on Linux, the program's own folder on Windows, so no other file is touched), `wal` (`GL_LoadWal`),
`decode` (the PNG and JPEG decoder: pixels, or its reason) and `find` (`GL_FindImage` with the image type a case names
in `itype`: size, upload size, alpha and type of the image, with a PNG or JPEG beside an original, or alone when the case
`ask`s for another extension than its file's). The groups: `pcx`, `tga`, `wal` (the formats' headers, sizes, packed
data, palettes and the pixel data), `images` (PNG and JPEG decoding and refusals, the length of a file name, small and
large pictures, the types the folders give, and replacements).

**Sounds** (`formats/wav.py`, `codec.c`, `sound.c`). `wav.py` builds RIFF / WAVE files from chunks (fmt of 16, 18 or 40 bytes,
WAVE_FORMAT_EXTENSIBLE, data, cue, and the LIST "mark" chunk the 1999 loader reads as a loop length) and has `check()`,
which states what the whole-file check (`SND_WavInfo`) must make of a file: its values or the reason it refuses it, and
the floats the samples become (`floats()`). `kploader` has two sound loaders, `wav` (`codec.c`: `SND_WavInfo` and a hash
of the floats of `SND_WavFloats`) and `ogg` (`SND_OggDecode`), which compile the engine's `client/snd_codec.c` as it is.
In the headless host the `sound` loader (`sound.c`) runs `S_LoadSound` on a `sound/` file, as the mixer asks for a
sound, and reports the cache: length, sample width, loop start, rate and stereo (the 1999 path for a mono 8 or 16 bit file,
the float path with the band-limited resampler for the rest), or the line the engine printed when it refused the file; the
host's mixer rate (22050 Hz) and its 16-bit sound width are what `cases/wav.py` expects. The group `wav` has every row
(WAV-01 to WAV-10: the RIFF header, the chunk walk, the fmt chunk, format tags, channels, sample sizes, block align, rates
with the `retail` flag at 44100 and 44101 Hz, data lengths, cue and LIST loop marks) and the refusals of the Ogg Vorbis
reader (WAV-11: not Ogg, cut short, another codec, a damaged page). A valid Ogg Vorbis file cannot be written without an encoder:
decoding is left to the kp-tools tests and to fuzzing.

**This project's own text files** (`formats/sidecar.py`, `sidecar.c`, `cases/sidecars.py`). `kploader` compiles the
parsers of `.props` (`RM_PropsParse`, of the four kinds: model, image, effects, sprite), `.frames` (`RM_AnimParse`),
`.eject` (`CAS_Parse` and `CAS_CheckFiles`) and sound sets (`SS_Parse` and `SS_CheckFiles`) and runs them on a file with
the loaders `props`, `frames`, `eject` and `sset`; a case gives the kind or the arguments in `args` (the model's frame
count and names, whether a `use` may read files, whether a `.frames` text's sounds are looked for, `self`, whether the
second pass of files runs). The result is what the parser returned, what it reported (the findings with their lines, as
`line:text` or `line:warn:text`) and what the definition holds (a `.props` line's key number, number values, path,
block; a `.frames` declaration's states, blends, layers, events and mutes; an `.eject` definition's values; a set's
layers). A text is judged without regard to what the caller does with the errors: whole-file refusal is the caller's. A
case compares a value exactly or, for the findings, as a regular expression over the text (`re:` at the start of the
expected value, `formats/sidecar.py` `findings()`). The sounds, the model and the used files a text names are in the
case folder (`sidecar.fixtures()`, and `Case.files`; all the cases of a run share the folder, so a file one case adds
has a path no other case uses). The `.frames` partition is FRAMES-01 to FRAMES-27 (the text's items, comments, white
space, line length, byte order marks and byte values; the `state`, `states auto`, `blend`, `blendmode`, `layer`, `event`
(with its sound names and eject form), `mute` and `use` lines; the declaration's counts and hash) and FRAMES-28, the
order of refusals: a sound a line names is looked for while that line is read (an event's after its count, position and
`sound` word, before its volume; a mute's after its syntax and count), so a missing sound ends the parse before any
later error, in the file the line is in, and before the rule that a `mute` needs an event; with no file system no sound
is looked for. The range lines the glTF, morph and MD3 loaders read from the same text are GLTF-K30 (`cases/gltf.py`,
`mapping`). Not covered here, each by what covers it: the 64 KB limit of a `.props` file and its blocks that select no
material of a model (the loaders, which need a model and a file system: kp-tools `corpus.py` cases `props-too-large` and
`props-block-no-material`); `event clip` and `eject` events resolved against a model (`RM_AnimResolveEvents`,
`RM_AnimResolveEject`: the corpus `frames-event-*` and `eject-*` cases); the limits of the engine's casing and set
players and the reading of the files from the file system (the replay scenes).

**Files at the loaders' limits** (`cases/worst.py`, label `worst`). Each file sits on as many upper boundaries of the
tables as fit at once: `map_render` (the vertex, edge, face and texinfo lumps full, four light styles on every face,
lighting at four times Quake II's limit, 1024 models, visibility at its limit), `map_collision` (every count at the most the
collision map holds, the entity string at 0x40000), `mdx_verts` (2048 vertices, 4096 triangles, 64 skins, 9 sub-objects,
effects, frames up to a file of 0x200000 bytes), `mdx_frames` (1024 frames), `tga_rle` (4096 by 4096 with packets across
rows, 8192 by 1, 1 by 8192), `wav_long` (60 seconds at 48000 Hz stereo and at 44100 Hz mono), `pak_4096` (a downloaded pak of 4096 files, one of each kind the game takes as a download, host side only) and `map_hunk` (7,200 faces of 252 corners: more polygons than the renderer's hunk holds, so the game ends; a case that expects `ERR_FATAL` runs alone and is the loader's one test). Nothing large is
committed: `run.py worst NAME` makes the file in a folder of its own, loads it and checks its derived values, and each file
is a test `loader.worst.NAME` (and `.engine` on Linux, for the files the host loads) with the timeout of the
groups. They are not a group of the unit tests. The hash of the pixels or samples of the largest pictures and sounds is
left out (the hash is computed in Python and takes minutes there); their sizes and the format's own values are checked.

**glTF replacement models** (`formats/gltf.py`, `gltf.c`, `cases/gltf.py`). `formats/gltf.py` writes a `.glb` (or a
`.gltf` with its `.bin`) from Python dictionaries and `struct`, with no glTF library: a `Glb` keeps the document as a
dictionary that a case changes before it writes the file, and `container()` writes the two chunks as given for the damaged
containers. `kploader` runs `RM_LoadGltf` the way the engine does (a sizing pass, then the real one) on the file with the
original model made by `RM_Load` from the generated `.md2` or `.mdx` beside it (loader `gltf`), reports the model it
built (counts, the first positions, the indexes, the parts, the materials, the emitters, and for a skeleton the joints,
the clips and the frame to range mapping) or the refusal's text, and the lines the loader printed through `rm_diag`.
`gltforigin` runs `RM_GltfOrigin` (the original a glTF-only model gets), `gltffn` the plain functions (`FRM_ParseRanges`,
`Gltf_NameSubobject`, `Gltf_EmitterNodeNumber`) on a text, and the loader `model` registers the original model with a file
beside it as the client does, for the lookup, the order and the fall back to the original with its console line. The
cases cover the container and the buffers (the sizes, the chunks, the paths and URIs), the
checks behind the parser (`extras.kingpin` keys, sub-object numbers, texture coordinate sets, material values, images),
static and morph models, the emitters, the skinned models (joints, weights, clips, key times, the mapping) and the
lookup. A message that the vendored parser's validation always reaches first is not a case of its own (the loader's own
check behind it cannot be reached). Not covered here: the checks whose inputs are a size or a count of hostile scale
and the comparison of a replacement with its original
(`r_modeldigest`, the kp-tools corpus).

## Unit tests

A unit test checks one source file of the engine on its own, without the engine around it: `tests/unit/test_<unit>.c` is a
program that links the unit's `.c` file (or the few it needs) with `fakes.c`, which stands in for the engine services the unit
calls, and the test controls those fakes. The unit's own code is the engine's, not a copy. The tests are written with
[Acutest](https://github.com/mity/acutest) (`tests/unit/acutest.h`, one header, MIT licence kept in its header: the version
of commit `31751b4089c93b46a9fd8a8183a695f772de66de`, 2024-01-24, SHA-256
`dd7be5716a7811ae2d967c0e6e660393291583ba3e1712d4083570337ab3f619`; Acutest has no tagged releases). They build and run
on every platform and every compiler of CI, with the sanitizers (the slow compilers and the sanitizers on a release:
see "CI"). Their CTest names start with `unit.`; they carry the label `unit`, which the loader tests (see "The loader
tests") also carry, so `-L ^unit$` runs both and `-R ^unit\.` only these:

```
ctest --test-dir build/linux-gcc -R ^unit\. --output-on-failure
build/linux-gcc/tests/unit/test_netchan --list              # the tests of a program
build/linux-gcc/tests/unit/test_netchan stream_loss         # one test (a name, or part of it)
```

| Path | What |
|---|---|
| `unit/acutest.h` | the test framework (not changed) |
| `unit/fakes.h`, `unit/fakes.c` | the fakes: a datagram transport the test reads and feeds (`NET_SendPacket` keeps what the unit sends), a table of cvars, the console text, `Com_Error` (it aborts unless the test has armed it, then it jumps back), the game library's extension entry point (`Sys_GetGameExtensionEntry` answers `fake_game_extension_entry`), the clock (`fake_ms`). Every unit also links the engine's own `game/q_shared.c` (`Fake_Reset` runs `Swap_Init`), so there is no copy of its functions |
| `unit/test_netchan.c` | the reliable channel (`qcommon/net_chan.c`, with `qcommon/msg.c`): two channels talk through the fake transport; the room for the unreliable part in each state of the reliable data |
| `unit/fake_tcp.h`, `unit/fake_tcp.c` | the platform's TCP and thread services as the tests control them (`Sys_Tcp*`, `Sys_ThreadStart`, `Sys_TickMs`): a scripted peer (data, a close or an error, each a given time after the step before), a clock that only the waits move, and threads that run at once, later or not at all; no socket, thread or real time. A use the engine must not make ends the program |
| `unit/test_master.c` | the master server query (`client/cl_master.c`, with `client/cl_srvlist.c`) against the scripted peer: the exchange, the spec, every result of the connect, a missing or split greeting, the requests, the reply in chunks, closed, full, late and failed, the wrap of the clock and the thread |
| `unit/test_srvlist.c` | the master's side of the list parser (`client/cl_srvlist.c`): the list reply, the challenge and its answer, the two requests, the master's host and port and the saved list; the expectations are written by hand |
| `unit/test_msg_tent.c` | the temporary entity and muzzle flash decoders (`qcommon/msg_tent.c`, with `qcommon/msg.c`): every type written as the message holds it, every type byte, the extremes, the direction, a message cut at every byte, two events in a row, the muzzle flash entity range and weapon byte; the sound message reader (`MSG_ReadSound`): no flag, each flag alone and all together, a negative time offset, the channel short's sign, a message cut at every length; a configuration string's room (`MSG_ConfigstringRoom`) at slots 6, 7, 8, 28 and 29 |
| `unit/fakes_cm.h`, `unit/fakes_cm.c` | the collision model of a unit that calls it: the map is one wall, the head nodes are boxes, and the traces are the swept box against an axis aligned box that the test works out by hand (a box is never turned); the shape traces (a turned box, a sphere or a capsule) record each call, with its shape (a capsule's segment and radius), and answer from a table of head nodes the test fills (a hit at a fraction, a start in solid, all in solid; any other head node a miss); `CM_EntityCapsule` answers by `qcommon/cmodel.c`'s rule; linked by the tests that name it |
| `unit/test_world.c` | the client's world queries (`client/cl_world.c`): traces and point contents over the fake collision model, with a ring of entity states the test builds: the map, an inline model, a packed box, the entity left out, the start inside a solid, the entities that are passed, the limit of eight, the ring's wrap. It also covers the client's shape trace (`CL_WorldShapeTrace`), each case for a turned box and for a sphere: the map (head node 0, the world mask), a box entity (the encoded box's head node, the entity mask), a brush model with its angles, the local player left out, the nearest answer, the two masks, a start in solid kept or all solid, and the shape each call is given (the turned box; for a sphere no box and the radius's bits, radius 0 included). |
| `unit/test_shape_agree.c` | the two worlds of a movement module's shaped traces (`server/sv_world.c`, `client/cl_world.c`): the server's `SV_MoveShapeTrace` and the client's `CL_WorldShapeTrace` over one world, built as server edicts and as a snapshot over `fakes_cm.c`. Each agreement case runs for a turned box, a sphere and a capsule: the same collision calls (head nodes, masks, origins, angles, the shape, the sweep) and the same answer, for nearest-wins in every order, a box beside the line, a start in solid and all in solid, the map blocking at once, no player's step, a mover out of range and the top slot. Also: the server's entity bounds for a sphere are the radius's, for a capsule the ends' with the radius (the box beside the line is not asked when it lies just outside them, and is when just inside), and a small sphere above the mover's own box never asks for it and meets another player's box above it, naming that entity on both sides |
| `unit/test_svshapes.c` | each entity's own shape on the server, over `fakes_cm.c`: the store, a drop and when a shape applies (`server/sv_shapes.c`); linking, clipping, point contents, the touch hull, Touching and Sweep (`server/sv_world.c`; a capsule mover moves from the origin, and the entities asked are those within its ends' bounds with the radius), with the base's answers written out for every solid kind without a shape; lag compensation with a shaped player (`server/sv_antilag.c`, `server/sv_lagcore.c`): a changed angle or shape (a capsule's ends included, by `CM_EntityShapesEqual`) alone rewinds him, he is put back with angles and shape, and the shot's start is tested exactly against the rewound shape. A timing case prints `sv_world.c`'s share for 64 boxed entities with and without shapes (not a pass condition; the collision's cost is `unit.cmentshape`'s) |
| `unit/test_lagcore.c` | the parts of lag compensation that hold no engine state (`server/sv_lagcore.c`): a player's box history (its box, angles and shape), its lookup by time and the shot clock; each record's angles lerped the short way round (across 180 and -180), the shape the earlier record's, a break between shaped records |
| `unit/test_predcore.c` | the client's movement prediction (`client/cl_predcore.c`, with the engine's `qcommon/pmove.c`): fake worlds (a floor, a floor with a step) passed through `predin_t`; the snapshot check; the stair step, the pending command and the vehicles; 32-bit positions: the prediction reads `basew`, the wide move within 16 bits is the classic one and runs on past 4,096 units in step with a server, and the snapshot check at the ends of the 32-bit range; the movement state record: the snapshot's words (`predin_t.state`) are what the first replayed command's step reads, each step's record goes to the next command's and then to the pending command's, and none is kept after |
| `unit/test_predwatch.c` | the client's prediction watch (`client/cl_predwatch.c`) with the fake log and a fake world: a cleared watch is all zero and logs nothing; a miss episode's `pred.miss` and its `pred.settled` after 500 ms with no miss, a late miss that settles one episode and opens the next, one episode logged a second and the next with `skipped`; `pred.reset` with and without the teleport flag, none against a command nothing was predicted for; the predicted player stuck in a solid or blocked (`move.stuck`, `move.free`, `side=client`), the blocked time counted in the commands' msec (a long gap between two steps is not blocked), the dead and the spectator not watched |
| `unit/test_dircore.c` | the core of an entity's drawn direction and of a part layout group's pose (`client/cl_dircore.c`, which needs no engine state): `CL_DirLerp` (no direction, none before, through 180 degrees, the fractions 0 and 1); `CL_DirGroupPose` against `game/kp_entity.h`'s words worked out in doubles from rotation matrices in the renderer's order: the client's own turn of a player's own models (factors 1 and `CL_DIR_PITCH_SHARE`) gives, bit for bit, the angles of the turn about the entity's own up axis for a level entity and a direction pitched from -90 to 90 (a pinned table; its tilted and past-90 rows follow the turn in the entity's frame); no turn (the entity's angles, or no direction) gives the angles bit for bit and a shift of k E offset, exactly zero with no offset; the level answer (no trigonometry) against the general one, with factors, for directions pitched past 90 and as the tilt goes to 0; a direction along the entity's up axis turns by the yaw difference; a factor of 1 with open clamps points the group's forward axis along the direction on entities pitched and rolled 30 and 89.5 degrees; clamps hold a product (past 180 and 90) and do not wrap it; the pivot's drawn point is unmoved by the turn at scale 0 and 0.5 (k 1.5, lift 12); `turned` only for a direction turn; angles, a scale or a direction that are not finite, or a result that overflows, give the entity's pose |
| `unit/test_partlayout.c` | an entity's part layout as the engine keeps it (`qcommon/partlayout.c`, `game/kp_entity.h`), the rule the server and the client check a layout's groups by: counts 1 and 10 taken, 0, -1 and 11 refused; a mask of 0, past the ten bits, each bit alone, parts two groups name; turn and frame rule 0 and 1 taken, 2 and `UINT_MAX` refused, frame 65535 taken and 65536 refused whatever the rule; each real at both ends of its range taken, one float past either end, NaN and both infinities refused; a clamp of no width taken, a min above its max refused; and the layout's text in a KPNP table entry (`PL_LayoutText`, `PL_ParseLayout`): a known group's text word by word (eight lowercase digits, most significant first; reals as their binary32 bits, -0.0 and a denormal among them); a round trip bit for bit over 2000 random valid layouts of 1 to 10 groups (fixed seed; both zeros, denormals and the ends of each range among the reals); a buffer one byte short gives 0 and writes nothing, 10 groups give exactly `PL_TEXT_MAX`; refused, with the caller's groups left as they were: lengths 0, 127, 129 and 11 groups, an uppercase digit, a space, a 0 byte and other bytes next to the digits, NaN and both infinities in each real's word, turn, frame rule and frame above their largest, and decoded groups that break a rule; a text read only up to its length, with no 0 after it (in a block of exactly its size, which the sanitizer build checks) |
| `unit/test_svpartlayout.c`, `unit/fakes_partlayout.c`, `unit/fakes_tablesfit.c` | the layout calls of `KP_DRAFT_ENTITY_1` (`server/sv_partlayout.c`, `game/kp_entity.h`), called directly (`unit.sventity` tests the table), with the server's own entity check (`SV_LibraryEntity`, `server/sv_ext.c`) and the group rule (`qcommon/partlayout.c`), over a fake budget (`unit/fakes_tablesfit.c`: `SV_TablesFit` answers what the test set and keeps what it was asked): every status of `SV_LayoutDefine` and `SV_LayoutSet` in the header's order (BAD_TIME first, whatever else is wrong; BAD_LAYOUT before the count; every member's refused value in the first and the last of ten groups; the budget asked last, with the resource tables as they are and the layouts' table's entries and bytes with this layout); values kept bit for bit (-0, a denormal, every range's ends); count 0 empties, never asking the budget; a refused call keeps the layout; the table's entries (the highest defined plus one, lowered when the highest is emptied); a level's start; the next level, whose server is set up before its start, sees none of the last level's layouts or numbers; a saved level's read clearing the numbers and keeping the layouts and the closed window; a drop of one entity's number; the queries outside their ranges |
| `unit/test_kplight.c` | a light as the engine keeps it (`qcommon/kplight.c`, `game/kp_entity.h`'s light group), its header included alone: the rule (`KL_Valid`: each real at both ends of its range, one float past, NaN and the infinities, naming the key; the enumerations past their largest; a cookie's characters; a map's light: attach world, aim attach, no view_offset, its origin within `KL_MAX_ORIGIN`); the wire text (`KL_Text`, `KL_ParseText`: every word of a known light, a round trip bit for bit, a buffer one byte short, `KL_ENTRY_MAX`, word counts above and below 32, bytes that are not lowercase digits, a partial light, cookies refused); a game library's or a map's text (`KL_FromPairs`: every default and key, intensity folded into the colour, the forms of numbers, names, whole numbers and `attach part N`, a key twice or unknown, a map's keys and aims: `angles` pitch yaw roll, `mangle` yaw pitch roll with pitch up, `angle`'s yaw, up and down); the blocks (`KL_ParseBlocks`: quoted and bare tokens, comments, a block opened by a token that starts with `{` and closed by a key that starts with `}`, as the game's reader does, a token of 128 characters or 65 pairs refusing their block) |
| `unit/test_sventlight.c`, `unit/fakes_entlight.c`, `unit/fakes_tablesfit.c` | the light calls of `KP_DRAFT_ENTITY_1` (`server/sv_entlight.c`), called directly, with the server's entity check and the light's rule, over a fake budget: every status of `SV_LightDefine` and `SV_LightSet` in the header's order (BAD_TIME first; the text's refusals, in the last of 257 blocks too; NO_ROOM with the lights' and the layouts' entries and bytes, for an entry past `KPNP_LIB_ENTRY_MOST` without asking the budget, and when the level's declarations would pass `KPNP_LIB_LEVEL_MOST`, asked after the budget); the refusal's developer line; values kept; an empty text; a refused call keeping the lights; the entries, longest entry and bytes; a level's start, shutdown, saved-level read and the next level |
| `unit/test_pmove.c`, `unit/data/pmove_golden.txt` | the golden movement test of the engine's `Pmove` (`qcommon/pmove.c`): scripted command runs over a fake world of convex brushes (a floor, a step, a wall, a ceiling, two slopes, a ladder, a pool with a current and a ledge, a slick floor with a wall, a sinking platform entity, a conveyor, a box entity) in every movement type, with jumps, landing, ducking, teleport time, `snapinitial`, rounding to the nearest eighth on and off, and runs across the 16-bit range, where a velocity past the range must stop at its end instead of wrapping; one line per command with the whole movement state and every output, each float as its bits, compared with the golden file. Every case runs again wide (`PM_MoveState` on 32-bit positions): its lines must be the narrow ones until a value leaves 16 bits, and the move must not touch `pm->s`'s position and velocity; the golden file's `wide` section holds the wide runs that leave 16 bits and the cases at the ends of the 32-bit range (stuck at both ends among them) and with a trace that gives floats that are not numbers. Its own `main`, not Acutest: `test_pmove --bless` writes the golden file, `test_pmove --time N` runs every case N more times narrow and N times wide and prints how long each took |
| `unit/test_sndmix.c` | the mixer's paints (`client/snd_mix.c`) at `s_volume` above 1: the 16-bit, stereo and echo paints do not overflow, and a full-scale sample keeps its sign at the largest volume; a sum of loud channels past the int range is held at its end, with the room reverb on as well, and the device gets the loudest sample of that sign; an `s_volume` above 4, below 0 or not a number paints as 4, 0 and 0; at `s_volume` up to 1 the 16-bit paint and the 8-bit sounds' scale table give Quake II's values; with the room reverb (`client/snd_reverb.c`, `s_reverb 2`, in a room of the fake collision model) the music plays at its level with no echo and a game sound echoes; the voice path (`S_PaintVoice`, with `client/snd_dsp.c`): a neutral voice, and one the echoes of `s_reverb_test` take, paints the 1999 integers, a voice that leaves the 1999 paints for a block keeps its level and place and returns to them, a dry share, a filtered voice, a pitched set voice against a reference paint, a new voice at its targets from its first sample, a pitched loop across its wraps, a voice's end at pitch 2 and 0.5, and a release |
| `unit/test_kpframe.c` | the client's frame events (`client/kpframe.c`): the order of the registrants, a registrant added or removed during an event, the full table, the scene state, an event fired from inside another and the reset after a jump |
| `unit/test_snddsp.c` | the core of each voice's processing (`client/snd_dsp.c`, which needs nothing of the engine): the read against a reference read, the step, the filter (step response, ramp, flush, the tangent's error), Doppler, the acoustics, the start position, the onset, the neutral voice and the neutral answer to inputs that are not finite numbers |
| `unit/test_sndspatial.c` | each voice's targets (`client/snd_spatial.c`), against a fake core and a fake world that record what they are asked: which voices `s_doppler` and `s_spatial_eq` reach, the source's velocity from the snapshot before (and none from one too far behind, from entities that have left the ring or for an entity not in the newest snapshot), `s_doppler` held within 0 to 4, a source whose place is not a number neither shifted nor traced, the occlusion rays (the centre first, the side rays' ends, a first trace's share as found, a ray stopped short of the source), water at both ends, the frame's ray budget and the order of the queue, which traces nothing a voice no longer needs |
| `unit/test_svsound.c` | a game library's sounds (`server/sv_sound.c`, `game/kp_sound.h`) with the server's own sending (`server/sv_send.c`), against a fake registry, level, entities and KPNP send: the table offered as `KP_DRAFT_SOUND_1` with its own size and Start (`KP_SOUND_HAS`, false for a NULL table), `SV_SoundUsed` following whether the library looked the name up, Start's statuses in the header's order with every member at and past each end of its range, a record read in whole members, a flag bit the header does not define ignored, `NO_ROOM` when the sound would overflow the frame's multicast or a recording demo's copy of it, the record a KPNP client is sent, and the protocol 32 bytes the same as `gi.sound`'s |
| `unit/test_snddma.c` | the stock channels (`client/snd_dma.c`, with empty stand-ins for the rest of the sound system): 64 sounds of 64 entities started together each keep a channel; with every channel taken, one more sound cuts the one nearest its end; where a voice starts in its sound and what its start adds (a start past the end of a sound without a loop makes no voice and frees its pitch copy); the kept entity loop sounds: the eight nearest kept and the rest merged, the same channels the next frame, a nearer entity displacing the farthest (which fades out), a changed sound, an entity that does not move with `s_doppler` alone, and one sound no louder kept than merged (255 a side in all) |
| `unit/test_kpframes.c` | the sidecar parser (`qcommon/kpframes.c`): every keyword and its limits, the items and comments, the line and word limits, the byte order marks, `states auto`, `use` through a fake reader, the sound names the text gives, the message cuts, the declaration block, the range lines and the two queries; every refusal is checked by its whole message, the text is a heap copy of exactly its length, and damaged texts (every truncation, byte values, seeded edits) must give the same answer twice and a declaration within every limit |
| `unit/test_kplogonce.c` | the keys of the lines printed once (`qcommon/kplogonce.c`): the first and the second ask, a key with two indexes and two keys with one index, the three scopes apart, clearing one scope, growth past the first 64 slots with every earlier key kept, a full scope (kept keys answer 0, a new key 1 each time), a bad scope or a NULL key, and a clear of an empty scope |
| `unit/test_console.c` | the console's notify lines (`client/console.c`, included directly with empty engine stand-ins): `Con_ClearNotifyKeepChat` clears an ordinary line and keeps a chat line's time, `Con_ClearNotify` clears both, and chat printed after a clear shows as usual |
| `unit/test_svgamefile.c` | the file service of game libraries (`server/sv_gamefile.c`) over fakes of the file system's two reads: the status each of their answers gives, NULL arguments, a file of 0 bytes, `Free` of a buffer, of NULL, of one given back already and of a pointer never given, the release of the buffers a library still holds, and source names one byte too long for their buffer or longer than 63 bytes |
| `unit/test_svext.c` | the server's side of the extension interface (`server/sv_ext.c`) with a module written in the test, whose entry point the fake `Sys_GetGameExtensionEntry` offers: the names the registry takes and refuses (the grammar of KP-RFC 0002, the 63-byte limit, a name registered twice, no table, a full registry, a registration while a library is loaded, with or without the entry point), the call of `SetGameExtensions` (none for a library without it, one for each load), and `GetExtension`'s rules (an unknown name, a name with no end within 64 bytes, the same pointer for the same name, the longest name, a lookup from inside `SetGameExtensions`, no table after `ShutdownGame`) |
| `unit/test_sventity.c` | the server's table of `KP_DRAFT_ENTITY_1` (`server/sv_entity.c`, `game/kp_entity.h`) over a fake extension list, with stand-ins for its calls: one registration under the name, `size` the table's and every call present (`KP_ENTITY_HAS`); a `size` that ends inside call k or just before it having the calls before k and none from k on (for each call k; `size` 0 and -1: none); each member (twelve calls, `ShapeSetCapsule` the last) reaching its call with its arguments and returning its status; `SV_EntityUsed` answering whether the library looked the name up; after the library's frame, each entity from 1 below `num_edicts` (and `MAX_EDICTS`) not in use dropped from the direction, shape and layout stores, and nothing read before the name is looked up or without edicts |
| `unit/test_sventdir.c` | the direction calls of `KP_DRAFT_ENTITY_1` (`server/sv_entdir.c`, `game/kp_entity.h`), called directly (`unit.sventity` tests the table), with the server's own entity check (`SV_LibraryEntity`, `server/sv_ext.c`), over its own game of exactly `MAX_EDICTS` entities: every status of `SV_DirectionSet` and `SV_DirectionClear` in its order (no game, a game that is not running, a game without edicts, the world, -1, `num_edicts`, an entity not in use, `MAX_EDICTS` and past it with `num_edicts` above it, each also with a NaN to show the entity is checked first; a NaN or an infinity in either angle), a refused call changing nothing, the angles kept from -180 to 180 (725 is 5, -190 is 170, 180 is -180, 1e9), the snapshot's read at its edges, a new level clearing all, a drop of one entity's direction |
| `unit/test_entshape.c` | the shape calls of `KP_DRAFT_ENTITY_1` (`server/sv_entshape.c`, `game/kp_entity.h`), called directly (`unit.sventity` tests the table), and `KP_DRAFT_COLLISION_1`'s TraceEntity with shapes (`server/sv_collision.c`), with the server's own registry and entity check (`server/sv_ext.c`), over fakes of the game, the world and the collision code: every status of the shape calls (ShapeSetCapsule's among them) in the header's order; the rounding to 1/8 of all seven numbers of a capsule, its bounds check at 4096 and past it, ends that meet stored as the ball with zero ends, and ShapeSetBall storing the record ShapeSetCapsule stores for equal ends; the rounding to 1/8 and the thickness; the link of a linked entity; ShapeTouching's and ShapeSweep's outputs on each refusal and ShapeSweep's result; the result conversion; TraceEntity on an entity without a shape before and after the library looked `KP_DRAFT_ENTITY_1` up, on a shaped one, on a turned SOLID_BSP entity, and the entities it skips (no model, SOLID_NOT, not linked) |
| `unit/test_hudset.c` | a player's HUD element set (`qcommon/hudset.c`, `game/kp_hud.h`): each of `Set`'s rules at both ends of its range, one field wrong at a time; which slots of each kind take text and numbers of which source; `Shown` for values that are no kind and kinds outside the room; the room (two elements, three slots, ten text bytes: `NO_ROOM` one past each) and the kinds and sources outside it; a text of exactly `KP_HUD_TEXT_MAX` bytes, and a slot set from its own text; a change of kind empties the slots, a change within the kind keeps them and sends one record; the bytes a text drops; the server's copy counting what the client still holds until it is sent, and the order of its changes (removals, elements, slots; a removal before an element set again); a slot changed and changed back is still sent, an element set the same again is no change, and a change marked sent that was not given does nothing; the client's store, which removes at once; the box of each anchor; text read from buffers of exactly its length |
| `unit/test_svhud.c`, `unit/fakes_hudset.c`, `unit/fakes_hudset.h` | the server's side of the HUD elements (`server/sv_hud.c`) against a fake client slot and a fake set: the extension's name and table, the table's size and each call's presence (`KP_HUD_HAS`, false for a NULL table), every status of every call in the header's order whatever else is wrong, the element as a growing record (a size below the first and a negative one refused, a longer record read up to the server's size, a flag bit the header does not define dropped), the level's image table's size, text of 1,024 bytes with no zero and of 1,023 with one, a refused call that leaves the set alone, and a clock's frame kept as the level's tick. The level's stat bindings (`Bind`): every status in the header's order (the binding number, then the record's size and rules with the level's image table, then `NOT_SHOWN`, then the movement module's), the record as a growing one (a size that is not a whole member more included), a level declared with the table, without it or not yet (asking with the level's part layouts), one binding of a stat in a movement type (an empty slot's pair taken by none), a change sent once and no send for the same record, a change of each member alone sent, the store emptied by the next level, and the table's entries and its share of the budget |
| `unit/test_hudstat.c` | a stat binding's rules, value and wire text (`qcommon/hudstat.c`, `game/kp_hud.h`, Bind): the meter binding's level for each row of a table of the source's number and the level shown before (the hold, the limit's picture, a level that falls only below its edge less the hold); a number's rounding (halves both ways, the limits of -32768 and 32767, the base); each rule of `HudStat_BindingRule` at each side of its bound; the text round trip for extreme records; the reader's refusals (empty, a double, leading or trailing space, 11 digits, 2147483648 in a signed field, -1 in an unsigned one, a minus alone, any other byte, nine numbers, a trailing bad number) and its acceptance of trailing well-formed numbers; `HudStat_Speed` (a 3-4-5 velocity in eighths gives 5, the limits of 2^24) and `HudStat_RecordNumber` (each kind's count, a float that is not finite, an integer out of range) |
| `unit/test_clhudstat.c`, `unit/fakes_clhudstat.c` | the client's bindings (`client/cl_hudstat.c`, with `qcommon/hudstat.c`) against fake movement-module counts: a value set and read, a value the reader refuses empties its binding and prints one line a level; each frame's stats in every case that decides them (no prediction, another movement type, a record of another type, a word past the module's declared count, a float that is not finite, two bindings of one stat and type, the hold kept only under the same unchanged binding); `CL_HudStat` gives the server's value where no binding applies |
| `unit/test_movewatch.c` | the server's movement watch (`qcommon/movewatch.c`) and the log's rate limit (`KPLog_Limit`, `qcommon/kplog.h`) with the fake log: the limit logs the first, one per period after it with the count it kept out, across a clock that wraps; the join keys of the watch's events (`Movewatch_Keys`) with and without a KPNP connection, cut in a short buffer; `move.stuck`'s entity details (the world by name, an entity that is not the game's by its number only, none without a describe), the widest line within its budget and a longer one cut at a field with `cut=1`; `move.set`, `move.crash` and `move.sample` with their thresholds and limits; `move.trail`'s entries (oldest first, gaps, deltas, the heading, keys and buttons, the window), at a mark (`why=mark`; nothing before the level's first step) and, with entries too large for its line, the oldest left out (`cut=1`) |
| `unit/test_movewide.c`, `unit/fakes_movewide.c` | the server's side of wide movement (`server/sv_movewide.c`, with the engine's `qcommon/pmove.c`): the wide calls of `game/kp_move.h`, called directly through `server/sv_move.h`, against fake client slots and entities: every status of `WideDeclareLevel`, `WideSetPos` and `WidePmove` in its order, a slot's position kept for its connection and its level, the world's callbacks (the user pointer, the water's contents, the floor's surface flags, a trace all in solid, a record the Trace leaves alone), the command and the outputs, an entity number out of range (and one from the stuck watch's own test, which does not change the answer), a `WidePmove` from inside a callback, a callback that long-jumps, rounding to the nearest eighth per client, and a player past 16 bits |
| `unit/test_widetables.c`, `unit/fakes_widetables.c` | the server's side of wide tables (`server/sv_widetables.c`, with `qcommon/restable.c`; `game/kp_tables.h`) against fakes of the server: the extension offered under its name with its size and every call (`KP_TABLES_HAS`, false for a NULL table), every status of `SizesDeclare` in the header's order, the sum of the level's entries at and one past the bound, a server that cannot serve wide tables (UNAVAILABLE, and BAD_VALUE for an invalid declaration), `SizesGet` before the first level and after it, brush models past a classic table held from the start and the least a declaration takes (brush models + 3), the table a game that declared nothing fills, a map of exactly 254 brush models whose `*254` moves from 255 to 256 with a declaration, the reserved index 255 (taken by no name, its walk, given as any other on a level without wide tables), `EntrySet` and `EntryGet` in the classic and wide ranges, sets while a level loads (nothing sent), every case of the save trailer (written and read back, refused, a larger one growing the tables, a smaller one keeping the level's sizes and emptying the entries past the file's, a model at 255 refused), memory that cannot be had (a declaration is UNAVAILABLE, a level whose brush models pass a classic table cannot begin, a trailer is refused, nothing changed) and shutdown freeing everything; `SV_TablesFit`, the level's KPNP table budget (entries at the bound and one past, with given sizes and the level's own; the bytes of every value set, a status bar that runs on and a wide entry included, at the bound and one past), and the bound with the part layouts' entries counted (a declaration, a second one and a save's trailer refused where they fit without them; `unit/fakes_widetables.c`'s settable `SV_PartLayoutEntries`), and `KP_hud_binding`'s share of it (`SV_HudTableReserve`) in both sums at the bound and one past |
| `unit/test_cltables.c` | the client's resource tables (`client/cl_tables.c`, with `qcommon/restable.c`) against fakes of the client services it calls: the tables start at protocol 32's sizes with every block present, growth of the models (their skins separately, and ahead of the models), sounds and images with new entries zero, growth far past the first blocks to 60,000 entries with every entry of every table written and read back, a table at or below its size unchanged and a bad table or count refused, names across the classic edge (the configuration strings below it, the table's own above it, an index outside reads empty, a name too long cut), a table that would change size refused once the level is loaded, memory that cannot be had, and a level's clear giving back the classic sizes |
| `unit/test_cljuniors.c` | the level's junior lights (`client/cl_juniors.c`): a light stored at its slot and the count raised to it, a gap, a slot set twice or cleared, a slot outside the table refused, a short string; an entity's light list from its bits, ended at 0 and at the count given (the level's over KPNP, the table's over protocol 32); the clear each level |
| `unit/test_cllightcore.c` | a light placed in the world as the scene draws it (`client/cl_lightcore.c`, with `qcommon/kplight.c` and `qcommon/cmobox.c`): attach entity, scale (with the renderer's lift), direction and each of the ten parts; aim direction, angles, the view's frame, aim converge with its distance held to the light's two values (a NaN to the nearest); the flare; the colour times the style held to 16; dark lights, numbers that are not finite and attach world refused; a map's lights (`CL_MapLightsParse`): none, the keys read and the editor's ignored, counted then filled, targets (the first block of a targetname, more targets than one pass looks for among lights with none and refused blocks), refused blocks reported in the counting pass as in the filling one |
| `unit/test_rlightcore.c` | the renderer's checks of the scene's lights (`ref_gl/gl_rlightcore.c`): `RL_Check`'s set (its size, `light_size`, the counts, the records' and the keys' bytes past 2^31, NULL arrays, a key below 0); `RL_LightValid` (kind and flags, each number's range and NaN, a spot's axes, holder, the flare); `RL_LightAt` (records further apart than a light, a record that ends at `flare_origin`) |
| `unit/test_msgitems.c` | the write log and the item reader of GAMEDATA (`qcommon/msg.c`) with an item reader over an array: every write call logged as passed (a far position, one out of range or not a number), the log emptied, marked by a raw write, a full log or an overflow; every read in item mode narrowed as protocol 32's write narrows it, positions whole as one item or three, the nearest float of eighths no float holds, refusals (another kind, an integer or a coordinate outside 32 bits, a direction out of the table, a refused item, past the last item), a copy of the buffer, and a write read back as its bytes read |
| `unit/test_svkpnp.c`, `unit/fakes_svkpnp.c`, `unit/fakes_svkpnp.h` | in a build with libkpnp: what `server/sv_kpnp.c` sends a KPNP client and does with what it receives, against a fake library (libkpnp's headers, not its code). The game's units go out as GAMEDATA on a wide level and as protocol 32's bytes otherwise. While the client's level is due, its reliable units wait and follow the level in order, and its unreliable ones are dropped; a client whose waiting units no longer fit is dropped, and the buffer never overflows. A game with a local client has a server object, and with `sv_kpnp 0` the library sees only the local client: another machine's datagrams and connect requests are handled as protocol 32's. `SV_KpnpStart` makes the object by local client, `sv_kpnp` and `maxclients`, and a wide level can be served wherever there is one. A level's file list is made and declared only when other machines may join (`sv_kpnp 1`, more than one slot); a server only its own player can join (`sv_kpnp 0`, or one slot) makes none and clears any list kept before (`file_list`). A level the library refuses restarts each KPNP client that protocol 32 can take back and drops the others, and a level beyond protocol 32 then ends; a wide level after it makes the local client's object again. An INPUT gives lag compensation the time of the snapshot it acknowledges, or no time when the server cannot use that snapshot; lag compensation is not told while the game is paused or the client is not in it. A game's own sound message, reliable or not, each flag alone and all together, goes as one `kp.sound` event with the values protocol 32's client reads, and as GAMEDATA on a wide level with its position whole; one cut short, with a byte or a message after it, or with a channel past the entities, and one the library does not take (a reliable one then costs the client its place), is not sent and is counted (`game_sounds_unsent`); a reliable sound held while the level is due is sent after it, and an unreliable one dropped; any other unit (a print, message 22) is handed on unchanged. A server with a movement module closes, at its HELLO, a remote client lacking an extension the module needs (reason 3), with a text naming every one it lacks in the order of the gates (the movement modules', the declaring modules', the oriented trace's, the sphere trace's); a module that imports `kp_trace_sphere` closes a client lacking only the sphere trace's extension and admits one with it (`door_sphere`); a client lacking all four gates gets the whole close text with every name, pinned byte for byte within `KPNP_CLOSE_TEXT_MAX` (`door_all`); the local client and a server with no module admit it. The HUD (`server/sv_kpnphud.c`, with the real set of `qcommon/hudset.c`): which clients `SV_ClientHudSet` gives a set: an offer that names no kind of the header or does not read source NUMBER draws nothing, and so does a client whose level did not declare the HUD classes (a client takes what its level declared when the level is sent: at its HELLO, at a level change, or once a level that waited goes out), a new connection or level that empties the set and sends none of the old one's changes, the records in their order (a sent element given another kind: its removal, then the new element), waiting at a full buffer and stopped for the level on any other failure (`hud_unsent` and one line), and the rate budget, which sends within half the client's stated rate and carries at most 2,048 bytes into a frame however high the rate; never an overflow. The stat bindings' table: whether the running level was declared with `KP_hud_binding` (none without a server object, not yet until the level is declared, then as declared), and a changed binding set only once the running level is declared with it (not before, not in a level without it, not after the next level began; a refused entry changes nothing else) |
| `unit/test_netkpnp_clock.c` | in a build with libkpnp: the KPNP clock (`Netkpnp_ClockStart`, `Netkpnp_Now`, `Netkpnp_AdvanceTo` and `Netkpnp_SleepMs`, `qcommon/net_kpnp.c`): a step of `curtime` counts in full up to a second and as a second past it (one millisecond over, 31 s, `INT_MAX`), the step after a capped one in full from its own `curtime`, 310 steps of 100 ms as 31 s, and a wrap of `curtime` (20 ms in full, 5 s as a second); moving the clock on to a wake 31 s ahead moves it whole, and the sleep before a wake (31 s ahead, 5 ms, 1 us, past, never) is unchanged by the cap; under `fixedtime` the clock counts the frames' game time (`com_fixed_ms`): no frame, however much real time passes, moves it; a 10 ms frame moves two clocks alike by 10 ms; `fixedtime` turned on and off makes no jump at either change; a 5 s frame counts as a second; a clock with a peer on another machine counts real time under `fixedtime` too |
| `unit/test_netkpnp_ext.c` | in a build with libkpnp: the extensions a KPNP side offers (`Netkpnp_Extensions`, `qcommon/net_kpnp.c`) for each of the 16 combinations of the four offer flags (the movement modules', the declaring modules', the oriented trace's and the sphere trace's), in their order, and wide movement's always |
| `unit/test_msg_kpnp.c` | in a build with libkpnp: KPNP's classes, tables and rows (`qcommon/msg_kpnp.c`, with `qcommon/msg.c`) against libkpnp: the server's declarations and the client's bindings name the same fields, as libkpnp's registry has them, and libkpnp takes both; the tables hold every configuration string once; the entity and player rows, the player's and entity's text, its wide row and its movement values, the angles, the refusals, the part and light runs and GAMEDATA's units and items come back as written; with `qcommon/restable.c`, the level's wide tables: the library takes the tables at sizes past protocol 32's and the classes with `parts.wide`, `MSG_KpnpTableDescs` at protocol 32's sizes (or none given) is main's and at sizes past them changes only the four tables (a size below protocol 32's is protocol 32's, the entries' sum is the level's entry count at the largest level the default entries hold), `MSG_KpnpClasses` with `parts.wide` in the place of `parts`, and the `parts.wide` run (an index of 0, 127, 128, 300 and INT_MAX, the longest run, the refusals: a sixth varint byte, a value above INT_MAX, one not in its fewest bytes, a cut run, both runs in a row, a run longer than its room). The player's class follows the level's movement module: `MSG_KpnpClasses (0, 0)` is a level's without a module, `(16, 0)` one whose module declares nothing, and `(3, 16)` the base fields, three values and sixteen state words by name; the state words follow the values in the row. An entity's direction: the entity class with and without `MSGK_DECLARE_DIRECTION` (without, the class of a level with no entity extension; with, `KP_direction.y`, `.x` and `.set` last), the bindings of a client that has none reading a level that declares them as a level that does not, a row's direction through libkpnp and back within one 16-bit step, and the client's reader: bit 0 of `.set` alone, a NaN, an infinity or a value past -360 to 360 read as no direction, the edges; the entity's shape fields: the four declarations (neither group, the direction, the shape, both) and their order, the shape group's thirteen fields (the six ends last), the shape row's writer and reader (kinds 0 to 255, bounds, thickness, a ball's sides, a capsule's ends: either order, at the bound, 1/8 apart on one axis only, margins that differ or lie below 1/8, ends 1/16 apart, values that are not finite, a box's and a ball's ends ignored and read as zeros, the whole record written on every refusal), a box, a ball and a capsule over a connection, a class that declares the group's first seven fields only (a box and a ball arrive, a capsule is none), 1.23.0's bindings reading every declaration, and the kind declared as a real (taken with its fraction dropped, one past a byte not held). An entity's part layout: `KP_part_layout` last after every other group, alone and with each; `KP_part_layouts` appended only when layouts take entries (1, 256), number 12, length 1280, found by name as no configuration string table; a row's layout number over a connection; 1.23.0's bindings reading a level that declares the field read the same rows. `kp.sound` without `MSGK_DECLARE_SOUND` is the class without its `KP_sound` fields; with it the four fields follow `offset`, unsigned integers of form 0 bound to 32-bit members, and a sound row with them comes over a connection whole (a start of 4,000,000,000, a dry share of 300, every flag bit), or with zeros in their place on a level that does not declare them; an origin at `KP_SOUND_ORIGIN_MAX` of either sign on each axis comes over exact; the receiver's check of the `KP_sound` values (`MSG_KpnpSoundAdditions`) keeps each at the ends of its range, leaves out one just past them and clears the flag bits not defined. A part's model index the level's `kp.models` does not hold (`MSG_KpnpPartsHeld`, the staging of a part's, the entity's and the gun's index outside the table as none, a narrow level's part as it is, sizes below protocol 32's as protocol 32's). An entity's lights: `KP_lights` declared only when light numbers take entries, number 13, after `KP_part_layouts`, with the longest entry as its length; `KP_light` last in the entity class; a row's light number over a connection, and 1.23.0's bindings reading the same rows. With `MSGK_DECLARE_HUD` the level declares the two HUD classes after the four (none without it); their rows come back as written at every field's limit, and a row with an unsigned field past what the engine's signed field holds is refused; the largest record of each fits a message of 4,096 bytes; and `Netkpnp_Extensions` lists each offer its flags ask for, the client's HUD offer holding the room of `HUD_CLIENT_*`, which `Netkpnp_HudRoom` reads back (with `qcommon/net_kpnp.c`); an offer cut short, one with a number past 32 bits, or none gives a zero room |
| `unit/test_skins.c` | the skin table of an MD2 or MDX file (`client/cl_skins.c`), the part of the client's download check that looks at the file: both headers, a short file, another ident, the counts either side of `MAX_MD2SKINS`, the offset and a table that ends at or past the end of the file |
| `unit/test_qmath.c` | the shared maths (`game/q_shared.c` and its header, which the renderer compiles too; the macro and the dot product are in the header); it includes `q_shared.h` rather than `fakes.h`, so it does not call `Fake_Reset`. The dot product (its grouping, its rounding to float, no fused multiply-add, signed zeros, overflow, NaN, denormals), the box against a plane in each form (the macro, `BoxOnPlaneSide`, `BoxOnPlaneSide2`: axial and slanted planes, each sign pattern and general type at three distances, a face, edge, corner or point on the plane, a box one rounding step from it, map coordinates, odd normals, a plane at infinity, the cases that give neither side, every type and signbits byte) and `Q_ftol` (halves to even, the values next to them, a double argument, the rounding modes, the ends of the int range); then a fixed-seed sweep of each against the others and against exact arithmetic, with one digest on every compiler. The table of partitions at the top of the file names the case of each, and what is outside the contract |
| `unit/test_qvec.c` | the shared vector, angle and rotation maths: angle differences, `vectoangles`, `VectorScale`, `VectorDistance`, normalising, cross products, bounds, `AngleVectors`, rotations and planes |
| `unit/test_qtext.c` | the shared text functions: the two tokenizers (limits, comments, quotes), the case-folding comparisons, `Com_sprintf`, `va`, `kp_strlwr` and the path functions |
| `unit/test_qinfo.c` | the info strings: reading, removing, setting (every refusal and the 511 and 512 limits in a 512-byte buffer) |
| `unit/test_qrand.c`, `unit/test_qbytes.c` | the seeded random sequence, and the byte-swap set, `Q_fabs`, `Q_log2` and `Com_PageInMemory` |
| `unit/test_bsplump.c` | the header and lump table of a map file (`qcommon/bsplump.c`, shared by the collision loader and the renderer's map loader): headers built byte by byte, the length, ident and version as read, every lump inside, past the end, negative, empty, shared or in the header, the 32-bit sums that wrap, whole records and part of one, the record sizes of both layouts, the guard on a count, the little-endian field readers, a BSPX lump by name (`BSP_FindBspx`: none, the first of several and of two of one name, a prefix of a name and a name longer than one, a name of all 24 bytes, a damaged directory, an entry outside the file), and `BSP_FitsOriginal` (each lump at its limit and one record over, lumps inside the file and whole records, the models, faces, planes, leaf faces, lighting and area portals the network test takes); the test stops on any undefined behaviour the sanitizers find |
| `unit/test_bspx.c` | the BSPX lighting lumps (`ref_gl/gl_bspx.c`, linked on its own). The light grid: grid lumps built byte by byte, each in a buffer of exactly its bytes; every bound of the check (the header, the spacing, origin and size, the node and leaf counts against the bytes left, a leaf's box near `INT_MAX`, its points, a point's count byte, every child and the root), the tree rule (the root a child, a node with two parents, an unreachable node, a chain of 20,000 nodes with no depth cap), the block the grid is laid out in, and the lookup against values worked out by hand (at a point, between points, occluded corners, outside the grid, a leaf that does not hold a corner, the order of a node's eight children, styles merged and style 255 left out, a point that is not a number). The fine lightmaps' records: the lump's length against the faces (a product that wraps in 32 bits), a record read field by field, and each check of a record (a size below 1, a number that is not finite, a row with no direction, samples past the lighting for each count of styles, a point on and just off the lightmap's edges, a point that is not a number); the test stops on any undefined behaviour the sanitizers find |
| `unit/test_cmbsp.c` | the collision map's decode (`qcommon/cmbsp.c`, with `qcommon/bsplump.c`): map files built byte by byte, damaged ones included, decoded into arrays of exactly the most the decode may write: every fault in the order the lumps are read, each count and field at its limits, the byte order and sign of every field, the node tree, and what a refused decode leaves |
| `unit/test_cmobox.c` | the geometry of a box with axes of its own (`qcommon/cmobox.c` with `qcommon/cmhull.c`, linked on their own): `CMO_Body` and `CMO_Low` (identity, quarter turns, off-centre boxes), `CMO_Separate` on a cube, a wedge, the wedge with bevel sides, a spindle whose faces lie far out on a diagonal and a slanted prism (the planes it writes, their order, the brush behind each, never past the scratch or the planes), a brush with no volume and an open one (-1), each plane's distance rounded up so the brush lies behind it, and the sizes' formulas; `CMO_SeparateSegment` giving `CMO_Separate`'s planes for the first axis of the same body, in the same order, and `CMO_SegmentMaxPlanes`' formula |
| `unit/test_cmsphere.c` | the sphere's clip of one brush (`qcommon/cmsphere.c` with `qcommon/cmhull.c`, linked on their own): the hull (`CMH_*`) on a cube (its windings and corners), a brush with bevel sides, refused planes, a brush with no volume and an open one, too many corners (planes whose normals are short of unit length), `CMH_Plane` rounded up, and the scratch's size; `CMS_Inside` skipping the entered face's plane, at an edge, within and past `CMH_EPSILON`; `CMS_Clip` on a cube and a wedge: a face (as the moved planes answer), a face behind the start not counted, an axial edge and a corner met diagonally, a skew edge, a fast sweep many radii long into a face and an edge (the head's: the fraction and the normal), grazing within the stop and leaving within it (no hit), a start inside an edge's infinite cylinder whose nearest point is off the segment, a corner that is not the nearest, the overshoot beside a corner moving away (no hit), a start inside by distance, a start equal to the end, ties to the first, a degenerate edge skipped, radii below 1/32 and 4096, and a brush with no side that has a winding (false: the planes alone); `CMS_ClipSegment` and `CMS_ClipParallelogram` against a double oracle over seeded random sweeps about the origin and far from it (the entry fraction, the normal and the plane, a start or an end inside), and head on, glancing, along the axis, through an end, no hit, a start within the stop margin beside an end, beside the cylinder, above the face and beside a parallelogram edge (the normal and plane the nearest feature's), a start inside the radius over the face moving to it and away, a side of 0.0005 with a start between its two corners, equal ends, and strips just above and just below `CMH_EPSILON` wide, long and short, `u` and `v` along one line, and one side or both of no length |
| `unit/test_cmentshape.c` | an entity's own shape in collision (`qcommon/cmodel.c`, included as the unit under test: `CM_EntityShapeTrace`, `CM_EntityShapeBounds`; `qcommon/cmobox.c`: `CMO_EntityAxes`, `CMO_ShapeBounds`; `qcommon/cmsphere.c`: `CMS_ClipBall`), linked with the map's loader and `unit/fakes_fs.c` for a map of one node (a trace with no map hits nothing): the frame against the renderer's rotation written out as matrices; `CMS_ClipBall` alone; every mover (a point, an upright box, a turned box, a sphere) against turned boxes and balls, checked against a double oracle of the test's own (the gap between the shapes followed along the sweep, the contact found by bisection); a ball's closed form; normals at a face, an edge and a corner; contents with and without `CONTENTS_MONSTER`; touching, grazing and all-solid sweeps; a ball's two routes against each other; capsule movers against the map's brushes, the box hull, and box, ball and capsule targets, and capsule targets against every mover, each against the oracle (extended with a capsule), with the position tests, the short-segment and radius 0 routes, `CM_RoundedEnd`'s plane for a grown face and a corner, inputs that make duplicate and degenerate planes (each answered by `CMS_Clip`, never by the fallback), and `CM_ShapeScratch` near `INT32_MAX / 7`; at every capsule hit the mover ends the stop margin (1/32) in front of the reported plane; the state one trace leaves (a turned box, a sphere and capsules of radius 8 and 0 in turn answering bit for bit as alone); the bounds against the turned corners; the bound reject, 10,000 sweeps of `CM_EntityShapeTrace` and of its static sweep without the reject (`CM_EntityShapeSweep`) giving the same bits. Printed, not checked: how a box at angles 0 compares with `CM_TransformedBoxTrace`, and the time a trace takes against 64 shaped entities beside the box hulls of entities without shapes, and a capsule target's beside a ball's |
| `unit/test_qshwin.c`, `unit/test_qshunix.c` | the platform layer both binaries compile (`win32/q_shwin.c`, `unix/q_shunix.c`), on its own platform: the clock (never decreases, counts milliseconds, `curtime`, the first call keeps 16 bits), folders, whether a file is there (on Linux), whether an open file is a file, not a folder (on Linux) or a device (on Windows), the case of a path (on Linux: the names on disk, a missing part, the first `keep` characters, a backslash), the home folder (on Linux: from `HOME`, none without it); on Windows also the renderer's hunk (`ref_gl/q_shwin.c`: a first block of size 0, rounding to 32, zeroed writable memory, the whole reservation and one byte over, `Hunk_End`, the address space given back, begin and free and begin again, and the sizes `Hunk_Alloc` refuses: negative, or too near `INT_MAX` to round, on Linux too). These programs link no fakes: the test supplies `Sys_Error` and `Com_Printf` |

A test file starts with its partition table, a comment listing each function, each partition of its inputs, a representative
input and the case that covers it, so a reviewer can check the table against the cases. The renderer compiles the same
`game/q_shared.c`, so there is one copy to test.

To add a unit test:

1. Write `tests/unit/test_<unit>.c`: `#include "acutest.h"` and `"fakes.h"`, one `static void test_...(void)` per case with
   `TEST_CHECK` (the test goes on after a failure) or `TEST_ASSERT` (it stops), and a `TEST_LIST` at the end. Start every
   case with `Fake_Reset ()`, so it does not depend on the one before; each case also runs in its own process.
2. Add one line to `tests/unit/CMakeLists.txt`: `kp_unit_test(<unit> <the unit's .c files, relative to tests/unit>)`. A unit that defines what `fakes.c` would (a platform file defines `Sys_Milliseconds`) takes `NOFAKES` after its name: `fakes.c` is not linked, and the test supplies the engine services the unit calls.
3. When the unit calls an engine function `fakes.c` lacks, the link fails and names it: add the fake to `fakes.c` (keep
   it small, with the test's view in `fakes.h`), not a second copy of the engine's code. A unit that needs a lot of the engine
   is not ready for a unit test: split the part that does not need it into its own file first (as `msg.c` was from
   `common.c`).
4. Seed any randomness (`test_netchan.c` has a seeded generator): a run must give the same result every time.

The program is built as the engine is (its compiler flags, `-Werror` where CI sets it), so a warning in a test fails the
build.

## The movement module tests

A movement module (`qcommon/kpmovecode.h`) is one WebAssembly file that the engine runs in place of `Pmove`. The tests run
two modules (`tests/movecode/`, see its `README.md`), each committed as a C header so that every compiler runs the same
bytes: the reference module, the engine's own `qcommon/pmove.c` compiled to WebAssembly (`tests/movecode/move_wasm.h`),
and the example vehicle module (`tests/movecode/vehicle/`, MIT, `vehicle/vehicle_wasm.h`), which declares two movement
types of its own, 16 (a car) and 17 (a bike), three movement values and a state record. `modfile.py` gives the Python
tests their bytes (`module_bytes()`, `vehicle_bytes()`).

| Test | What |
|---|---|
| `unit.movecode` (`unit/test_movecode.c`) | the movement modules' check and bridge (`qcommon/movecode.c`, `movecode_check.c`) and their runtime seam (`movecode_wamr.c`) on small modules written byte by byte (its table of partitions names the case of each): the check's refusals, the open, a step's outputs and every refusal of one, the runtime's limits (recursion, call depth, a callback left by a long jump), the host calls' argument ranges, a wide step, the values. The declaration (`kp_decl_offset`): each refusal in the header's order (its size, no modes and too many, a mode below 16, above 255 or negative, a mode twice, the counts of values and state words out of range, a record past the memory or over the input and output records, the declaration past the memory, a negative offset), and a module without it as before (it runs every movement type and may write types 0 to 9 only). The state record: in and out, left as the step found it by a trap or a refused output, a float word that is not finite refused (NaN, either infinity) where an integer word of the same bits passes; a declared movement type written out passes, 12 and an undeclared 20 are refused; only the declared values reach the module. It also covers `kp_trace_oriented`: the check takes the third import and refuses its wrong type, a run writes only `out`, and each refusal comes in the header's order with its reason; and `kp_trace_sphere` (the sphere probe module of `unit/movedecl.h`): the check takes the fourth import, refuses its wrong type, and takes all four host calls together; a run writes only `out` and a token; each refusal in the header's order with its reason (the world's refusal "for sphere traces"), each limit inclusive (radius 0 and `KPM_MAX_EXTENT` taken, -0.0 taken and given to the world as +0, the next float past either refused, NaN refused), the mask passed as given, no world traps, and the budget of tokens shared by the three traces. The test module builds its record into its data at a chosen place with a copy of it, so the tests move the record, vary it, and prove that only `out` was written. A recording world answers the first call with a hit on the box entity and every later one with a miss |
| `unit.movelevel` (`unit/test_movelevel.c`) | which movement each side runs (`qcommon/movelevel.c`) with the real bridge and runtime: the server with no module, a refused one and a loaded one, the local client, a failed step held in place, a wide step, the values, the local client's records, and the client's choice of the level's movement. Which types the server's module runs: none without one, every type for a module that declares none, the declared ones for one that does. The dispatch: a movement type the module declares runs it, any other gives `PM_Step`'s result bit for bit. The owner rule on both sides: a record of another type is read as zeros of this one, and a failed step after a change of type leaves zeros of the new type. `gi.Pmove` in a player's command keeps the record, outside one keeps nothing, and nothing after the server stops. The server's stuck watch (`qcommon/movewatch.c`): a step that ends inside a solid, a step the module fails and a command that leaves the player where it was for 500 ms each give one `move.stuck` (why `solid`, `held`, `blocked`) and one `move.free` when it ends; a spectator is not watched; a new record or a level's start inherits no episode; one episode a second is logged and the next says how many were not |
| `unit.svmove` (`unit/test_svmove.c`) | the server's movement extension (`server/sv_move.c`, `game/kp_move.h`) with the real movelevel and bridge and the declaring test module: one name is registered, `KP_DRAFT_MOVE_1`; the table's size and every call's presence, a table cut short at each call, and a NULL table with none; each wide member reaching its function; every status of `ModuleRuns`, `ModuleDeclares`, the values calls and the state calls, in the header's order (a failure changes nothing); `ModuleRuns`' answers, 1 for a declared type and 0 for another; `ModuleDeclares`' counts as a module declares them (16, 0 and 0 for the reference module, which declares nothing); `ValuesSet` and `ValuesGet` of a slot's sixteen values, the other slots left; the state record's bad values (a count outside 0 to 64, a NULL pointer, a type outside 0 to 255, a float word the module declares that is not finite), `StateGet` after a step, and `StateSet` then a step with a declaring module; a NaN is refused in a float word and kept in an integer word |
| `unit.movecode_vehicle` (`unit/test_movecode_vehicle.c`) | the example vehicle module through the bridge and runtime: the declaration's layout; the header's bytes against its SHA-256, the module opens and declares types 16 and 17, three values and its state words; a seeded tape of both types (edge records, then generated ones) through a world that is a pure function of the bits of each call's arguments (every trace: the body's sweeps are oriented, the wheels' and the head's spheres), the record carried from step to step as the server carries it, into one SHA-256 that must be the blessed digest on every compiler, and the same twice on one instance; on a flat floor three cars of different power and weight reach speeds in the order of power to weight; the same commands with the record zeroed at each step end elsewhere; the bike leans into a turn and back upright on the straight; the bike climbs a ramp of the size of gen_ramp's in a world that answers its slope and its platform, passes the foot and the crest and ends on the platform with no sweep that starts in solid; in a world of upright blocks (`wheel_kerb`): over a kerb lower than a wheel's radius the front wheel's ground rises smoothly over several steps, its normal tilts at the lip and comes back, no sweep starts in a solid and the bike ends on the kerb, across a seam of two floor brushes the ride is the one on a single brush, steps of 4 and 12 are climbed at speed, and steps of 14 and 18 stop a crawl and crash a ride at speed; under an overhang whose underside is above the body's box and below the head (`head_crash`): at speed the head meets its face and the bike crashes there, stopped and held with the throttle on, crawling into it the head blocks without a crash, and brushing the overhang's side at a shallow angle at speed gives no crash; a world whose traces give the largest finite floats leaves every float word finite; a step's traces as the stuck watch reads them (`Movecode_Traces`) |
| `unit.movecode_tape` (`unit/test_movecode_tape.c`) | the determinism test: the reference module runs a tape of 33 edge records (every field at its limits, each movement type, the flags) and 20,000 records from a seeded integer generator, in a world that is a pure function of the bits of each call's arguments (no floating point arithmetic: every float it returns is built from bits and is finite; the number and order of calls are hashed too). The checked outputs of every step and its result go into one SHA-256, which must be the blessed digest on every compiler and platform. It also checks that a second run on the same instance (the memory is restored before each call) and a run on a second instance give the same digest, that a refused step leaves `pm` and `step` as they were, and that the world is pure. It also runs the oriented tape (`tape_oriented`): a probe module (`unit/movedecl.h`) calls `kp_trace_oriented` with queries from its state record (each limit, NaN, the axis tolerance's edge on both sides, then random ones), whose answers and refusal reasons go into a digest of its own, `BLESSED_ORIENTED`; and the sphere tape (`tape_sphere`): the sphere probe module calls `kp_trace_sphere` with queries from its state record (each limit, NaN, the radius's edges, then seeded random ones) into a digest of its own, `BLESSED_SPHERE` (refused steps change nothing; `tape_sphere_instance` gives the same on a second instance) |
| `unit.movecode_module` (`movecode/build.py --check`) | the committed modules are up to date, each of them: fails when its sources, the interface header, the stand-in headers or the build's switches changed since its header (`move_wasm.h`, `vehicle/vehicle_wasm.h`) was made (the header records their SHA-256), and where the clang and wasm-ld that made them are installed, rebuilds them and compares; skipped (77) where they are not |
| `host.movecode_local` (`host/movelocal.py`) | a local game over protocol 32 (`cl_kpnp 0`): the client scene `player_walk` is played with `sv_movement` empty (the scene's hash file holds, and no `move.module` event is logged), with the reference module (the server loads it: one `move.module` event with the module's SHA-256 in the structured log, `home/.kingpin/last-run.log`, and its console line; the local client's prediction misses in no tick the control's does not; the stub game's player's origins are the control's), with a variant of it whose `pm_accelerate` is 5 (loaded; the origins differ from the control's, so the server ran the module; no prediction miss the control does not have, so the client predicted with the same module) and with the module's first byte changed (the refusal is logged with its reason and printed, and the walk is the control's); and the module again with `cl_kpnp 1`: the local game over KPNP, nothing fetched, no client-side module, no extra miss (skipped without libkpnp). Linux only, as the client scenes (on Windows `kphost` plays the server scenarios only) |

To bless the tape's digest (after a change of the module, of `qcommon/pmove.c` or of the tape), build and run the test on
`win32-release`, `linux-gcc` and `linux-clang`: `tape_digest` fails and prints the digest; the three must print one
digest, which goes into `BLESSED_DIGEST` in `test_movecode_tape.c` (the oriented tape's, `tape_oriented`, into
`BLESSED_ORIENTED`, after a change to `qcommon/movecode.c`'s bridge, `qcommon/pmove.c` or that tape; the sphere tape's,
`tape_sphere`, into `BLESSED_SPHERE`, after a change to the bridge or that tape; say in the commit why), and `win64` is checked with them before a release
(`kp-checks -Release`). A digest that differs between compilers is a defect in the runtime or the bridge, not a reason to
bless two. The vehicle module's tape is blessed the same way (after a change of the vehicle module or of its tape):
`unit.movecode_vehicle`'s `tape_digest` prints its digest, which goes into `BLESSED_DIGEST` in
`test_movecode_vehicle.c`.

To rebuild the modules: `python tests/movecode/build.py`, which builds both from its table of targets (clang with the
wasm32 target and wasm-ld 23.1.7 made the headers that are committed). `unit.movecode_module` runs `build.py --check`,
which checks both and fails on either. Any edit of `qcommon/pmove.c` or `game/q_shared.c`,
even in a function the module does not use, changes the sources' SHA-256 that `move_wasm.h` records, so run `build.py`
and commit the new `move_wasm.h` with it; when only its `sources:` line changes, the module is the same.

### A movement module over KPNP

The server offers its module to KPNP clients that offer the movement modules' extension (`NETKPNP_EXT_MOVECODE` in
`qcommon/net_kpnp.h`); such a client stores it in its game folder under a path made from its SHA-256 and predicts with
it. The tests are registered only in a build with libkpnp.

| Test | What |
|---|---|
| `server.scenario.kpnp_movecode` | the server scenario of that name (see "The server scenarios"): what the server sends a scripted client that offers the extension, and how it refuses one that does not and a protocol 32 client; on Windows x86 too, as every scenario ("On Windows x86") |
| `server.scenario.kpnp_module_door` | the same with the example vehicle module, whose declaration and imports of the oriented and sphere traces make the server ask for the declaring modules', the oriented trace's and the sphere trace's extensions too (`NETKPNP_EXT_MOVE_MODES`, `KP_DRAFT_MOVE_MODES_1`; `NETKPNP_EXT_MOVE_ORIENTED`, `KP_DRAFT_MOVE_ORIENTED_1`; `NETKPNP_EXT_MOVE_SPHERE`, `KP_DRAFT_MOVE_SPHERE_1`): a scripted client that offers all of them fetches the module and enters; one that lacks any is closed at its HELLO, before any level or file, with the text that names every extension it lacks |
| `server.scenario.kpnp_move_module` | the server scenario of that name: a game asks which movement types the server's module runs and what it declares, inside SpawnEntities and after a player moved |
| `host.scene.kpnp_vehicle`, `kpnp_vehicle_withheld`, `kpnp_wide_vehicle`, `kpnp_vehicle_bike`, `kpnp_vehicle_bike_chase`, `kpnp_vehicle_oriented`, `kpnp_vehicle_sphere` | the client scenes of those names (see "The KPNP scenes"): the engine's own client drives the example module's car and bike over KPNP, on a classic and a wide level and up a ramp onto a platform, and predicts from the state words each snapshot carries and through its own world's oriented and sphere sweeps without a miss (over a kerb, off a ledge and through the rider's crash at a beam); with the words withheld it misses; the bike is also driven in the chase camera, drawn from the prediction |
| `host.kpnp_movecode` (`host/kpnpmove.py`) | the engine program as a dedicated server with the stub game library on the generated content, its module the reference module with `pm_accelerate` 5 (so that a client that predicts with `Pmove` misses), and as clients with the null renderer, on `127.0.0.1` (the server on a port the system picks, as in `host.kpnp_download`): a KPNP client offers the extension, fetches the module into `kpmove/<hex>.wasm` in the game folder it writes to, selects it (its `move.module` event) and flies back and forth (the stub game's players are spectators) with no prediction miss, then is moved 16 units at once by the stub game's `nudge` command and shows a miss (so its misses are counted); a second connection holds the file and fetches nothing; with `cl_movecode 0` the client offers nothing, stores nothing and is closed by the server at its HELLO (reason 3) with the sentence that says what to use; the module's bytes in the client's installed game folder are not held (it fetches them into the folder it writes to); a file of other bytes, and one a byte longer than a module may be, under the store path are neither fetched over nor run, and the client closes (reason 5) naming the module; a protocol 32 client is refused with the same sentence. None of the refused clients enters. Linux only, as `host.kpnp_download`'s generated run; skipped (77) where the engine has no KPNP |
| `host.kpnp_movecode_demo` (`host/kpnpmove.py --demo`) | the same server; a KPNP client with the module records its walk (`demos/kpnpmove.kpnp`), and another client, in folders that do not hold the module, plays the recording to its end: a demo's play never refuses for its movement, closes nothing and fetches nothing. **Skipped (77) with libkpnp 0.3.0 and earlier**: its demo player ends play of a recording whose server activated an extension the library does not implement (kp-network-protocol issue #1). The skip is taken only for that end (the demo player's "extension" cause and its line) after a recording that passed its checks; any other result fails. The skip goes when the engine's libkpnp carries the fix |

## The shader check

The renderer's GLSL sources are files in `ref_gl/shaders/`: `NAME.vert.glsl` and `NAME.frag.glsl` for a program's
stages, and the parts the renderer puts in front of them (`prelude_*.glsl` for the GLSL 3.30 programs, `fog_*.glsl` for
the GLSL 1.20 ones that use the fixed-function fog). A model program's stage is a list of part files instead
(`model_*.glsl`, one alternative of one feature each), which `ref_gl/gl_rmgpu.c` chooses by the variant's key and joins
in order; the check builds the same lists. The build makes them C strings in
`build/<preset>/ref_gl/gen/ref_shaders.h` (`cmake/shaders.cmake`), without their `//` comments, so the renderer reads
no file at run time.

`shaders/glslcheck.py` compiles and links every program with
[glslangValidator](https://github.com/KhronosGroup/glslang): each stage put together as `ref_gl/gl_program.c` does it,
for each variant in its table (the `#define` lines the program's builder passes) and, for a GLSL 3.30 program, in both
the compatibility and the core profile, each with and without the lines a driver with `fma` gets. A program the
renderer joins from several files per stage (`GLP_Build330Parts`) has them listed in its row in the same order: the
scene lights' programs take the part that places the face as the face's own draw does (`world_page_place.vert.glsl`,
`world_styles_place.vert.glsl`), `scene_lights.frag.glsl` (the lights' sum and shadow test) and a part for the
variant's colour and highlight, and the beams' program takes `scene_lights.frag.glsl` before `light_beam.frag.glsl`.
The model program has
too many combinations to build them all, so its table is a set in which every two options that can go together do at
least once. Any message from glslang fails the check. So does a fragment input that the vertex stage does not write with
the same type and interpolation, compared on the preprocessed stages (a self-test at the start of each run shows the
comparison catches a mismatched pair, and says whether glslang's own link step does). So does a name that a file tests
with `#ifdef` or `defined ()` when no variant of the programs that use the file defines it, or every variant does: a
program that gains a `#define` gets it in the table here too. A file in `ref_gl/shaders/` that no program in the table
uses also fails. The check needs no build:

```
python3 tests/shaders/glslcheck.py                                 # glslangValidator on the PATH
python3 tests/shaders/glslcheck.py --glslang PATH/glslangValidator
```

On Debian and Ubuntu, glslangValidator is in the package `glslang-tools`. The `Python (tests)` job of CI runs the check.

A program added or changed in `ref_gl/shaders/` keeps a layout that reads in one pass, and the review of its pull request
checks it: one feature per block, function or part file; no `#ifdef` nests woven through each other; a short `main ()`
that is a list of calls; a `#define` only for what changes a variant's inputs or outputs, not for logic a function could
hold; and names in the shaders' own scheme: `kp_` for the preludes' shared names, `u_` for uniforms (the GLSL 1.20
programs' samplers too), `s_tex0` .. `s_tex15` for the GLSL 3.30 programs' samplers, `v_` for values passed between the
stages, `a_` for attributes. New names spell colour `color`, as GLSL does (`world_color`, `u_color`); the older
`u_colour` and `lit_colour` keep theirs.

## Python checks

The test scripts are checked with [ruff](https://docs.astral.sh/ruff/) (lint and format) and
[mypy](https://mypy.readthedocs.io/) in strict mode, with the settings in `pyproject.toml`. With
[uv](https://docs.astral.sh/uv/) installed, from the repository's root:

```
uvx ruff@0.17.6 check tests
uvx ruff@0.17.6 format --check tests
uvx --with-requirements tests/requirements.txt mypy@2.4.1 --config-file tests/pyproject.toml
```

mypy needs the packages of `requirements.txt` (the loader tests import them).

`uvx ruff@0.17.6 format tests` rewrites the files in the formatter's layout. A change to the scripts passes all three.

## CI

Pull requests and pushes to `main` run one quick compiler per platform, `win32-release` and `linux-gcc`, and the
`Python (tests)` job (`.github/workflows/build.yml`). Each quick compiler runs in two jobs, named after what they run,
that build the same tree side by side and share its tests between them, and a third job under the compiler's own name,
`Windows (win32-release)` or `Linux (linux-gcc)`, passes when both passed: that one is the check a pull request must
pass. The slow compilers, `win64`, `linux-clang`, `linux-asan` and `linux-tsan` (a job each, with the same steps as
`win32-release` or `linux-gcc`), run only on a version tag (`v*`, a release) and on a run started by hand
(`workflow_dispatch`, to try a release candidate first). The `Runs` column of the table below says which. Before a
release, run the Build workflow by hand on the candidate. Each job is named after its compiler, `Windows (win64)` or
`Linux (linux-asan)` for example, with no matrix, so a job a pull request skips is listed under that name too. A pull
request also runs `clang-tidy (changed lines)`, a job of its own beside the builds: clang-tidy with the repository's
`.clang-tidy` on the changed `.c` files, failing on a finding on a line the pull request adds or changes; it configures
`win32-release` for the generated headers and builds nothing else.

The two Windows jobs (`win32-release`, `win64`) configure with
`-DKP_BUILD_TESTS=ON`, download the Mesa release above (checked against its SHA-256 and kept in the Actions cache) and
run `ctest` after the build; a failed test prints its output, with the runner's CPU line. They have no game data, so the
retail scenes, `host.engine_demos` and `host.engine_download_loss` show as skipped there. Every job builds the engine
and the tests with libkpnp (`KP_KPNP_DIR`), checked out at the tag `KPNP_REF` of `.github/workflows/build.yml`, so the
KPNP scenes and scenarios run there; its "Example downstream" build is without the library, so the
engine's build without it is compiled too. The four Linux jobs
(`linux-gcc`, `linux-clang`, `linux-asan`, `linux-tsan`) configure with `-DKP_BUILD_TESTS=ON` and run `ctest` after the
build (the retail demos show as skipped). Every job runs `ctest -j 4` (the runner's four cores) on the suites that can
find something there, chosen by label. Label `selftest` marks the test scripts' own tests (`loader.selftest`,
`loader.coverage`, `loader.pool`, `host.cldiff`, `server.diff`): Python only, no engine code. Label `prerelease` marks the slow tests of
rare regressions, which a quicker test covers on every pull request (`loader.qbsp_twins_all`: the twins of the large
maps, beside `loader.qbsp_twins` on the small ones): the pull requests and `main` leave them out, and a version tag (a
release) or a run started by hand (`workflow_dispatch`, to try a release candidate first) runs them in a step of their
own, "Pre-release tests", in the jobs that run the loader tests.

| Job | Runs | ctest | Pre-release tests | Why |
|---|---|---|---|---|
| `win32-release`: engine, loaders and downstream | always | `-LE "replay\|prerelease"` | `-L prerelease` | the loaders on x86, the server scenarios on x86 (`server.game_library`; every scenario in the pre-release tests), and the example downstream |
| `win32-release`: renderer scenes | always | `-L replay -LE prerelease` | | the renderer tests on the shipped build |
| `win64` | release | `-LE "selftest\|prerelease"` | `-L prerelease -LE selftest` | the same on x64; the `selftest` tests run in `win32-release` |
| `linux-gcc`: engine, loaders and downstream | always | `-LE "scenes\|scenarios\|prerelease"` | `-L prerelease` | the reference: the loaders, the unit tests, the host's tests and the `selftest` tests, and the example downstream |
| `linux-gcc`: client scenes and server scenarios | always | `-L "scenes\|scenarios" -LE prerelease` | | the reference for the client scenes and the server scenarios |
| `linux-clang` | release | `-LE 'loader\|worst\|selftest'` | | the engine as clang optimises it without a sanitizer's instrumentation (the scenes' `cc=clang` hash lines, which the sanitizer jobs, clang builds too, also check); the loader tests run in `linux-gcc` and `linux-asan` |
| `linux-asan` | release | `-LE 'selftest\|prerelease'` | `-L prerelease -LE selftest` | the engine's code under AddressSanitizer and LeakSanitizer, the loaders on their damaged files included |
| `linux-tsan` | release | `-LE 'loader\|worst\|selftest'` | | the engine's threads (the sound loader, `Sys_CasePath`'s cache) run in the host's tests and the scenes; the loader tests run on one thread (`kploader` with `r_async 0`; `kphost` calls the loaders directly) |

"always" is every pull request, push to `main`, version tag and run by hand; "release" is a version tag or a run by
hand. So on a pull request only `linux-gcc`'s `cc=gcc` lines of the client scenes are checked: a change that moves a
scene's hash is still blessed on `linux-gcc` and `linux-clang` (each adds its own `raw` line), and the clang lines are
checked on the next release run.

The same run by hand, in a build configured with `-DKP_BUILD_TESTS=ON`, for example
`ctest --test-dir build/linux-tsan -j 4 --output-on-failure -LE 'loader|worst|selftest'`. The tests can run side by
side: each writes files of its own (a folder of its own under `build/<preset>/tests/`, or for a loader group its own
results file in the shared cases folder) and the host plays in a new home folder; on Linux none opens a socket (the
host's packet queue; the dedicated server starts with `noudp 1`) but the KPNP tests (`host.kpnp_download`,
`host.kpnp_demo`, `host.kpnp_movecode`, `host.kpnp_movecode_demo`, `host.kpnp_peer`), whose engines talk over
127.0.0.1. On Windows only `host.engine_download_loss` and `host.engine_kpnp_download` open sockets, on 127.0.0.1. Each
of these servers (and the relay) is on a port the system picks, free when the test starts, so two runs on one machine,
from two build folders, do not meet.

The two sanitizer jobs first limit the kernel's mmap randomisation to 28 bits, which their runtimes need. When a test
fails in `Linux (linux-gcc): client scenes and server scenarios`, the job plays the client scenes again with
`--explain` (it checks out the whole history for that) and attaches the field diffs of the failed ones as the artifact
`client-scene-field-diffs`, and does the same for the server scenarios (`server-scenario-field-diffs`). The
`Python (tests)` job runs the three Python checks and the shader check on Linux.

Every Windows and Linux job but the two scenes jobs then configures a second build tree,
`build/<preset>-downstream`, with the example downstream built in
(`-DKP_DOWNSTREAM_DIRS=tests/downstream/example;tests/downstream/example-second`), builds it with warnings as errors and
runs `ctest -L downstream` there: the modules' calls on that compiler and platform (`downstream/README.md`). Both builds
compile through [ccache](https://ccache.dev/) (the Linux package; on Windows the release archive, checked by its
SHA-256): the second build takes from it every object the first compiled from the same preprocessed source and options,
and compiles the rest (the modules' files and the files that differ without libkpnp or with the modules' list of
calls). Its statistics follow each build in the log. The objects are kept in the Actions cache from one run to the next
(`ccache-<preset>-<run>`): a job starts from those of the latest run of its pull request, or else of `main`, so most of
its compiling is taken from there; on Windows the link, which generates the code (`/LTCG`), is not. The job that builds
both trees saves them, whether or not its tests passed.

Each job of a pull request or a push to `main` takes under 5 minutes. Its `Tests` step is capped (`timeout-minutes`)
at 4, and the job at 10, which leaves room for a run that finds no objects in the cache (a new compiler on the runner
image) on one of the slower runners; a version tag or a run by hand has 60 for both, for the pre-release tests and the
slow compilers. The tests are bound by the runner's four cores, not by waits: `ctest -j 8` takes as long as `-j 4`. A
change that makes the tests slower than the cap fails there; before then, move tests between the two jobs of a
compiler, or give a slow test of a rare regression the label `prerelease`.
