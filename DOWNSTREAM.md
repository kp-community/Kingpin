# Building on the engine: the downstream guide

A downstream is a project that builds its own engine and renderer from this repository's source plus files of its own.
The rules are [KP-RFC 0001](rfc/kp-rfc-0001-downstream-interface.txt): what is frozen (section 4.1), the promise
levels (section 4), editing upstream files (section 6), extension points and how to ask for one (section 7), the build
entry (section 8), naming (section 9) and the registry (section 16). This guide holds the lists those rules refer to.
Both are drafts under review.

## Source-stable functions, types and macros

Interface number: `KP_DOWNSTREAM_API_VERSION` in `qcommon/kpmodule.h`, 1 (KP-RFC 0001 section 4.2), from the release
that carries the build entry.

| Function, type or macro | Declared in | What it is for |
|---|---|---|
| `cvar_t`, members `string` and `value` | `game/q_shared.h` | A console variable: `string` is its value as text, `value` the same as a number. The structure is also part of the frozen game interface (KP-RFC 0001 section 4.1); these two members are the ones a downstream reads. |
| `cvar_t *Cvar_FindVar (char *var_name)` | `qcommon/qcommon.h` | The console variable of that name, NULL when there is none. Reads upstream's and the game's variables; a downstream gives them starting values only through its defaults file (KP-RFC 0001 section 9). |
| `void Cbuf_AddText (char *text)` | `qcommon/qcommon.h` | Adds text to the end of the command buffer. Text added while a line of server text runs is server text too. |
| `qboolean Cmd_FromServer (void)` | `qcommon/qcommon.h` | True while a line of server text runs, including what it runs or queues (an alias, an exec, added text). A command only the player may use asks it each time it is called (KP-RFC 0001 section 10). |
| `char *Key_KeynumToString (int keynum)` | `client/client.h` | A key's name; a one-character name is in a static buffer, valid until the next call. |
| `int Key_StringToKeynum (char *str)` | `client/client.h` | A key name's number, -1 when there is none. |
| `kpmodule_t`, `refmodule_t`, all members | `qcommon/kpmodule.h` | A module's calls for its engine part and its renderer part (KP-RFC 0001 section 8.2). The first member is the size the module was built with; a call added later is a new member at the end. |
| `KPMODULE_INIT`, `REFMODULE_INIT` | `qcommon/kpmodule.h` | Sets that size: `const kpmodule_t EXAMPLE_EngineModule = { KPMODULE_INIT, .Startup = EXAMPLE_Startup };` |

## Provisional extension points

None offered yet. Each point, once offered, is listed here with its public header, whose comment is its contract
(KP-RFC 0001 sections 7.2 and 7.3), and its `KP_HAVE_` macro (section 4.4).

### Agreed, not yet offered

What upstream and downstreams have agreed for the initial points before their headers exist (KP-RFC 0001 section 7.3).
Upstream changes an entry only with an entry in the change section below. When a point is offered, its header carries
the agreement and the entry here is removed. The fourth initial point, asset sources, is specified in KP-RFC 0001
section 11.

**Frame events** (`KP_HAVE_FRAME_EVENTS`). A module registers to be called at four moments of the client's frame.

- `SceneAssembling`: after the scene of the frame is cleared and before the client adds its entities, particles and
  lights, so that the module adds its own.
- `SceneAssembled`: once the client's entities are in the scene and before the scene is sorted and rendered, so that
  the module inspects, changes or adds entries.
- `HudDrawing`: after the view is drawn and before the console and the menus, so that the module draws in two
  dimensions through the renderer tables. A registrant gives, as an argument of its registration, whether it is
  called before the client's own status display, which then draws over it, or after it.
- `FrameDrawn`: once in every client frame, after the frame is drawn and before the sound is mixed, also when no game
  is shown.

`SceneAssembling` and `SceneAssembled` come once for each scene the client builds: none while a game is paused, two in
a stereo frame. `HudDrawing` comes each time the view is drawn, a paused game included. A frame event is a
notification: the registrant cannot stop the frame or other registrants, and none ends by the error routine's jump.
The entities of the scene came from a server. All calls are on the main thread.

**Screen layers** (`KP_HAVE_SCREEN_LAYERS`). A module registers a layer on the engine's menu stack, the same stack
upstream's own menus use.

- While a layer is on top of the stack it receives key, character, mouse movement, mouse button and mouse wheel input
  in place of the game, except what the engine keeps for itself, which the header lists. It draws after the game's
  view each frame through the renderer tables' 2D drawing.
- The layer is pushed and popped as a menu is; the engine decides where input goes, and a layer claims input only by
  being on the stack.
- A layer that received the press of a key or mouse button receives its release, or a cancel when the window loses
  the input focus or the layer leaves the top of the stack, so that no press is left held.
