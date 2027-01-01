# Downstream modules

The tests of the build entry for downstream projects (`cmake/downstream.cmake`, `qcommon/kpmodule.h`): another project's
modules built into the engine and the renderer through the build input `KP_DOWNSTREAM_DIRS`, and called through the
list the build generates.

| Path | What |
|---|---|
| `example/`, `example-second/` | the example downstream: two modules under the reserved prefix EXAMPLE, the first with the build's identity block. Each call prints a `downstream: <module> <call>` line |
| `modules.py` | runs a program of the build and checks the order of those lines (below) |
| `check.cmake` | reads downstream folders as the build does, under `cmake -P`, for the tests of its checks |
| `bad/` | folders the build must refuse, one reason each |
| `include-outside/` | a folder the build accepts: its include folder lies outside it |
| `header_alone*.c` | each public header `DOWNSTREAM.md` lists, compiled as the only header of a source file |
| `header_together.c` | those headers included together, each twice, as a module includes them |

## The example build

Configure a second build tree with both example folders, in this order, and the tests:

    cmake --preset win32-release -B build/downstream -DKP_BUILD_TESTS=ON "-DKP_DOWNSTREAM_DIRS=tests/downstream/example;tests/downstream/example-second"

In that build `ctest -L downstream` checks the calls of both modules; in a build without modules the same tests check
that no call is made and the example's command is unknown. A build with other modules registers only the checks.

| Test | Where | What |
|---|---|---|
| `downstream.check.*` | every build | each refusal of `cmake/downstream.cmake` by its message, and the example folders read |
| `downstream.dedicated` | Linux | a dedicated server: `Startup` in list order, the module's command from `default.cfg`, `AssetSourcesChanged` and `GameFolderChanged` (in that order), the command again, `Shutdown` in reverse order; the example's name and version suffix on the start-up line; the player's `config.cfg` wins over the module's defaults file; the asset sources' `AssetSourcesAssembling` calls (below) |
| `downstream.engine` | Windows | the engine with the host's null renderer: `RendererLoaded` after the renderer's first load and after `vid_restart` (the second module leaves that call out), the command, the defaults file's value with no `config.cfg`, `MapRegistering` when a demo of one map (written by `modules.py`, on the replay tests' content) registers that map, `AssetSourcesChanged`, `GameFolderChanged`, `Shutdown`; the calls read from `qconsole.log`, which opens after start-up, upstream's developer lines from `last-run.log`; the asset sources' scripts, images and calls (below) |
| `downstream.engine_gl` | Windows, `KP_MESA_DIR` | the same run with the real renderer on Mesa: the renderer parts' calls among the engine parts', and the two orders of KP-RFC 0001 section 8.2: the engine parts' `MapRegistering` before the renderer parts', the renderer parts' `AssetSourcesChanged` (from the images freed at the game-folder change) before the engine parts' `AssetSourcesChanged`, and that before `GameFolderChanged` |
| `downstream.renderer` | Windows, `KP_MESA_DIR` | the renderer played through the replay scene `state_vid_restart`: the renderer parts' `Startup`, `MapRegistering` (the scene registers a map), `Shutdown` in reverse order, and both again; the first module's post passes (below) after each start, and the frame after the restart against `example.refhash` |

