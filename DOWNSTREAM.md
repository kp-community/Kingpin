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
| `void Com_Printf (char *fmt, ...)` | `qcommon/qcommon.h` | Prints printf-formatted text to the console and the log. Engine part, main thread only. Text past 4095 characters is cut. Promised: the text is printed at most once; its log level, colour, and where it goes under a redirect or while a demo rewinds are not. It may be a macro: do not take its address, and do not define `KPLOG_AREA`. |
| `cvar_t *Cvar_Get (char *var_name, char *value, int flags)`, with `CVAR_ARCHIVE`, `CVAR_USERINFO`, `CVAR_SERVERINFO`, `CVAR_NOSET` | `qcommon/qcommon.h`, `game/q_shared.h` | The variable of that name, created with `value` when absent. When it exists its value is kept and `flags` are added to its flags, never removed. NULL when it is absent and `value` is NULL, or when an info-flagged name or value has a character the info string refuses. Main thread; the module's own names only (KP-RFC 0001 section 9). `CVAR_LATCH` is not promised. |
| `typedef void (*xcommand_t) (void)`; `void Cmd_AddCommand (char *cmd_name, xcommand_t function)`; `void Cmd_RemoveCommand (char *cmd_name)` | `qcommon/qcommon.h` | Registers or removes a console command. `cmd_name` must stay valid until the command is removed (it is not copied); `function` is not NULL. A name already in use is refused with a warning and nothing is registered. A module removes only commands it added. Main thread. |
| `int Cmd_Argc (void)`; `char *Cmd_Argv (int arg)`; `char *Cmd_Args (void)` | `qcommon/qcommon.h` | The running command's arguments: their count, the command's name included; one argument (an empty string when out of range, never NULL); all of them after the name. Read only, and valid until the command returns or runs command text. |
| `K_TAB` to `K_MWHEELRIGHT`, `K_PAUSE`: every `K_` name in the header | `client/keys.h`, through `client/client.h` | Key numbers, 0 to 255, with the values they have today. A printable key's number is its lower-case ASCII code. |
| `extern refexport_t re` | `client/client.h` | The loaded renderer's table (its slots are frozen, KP-RFC 0001 section 4.1). A module reads it and calls a slot only when the slot is within `re.size` and not NULL; every slot is NULL while no renderer is loaded. It never writes to it, and keeps no slot's value across a load of the renderer (`RendererLoaded`). Main thread. |

## Provisional extension points

A module's engine part includes `client/client.h`, which includes the header of every point the engine offers, and tests the points' `KP_HAVE_` macros there; it does not include a point's header directly (KP-RFC 0001 section 4.4).

A module's renderer part includes `ref_gl/gl_local.h`, which includes the header of every point the renderer offers, and tests the points' `KP_HAVE_` macros there in the same way.

Each point, once offered, is listed here with its public header, whose comment is its contract (KP-RFC 0001 sections
7.2 and 7.3), and its `KP_HAVE_` macro (section 4.4).

