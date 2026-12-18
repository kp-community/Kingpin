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
| `header_alone.c` | `qcommon/kpmodule.h` compiled as the only header of a source file |

## The example build

Configure a second build tree with both example folders, in this order, and the tests:

    cmake --preset win32-release -B build/downstream -DKP_BUILD_TESTS=ON "-DKP_DOWNSTREAM_DIRS=tests/downstream/example;tests/downstream/example-second"

In that build `ctest -L downstream` checks the calls of both modules; in a build without modules the same tests check
that no call is made and the example's command is unknown. A build with other modules registers only the checks.

| Test | Where | What |
|---|---|---|
| `downstream.check.*` | every build | each refusal of `cmake/downstream.cmake` by its message, and the example folders read |
| `downstream.dedicated` | Linux | a dedicated server: start-up in list order, the module's command from `default.cfg`, a game-folder change, the command again, shutdown in reverse order; the example's name and version suffix on the start-up line |
| `downstream.engine` | Windows | `kingpin.exe` with the host's null renderer: the call after the renderer's first load and after `vid_restart` (the second module leaves that call out), the command, a game-folder change, shutdown; read from `qconsole.log`, which opens after start-up |
| `downstream.renderer` | Windows, `KP_MESA_DIR` | `ref_gl.dll` played through the replay scene `state_vid_restart`: the renderer parts' start-up, shutdown in reverse order, start-up again |

The renderer parts are not run on Linux: `kpreplay` is Windows only.

Only the `downstream` tests are meant for a build with modules. The others expect upstream's program: the client
scenes and the null renderer, for example, read the release drawn on the console without a version suffix.