Both engine parts also register asset sources in `Startup` (`qcommon/kpassets.h`). The first module's `AssetSourcesAssembling` inserts two
memory sources at the front of the list. One supplies `example_hello.cfg` (a script that echoes a `downstream:` line and runs the module's
command `example_origin`, which says whether the player's text or the server's runs it). The other has the prefix `pics/`, so it is asked
only for images, and supplies `pics/example_logo.tga` (an image's encoded bytes), a local asset, and `pics/example_made.tga`, which it makes
from `pics/example_second.tga` through its read, declaring the lesser origin of the read's and its own. The second module inserts its source
at the end of the list, supplying as the server's assets `example_second.cfg` (a script of a type the game does not download, found only by
`exec`) and `pics/example_second.tga` (an image). The tests run `exec example_hello.cfg` (the command as the player's text), `exec
example_second.cfg` (the command as the server's text) and the module's command `example_assets`, which reports each image's length, whether
a server could have sent it and its first pixel (`FS_LoadExecFile`): the made image is the second's, with the server's origin. They run from
`default.cfg` and again after a change of game folder, and check the order of the `AssetSourcesAssembling` calls: the first module's, then
the second's, twice at start-up (after the modules' `Startup` calls, and after the configuration files) and once at the change of game
folder, before `AssetSourcesChanged` and `GameFolderChanged`. The second module's `size` ends at `MapRegistering`, as a
module built before `AssetSourcesChanged` was added: the tests check that it gets `GameFolderChanged` with no call of the new
member before it. A build without modules cannot exec the scripts.

The first module's `AssetSourcesAssembling` also links every other call of the point, as `SceneAssembled` does for the frame events: it reads each
entry with `KP_AssetSourceCount` and `KP_AssetSourceInfo`, makes a `KP_AssetSourceMove` that changes nothing, and asks `KP_AssetSourceInsertFolder`
and `KP_AssetSourceInsertPack` for a folder and a pack that are not there (both refused, with a line each). The module's command
`example_detach` calls `KP_AssetSourcesRemove`; the tests do not run it, because they look at the registration upstream removes after `Shutdown`.

`example_reassemble` calls `KP_AssetSourcesReassemble` and prints what it returned; `example_refuse WHERE...` (`mapregistering`, `hud`,
`gamefolder`, `sourceschanged`) makes the module call it once from each place named, where upstream refuses it (the module prints
`downstream: example refused WHERE 0`, upstream one line naming the state); `setgame_gamefolder` and `setgame_sourceschanged` make it change the game folder from `GameFolderChanged` and `AssetSourcesChanged`, which upstream refuses too ("Not a usable game directory: the asset sources are being assembled, asked or changed"; the module prints `0` when the folder is as it was). The dedicated test runs `example_reassemble` from
`default.cfg` (before start-up's second assembly: it returns 1, with no call of any module) and after the game-folder change (each
module's `AssetSourcesAssembling`, then `AssetSourcesChanged`, and no `GameFolderChanged`), and the refusals from the two
notifications; the engine test runs it at the end of the demo (the renderer parts hear before the engine parts) and the refusal
from `MapRegistering`. Both check the `fs.sources` events of the structured log (why, result, problem of a refusal and the counts, not
the times: one for each assembly, a reassembly taken in by start-up's second as `later`, and none in a build without modules). `HudDrawing` needs a drawn scene, which the demo has none of: the client scene `reassemble_hud` covers it.

Both engine parts register a frame event in `Startup` (the first module a FrameDrawn, the second a HudDrawing) and
neither removes it at `Shutdown`. `downstream.dedicated` and `downstream.engine` run with `log_level debug` and check that
upstream's lines `frame events: 1 registrations of module N removed` and `asset sources: 1 registrations of module N removed` in
`last-run.log` follow each module's `Shutdown` line (the second module's first), and that a build without modules prints none. A line is
printed only for a module that left a registration.

The first module's frame event also has a SceneAssembled call that reads each of the scene's entries with
`KP_SceneEntityCount` and `KP_SceneEntity` (with its info) and calls `KP_SceneEntityHide` with no entry, which does
nothing: a link check, so that the build shows the three compile and link for a module; no test reads the result.

With entity pose data the first module also calls the point. In `MapRegistering` it registers the replay tests'
`models/gen/box.md2`, tests the renderer's slots as `DOWNSTREAM.md` says (within `re.size`, not NULL), asks
`re.ModelPosePoints` for the model and gives `re.SetModelPoseBinding` a binding of each point to its own piece, which
must be kept, and one made for another handle, which must be refused (`downstream: example pose binding 1` and
`stale 0`; the pose lines are not calls of the order check). `downstream.engine` and `downstream.engine_gl` require
those two lines, and a build without modules prints none. `downstream.engine_gl` needs the real renderer's slots, which
the null renderer's own stand in for in `downstream.engine` (a fixed model of two pieces, four points and one join).
In `SceneAssembled` the module adds an entry of its own, poses it with a pose of one piece (`KP_ScenePoseAdd`,
`KP_SceneEntityPose`) and sends a pose with no pieces, which must be refused (`example pose scene posed 1 refused 1`,
once). The demo builds no scene, so like the scene entry calls above this is a link check: no test reads the line.
The same call adds a white point light at the view, dims the first light a server entity carries and hides a light
that is not there (`KP_SceneAddLight`, `KP_SceneLight`, `KP_SceneLightHide`), and says once that it added its light
(`downstream: example light added`): a link check too. The client scene `frame_events_lights` runs these calls.

The second module also registers a screen layer, a line of the Options menu that pushes it and a line of Customize Controls
for a key held down (`+example_zoom` and `-example_zoom`, commands of its own) in `Startup`, and leaves all three at
`Shutdown`. `downstream.dedicated` and `downstream.engine` read the same `last-run.log` and check that upstream's line
`screen layers: 1 layers, 1 menu entries, 1 controls of module 1 removed` comes after the second module's `Shutdown` line and
before the first module's; a build without modules prints none. For a play-test the layer is pushed on demand: the console
command `example_layer own` (or `system`, `game`, each of the first two also with `over` after it, as in `own_over`) shows a
panel of what it receives, and `example_layer 0` or Escape pops it; the Options menu's line "example layer" pushes it over
the menu, and Customize Controls binds keys to "example zoom", whose commands print a line when they run. `example_layer` is
the module's own command and refuses when the server's text runs it (`Cmd_FromServer ()`); nothing runs until it is used.

The first module's renderer part adds post passes (`ref_gl/kppost.h`) in `Startup`: `example_tint`, a view pass that swaps
red and blue; `example_frame`, a screen pass that darkens the pixels within 4 of the window's edge by half (its first value)
and multiplies the others by `pics/gen_panel.tga`, an image of the replay tests' content it names, and adds its second
image, which it does not name and which must read black; `example_removed`, which it removes again at once and which
must never be asked to draw; `example_broken`, a screen pass whose text does not compile; `example_copy`, a screen pass
that copies the picture as it is, so that the screen stage draws two passes; and three passes the renderer refuses (a
NULL pass, an unknown stage, no `PassDrawing`). The first two get their own flag as `user`. After each start of the
renderer it prints `downstream: example r_pass refused 3`, and `r_pass view` and `r_pass screen` the first time each
pass is asked to draw. `downstream.renderer` requires those lines after each start, upstream's three refusal lines and
its line `post pass example_broken: its program did not build; removed` (and no other pass removed for its program)
once for each start, and the restart scene's second frame (after the video restart) to match `example.refhash`: the
view's colours swapped, the 2D caption not, and the screen pass over all of it. `downstream.renderer` then plays the
replay scene `twod_stretchraw_palette`. Its first frame draws a cinematic frame, which the renderer loads into texture
0. The test requires that frame to match `example_cinematic.refhash`: a slot without an image must read black there
too, not the cinematic's frame.

To bless the pictures, look at the shots of a passing run (`kpshot_2.tga` in the test's output folder,
`<build>/tests/downstream/out/renderer`, and `kpshot_1.tga` in `renderer_cinematic` beside it, or a `kpd` folder under
the temporary folder when a path is too long for the renderer's screenshot; the test names each file), then run the
test's command (`ctest -R downstream.renderer -N -V` prints it) with `--bless` added: it writes `example.refhash` and
`example_cinematic.refhash` when the calls and the pass lines hold. This bless plays each scene once and writes what
it shot; it does not play it a second time to compare, as the replay suite's bless does.

Each time a renderer is loaded, the first module's engine part makes a 2 by 1 picture from pixels with
`re.RegisterImageRGBA` ("example_rgba.tga") where the renderer offers the slot (within `re.size`, not NULL), and prints
`downstream: example image made`, `image refused` when the slot returns NULL, or `image not offered`.
`downstream.engine_gl` requires `made` after each `RendererLoaded`, and `downstream.engine` `not offered`: the null
renderer does not offer the slot.

The renderer parts and the client's calls are not run on Linux: `kpreplay` is Windows only, and the Linux test is a
dedicated server. Without `KP_MESA_DIR` the renderer parts' `AssetSourcesChanged` and the order between the two
programs' calls are not recorded.

Only the `downstream` tests are meant for a build with modules. The others expect upstream's program: the client
scenes and the null renderer, for example, read the release drawn on the console without a version suffix.