| Extension point | Header | Macro | What it is for |
|---|---|---|---|
| Frame events | `client/kpframe.h` | `KP_HAVE_FRAME_EVENTS` | A module is called while the client builds a scene, draws the view and finishes a frame: to add to, read, change and hide the scene's entries and lights, to draw in two dimensions, to do its own work once a frame. |
| Screen layers | `client/kpscreen.h` | `KP_HAVE_SCREEN_LAYERS` | A module's layer is pushed on the engine's menu stack, as upstream's menus are: it draws in two dimensions and takes the keys, characters and mouse while it is on top (with `KP_LAYER_GAME`, only the keys it accepts). A module can also add a line to the Options menu that pushes its layer, and a line to Customize Controls for one of its commands. |
| Asset sources | `qcommon/kpassets.h` | `KP_HAVE_ASSET_SOURCES` | A module puts sources of its own into the list the engine asks for the files it reads by name (`FS_LoadFile` and the other by-name lookups; not listings, the game library's search and reads, or links; streamed opens ask the list's folders and packs but not a module's own sources), and moves the list's entries, and has the list assembled again when something on its side changes: assets supplied from memory or made from other sources, and folders and pack files it names, read by upstream's own code. The module declares the origin of what it supplies (what a server could have sent, or local), and moving a source changes no origin. |
| Entity pose data | `client/kppose.h` | `KP_HAVE_ENTITY_POSE_DATA` | A module supplies the pose of a model for scene entries during the scene events, in place of the pose from their animation frames; the renderer checks it against the model and draws the entries with it in every pass. The renderer's `ModelPosePoints` gives the model as a frame shows it, and also where its pieces join: pairs of pieces and the centre of their seam at the frame asked, within the model and with the other models of the body the caller names in `with`; a model it cannot use gives no joins. |
| Post passes | `ref_gl/kppost.h` | `KP_HAVE_POST_PASSES` | A module's renderer part adds fragment programs the renderer draws over the picture: over the drawn view of a scene with a world (after its bloom and screen blend, before the 2D), or over the whole window once a frame (after everything the frame drew, before a screenshot reads it or it is shown). Each pass reads the picture so far and writes it again, with eight vec4 values and up to four images by name that it gives each frame, or sits the frame out. |

### Agreed, not yet offered

What upstream and downstreams have agreed for the initial points before their headers exist (KP-RFC 0001 section 7.3).
Upstream changes an entry only with an entry in the change section below. When a point is offered, its header carries
the agreement and the entry here is removed.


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
`Com_Printf`, `Cvar_Get` (with `CVAR_ARCHIVE`, `CVAR_USERINFO`, `CVAR_SERVERINFO`, `CVAR_NOSET`), `Cmd_AddCommand`,
`Cmd_RemoveCommand`, `xcommand_t`, `Cmd_Argc`, `Cmd_Argv`, `Cmd_Args`, the `K_` key numbers, `re`,`Cbuf_AddText`, `Cmd_FromServer`, `Cvar_FindVar` with `cvar_t` (`string`, `value`), `Key_KeynumToString`,
`Key_StringToKeynum`.

Provisional: frame events (`client/kpframe.h`, `KP_HAVE_FRAME_EVENTS`); the header adds one exception to the agreed text: SceneAssembling and SceneAssembled come
none while a game is paused, except the one rebuild a video change forces. It also offers
`KP_SceneEntityCount`, `KP_SceneEntity` and `KP_SceneEntityHide` (read, change and hide the scene's entries, with the
info record `kpsceneentity_t` and `KPSCENEENTITY_INIT`, and `KP_SCENE_*` and `KP_SCENE_PART_*` for what an entry is),
and `playernum` at the end of `kpframe_t` (in SceneAssembling, SceneAssembled and HudDrawing).

Provisional: screen layers (`client/kpscreen.h`, `KP_HAVE_SCREEN_LAYERS`); the header adds to the agreed text: LayerDrawing
is not called on the loading plaque's black frame, and does come while a cinematic plays (a game-mode layer's not while the
console covers it); layers under KP_LAYER_OVER layers are drawn while they are not on top; the
own-pointer mode also gives the pointer's positions and holds the pointer inside the window, and the pointer is shown and
released whenever the window is not active; a mouse button pressed over the window is released to the layer when
it goes up outside the window too; the stack holds 16 layers, the menus included, the registration table 16
registrations of modules, and a push is refused (a line printed, 0 returned, nothing changed) for a full stack, flags or a
pointer mode that are not defined, a layer pushed again as the other kind, and a handle not registered or removed
meanwhile; the console key takes every layer that takes input off the stack, and so do the chat commands (messagemode,
messagemode2, togglechat) when a layer or a menu is on the stack, and upstream's menus when one starts a game, loads or
saves one, joins or starts a server or opens the console (each layer gets LayerPopped); from the game the chat
commands take no layer off and cancel no key, and a key the layer holds gets its release; a disconnect takes
every layer off (not one pushed while already disconnected, until the next disconnect); KeyCancelled also comes when the
engine lets every key go (the window losing the input focus, the console), and the cancel for a key a KeyPressed call
pushes a layer that takes input over arrives inside that call, whether it returns 1 or 0 (a game-mode layer's push of a
game-mode layer cancels nothing); KeyPressed returns whether the layer
takes the key, and a key it declines (or a NULL KeyPressed) behaves as with no layer: its binding runs, the engine's
work for a key press happens, and a declined Escape opens the main menu over the layer; a layer pushed while a key is
held does not see that key's press but gets its auto-repeats (repeat above 0) and, if it got one, the release (not when a
game-mode layer below it holds the key: that layer gets them); a layer
that the engine removes after its module's Shutdown call has its held keys let go without KeyCancelled (no call is made
after Shutdown); with in_script set no key and no mouse motion reaches a layer, and its pointer mode is not applied (typed
characters still arrive; held keys are cancelled by the usual events); a layer pushed with KP_LAYER_GAME (game mode) is
asked for the keys it accepts while the game has them and the client is active (during a demo's playback too, except the
mouse wheel, which controls the demo first), stays below every layer that takes input and is always drawn, is asked
after the game-mode layers above it that declined the key (the one that takes a key holds it, with its auto-repeats and
release, until it leaves the stack or a layer that takes input is pushed), and leaves
the mouse, the characters and the pause to the game. The header also offers `KP_ScreenLayerFlags`, the flags a layer is
on the stack with (those of the push that put it there, or of its last push since; 0 while it is not on the stack). The
structure `kpscreen_t` ends with two read-only members, `console_scale` and `chat_top_y`, for a module that places its
own items by the console's text and the chat lines. A push can come from server text through the module's own command; a module pushes a layer meant for the
player alone from a command that tests `Cmd_FromServer`, not from the value of a console variable.
The point also offers `KP_MenuEntryAdd` and `KP_ControlAdd` (with `kpmenuentry_t`, `kpcontrol_t`, `KPMENUENTRY_INIT`,
`KPCONTROL_INIT`, `KP_MenuEntryRemove` and `KP_ControlRemove`), which add a line to upstream's Options menu that pushes the
module's layer over it, and a line to Customize Controls that binds keys to one of the module's own commands (up to 3
entries and 64 controls, and Customize Controls scrolls when its lines do not fit); the lines go with the module's
Shutdown call as its layers do.

