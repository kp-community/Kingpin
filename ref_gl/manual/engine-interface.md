# The engine interface of ref_gl.dll

This page is for engine programmers. It explains how an engine loads `ref_gl.dll` and talks to it. The DLL has two entry
points. `GetRefAPI` is the interface of the retail game: the retail `kingpin.exe` 1.21 uses it, and it never changes.
`GetRefAPIEx` is the extended interface: an engine that knows it gets extra features (scaled 2D, an animation layer,
coloured console text, structured logging). Everything here comes from `ref_gl/ref_ex.h`, `ref_gl/ref.h`,
`ref_gl/ref_gl.def`, `ref_gl/gl_rmain.c` and `qcommon/kplog.h`. Include `ref.h` (it includes
`ref_ex.h`) to get every type named below.

The DLL is 32-bit x86. All functions use the default C calling convention (`__cdecl`). All sizes below are for x86.

## Contents

- [The two entry points](#the-two-entry-points)
- [Size rules](#size-rules)
- [Data passed by pointer](#data-passed-by-pointer)
- [Import slots](#import-slots)
- [Export slots](#export-slots)
- [What an extended engine enables](#what-an-extended-engine-enables)
- [Detecting the renderer](#detecting-the-renderer)
- [Version](#version)
- [Example: loading the DLL](#example-loading-the-dll)

## The two entry points

`ref_gl.def` exports three names: the two entry points `GetRefAPI` and `GetRefAPIEx`, and `GetRefVersion` (see
[Version](#version)), which needs no import table.

### GetRefAPI (retail)

```c
typedef refexport_retail_t (*GetRefAPI_t) (refimport_retail_t);

refexport_retail_t GetRefAPI (refimport_retail_t imports);
```

- The engine passes `refimport_retail_t` **by value**: 17 function pointers, 17 dwords on the stack.
- The renderer returns `refexport_retail_t` **by value**: `api_version` followed by 32 function pointers, 33 dwords.
  On x86 the caller passes a hidden pointer to a 33-dword return buffer.
- `api_version` is always `REF_API_VERSION_RETAIL` (3). The retail `kingpin.exe` 1.21 accepts only this value.
- The layout is fixed. `ref_ex.h` checks at compile time that the tables are 33 and 17 pointers wide.

A renderer loaded through `GetRefAPI` assumes a retail host. It uses no extension: it treats `refdef_t` as ending at
`REFDEF_SIZE_RETAIL`, it ignores `entity_t.anim`, and it supplies its own replacements for the extended imports (see
[Fallbacks for missing imports](#fallbacks-for-missing-imports)). The extended exports exist inside the DLL but are not
returned.

### GetRefAPIEx (extended)

```c
typedef int (*GetRefAPIEx_t) (const refimport_t *ri, refexport_t *re);

int GetRefAPIEx (const refimport_t *imports, refexport_t *exports);
```

- Both tables are passed **by pointer**. Each one starts with its own size in bytes.
- The return value is `REFEX_ABI` (currently 1) when the renderer filled `re`. It is 0 when the renderer declines; the
  engine then falls back to `GetRefAPI`.
- `REFEX_ABI` changes only on an incompatible change of the extended interface. The intent is that it never changes.

The renderer declines (returns 0 and writes nothing) when any of these is true:

| Condition | Meaning |
|---|---|
| `imports` or `exports` is NULL | no tables |
| `imports->abi != REFEX_ABI` | a different, incompatible extended interface |
| `imports->size < REFIMPORT_SIZE_RETAIL` | the import table does not even hold the retail slots |
| `exports->size < REFEXPORT_SIZE_RETAIL` | the export table does not even hold the retail slots |

The table headers:

```c
typedef struct refexport_s
{
    int       size;   // set by the engine before the call; the renderer writes no byte past it
    int       abi;    // REFEX_ABI, set by the renderer
    unsigned  caps;   // renderer behaviours that are not a slot (none yet: 0)
    /* the 32 retail export slots, then the extensions */
} refexport_t;

typedef struct refimport_s
{
    int       size;         // sizeof (refimport_t) as the engine compiled it
    int       abi;          // REFEX_ABI
    unsigned  caps;         // REFEX_HOST_* flags
    int       refdef_size;  // sizeof the engine's refdef_t (>= REFDEF_SIZE_RETAIL)
    /* the 17 retail import slots, then the extensions */
} refimport_t;
```

The retail slots appear in both families in the same order and with the same types. `ref_ex.h` defines them once, in
the macros `REF_EXPORTS_RETAIL` and `REF_IMPORTS_RETAIL`.

## Size rules

### Constants

| Name | Value | Meaning |
|---|---|---|
| `REF_API_VERSION_RETAIL` | 3 | `api_version` of the retail table |
| `REFEX_ABI` | 1 | the extended interface's ABI number |
| `REFDEF_SIZE_RETAIL` | `0x80` | size of the retail `refdef_t` (it ends after `lightpaints`, at `0x7C`) |
| `REFEXPORT_SIZE_RETAIL` | `REFEX_END (refexport_t, AddFogBrush)` = 140 bytes | an extended export table with only the retail slots |
| `REFIMPORT_SIZE_RETAIL` | `REFEX_END (refimport_t, Com_ServerState)` = 84 bytes | an extended import table with only the retail slots |
| `sizeof (refexport_t)` | 160 bytes | the export table of this version |
| `sizeof (refimport_t)` | 104 bytes | the import table of this version |
| `REFEX_HOST_ENTITY_ANIM` | `0x00000001` | `refimport_t.caps`: `entity_t.anim` is valid (see below) |

### How sizes are exchanged

1. The engine sets `ri.size = sizeof (refimport_t)` and `re.size = sizeof (refexport_t)`, both as the engine compiled
   them, and calls `GetRefAPIEx (&ri, &re)`.
2. The renderer copies `min (ri.size, its own sizeof (refimport_t))` bytes of the import table. It clears every import
   slot past that size, so a slot the engine does not know reads as NULL.
3. The renderer writes `min (re.size, its own sizeof (refexport_t))` bytes of the export table, and stores that number
   in `re.size`. It never writes a byte at or past the engine's `re.size`.
4. The engine then clears every export slot past the new `re.size`:

   ```c
   RefEx_Clip (&re, re.size);
   ```

   After that, the engine only has to test a slot for NULL.

`RefEx_Clip (table, n)` clears the bytes of `*table` from `n` to the end of the structure and sets `table->size` to
`min (n, sizeof (*table))`. Both sides use it right after the handshake.

`REFEX_END (type, field)` is the end offset of a field. A peer table of size `n` has the field when
`n >= REFEX_END (type, field)`. After `RefEx_Clip` this test is not needed: a missing slot is NULL.

### Rules for both tables

- Read a slot only when it lies inside the peer's size and is not NULL. NULL means the feature is absent.
- Slots are only ever appended. They are never removed, reordered or retyped. A withdrawn feature leaves a NULL slot.
- The renderer copies the import table during the call, so the engine's `refimport_t` need not outlive it. What the
  slots point to must stay valid while the DLL is loaded; this includes the `log_max` array.

### When engine and renderer disagree

| Case | What happens |
|---|---|
| Same version | Every slot is exchanged. |
| Older engine (smaller tables) | The renderer reads only the engine's import bytes; the imports the engine lacks become NULL and get [fallbacks](#fallbacks-for-missing-imports). It writes only the export bytes the engine has room for, and `re.size` stays the engine's size. The engine never sees exports it does not know. |
| Newer engine (bigger tables) | The renderer reads only the import bytes it knows and ignores the rest. It writes its own export table and sets `re.size` to its own `sizeof (refexport_t)`. The engine's `RefEx_Clip (&re, re.size)` then clears the slots the renderer does not have. |
| Tables smaller than the retail slots | The renderer declines (returns 0). |
| `abi` differs | The renderer declines (returns 0). |
| No `GetRefAPIEx` in the DLL | A retail-only renderer: use `GetRefAPI`, with no extensions. |

## Data passed by pointer

Data passed by pointer keeps the retail layout and meaning: `entity_t`, the first `REFDEF_SIZE_RETAIL` bytes of
`refdef_t`, `dlight_t`, `particle_t` and `lightpaint_t`. The renderer reads engine-side extensions of that data only when
the engine declares them in `refimport_t`.

### refdef_t

- The retail `refdef_t` is `REFDEF_SIZE_RETAIL` (`0x80`) bytes. It ends with `num_lightpaints` and `lightpaints`.
- This version adds one field at `0x80`: `float gun_fov_y`, the vertical field of view of the view weapon.
- The engine states the size of its `refdef_t` in `refimport_t.refdef_size`. In `RenderFrame` the renderer copies that
  many bytes and sets every field past it to zero. A value below `REFDEF_SIZE_RETAIL` is treated as
  `REFDEF_SIZE_RETAIL`. If the engine's `refdef_t` is bigger than the renderer's, the renderer reads only the fields it
  knows.
- A host loaded through `GetRefAPI` always has `refdef_size = REFDEF_SIZE_RETAIL`, so `gun_fov_y` reads as 0.
- `gun_fov_y`: when it is greater than 0 and differs from `fov_y`, the view weapon is drawn with that vertical field of
  view. When it is 0 (or equal to `fov_y`), the weapon uses `fov_y`.

### entity_t

- The stride of `entity_t` is `0xEC` (236) bytes, as in the retail game. Do not change it.
- `entity_t.anim` (an `unsigned short` at offset `0x56`) sits in what is padding in the retail layout. It is a 1-based
  handle into this frame's `SetEntityAnims` requests: `anim = 1 + index`, 0 means no request.
- The renderer reads `anim` only when `refimport_t.caps` has `REFEX_HOST_ENTITY_ANIM`, and only when the value is not
  larger than the number of requests passed to `SetEntityAnims` for this frame. Otherwise it ignores the field.
- A retail host never sets the flag, so whatever bytes the retail engine leaves there are never used.

### Other structures

`dlight_t`, `particle_t`, `lightpaint_t` and `lightstyle_t` are as in `ref.h` and are not extended.

## Import slots

The engine fills these. Slots 0 to 16 are the retail imports, in retail order. In `refimport_retail_t` they are the
whole table; in `refimport_t` they follow the four header fields (`size`, `abi`, `caps`, `refdef_size`).

| Slot | Name | Signature | Kind | What it does |
|---|---|---|---|---|
| 0 | `Sys_Error` | `void (int err_level, char *str, ...)` | retail | Fatal or drop error. |
| 1 | `Cmd_AddCommand` | `void (char *name, void (*cmd) (void))` | retail | Registers a console command. |
| 2 | `Cmd_RemoveCommand` | `void (char *name)` | retail | Removes a console command. |
| 3 | `Cmd_Argc` | `int (void)` | retail | Argument count of the running command. |
| 4 | `Cmd_Argv` | `char *(int i)` | retail | Argument `i` of the running command. |
| 5 | `Cmd_ExecuteText` | `void (int exec_when, char *text)` | retail | Runs command text. |
| 6 | `Con_Printf` | `void (int print_level, char *str, ...)` | retail | Prints to the console. |
| 7 | `FS_LoadFile` | `int (char *name, void **buf)` | retail | Loads a file and returns its length, or -1 when it is absent. With `buf` NULL it only tests whether the file exists. |
| 8 | `FS_FreeFile` | `void (void *buf)` | retail | Frees a buffer from `FS_LoadFile`. |
| 9 | `FS_Gamedir` | `char *(void)` | retail | The current game directory. |
| 10 | `Cvar_Get` | `cvar_t *(char *name, char *value, int flags)` | retail | Finds or creates a cvar. |
| 11 | `Cvar_Set` | `cvar_t *(char *name, char *value)` | retail | Sets a cvar. |
| 12 | `Cvar_SetValue` | `void (char *name, float value)` | retail | Sets a cvar to a number. |
| 13 | `Vid_GetModeInfo` | `qboolean (int *width, int *height, int mode)` | retail | Size of a video mode. |
| 14 | `Vid_MenuInit` | `void (void)` | retail | Builds the video menu. |
| 15 | `Vid_NewWindow` | `void (int width, int height)` | retail | Tells the engine the window size. |
| 16 | `Com_ServerState` | `int (void)` | retail | The server state. |
| 17 | `FS_FileGamedir` | `int (char *name)` | extended | The rank of the game directory `FS_LoadFile` would read `name` from (higher = higher priority), or -1 when the file is absent. The renderer uses it to decide whether a replacement file (for example a hires texture or a model replacement) comes from the same or a higher-priority directory than the file it replaces. |
| 18 | `Log_Event` | `void (int area, int level, const char *event, const char *fmt, ...)` | extended | A structured log event: `event` is a name such as `gltf.tangent`, `fmt` gives logfmt `key=value` fields. |
| 19 | `Log_Printf` | `void (int area, int level, const char *fmt, ...)` | extended | Log text in `Con_Printf` style. |
| 20 | `log_max` | `const unsigned char *` (array of `LA_NUM`) | extended | Not a function. `log_max[area]` is the most verbose level any log sink wants for that area. The renderer tests `level <= log_max[area]` before it formats anything. |
| 21 | `Con_PrintfArea` | `void (int area, int print_level, char *str, ...)` | extended | `Con_Printf` in a log area. |

Areas and levels are the enums `logarea_t` (`LA_CORE` ... `LA_PERF`, `LA_NUM`) and `loglevel_t` (`LL_OFF`, `LL_ERROR`,
`LL_WARN`, `LL_INFO`, `LL_DEBUG`, `LL_TRACE`) in `kplog.h`. A lower level is more severe. The renderer prints in
`LA_RENDER` by default, and in `LA_MODEL` (model and image loaders), `LA_MAP` (world and overlays) and `LA_VIDEO`
(window and GL setup).

### Fallbacks for missing imports

When an extended import is NULL (a retail host, or an older engine), the renderer puts its own function in its place:

| Missing | Fallback |
|---|---|
| `FS_FileGamedir` | Returns 0 when `FS_LoadFile (name, NULL)` finds the file, -1 otherwise. Every existing file has the same rank, so a replacement file is not preferred by directory. |
| any of `Log_Event`, `Log_Printf`, `log_max` | All three are replaced together. Every area is set to `LL_INFO`. Text goes to `Con_Printf`: `PRINT_ALL` for `LL_WARN` and more severe, `PRINT_DEVELOPER` for the rest. |
| `Con_PrintfArea` | Stays NULL; the renderer uses `Con_Printf`. |
| `refdef_size` below `REFDEF_SIZE_RETAIL` | Raised to `REFDEF_SIZE_RETAIL`. |

## Export slots

The renderer fills these. In `refexport_retail_t` dword 0 is `api_version` and slots 1 to 32 follow. In `refexport_t`
slots 1 to 32 follow the three header fields (`size`, `abi`, `caps`), and slots 33 to 37 are the extensions.

| Slot | Name | Signature | Kind | What it does |
|---|---|---|---|---|
| 0 | `api_version` | `int` | retail table only | Always `REF_API_VERSION_RETAIL` (3). |
| 1 | `Init` | `qboolean (void *hinstance, void *wndproc)` | retail | Starts the renderer: window and GL context. |
| 2 | `Shutdown` | `void (void)` | retail | Stops the renderer. |
| 3 | `BeginRegistration` | `void (char *map)` | retail | Starts a level load; `map` is the world model. |
| 4 | `RegisterModel` | `struct model_s *(char *name)` | retail | Loads or finds a model. |
| 5 | `RegisterSkin` | `struct image_s *(char *name)` | retail | Loads or finds a skin image. |
| 6 | `RegisterPic` | `struct image_s *(char *name)` | retail | Loads or finds a 2D picture. A name without a leading `/` or `\` means `pics/<name>.pcx`. |
| 7 | `SetSky` | `void (char *name)` | retail | Sets the sky by name. |
| 8 | `SetEnvironmentMap` | `void (float density, vec3_t fogval, float density2, vec3_t fogval2)` | retail | The map's two fog colours and densities. |
| 9 | `RegisterModelSkin` | `void (struct model_s *model, char *name)` | retail | Adds a skin to a model. |
| 10 | `EndRegistration` | `void (void)` | retail | Ends a level load and frees what was not registered. |
| 11 | `RenderFrame` | `void (refdef_t *fd)` | retail | Draws the 3D view. |
| 12 | `ClearDepthBuffer` | `void (void)` | retail | Clears the depth buffer. |
| 13 | `DrawGetPicSize` | `void (int *w, int *h, char *name)` | retail | Size of a picture. |
| 14 | `DrawPic` | `void (int x, int y, char *name)` | retail | Draws a picture. |
| 15 | `DrawPicAlpha` | `void (int x, int y, char *name, float alpha)` | retail | Draws a picture with alpha. |
| 16 | `DrawStretchPic` | `void (int x, int y, int w, int h, char *name)` | retail | Draws a picture scaled to `w` x `h`. |
| 17 | `DrawStretchPicAlpha` | `void (int x, int y, int w, int h, char *name, float alpha)` | retail | Scaled picture with alpha. |
| 18 | `DrawChar` | `void (int x, int y, int c)` | retail | A character of the console font. |
| 19 | `DrawNewChar` | `void (int x, int y, int c)` | retail | A character of the alternate font. |
| 20 | `DrawCharNote` | `void (int x, int y, int c)` | retail | A character of the note font. |
| 21 | `DrawCharScoreboard` | `void (int x, int y, int c, int arg4, float arg5, float arg6)` | retail | A scoreboard character. `arg4` carries a pointer to an RGB colour (`float *`) in an `int`; `arg5` is the scale, `arg6` the alpha. |
| 22 | `DrawTileClear` | `void (int x, int y, int w, int h, char *name)` | retail | Tiles a picture over a rectangle. |
| 23 | `DrawFill` | `void (int x, int y, int w, int h, int c)` | retail | Fills a rectangle with palette colour `c`. |
| 24 | `DrawFillRGBAlpha` | `void (int x, int y, int w, int h, float r, float g, float b, float a)` | retail | Fills a rectangle with an RGBA colour. |
| 25 | `DrawFadeScreen` | `void (void)` | retail | Darkens the whole screen (menus). |
| 26 | `DrawStretchRaw` | `void (int x, int y, int w, int h, int cols, int rows, byte *data)` | retail | Draws an 8-bit image (cinematics). |
| 27 | `CinematicSetPalette` | `void (const unsigned char *palette)` | retail | Palette for `DrawStretchRaw`; NULL restores the game palette. |
| 28 | `BeginFrame` | `void (float camera_separation)` | retail | Starts a frame. |
| 29 | `EndFrame` | `void (void)` | retail | Ends a frame and swaps buffers. |
| 30 | `AppActivate` | `void (qboolean activate)` | retail | The window gained or lost focus. |
| 31 | `SFXSpritesNew` | `void (int a1, int a2, vec3_t a3, vec3_t a4, int a5, float a6, float a7, float a8, float a9, float a10, float a11, float a12, float a13)` | retail | Spawns a sprite effect. In this renderer the arguments are type, flags, origin, direction, extra, life, start alpha, end alpha, fade time, start width, end width, start height, end height. |
| 32 | `AddFogBrush` | `void (void *pos, float f)` | retail | Called by the retail engine for `TE_FOG_BRUSH`. Fog brushes are not implemented: this renderer sets the slot to a function that does nothing. The retail renderer leaves the slot unset, so an engine must treat slot 32 of a retail-only renderer as absent. |
| 33 | `Set2DScale` | `void (float s)` | extended | See below. |
| 34 | `ModelAnimDef` | `const ranim_def_t *(struct model_s *model)` | extended | See below. |
| 35 | `SetEntityAnims` | `void (const ranim_req_t *reqs, int count)` | extended | See below. |
| 36 | `DrawCharColor` | `void (int x, int y, int num, const float *rgb)` | extended | See below. |
| 37 | `LogFields` | `int (int what, char *buf, int size)` | extended | See below. |
| 38 | `DrawPicColor` | `void (int x, int y, char *name, const float *rgba)` | extended | See below. |

`refexport_t.caps` holds renderer behaviours that are not a slot. None are defined yet; the renderer sets it to 0.

## What an extended engine enables

An engine that calls `GetRefAPIEx` gets these. Each one is optional: test its slot (export) or set it (import).

### Set2DScale (export 33)

`void Set2DScale (float s)`. All `Draw*` calls after it draw in a virtual screen of `width / s` x `height / s`, so 2D
drawing is `s` times bigger (a HUD scale). Values below 1 are treated as 1; `s = 1` resets. The scale lasts until the
next `BeginFrame` or `RenderFrame`, which set it back to 1.

### ModelAnimDef and SetEntityAnims (exports 34 and 35)

The animation layer. Its types are in `ref_gl/ranim.h`, which has no engine types so the engine can include it too.

- `const ranim_def_t *ModelAnimDef (struct model_s *model)`: the animation declaration of a model, read from its
  `X.frames` sidecar file when the model loads. It returns NULL for a model without one, and for a model that is not an
  alias model. The pointer is valid until the model is freed. The declaration lists states, blends, layers, sound and
  eject events, and mutes. For eject events it also names the game-relative `X.eject` file they use (`ranim_def_t.eject`,
  empty when there are none). The renderer checks that this file exists but does not read it: the engine reads it and
  spawns the casings, and defines its format.
- `void SetEntityAnims (const ranim_req_t *reqs, int count)`: this frame's animation requests. The renderer copies
  them. Call it before every `RenderFrame`. At most `RANIM_MAX_REQS` (256) requests are kept; a negative count means 0.
  An entity refers to request `i` by setting `entity_t.anim = 1 + i`.
- Requests are used only when the engine sets `REFEX_HOST_ENTITY_ANIM` in `refimport_t.caps`. A model that declares
  nothing never needs a request: it is drawn from `frame`, `oldframe` and `backlerp` as before.

### DrawCharColor (export 36)

`void DrawCharColor (int x, int y, int num, const float *rgb)`. Like `DrawChar`, tinted by `rgb` (three floats, 0 to
1). For example, a console can draw warnings and errors in colour.

### DrawPicColor (export 38)

`void DrawPicColor (int x, int y, char *name, const float *rgba)`. Like `DrawPicAlpha`, recoloured by brightness: each
texel is drawn as its brightness times `rgba[0]` to `rgba[2]` (0 to 1), where the brightness is the texel's largest
channel (`max(r, g, b)`), and `rgba[3]` (0 to 1) multiplies the texel's alpha. A red picture and a white picture tinted
green both draw green at full strength, each keeping its own shading and edges, so a HUD can draw the stock red
crosshairs in any colour. The renderer keeps a greyscale copy of the picture, made on the first call and freed with the
picture.

### LogFields (export 37)

`int LogFields (int what, char *buf, int size)`. The renderer's fields for the engine's own log events. It writes logfmt
`key=value` fields (no leading space, NUL-terminated) into `buf` and returns their length. It returns 0 when `size` is
below 1.

| `what` | Fields |
|---|---|
| 0 | the video and GL state: `mode`, `fullscreen`, `msaa`, `gl_vendor`, `gl_renderer`, `gl_version`, `glsl`, `gpu_path`, `pbr` (with `pbr_reason` when it is 0), `aniso` |
| 1 | the last map load: `world_surfs`, `world_verts`, `world_mb`, then as they apply `lighting` (and `lighting_reason` or `lightmap_pages`), `overlay` and its counts, `model_buffers`, `model_mb` |

Call it when writing the one event of a startup, a video restart or a map load.

### Extended imports

- `refdef_size` in the import header: lets the renderer read `refdef_t` fields past `REFDEF_SIZE_RETAIL`
  (`gun_fov_y`).
- `caps` with `REFEX_HOST_ENTITY_ANIM`: lets the renderer read `entity_t.anim`.
- `FS_FileGamedir` (import 17): lets the renderer prefer replacement files by game directory.
- `Log_Event`, `Log_Printf`, `log_max` (imports 18 to 20): the renderer's messages go into the engine's log, by area and
  level, and cost nothing when no sink wants them.
- `Con_PrintfArea` (import 21): the renderer's console prints carry a log area.

## Detecting the renderer

1. `LoadLibrary` the DLL.
2. `GetProcAddress (dll, "GetRefAPIEx")`. If it is NULL, the DLL is a retail-only renderer: go to step 6.
3. Zero both tables. Fill `refimport_t` (`size`, `abi = REFEX_ABI`, `caps`, `refdef_size`, the retail slots and the
   extended slots you have). Set `re.size = sizeof (re)`.
4. Call `GetRefAPIEx (&ri, &re)`. Accept the renderer when it returns `REFEX_ABI`, `re.abi == REFEX_ABI` and
   `re.size >= REFEXPORT_SIZE_RETAIL`. Then call `RefEx_Clip (&re, re.size)`.
5. Test `re.caps` for renderer behaviours (none are defined yet) and test each extended slot for NULL. Done.
6. Fallback: `GetProcAddress (dll, "GetRefAPI")`, call it with the 17 retail imports, check
   `api_version == REF_API_VERSION_RETAIL`, and use no extension. If the DLL had no `GetRefAPIEx`, treat slot 32
   (`AddFogBrush`) as absent.

An engine that wants to test its loader against these rules can check, for example:

- `GetRefAPI` called exactly as the retail engine calls it returns `api_version` 3 and writes no byte outside the
  33-dword return buffer;
- `GetRefAPIEx` with tables of this version's size fills both and returns `REFEX_ABI`;
- with smaller tables (an older engine) it writes nothing at or past `re.size` and leaves `re.size` unchanged;
- with bigger tables (a newer engine) it sets `re.size` to its own size, and `RefEx_Clip` leaves the unknown slots NULL;
- with a wrong `abi`, or tables smaller than the retail slots, it returns 0 and writes nothing.

## Version

There are three ways to read the version, and none of them needs the renderer to be initialised:

- **`GetRefVersion` export.** `int GetRefVersion (const char **text);` (declared in `ref_ex.h` as `GetRefVersion_t`).
  It returns `(major << 16) | (minor << 8) | patch`, and when `text` is not NULL it sets `*text` to a static string
  such as `"kp-refgl 1.2.0"`. The retail `ref_gl.dll` has no such export, so `GetProcAddress (dll, "GetRefVersion")`
  returning NULL means "not this renderer". It needs no import table and can be called before `GetRefAPI` or
  `GetRefAPIEx`, which makes it the simplest test for a loader such as a community patch.
- **Version resource.** The DLL carries a standard Windows version resource: product name `kp-refgl`, file and
  product version, and the licence notice (readable with `GetFileVersionInfo` or the file's Properties dialog).
- **Console line.** At start-up the renderer prints `ref_gl: kp-refgl <version>` to the console.

## Example: loading the DLL

```c
#include <windows.h>
#include <string.h>
#include "ref.h"			// includes ref_ex.h

refexport_t	re;				// the renderer's table; retail slots and extensions
int			re_extended;	// 1 = loaded through GetRefAPIEx

static unsigned char	log_levels[LA_NUM];		// must stay valid while the DLL is loaded

static void FillRetailImports (refimport_t *ri)
{
	ri->Sys_Error = Engine_Sys_Error;
	ri->Cmd_AddCommand = Engine_Cmd_AddCommand;
	/* ... the other retail slots, through Com_ServerState ... */
	ri->Com_ServerState = Engine_Com_ServerState;
}

int LoadRenderer (const char *path)
{
	HMODULE			dll;
	GetRefAPIEx_t	getex;
	GetRefAPI_t		getretail;
	refimport_t		ri;

	dll = LoadLibraryA (path);
	if (!dll)
		return 0;

	memset (&ri, 0, sizeof(ri));
	FillRetailImports (&ri);

	// 1. the extended interface
	getex = (GetRefAPIEx_t)GetProcAddress (dll, "GetRefAPIEx");
	if (getex)
	{
		ri.size = sizeof(ri);
		ri.abi = REFEX_ABI;
		ri.caps = REFEX_HOST_ENTITY_ANIM;		// only if the engine fills entity_t.anim
		ri.refdef_size = sizeof(refdef_t);
		ri.FS_FileGamedir = Engine_FS_FileGamedir;	// optional
		ri.Log_Event = Engine_Log_Event;			// optional, all three or none
		ri.Log_Printf = Engine_Log_Printf;
		ri.log_max = log_levels;
		ri.Con_PrintfArea = Engine_Con_PrintfArea;	// optional

		memset (&re, 0, sizeof(re));
		re.size = sizeof(re);
		if (getex (&ri, &re) == REFEX_ABI && re.abi == REFEX_ABI
			&& (size_t)re.size >= REFEXPORT_SIZE_RETAIL)
		{
			RefEx_Clip (&re, re.size);		// slots the renderer does not have are now NULL
			re_extended = 1;
			return 1;
		}
	}

	// 2. the retail interface
	getretail = (GetRefAPI_t)GetProcAddress (dll, "GetRefAPI");
	if (getretail)
	{
		refimport_retail_t	rri;
		refexport_retail_t	rre;

		memcpy (&rri, &ri.Sys_Error, sizeof(rri));		// the 17 retail slots, same order
		rre = getretail (rri);
		if (rre.api_version == REF_API_VERSION_RETAIL)
		{
			memset (&re, 0, sizeof(re));
			re.size = (int)REFEXPORT_SIZE_RETAIL;
			memcpy (&re.Init, &rre.Init, sizeof(rre) - offsetof (refexport_retail_t, Init));
			if (!getex)
				re.AddFogBrush = NULL;		// a retail-only renderer leaves slot 32 unset
			re_extended = 0;
			return 1;
		}
	}

	FreeLibrary (dll);
	return 0;
}
```

After loading, call an extension only when its slot is set:

```c
if (re.Set2DScale)
	re.Set2DScale (hud_scale);
if (re.DrawCharColor)
	re.DrawCharColor (x, y, ch, warn_rgb);
else
	re.DrawChar (x, y, ch);
```

In a retail-loaded renderer every extended slot is NULL, so the same code works with both interfaces.
