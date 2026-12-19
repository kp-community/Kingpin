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

## The example build

Configure a second build tree with both example folders, in this order, and the tests:

    cmake --preset win32-release -B build/downstream -DKP_BUILD_TESTS=ON "-DKP_DOWNSTREAM_DIRS=tests/downstream/example;tests/downstream/example-second"

In that build `ctest -L downstream` checks the calls of both modules; in a build without modules the same tests check
that no call is made and the example's command is unknown. A build with other modules registers only the checks.

| Test | Where | What |
|---|---|---|
| `downstream.check.*` | every build | each refusal of `cmake/downstream.cmake` by its message, and the example folders read |
| `downstream.dedicated` | Linux | a dedicated server: `Startup` in list order, the module's command from `default.cfg`, `GameFolderChanged`, the command again, `Shutdown` in reverse order; the example's name and version suffix on the start-up line; the player's `config.cfg` wins over the module's defaults file |
| `downstream.engine` | Windows | the engine with the host's null renderer: `RendererLoaded` after the renderer's first load and after `vid_restart` (the second module leaves that call out), the command, the defaults file's value with no `config.cfg`, `GameFolderChanged`, `Shutdown`; read from `qconsole.log`, which opens after start-up |
| `downstream.renderer` | Windows, `KP_MESA_DIR` | the renderer played through the replay scene `state_vid_restart`: the renderer parts' `Startup`, `MapRegistering` (the scene registers a map), `Shutdown` in reverse order, and both again |

The renderer parts are not run on Linux: `kpreplay` is Windows only. Not recorded yet: the engine part's
`MapRegistering` and the renderer part's `AssetSourcesChanged`, and so the order between the two programs' calls
(KP-RFC 0001 section 8.2), which need the engine with the real renderer loading a map and changing the game folder.

Only the `downstream` tests are meant for a build with modules. The others expect upstream's program: the client
scenes and the null renderer, for example, read the release drawn on the console without a version suffix.