The extended renderer table gains `Draw2DQuads` and `DrawCharStyle` (`ref_gl/ref_ex.h`, appended after `FreeImages`,
frozen from the release that carries them). `Draw2DQuads` clamps a picture to its own edges, or repeats it where s or t
lies outside 0..1 with `R2D_REPEAT` (its own wrap mode is put back afterwards); a name of NULL ignores the flag, and a
flag bit that is not defined draws nothing.

The renderer's host capabilities gain `REFEX_HOST_AREABYTES`, and `refdef_t` gains `areabytes`, the length of the view's
area bits, read only when the host declares the bit (`ref_gl/ref_ex.h`, `ref_gl/ref.h`). The engine declares it, so a
module that fills a `refdef_t` of its own with `areabits` set also sets `areabytes`, or zeroes the structure first (0 is
the 32 bytes of the original game).

Provisional: entity pose data (`client/kppose.h`, `KP_HAVE_ENTITY_POSE_DATA`, reached through `client/client.h`). The header is the
contract (KP-RFC 0001 section 7.3). It adds to the agreed text: `KP_ScenePoseAdd` and `KP_SceneEntityPose` are called inside
the frame events (SceneAssembling and SceneAssembled) and refuse at any other time; the lighting origin is a point of the world;
a posed entry gets neither its scale nor an animation request, and `kpframe.h` now says a module sets `anim` only to 0 or leaves
the value `KP_SceneEntityPose` set; and the limits (`KP_POSE_MAX_PIECES`, `KP_POSE_MAX_POSES`, `KP_POSE_MAX_SCENE_PIECES`,
`KP_POSE_MAX_COORD`, `KP_POSE_MAX_SCALE`, one reference for each entry), with a piece that mirrors (a determinant not
above 0) refused and, in this renderer, a budget of posed points in a frame (the header names it); the query names at most
`RPOSE_MAX_WITH` (7) other models of the body, whose frame counts may differ (the joins are found over the frames
every model of the body has, and there are none for a frame outside one of them), and gives at most `RPOSE_MAX_JOINS` joins.
The extended renderer table gains `SetEntityPoses`, `SetModelPoseBinding` and `ModelPosePoints` (`ref_gl/ref_ex.h`, appended after `DrawCharStyle`, frozen from the release that carries them), with the types
of `ref_gl/rpose.h`. `SetEntityPoses` is the client's call: a module does not call it, since its own set would replace the
scene's; its poses go through `KP_ScenePoseAdd`.