- When it is pushed a layer says whether it uses the system's pointer, shown, with mouse positions on the screen, or
  draws its own, with the system's pointer hidden; the engine applies that while the layer is on top and restores the
  game's mouse mode when it leaves.
- All calls are on the main thread.

**Entity pose data** (`KP_HAVE_ENTITY_POSE_DATA`). A module supplies the pose of a model for an entity in place of the pose the renderer would
compute from the entity's animation frames.

- The renderer stays in charge of drawing: it asks for the pose, checks what it is given against the model, and draws
  as it draws any entity.
- A pose says where each rigid piece or bone of a body has moved: a transform from the model's space in a source
  frame, the frame the body was frozen in or one that still advances, to the entity's space. One pose may serve the
  several entities that make up one body, so that a vertex of one model can follow a piece of another.
- A module may give, for a model, a binding of each vertex to at most four pieces with weights, given once and kept
  until the asset sources change or the next map registration; without one, each vertex goes with its own piece.
- The pose may give a lighting origin, which the renderer then uses wherever it lights the entity.
- The renderer derives normals and culling bounds from the pose, leaving out the parts the entity hides, and uses the
  pose in every pass that draws the entity.
- A module that needs the model as a frame shows it (its points, the piece each belongs to, and a handle that changes
  when the model does) asks for it, whether or not the entity is drawn.
- Bounds and other geometry of a model at a frame are a separate renderer capability (KP-RFC 0001 section 5.3).

## Build entry

From the release that carries it (KP-RFC 0001 section 8). Configure with the outside folders named:

```
cmake --preset win32-release -DKP_DOWNSTREAM_DIRS=../example
```

Each folder holds `kp-downstream.cmake`, which calls `kp_downstream_module` once and may call
`kp_downstream_identity`:

| Argument | Of | What it gives |
|---|---|---|
| first argument | `kp_downstream_module` | The module's name: the prefix, or `prefix_name`, in lower case; unique in the build. |
| `ENGINE`, `RENDERER` | `kp_downstream_module` | The module's own files for each program, inside the folder. Only a program with files may have `..._CALLS`. |
| `ENGINE_CALLS`, `RENDERER_CALLS` | `kp_downstream_module` | The `kpmodule_t` / `refmodule_t` constant of each part. |
| `INCLUDE_DIRS`, `DEFINITIONS`, `LIBRARIES` | `kp_downstream_module` | What the module's files need, for both programs; `ENGINE_...` and `RENDERER_...` for one. They reach only the module's files. Include folders may lie outside the folder. |
| `DEFAULTS` | `kp_downstream_module` | A defaults file, by file name (`.cfg`, not `default.cfg`, `config.cfg` or `autoexec.cfg`), run after `default.cfg` and before `config.cfg`. |
| `NAME` | `kp_downstream_identity` | Required: the product name (up to 63 characters). |
| `ICON` | `kp_downstream_identity` | An `.ico` file inside the folder, for the programs (Windows). |
| `WINDOW_TITLE` | `kp_downstream_identity` | The window title (up to 63 characters; the name by default). |
| `VERSION_SUFFIX` | `kp_downstream_identity` | Up to 24 characters after the release, at start-up, on the console, in the menus and in the programs' version information. |
| `FILE_TAG` | `kp_downstream_identity` | Up to 8 lower-case letters and digits in place of `kpc` in the programs' file names (`kingpin_<tag>`, `ref_<tag>`, and `SDL3_<tag>` on Windows). |

Paths in a build file are relative to its folder; a relative entry of `KP_DOWNSTREAM_DIRS` is relative to the upstream
source folder. `NAME`, `WINDOW_TITLE` and `VERSION_SUFFIX` are printable ASCII without `"`, `\`, `@`; a `DEFAULTS` name
is letters, digits, `_`, `.` and `-`, not starting with `.` or `-`.

A worked example, built and tested in CI, is `tests/downstream/example`. A folder that breaks a rule is refused at
configure time with the folder and the reason.

## Prefix registry ("Downstream Prefixes")

| Prefix | Holder | Source | Added |
|---|---|---|---|
| KP | Community Kingpin | this repository | 2026-12-18 |
| EXAMPLE | Community Kingpin (the example downstream and examples in documents) | this repository | 2026-12-18 |

## Tolerated edits

| Prefix | File and function | What the edit does | Why it is needed | Retired by |
|---|---|---|---|---|

None.

## Changes

### Next release

Interface number 1. The build entry (`KP_DOWNSTREAM_DIRS`, `kp-downstream.cmake`, `kp_downstream_module`,
`kp_downstream_identity`). Source-stable: `kpmodule_t`, `refmodule_t`, `KPMODULE_INIT`, `REFMODULE_INIT`,
`Cbuf_AddText`, `Cmd_FromServer`, `Cvar_FindVar` with `cvar_t` (`string`, `value`), `Key_KeynumToString`,
`Key_StringToKeynum`.