Entity pose data, where the agreed text differs: "the renderer asks for the pose" became "the pose rides with the scene the
engine hands over": the client sends the scene's poses through `SetEntityPoses` before each `RenderFrame` and the entry's `anim`
carries the reference (KP-RFC 0001 section 7.3 already has the scene component carry the request); the set and the posed
results end with that `RenderFrame`. An entry that hides every sub-object of its model is not posed. The entry's origin stays
the body's place for sorting and the reflection, and its `model_lighting` is the entry's as the client filled it; the entry's
own `frame` still chooses what the model keys by frame, and the pose's `frame`, `oldframe` and `backlerp` choose only the source
points. A binding lasts as long as its
model stays loaded, not until the asset sources change: every map registration frees the models, so it is freed at a change of
the asset sources with a map in play too; with no map in play it is freed with the model, and given again for the model
loaded anew, a binding made for the old handle is refused. A module gives its bindings in `MapRegistering`. A pose the
renderer refuses for an entry (a check of the header fails) draws the entry from its `frame`, `oldframe` and `backlerp`, without the animation request the pose reference replaced.
`KP_SceneEntityPose` refuses while the renderer has no `SetEntityPoses`, and the entry then keeps its animation request.
"Each rigid piece or bone" became pieces only: a model with a skeletal replacement is drawn unposed in this release, and
`ModelPosePoints` refuses it.

Entity pose data: the agreed entry gains where the pieces join, promised on 2026-12-19: the model as a frame shows it also says,
for the body of the models asked about, which pieces join and where (`rpose_points_t.joins`, with `rpose_query_t.with` naming the
other models of the body). The agreed entry itself is removed now that the point is offered, so this entry is the record of the
addition.

Provisional: asset sources (`qcommon/kpassets.h`, `KP_HAVE_ASSET_SOURCES`, reached through `client/client.h`). The header is the
contract (KP-RFC 0001 section 7.3): the calls, when the list is made, what a source says of an asset, the origin values,
and what upstream keeps for itself (links, writes, listings, streamed opens, the game library, downloads). It offers, beyond
the sources of a module's own, `KP_AssetSourceInsertFolder` and `KP_AssetSourceInsertPack`, which have upstream open a folder or a
pack file with its own checks, with an origin argument that marks everything in it as what a server sent.
`KP_AssetSourcesReassemble` has the list assembled again, with what that frees and loads again, when something on the module's side
changes; a module that does it on a server's word answers for the names, the origin and the rate (the header lists them).
The module is responsible for what it declares and for the order it makes. Upstream cannot check the origin a source
declares for an asset: one that declares local for bytes a server could have sent, or supplies a `config.cfg` or an
`autoexec.cfg` a server could have written, gives that server the player's authority, and the origin of what it makes is
no more trusted than the least trusted of what it was made from. Moving a source changes no asset's origin and no upstream check:
a module that moves a folder that holds a server's downloads above the installed packs lets a server's file of a type the game
downloads replace the installed file of its name, which upstream's own order does not do, and keeping KP-RFC 0001 section 14.1
for that name is then the module's. The same goes for an asset a source supplies under the name of a file the game
downloads: this server does not offer it and this client does not fetch it. The files of a folder or pack a module inserted
are offered and sent under upstream's download rules, as the files of its own folders and packs are, and keeping KP-RFC 0001
section 14.1 for them is the module's.

Asset sources, `kpassetsource_t` gains `prefix` after `Release`: a module source can name the beginning of the names it is
asked for (case aside), and a lookup skips it for any other name without calling it; `kpassetsourceinfo_t` gains `prefix`
after `name`. The size of `kpassetsource_t` is larger, so a module built with this header is refused by an engine whose
header does not have the member; a module built with the older header sets no prefix and is asked for every name.

Asset sources, `KP_AssetSourceInsertFolder` and `KP_AssetSourceInsertPack`: a path that is not absolute is taken from the base
folder (`"crash/x_extra.pak"`), so a module does not put the base folder in front of it; an absolute path is accepted as it is.
The bound on the path as opened applies to that result: 117 characters for a folder, 127 for a pack. Trailing slashes and
backslashes are dropped; an empty path, a path of separators only and a bare drive (`"C:"`) are refused, as is a folder path
that names a file.

Asset sources, `KP_AssetSourceInfo`: `name` of a folder a module inserted is its last path component (it was empty); upstream's
own folders still have an empty `name`.

Asset sources, `KP_AssetRank` and `KP_AssetSourceJoin` (additions; no struct changes): `KP_AssetRank (read, name)` gives the
rank of the source a read finds `name` in, or 0 where `KP_AssetHas` gives 0, for a source that compares where two names come from.
`KP_AssetSourceJoin (index, with)` puts a folder or pack a module inserted in the group of another folder or pack, so that they
share a rank, as a game folder and its packs do; it is refused, with one line, for an upstream entry or a module source at
`index`, a module source at `with`, an index outside the list or the same index twice.

Module calls, `kpmodule_t` gains `AssetSourcesChanged` after `MapRegistering` (source-stable, appended: the interface number
stays 1). It is called at every change of the asset sources, after the renderer parts' `AssetSourcesChanged`: at a change of
the game folder, before `GameFolderChanged`. A module built before it is not called for it and gets `GameFolderChanged` as
before.

Asset sources, `KP_AssetSourcesReassemble`: a module has the list assembled again between changes of the game folder, for a
change on its own side (a setting, a pack it downloaded, a server's word it chose to act on). Upstream's folders and packs
stay as they are; the modules' entries are made again by their `AssetSourcesAssembling`; sounds and images are freed, and a map
in play is reloaded (its sounds at once, the rest at the next frame: a visible reload, the client's half of a map load) after
its file is checked against the server's checksum; a mismatch ends the connection and, when this program runs the server, the
server stops too, as after any error. Refused during an assembly or a source's call, at quit, while modules are told of a
change, while a frame is drawn, during a map registration, while the client starts, and with nothing registered; taken in by
the start-up assembly before it. The origin rules and download refusals apply at every lookup, so a reassembly changes none of
them; acting on a server's word is the module's decision, and the header lists what it then answers for. The renderer part's
`AssetSourcesChanged` now also comes at a reassembly.

Shared headers: the engine and the renderer now compile one copy of each header the renderer had its own copy of. `client/ref.h`
is gone: include `ref_gl/ref.h`. The renderer's `ref_gl/q_shared.h` and `ref_gl/q_shared.c` are gone: include and compile
`game/q_shared.h` and `game/q_shared.c`. `ref_gl/qfiles.h` is gone: include `qcommon/qfiles.h`. `ref_gl/game.h` is gone: include
`game/game.h`. `ref_gl/anorms.h` is gone: include `client/anorms.h`. `ref_gl/winquake.h` is gone, and nothing replaces it.

Module calls, `AssetSourcesChanged` (both parts) now also comes when the player's `redownload` has moved a file of the
game folders aside, before it connects again. `GameFolderChanged` does not follow it then, and no source is asked to
register again. A file a download adds (over either protocol) brings no call.

Provisional: post passes (`ref_gl/kppost.h`, `KP_HAVE_POST_PASSES`, reached through `ref_gl/gl_local.h`). The header is
the contract (KP-RFC 0001 section 7.3). The point belongs to the renderer's post-frame work (bloom and the screen
blend). A module's renderer part adds GLSL 3.30 fragment programs (no `#version` line) in its `refmodule_t` calls. The
view stage runs after the renderer's bloom and screen blend and before the 2D, not for a scene drawn without a world (the
inventory's and the menus' model views); the screen stage runs after everything the frame drew and before the
picture is read for a screenshot, `r_shot`, the frame capture or a test picture, or shown. A pass gives eight vec4 values
and up to four images by name each frame (`kp_Image0` to `kp_Image3`, a name as `DrawPic` takes it; one not found reads
as black). A pass whose program does not build is removed at its first run with one line.

The extended renderer table gains `RegisterImageRGBA` (`ref_gl/ref_ex.h`, appended after `ModelPosePoints`, frozen from
the release that carries it), with its flags `RIMG_SKIN`, `RIMG_REPEAT`, `RIMG_EXACT` and `RIMG_NEAREST`: an image
made from pixels under a name, found by `RegisterSkin`, `DrawPic` (with "/" before the name) and a post pass as any
image, and made again in place under the same handle, with the new size and flags, when called again with the name.
The pixels are brightened as a file of the same kind is, unless `RIMG_EXACT` is set: then each texel is the pixel
given, at the image's own size, for colour tables, masks and noise a post pass reads. An `RIMG_EXACT` image is filtered
linearly, and an `RIMG_NEAREST` image is not filtered (a sample is the nearest texel), whatever `gl_texturemode` is.

Frame events, the scene's lights (additions to `client/kpframe.h`, covered by `KP_HAVE_FRAME_EVENTS`):
`KP_SceneAddLight`, `KP_SceneLightCount`, `KP_SceneLight` and `KP_SceneLightHide` add, read, change and hide the scene's
lights in SceneAssembling and SceneAssembled, as the entity calls do the scene's entries, with the info record
`kpscenelight_t`, `KPSCENELIGHT_INIT` and `KP_SCENE_LIGHT_MAP`, `_SERVER` and `_MODULE` for where a light came from. A
light is an `rlight_t` (`ref_gl/rlights.h`, which `client/client.h` includes) with its origin and axes in the world, and
its cookie from the current renderer. The lights follow the entries' rules with these differences: the client's lights
are those the server's entities carry, then the map's (its `kp_light` entities); the client sets no limit on them; after
SceneAssembled the hidden ones are taken out and the rest sorted nearest the view first; a light's information is always
recorded; and a light a module leaves with a value outside `rlights.h`'s rules is left out by the renderer, with one line
at the developer level for each reason, while the scene's other lights are drawn. The player's own entity is not in the
entries in first person, but the lights it carries are in the lights. A light's `light` and `index` came from a server,
and every value of a light the client added came from a server, a demo or the map. `KP_SceneLightsDrawn`, at any time,
gives whether the renderer answered `RLIGHTS_DRAWN` for the last scene the client sent. This release's renderer answers
it while the player's `r_lights` is on, and not with `r_lights 0` or, from the next scene on, after the driver could not
build the light programs.

The extended renderer table gains `SetLights` (`ref_gl/ref_ex.h`, appended after `RegisterImageRGBA`, frozen from the
release that carries it), with the types of `ref_gl/rlights.h` (`rlight_t`, `rlights_t` and the `RLIGHT_` values), whose
sizes `ref_ex.h` asserts and whose members are only ever appended. The client sends the scene's lights with it before
each `RenderFrame`, as it sends the poses; the set is gone after that `RenderFrame`. It answers `RLIGHTS_DRAWN` (2) when
the set is kept and the renderer draws the scene's lights, `RLIGHTS_KEPT` (1) when it is kept but the renderer draws
none, and `RLIGHTS_REFUSED` (0) when the set is refused (the reasons are in `ref_ex.h`; the values are in
`ref_gl/rlights.h`). `SetLights` is the client's call: a module does not call it, since its own set would replace the
scene's; its lights go through `KP_SceneAddLight`. This release's renderer answers `RLIGHTS_DRAWN` while the player's
`r_lights` is on, and `RLIGHTS_KEPT` when it is off or, from the next set on, after the driver could not build the
light programs. It lights the map, brush entities and opaque models, with shadows, cookies, beams and flares as the
player's `r_light_shadows`, `r_light_shadowsize`, `r_light_shadowcells`, `r_light_beams` and `r_light_flares` allow (a
scrap-packed 2D pic cannot be a cookie and falls back to a round spot; use `RegisterSkin` or `RegisterImageRGBA` for
cookies); it does not light water, the sky, sprites, particles, translucent or fading models, shells or a model's
reflection yet, or a view drawn without a map.
