# kp-refgl modding guide

This guide is for modders and artists who want to give *Kingpin: Life of Crime* new art through kp-refgl, the replacement
`ref_gl.dll`. It covers model replacements in glTF 2.0 (`.glb` / `.gltf`), in Quake III MD3 and in the hires/ folder, the `.props` text files
that tune how models, textures and effects are drawn, the `.frames` files that map animation clips to game frames and
declare the animation layer, map overlays (`maps/NAME.overlay.glb`), PNG/JPEG and hires/ texture replacements, and texture
clarity. Every file name, key, range and limit below is the one the renderer checks. All files are read through the game's
file system, so they work loose in a game directory or inside a `.pak`. The table at the end says which features need an
engine with the extended interface (`GetRefAPIEx`) and which work with the retail `kingpin.exe` 1.21.

## General rules

- **Paths** are game-relative, with `/` separators: `models/props/chair.mdx`, not `C:\Kingpin\main\models\...`.
- **Game-directory priority.** A replacement or sidecar file counts only when it comes from the same game directory as
  the file it replaces or describes, or from a higher-priority one. A mod's own original model or texture therefore beats
  a replacement that sits in `main`. This needs an engine with the extended interface (it provides `FS_FileGamedir`). With
  the retail engine every file that exists has the same rank, so this rule never ignores a file.
- **Fail early.** A file the renderer cannot honour is rejected with one console line that names the file and the
  problem. A rejected replacement falls back to the original art. Lines that start with `note:` are printed only with
  `developer 1`; `warning:`, `deprecated:` and `ignored:` lines and errors always print.
- **Most settings take effect at load.** `r_gltf`, `r_md3`, `r_dewobble` and `r_pbr` are read when a model is loaded; `r_hires`, `gl_pow2`,
  `gl_maxtexsize` and the `gl_tex_clarity*` cvars apply to images loaded afterwards, so use `vid_restart` after changing them.

## Model replacements

### What the renderer loads for a model

When the game asks for a model `X.mdx` or `X.md2`, the renderer looks for its art in this order:

| Step | File | Condition |
|---|---|---|
| 1 | `X.glb` or `X.gltf` (`r_gltf 1`), or `X.md3` (`r_md3 1`), beside the name | Both cvars default to 1. The original must also load: it supplies the frame count, the effect emitters and the sub-object (part) numbers. |
| 2 | `hires/X.mdx` or `hires/X.md2` (the same path below `hires/`) | Only when no glTF or MD3 file was accepted, and `r_hires 1` (the default). It must have exactly the original's frame count. |
| 3 | `X.mdx` / `X.md2` itself | Always, as the fallback. |

- If more than one of `X.glb`, `X.gltf` and `X.md3` exist, the one from the highest-priority game directory is used. If two
  or three of them are in that one game directory, none is used and the console says so
  (`both ... exist in one game directory: neither is used (remove one)`). With the retail engine every file has the same rank,
  so two of them anywhere means none is used.
- A replacement from a lower-priority game directory than the original is ignored (developer message).
- A rejected replacement prints `Mod_ForName: replacement for X rejected: REASON (using the original)`. A rejected hires/
  model prints `Mod_ForName: hires/X rejected: ...`.

**glTF-only models.** If `X.mdx` / `X.md2` does not exist at all but `X.glb` or `X.gltf` does, the glTF file is the model.
It is drawn with the MDX rules (part hiding and part skins by number, the 12-light directional lighting, MDX shadows). Its
frame count is: the number of morph targets (one per frame); else the end of the last `range` line of its frame mapping;
else the first clip's length at 10 frames per second, plus one. It must have 1 to 1024 frames. A glTF-only model has
nothing to fall back to: when it is rejected the game gets a load error (`Mod_ForName: glTF-only model X rejected: ...`).
With `r_gltf 0` a glTF-only model is not found.

A model can also be named directly with its `.glb` / `.gltf` extension; it is then loaded as a glTF-only model.

**MD3-only models.** The same holds for `X.md3` with no `X.mdx` / `X.md2`: see [MD3 models](#md3-models). A model can also be
named directly with its `.md3` extension.

### HD frames

An MD2 or MDX frame stores each vertex as three bytes on a 256-step grid of the frame's box. An HD file adds the fraction:
its `framesize` is `40 + 7 * num_xyz` instead of `40 + 4 * num_xyz`, and after the usual `num_xyz * 4` vertex bytes of each
frame come `num_xyz * 3` signed bytes, one per axis. The position is `byte + signed byte / 256` steps. The renderer reads
them whenever the frame size says so; the original game steps over the extra bytes.

### Cvars

| Cvar | Default | Archived | Meaning |
|---|---|---|---|
| `r_gltf` | `1` | no | Use `X.glb` / `X.gltf` replacements and glTF-only models (read when a model is loaded). |
| `r_md3` | `1` | no | Use `X.md3` replacements and MD3-only models (read when a model is loaded). |
| `r_dewobble` | `1` | yes | Smooth the vertex positions of standard MD2 / MDX models with more than 20 frames in time, within half a step of the stored bytes, and average the normals at seams of player-sized models (read when a model is loaded). HD models are not affected: their frames already carry the fractions. |
| `r_pbr` | `1` | yes | Draw materials with `shading = pbr` using the PBR program. With `0`, or when the driver lacks what the program needs, they are drawn with the retail shading, as if the key were absent. |
| `r_hires` | `1` | yes | Use the hires/ folder for models and textures (images loaded afterwards: `vid_restart`). |

### Frames: how a glTF replacement matches the game

The game, the server and the effects work by frame number, so a replacement must have **exactly as many frames as the
original**, or it is rejected. Three ways to supply them:

1. **Morph targets, one per frame** (vertex animation, what a Blender shape-key export gives): frame k = base shape +
   target k. A mesh without targets is one frame. A node whose target count differs from the frame count is rejected
   unless it has a weights animation.
2. **A weights animation, sampled.** A morph mesh whose node has a weights animation channel. The frame times come from
   the frame mapping (below); with no mapping, frame k plays the clip at k / 10 seconds.
3. **A skeleton** (JOINTS_0 / WEIGHTS_0 and animation clips). Each game frame is a pose of a clip, chosen by the frame
   mapping; with no mapping, frame k is the first clip at k / 10 seconds.

`extras.kingpin.morph` on the mesh node chooses between 1 and 2 when both are possible: `"frames"` (target k is frame
k) or `"animation"` (the weights animation is sampled). Without the key a node with a weights animation is sampled; a
morph mesh whose weights animation is not one target per frame and does not match is rejected with a message that asks
for the key.

**The frame mapping** is the `range` lines of `X.frames` beside the model (`X.mdx` -> `X.frames`; at most 65536 bytes), or,
when there is no such file, the string `extras.kingpin.frames` on the mesh node (same text). See
[.frames files](#frames-files).

### Axes, units and winding

- glTF (x, y, z) is game (x, -z, y): glTF +Y is game up. One glTF unit is one game unit.
- A mesh node's world transform is applied, except on a skinned mesh: a skinned mesh follows its skeleton, and the
  transform of its own node is ignored, as glTF requires.
- glTF front faces are counter-clockwise. Triangles are flipped to the game's order, unless the node's
  `extras.kingpin.winding_reversed` is `false`.
- A position beyond 1e7 units, or one that is not finite, rejects the file.
- Every glTF vertex is a pose vertex (vertices are not welded).

### The `extras.kingpin` keys of a model file

All engine keys live in one JSON object, `extras.kingpin`, on the glTF node, primitive or material named below. An unknown
key in `extras.kingpin`, or a value of the wrong type, rejects the file.

| Key | On | Value | Meaning |
|---|---|---|---|
| `model` | mesh node | string | One file may hold several models: the nodes whose `model` is the requested model name are drawn. When no node names it, the nodes that name no model are drawn; when there are none, the file is rejected and the message lists the models it holds. |
| `draw` | mesh node | `true` / `false` | `false`: a helper node kept in the file, not drawn. |
| `subobject` | primitive or material | whole number 0 to 31 | The MDX part number (for part hiding, part skins and bounds). |
| `emitter` | empty node | whole number | Marks the attachment point of the original's effect (sfx) entry with this number. |
| `emitter_frames` | emitter node | string, at most 256 characters | The frames the effect plays on: numbers and ranges (`"4 5"`, `"0-3 30"`) or `"all"`. Replaces the original's frame list for that entry. |
| `frames` | mesh node | string | The frame mapping text, used when there is no `X.frames` file. |
| `morph` | mesh node | `"frames"` / `"animation"` | See above. |
| `winding_reversed` | mesh node | `true` / `false` | `false` keeps the file's triangle order. |
| `shading` | material | `"retail"` / `"pbr"` | The material's shading (see [Materials and PBR](#materials-and-pbr)). On anything but a material it is an error. |

The old flat keys (`kingpin_model`, `kingpin_subobject`, `kingpin_emitter`, `kingpin_frames`, and
`winding_reversed` at the top level of `extras`) are still read for one release, with a `deprecated:` line.
`extras.kingpin_skin` and `extras.kingpin.skin` were removed: use `skin = embedded` (or `skin = PATH`) in the model's
`.props`.

**Sub-objects.** A primitive's part number is `extras.kingpin.subobject` on the primitive, else on its material, else a
material name ending in `.sub<N>` (for example `body.sub2`; Blender's `.001` suffix may follow). If the original has more
than one sub-object, every primitive must have a number.

**Effect emitters.** An original's effect entries are kept (types, timing). Each is attached to the replacement vertex
nearest, in frame 0, to the original's attachment point, or to an empty node named `emitter_<n>` (or with
`extras.kingpin.emitter = n`), where n is the entry number. An entry with no vertex to attach to is dropped with a warning.
An MD3 replacement uses its tags instead: see [Tags as emitter points](#tags-as-emitter-points).

### What is supported

- **Meshes:** triangle lists only; every primitive needs POSITION and NORMAL (vec3). TEXCOORD_0 and TEXCOORD_1 are read;
  all textures of one material must use the same set.
- **Materials:** up to 64 per file. `pbrMetallicRoughness` (base colour factor and texture, metallic, roughness,
  metallicRoughness texture), `normalTexture`, `occlusionTexture`, `emissiveFactor` / `emissiveTexture`, `alphaMode`
  (OPAQUE, MASK with `alphaCutoff`, BLEND). `baseColorFactor`, `emissiveFactor` and `occlusionTexture.strength` must be
  0 to 1, or the file is rejected. A `metallicFactor` or `roughnessFactor` outside 0 to 1 is not reported: it is read
  as 0 (metallic) or 1 (roughness).
- **Images:** PNG or JPEG only (WebP, KTX2 and others are rejected), embedded in the `.glb`, a base64 `data:` URI, or a file
  beside the model. Images above 8192 pixels on a side do not decode.
- **External files** of a `.gltf` (buffers, images) must be relative paths with `/` separators: no drive, no scheme, no
  leading `/`, and `..` only while staying inside the game tree.
- **Extensions:** `KHR_texture_transform` and `KHR_materials_emissive_strength`. A file that *requires* any other
  extension is rejected; other used extensions are ignored with one line each. On a `normalTexture`,
  `KHR_texture_transform` may only offset and scale (positive).
- **Skeletons:** one skin per model, 1 to 255 joints, at most 4 influences per vertex (JOINTS_0 / WEIGHTS_0; JOINTS_1 is
  rejected), weights 0 to 1 summing to 1, inverse bind matrices required, joints placed by translation / rotation / scale
  (not by a matrix), up to 64 animation clips, up to 256 joint palettes. Linear, step and cubic-spline keys are read.
- **Not supported (rejected):** Draco and meshopt compression, a skinned mesh with morph targets, JOINTS_0 on a node
  without a skin.
- **Ignored with a line:** `COLOR_0` vertex colours.

### Limits

| Limit | Value |
|---|---|
| File size | 256 MB |
| Frames (`RM_MAX_FRAMES`) | 1024 |
| Pose vertices of a replacement (`RM_MAX_POSEVERTS`) | 32768 |
| Render vertices after tangent splitting | 32768 |
| Vertex data of all frames (frames x vertices) | 512 MB |
| Materials | 64 |
| Animation clips (skinned model) | 64 (`RM_MAX_CLIPS`) |
| Joints | 255 (`RM_MAX_JOINTS`) |
| Influences per vertex | 4 (`RM_MAX_INFLUENCE`) |
| Joint palettes | 256 (`RM_MAX_PALETTES`) |
| Sub-object numbers | 0 to 31 |
| Original MD2 / MDX models | 2048 vertices (`MAX_VERTS`), 1024 frames, 64 skins (`MAX_MD2SKINS`) |

### Materials and PBR

By default a replacement is drawn with the game's own skins and the game's lighting (`skin = engine`). To draw the glTF
material's own colour, write `skin = embedded` (or `skin = PATH`) in the model's `.props`. A base colour factor that is not
drawn because of the skin rule gets a warning.

A material becomes physically based with `extras.kingpin.shading = "pbr"` on the glTF material, or `shading = pbr` in a
`.props`. This needs a glTF model; on an original MD2 / MDX it is an error. When a material is `pbr`, these defaults
change (only where no `.props` wrote the key): `skin = embedded`, `reflection = none`, `env strength = 1`, and the retail
specular term is off.

The renderer refuses, with one line each, and then rejects the whole replacement (the original is drawn):

- a `normalTexture` or `occlusionTexture` on a material that is not `pbr`;
- `skin = engine`, a `reflection` other than `none`, or a `specular`, `specular floor` or `env gain` line on a `pbr`
  material;
- `texture scale` in the `.props` of an image that is the base colour of a `pbr` material;
- `lighting directional = vertex3` on a model with a `pbr` material;
- NORMAL values that are zero, not finite or not of unit length (1 +- 0.01) on a model with a `pbr` material.

Normal maps are read as OpenGL (+Y up), as glTF requires. Without TANGENT data, tangents are generated with MikkTSpace.
With `r_pbr 0` (or when the driver lacks what the PBR program needs) `pbr` materials are drawn with the retail shading
and the console says so (developer message).

### hires/ models

`hires/X.mdx` / `hires/X.md2` is the same format as the original, with exactly the original's frame count. It is used only
when no glTF replacement was accepted, and only with `r_hires 1`. It follows the game-directory rule.

## MD3 models

Quake III `.md3` files work as model replacements, exactly like `.glb` files: `models/x/y.md3` beside `models/x/y.mdx` (or
`y.md2`) is drawn in its place, and the original still supplies the frame count, the effect emitters (such as the muzzle flash),
the sub-object numbers and the skin names. If the file is rejected, the console says why and the original is drawn. `r_md3 0`
ignores all `.md3` files. Servers and the original renderer never read them.

### What is drawn

- **Frames.** MD3 frame *k* is game frame *k*, so the file must have exactly the original's frame count, unless `range` lines in
  `y.frames` map the game frames onto it (below). Otherwise the load is rejected with
  `the replacement has N frames, the original M (give range lines in X.frames, or one frame per game frame)`.
- **Surfaces** are drawn in file order. A surface whose name ends in `.sub<N>` (for example `arm.sub1`; a `.001` suffix after it is
  allowed) belongs to sub-object *N* (0 to 31), so part hiding and part skins work by that number. When the original has more than
  one sub-object, every surface must carry the suffix.
- **Shaders.** The first shader name of a surface is read as a game image path (`models/x/y_color.tga`); a name without an
  extension gets `.tga`, and the usual replacement by name applies (a `y_color.png` beside it is used). Quake III shader scripts
  are not read. One material is made per image, named after the file without its extension, so `.props` blocks address it as
  `material y_color:`.
- **Which skin is shown.** When the original names a skin, the game's skin is drawn on the MD3's texture coordinates, and the
  console says once that the MD3's own image is not drawn. Put `skin = embedded` in `y.mdx.props` to draw the MD3's image instead.
  The other material keys (`skin = PATH`, `skin N = PATH`, `alpha`, ...) work as for glTF. `shading = pbr` is not available for MD3
  (the `.props` file is rejected with a message).
- **Normals.** As for glTF: when every normal of the file is one of the game's table normals (within a small tolerance), the
  model gets the original table lighting (`normals = table`); otherwise the file's normals light it (`normals = file`). A
  `normals` line in the `.props` file chooses either.
- **Emitters.** The original's effect entries are used. An entry with a tag (below) sits on that tag; any other entry is attached
  to the MD3 vertex nearest to the original's attachment point.

### Tags as emitter points

A Quake III tag is a point with axes, stored per frame, so it follows the animation exactly. Two kinds of tag name attach the
original's effect entries:

| Tag name | Attaches |
|---|---|
| `emitter_<n>` or `emitter_<n>_type_<t>` | effect entry *n* (`_type_<t>` is only informative) |
| `tag_flash` | entry 0, when no tag is named `emitter_0` (so a Quake III gun's muzzle tag works without renaming) |
| any other name (`tag_weapon`, `tag_barrel`, ...) | nothing; one console note lists them |

The effect sits on the tag's origin in every frame, and an entry that moves along its normal moves along the tag's first (forward)
axis. Type, size, timing, frames and part hiding stay the original's. A tag is not part of the mesh, the cull box or the shadow.
The file is rejected (the original is drawn) for a tag naming an entry the original does not have, or two tags for one entry.

### Frame mapping with `range`

An MD3 file has no named clips: its frames form one clip named `md3`, at 10 frames a second (MD3 frame *i* is at *i* / 10 s).
`range` lines in `y.frames` map game frames onto it, with the same syntax as for a glTF clip:

```text
# models/weapons/v_tomgun/tomgun.frames, for a 16-frame MD3 (0 to 1.5 s)
range 0  4  md3 0.0 0.3     # game frames 0-3 = MD3 frames 0-3
range 4  2  md3 0.4 0.5     # fire: MD3 frames 4 and 5
range 6  24 md3 0.6 1.5     # reload: 24 game frames over MD3 frames 6 to 15, interpolated in between
```

The model is baked when it loads: each game frame's positions and normals are interpolated between the two MD3 frames around its
time (normals made unit length again). A game frame in no range shows MD3 frame 0. The MD3 is rejected for a clip name other than
`md3`, a time beyond the clip, overlapping ranges, frames beyond the original's count, or a malformed line.

### MD3-only models

`models/x/y.md3` with no `y.mdx` or `y.md2` in any game folder is the model itself; the game still asks for `models/x/y.mdx`,
and a configstring may also name `models/x/y.md3` directly. It is drawn with the MDX rules (part hiding and part skins by number,
the 12-light directional lighting, MDX shadows). Its frame count is the file's, or the end of the last `range` line; its
sub-objects run from 0 to the highest `.sub<N>` of its surface names (a surface without the suffix is sub-object 0). It has no skin
names, so the MD3's own shader images are drawn, and no effect entries, so a muzzle flash needs an `.mdx` beside it (which makes the
MD3 a replacement instead).

An MD3-only model has nothing to fall back to: a rejected file stops the map load with
`Mod_ForName: MD3-only model models/x/y.mdx rejected: REASON`. Servers and the original renderer need an `.mdx`. With the stock game
code, a new gun is a replacement of an existing weapon's parts (`models/weapons/v_tomgun/tomgun.md3`, `lhand.md3`, `rhand.md3`
beside the originals).

### The file and its limits

Little-endian Quake III MD3 (version 15). Positions are in Quake units at 1/64 (so at most 511.98 units from the origin), with Quake
axes (+X forward, +Y left, +Z up): no conversion. Triangles have the winding of the original models. Texture coordinates are per
vertex, as stored. Normals are the latitude / longitude bytes of the format. The frame bounds, local origin and radius in the file
are not used: the boxes are computed from the positions. The whole file is checked before anything is loaded, and nothing is
clamped or fixed silently.

| Limit | Value |
|---|---|
| Frames | 1 to 1024 |
| Vertices per model | 32768 |
| Surfaces | 256 |
| Tags per frame | 64 |
| Shaders per surface | 256 (only the first is used) |
| Materials (distinct images) | 64 |
| Triangles | 1 000 000 |
| File size | 256 MB |

Files beyond Quake III's own limits (32 surfaces, 16 tags, 4096 vertices and 8192 triangles per surface) load here with a console
note, since other engines will not load them.

### What rejects an MD3 file

Each of these rejects the file with one line naming the cause (`Mod_ForName: replacement for X rejected: ...`; the original is
drawn, and an MD3-only model stops the map load):

- not an MD3 (bad magic), a version other than 15, a file or a surface that is cut short, or a header, frame, tag, surface or
  shader name without its terminating zero byte;
- a count outside the limits above (frames, tags, surfaces, shaders, vertices, triangles, materials), a surface whose frame count
  differs from the header's, or no triangles at all;
- a triangle index outside its surface, a texture coordinate or tag value that is not a finite number;
- two tags with one name, or a tag whose name differs between frames;
- a shader name with an extension other than `.tga`, `.png` or `.jpg`, or one that is not a game-relative path under 64 characters
  (no drive, no leading `/`, no `..`, no backslash);
- a frame count that differs from the original's without `range` lines, or a bad `range` line (see above);
- a `.sub<N>` number outside 0 to 31, or a surface without the suffix when the original has more than one sub-object;
- a tag naming an effect entry the original does not have, or two tags for one entry.

### Notes and image problems

With `developer 1` the console also prints notes that do not stop the load: bytes after the end of the file's data, a file beyond
Quake III's limits, surfaces that list more than one shader (only the first is used), a surface without triangles (skipped), tags
that attach nothing, and frame bounds in the file that do not match the vertices.

These lines about a surface's shader image always print, and the model still loads:

- `shader image ... is stored top-down (TGA image descriptor bit 5): the engine reads it bottom-up, so it is drawn upside down`.
  The game reads every TGA bottom-up. Many image editors and converters save TGA top-down by default: save the image bottom-up
  (or use PNG).
- `shader image ... is a TGA the engine does not read (true colour, 24 or 32 bit, only)`: a paletted or greyscale TGA. The
  game's skin is drawn instead.
- `shader ...: no such image`: the game's skin is drawn instead.

## `.props` files

A `.props` file is a small text file that sets how something is drawn. With no `.props` file, everything is drawn as the
game always drew it.

### Where they go

The file is named after the full name of what it describes, extension included:

| Describes | File | What it may hold |
|---|---|---|
| A model `models/x/y.mdx` (and its glTF replacement) | `models/x/y.mdx.props` | Model keys, material keys, `material` blocks |
| An image `textures/a/b.tga` | `textures/a/b.tga.props`, or `b.png.props` / `b.jpg.props` (the names of its replacements) | Material keys (no skin), the texture keys, the world keys, `lighting rgb`, effect keys. No blocks. |
| An image `X.pcx` | `X.pcx.props`, `X.png.props` or `X.jpg.props` | As above |
| An image `X.png` / `X.jpg` named directly | `X.png.props` / `X.jpg.props` | As above |
| A sprite model `X.sp2` | `X.sp2.props` | Effect keys and `alpha`, no blocks |
| All effects | `sprites/effects.props` | Effect keys and `alpha`, `effect` blocks |

- Two files describing one image (for example `b.tga.props` and `b.png.props`) are an error: neither is read.
- An old-style bare `X.props` (without the extension of what it describes) is still read when only one thing could own it, with a `deprecated:` line. If
  both a model and an image of that base name exist, it is not read and the message says how to rename it. If the
  full-name file also exists, the bare one is ignored with a warning.
- A model's or image's `.props` follows the game-directory rule. `sprites/effects.props` describes no single file, so it
  has no such check.
- For a glTF replacement, the `.props` is still named after the requested model: `X.mdx.props`, not `X.glb.props`.

### Syntax

```
# a comment runs to the end of the line
lighting = directional
lighting rgb = 255, 230, 200        # numbers separated by commas or spaces
skin = embedded

material Body:                      # a block: the lines below apply to the material named Body
alpha = mask 0.5
material 2:                         # or by number
reflection = none
```

- One `key = value` per line. Keys are not case sensitive; the words of a key are separated by single spaces (extra
  spaces are ignored). A UTF-8 byte order mark is allowed.
- `material NAME:` or `material N:` (N 0 to 999) starts a block that runs to the next block or the end of the file.
  `material *:` selects every material. Lines before the first block apply to every material. Blocks exist only in a
  model's `.props`.
- For a glTF replacement, NAME is the glTF material name and N its index in the file. For an MD3 replacement, there is one
  material per shader image, and NAME is the image's file name without folder or extension (`models/x/y_color.tga` is
  `material y_color:`). For an original MD2 / MDX, each part (sub-object) is one material, named by its number
  (`material 0:`, `material 1:`, ...).
- Model keys are not allowed inside a block.
- At most 256 lines with keys; files above 64 KB are ignored.

### Errors

Every bad line is printed as `FILE line N: REASON`. A file with any bad line is rejected whole:
`FILE rejected: N error(s), none of the file is applied`. In a model's `.props`, a block that names no material of the
model, or `shading = pbr` on an original model, also rejects the file. Image and model `.props` errors appear when the
image or model is loaded.

### Layers and precedence

Values are resolved from layers; a higher layer wins:

1. the engine's defaults;
2. values derived from the data (MD2 or MDX, parts, whether it is a glTF replacement, real normals);
3. the glTF material (base colour, metallic-roughness, `alphaMode`, `extras.kingpin.shading`);
4. the `.props` of the image a material shows (its embedded or `skin = PATH` image, else the model's first skin);
5. the model's own `X.mdx.props`.

A key the model's `.props` set is never overridden by an image's `.props`, whichever loads first. An image's `.props`
that says `shading = pbr` is not applied to an original MD2 / MDX that shows the image (one line; other users of the image
are unaffected). For effects, layer 4 is the effect image's own `.props` and layer 5 is `sprites/effects.props` (or the
sprite model's `.props`).

### Model keys (model `.props` only, outside blocks)

| Key | Value (range) | Default | Meaning |
|---|---|---|---|
| `lighting` | `table`, `directional`, `flat` | `table` | The lighting method. When the key is not written, the entity can still ask for directional lighting, as in the game; a written `lighting = table` always uses the shading table. |
| `lighting directional` | `lights`, `vertex3`, `retail` | MD2 `vertex3`, MDX `lights` | How directional lighting is evaluated. `retail` = what the game did for this format. |
| `lighting rgb` | 3 numbers, 0 to 1024 (255 = unchanged) | 255 255 255 | Scales the final light. |
| `lighting ambient` | 0 to 1 | 0.05 | Directional ambient. |
| `lighting min` | 0 to 1 | 0.1 | The light floor with RF_MINLIGHT. |
| `lighting point scale` | 0 to 4 | 0.4 | Scale of the point light sample under directional lighting. |
| `lighting lights` | `N[, S]`: whole numbers, N at most 12, S at most 3 and at most N | 12, 3 | Lights used, and how many of them are the strongest static ones. |
| `lighting fullbright` | 0 to 4 | 1.0 | The RF_FULLBRIGHT level. |
| `lighting dim` | 0 to 4 | 0.8 | The RF_DIMLIGHT level. |
| `glow` | 3 numbers 0 to 100: amplitude, speed, floor | 0.02, 7, 0.2 | The RF_GLOW pulse. |
| `dlight response` | `origin [linear] [N]` (N 1 to 65536), `vertex`, `world` | `origin`, N = 256 | How dynamic lights reach the model. With `origin`, the light is (intensity - distance) / N. |
| `normals` | `table`, `file`, `smooth` | `table` (`file` for skeletal models and glTF or MD3 models with non-table normals) | The normals used for lighting. `smooth` computes them at load from the triangles of every frame. A skeletal model always uses `file`. |
| `shadow` | `none`, `md2`, `mdx`, `retail` | by format | The shadow style; `retail` = the format's own. |
| `shell normals` | `retail`, `own` | `retail` for originals, `own` for glTF | Which normals the shell effect uses. |
| `shell offset` | 0 to 64 | 4 | Shell distance along the normal, in units. |
| `reflection los` | 0 to 100000 | 196 | Nearer than this, the reflection uses a per-vertex line of sight. |

### Material keys (model `.props`, and image `.props` except the skin keys)

| Key | Value (range) | Default | Meaning |
|---|---|---|---|
| `skin` | `engine`, `embedded`, or a game-relative image path | `engine` | `engine`: the game's skin. `embedded`: the glTF material's base colour (texture and factor). PATH: that image. Not allowed in an image's `.props`. |
| `skin N` | game-relative image path; N 0 to 63 | none | The image for skin number N (at most 8 per material). Not allowed in an image's `.props`. |
| `alpha` | `auto`, `opaque`, `mask CUTOFF`, `blend [FACTOR]` (numbers 0 to 1) | `auto` | Transparency. `mask` defaults to cutoff 0.5; `blend` multiplies the alpha by FACTOR (1). |
| `reflection` | `auto`, `none`, or an image path (optionally `PATH, alpha`) | `auto` | The reflection map. A path that is not found falls back to the engine's map with a console line. |
| `reflection strength` | 0 to 4 | 1 | |
| `specular` | `0` or `1` | 0 | The retail specular highlight. |
| `metallic` | 0 to 1 | 0 | |
| `roughness` | 0 to 1 | 1 | |
| `specular floor` | 0 to 1 | 0.35 | The highlight colour's strongest component is at least this. |
| `env` | `none`, `engine`, or an image path | `engine` | The environment image. |
| `env strength` | 0 to 1 | 0.4 | How much of the environment replaces the lit skin, times metallic. |
| `env gain` | 0 to 8 | 1.4 | |
| `mr texture` | `none`, `embedded`, or an image path | `none` (`embedded` when the glTF material has one) | The metallic-roughness image. |
| `shading` | `retail`, `pbr` | `retail` | `pbr` needs a glTF model (see above). |

Image paths in `.props` are game-relative, under 64 characters, with no `..`, drive or leading slash.

### Texture keys (an image's own `.props` only)

| Key | Value (range) | Default | Meaning |
|---|---|---|---|
| `texture scale` | `auto`, `intensity`, `gamma`, `raw` | `auto` | How the texels are scaled at upload: `auto` by image type, as the game; `intensity` = intensity and gamma; `gamma` = gamma only; `raw` = untouched. |
| `texture max size` | whole number 16 to 16384 | the image type's cap | The largest side this image is uploaded at. |
| `texture wrap` | `repeat`, `clamp` | `repeat` | `clamp` stops the image tiling at its edges. |
| `texture clarity` | 0 to 4 | `gl_tex_clarity` | Clarity strength for this image; 0 opts the image out. See [Texture clarity](#texture-clarity). |
| `texture clarity radius` | 0.5 to 8 | `gl_tex_clarity_radius` | |
| `texture sharpen` | 0 to 4 | `gl_tex_sharpen` | |

### World keys (an image's own `.props`; used where the image is a map texture)

A map texture takes these keys from its image's `.props`. Model-only keys (metallic, skin, ...) do nothing on a world
surface.

On ordinary lightmapped surfaces, `lighting rgb`, `specular`, `roughness`, `env`, `env strength` and `alpha = mask` are
drawn only by the per-pixel world shader. That shader is off by default (`r_worldshader 0`); it is on when the player sets
`r_worldshader 1`, and on any map that has a [map overlay](#map-overlays). It also needs `gl_dynamic 1`, `gl_lightmap 0`,
`gl_saturatelighting 0`, `gl_monolightmap 0` and multitexturing. Without it these keys show no effect on those surfaces.
On water and translucent surfaces, `lighting rgb` and `alpha` work either way; `reflection strength`, `flow speed`,
`dlight` and `alpha = blend` do not need the shader.

| Key | Value (range) | Default on a world surface |
|---|---|---|
| `specular` | `0` or `1` | from the surface flags |
| `roughness` | 0 to 1 | 1 |
| `env` | `none`, `engine`, image path | `engine` |
| `env strength` | 0 to 1 | 0.4 |
| `reflection strength` | 0 to 4 | from the surface flags (0.1 or 0.3 on reflective surfaces) |
| `alpha` | `opaque`, `mask CUTOFF`, `blend FACTOR` | from the surface flags (mask 0.666 for alpha surfaces, blend 0.33 / 0.66 for trans33 / trans66) |
| `flow speed` | 0 to 4096 | 32 on flowing surfaces, else 0 |
| `dlight` | `auto`, `on`, `off` | `auto`: whether dynamic lights light the surface |
| `lighting rgb` | 3 numbers 0 to 1024 (255 = unchanged) | 255 255 255 |

### Effect keys (`sprites/effects.props`, a sprite model's `.props`, an effect image's `.props`)

In `sprites/effects.props`, lines outside a block apply to every effect. Blocks select effects:

| Block | Selects |
|---|---|
| `effect N:` (0 to 255) | SFX sprite type N (also the textured particle types 1 to 49 and the muzzle flash types 99 to 109, which use the same images) |
| `effect particle:` | every particle type below |
| `effect particle N:` (N = 0, 50, 51, 52) | one particle type |
| `effect weather:` | the weather triangles |
| `effect beam:` | the beams |
| `effect *:` | every effect |

An effect image's own `.props` (for example `sprites/fire.tga.props`) applies to the SFX types that use that image.

| Key | Value (range) | Default | Meaning |
|---|---|---|---|
| `blend` | `auto`, `alpha`, `add`, `modulate` | `auto` | Blend mode; `auto` is the game's rule for the type. |
| `color` | 3 numbers 0 to 1024 (255 = unchanged) | 255 255 255 | Colour multiplier. |
| `intensity` | 0 to 8 | 1 | |
| `alpha` | `auto`, `blend [FACTOR]`, `mask CUTOFF` (0 to 1) | `auto` | `opaque` is not allowed for effects. |
| `size` | 1 or 2 numbers, 0 to 8 | 1 | Size factor (one number sets both). |
| `lifetime` | 0 to 4 | 1 | Lifetime factor; SFX sprite types only. |
| `fade near` | `auto`, `off`, or `D0, D1` (0 <= D0 < D1 <= 65536) | `auto` | Fade the effect in between these distances; `auto` is the game's hard close cut. |
| `fade far` | `off` or `D0, D1` | off | Fade out between these distances. |
| `fog` | `auto`, `off`, `fade` | `auto` | |
| `soft` | 0 to 4096 | 0 | 0 = off, else the soft-edge fade distance in units. |
| `texture` | game-relative image path | the type's image | Replace the effect's image. |
| `frames` | `COLUMNS, ROWS`: whole numbers 1 to 16 | 1 1 (4 4 for types 110, 111, 116) | The sprite sheet layout. |
| `flip` | `auto`, `off` | `auto` | `auto`: the random horizontal flip; `off` disables it. |
| `ramp` | 10 numbers: 9 colour values 0 to 1024, then a threshold above 0 and below 1 | the game's fire ramps | Particle types 50, 51 and 52 only. |
| `width` | 0 to 8 | 1 | Beams. |

## `.frames` files

`X.frames` sits beside the model (`models/weapons/tomgun.mdx` -> `models/weapons/tomgun.frames`) and is at most 65536
bytes. It does two jobs:

- **Frame mapping** (`range` lines): which glTF or MD3 clip time each game frame stands for. The renderer uses it by
  itself, so it works with any engine.
- **The animation layer** (`state`, `states`, `blend`, `blendmode`, `layer`, `event`, `mute`, `use`): blending
  between animations, rigid offsets and sounds on frames. The renderer parses these lines and hands them to the engine
  through `refexport_t.ModelAnimDef`; the engine sends the per-frame poses back through `SetEntityAnims`. This part needs
  an engine with the extended interface that also declares `REFEX_HOST_ENTITY_ANIM`; with the retail engine the lines are
  checked but change nothing.

### Syntax

- One item per line, or several separated by `;`. `#` starts a comment that runs to the end of the line. Words are
  separated by spaces or tabs, at most 64 per line. Keywords are not case sensitive.
- An unknown keyword is an error. The old `skin` line is an error (write `skin = ...` in the model's `.props`).
- An error rejects the whole animation declaration: `Mod_ForName: animation declaration for X rejected: REASON (the model
  loads without it)`. An error in the `range` lines rejects the glTF replacement (the original is drawn).

### Frame mapping: `range`

```
range FIRST COUNT CLIP START [END]
```

Game frames FIRST to FIRST + COUNT - 1 play clip CLIP from START to END seconds. END defaults to
START + (COUNT - 1) / 10 (the game's 10 frames per second); `-` also means the default.

- FIRST 0 to 1024, COUNT 1 to 1024, at most 1024 `range` lines.
- The clip must exist in the file; END must not be past the clip's length; the frames must lie within the original's
  frame count; a frame may be in only one range.
- For a glTF file, CLIP is the name of one of its animation clips. An MD3 file has a single clip named `md3` (MD3 frame
  *i* at *i* / 10 seconds); any other name rejects the MD3. See [Frame mapping with `range`](#frame-mapping-with-range).
- Used by skeletal replacements, by morph replacements whose weights animation is sampled, and by MD3 replacements.

### Animation layer lines

| Line | Meaning and limits |
|---|---|
| `state NAME FIRST COUNT [loop] [free SECONDS]` | A named animation of COUNT frames from FIRST. `loop`: the step from the last frame to the first is a normal step. `free SECONDS` (above 0, at most 60): while the frame stays in the state, the pose runs on its own clock, SECONDS per cycle. States may not overlap. Names are under 32 characters, without `,`, and not `*`. At most 128 states. |
| `states auto [loop]` | One state per run of frames whose names agree once the trailing digits are removed (`stand01`, `stand02` ... -> `stand`). Frames already in a state (from earlier `state` lines) are left alone. Needs frame names: originals have them, glTF replacements do not. |
| `blend FROM TO SECONDS [linear\|smooth]` | The cross-fade time when changing from state FROM to state TO; `*` means any state. SECONDS 0 to 10. The most specific line wins; of equals, the later one. Without a line: 0.1 s, linear. At most 128 lines. |
| `blendmode local\|linear` | How the blend is computed. |
| `layer NAME rigid [offset X Y Z] [angles P Y R] hold STATES [in S] [out S] [linear\|smooth]` | A rigid offset (at most 64 units per axis, model axes: +x forward, +y left, +z up) and rotation (at most 45 degrees, pitch yaw roll) of the whole model, eased in while the current state is one of STATES (comma-separated) and out when it is not. `in` / `out` default 0.1 s. |
| `layer NAME rigid [offset X Y Z] [angles P Y R] shot TRIGGER [in S] [out S] [jitter J] [max N] [while STATES] [linear\|smooth]` | The same offset as a one-shot kick. TRIGGER is `enter STATE` or `frame N [N ...]` (at most 8 frame numbers). `in` defaults to 0.02 s, `out` to 0.1 s (each 0 to 10; together above 0); `jitter` 0 to 1; `max` instances alive at once 1 to 8 (default 4); `while` limits the states in which a trigger counts. |
| `event frame POS sound NAME [volume DB]` | Play sound NAME at position POS of the frame line (decimals allowed). DB -60 to 6. |
| `event clip CLIP SECONDS sound NAME [volume DB]` | The same, at a time in a clip; converted to a frame position through the `range` lines (skeletal replacements only). |
| `event frame POS eject` / `event clip CLIP SECONDS eject` | A casing leaves the view weapon's ejection port. Needs `X.eject` beside the `.frames` file the line is written in (for a line in a file read with `use`, beside that file); all eject events of one model must use the same `X.eject`. The renderer only checks that the file exists and passes its name to the engine (see below). |
| `mute sound NAME` | While this model is the view weapon, the server's own sound NAME from the player is not played. Needs at least one sound `event` in the same declaration. At most 8. |
| `use PATH` | Read another `.frames` file here (relative to this file's folder unless PATH contains `/`). Nested at most 4 deep. |

- At most 16 layers and 64 events.
- Sound names are below `sound/`, end in `.wav` or `.ogg`, are under 64 characters, relative, without `..`, a drive,
  `*` or `#`, and must exist (`sound/NAME`, or the `.ogg` beside a `.wav` name).
- `layer NAME add` (additive clips) and the `shot muzzleflash` trigger are not supported.
- **`X.eject`.** The renderer does not read this file. An engine with the extended interface reads it and spawns the
  casings; its format is documented with that engine. With the retail engine eject events do nothing.
- On a skeletal replacement, a `loop` state must lie in one `range`, and its clip must run on to the loop point.
- A vertex model blends up to 3 poses at once, a skeletal one up to 4.
- `r_animdebug 1` logs every draw of an entity that has an animation request.

## Map overlays

A map overlay adds and replaces geometry, materials and lighting of a map without changing the `.bsp`. It is
`maps/NAME.overlay.glb` beside `maps/NAME.bsp` (binary glTF only). The overlay is all or nothing: any problem refuses the
whole overlay with one line, `map overlay: FILE refused for MAP: REASON; the map draws as 1999`, and the map is drawn as
the game always drew it. A loaded overlay prints a summary line (pieces, surfaces, faces hidden).

The overlay follows the game-directory rule against the `.bsp`. It is drawn only while the world lighting shader is in
use. A map with an overlay turns that shader on by itself (whatever `r_worldshader` says), as long as `gl_lightmap 0`,
`gl_saturatelighting 0`, `gl_monolightmap 0` and `gl_dynamic 1`; otherwise the whole map
draws as the game always drew it and one line says so.

### File-level keys: `asset.extras.kingpin`

| Key | Value | Meaning |
|---|---|---|
| `map_sha256` | 64 hexadecimal digits (required) | The SHA-256 of the `.bsp` file. An overlay made for another version of the map is refused. |
| `units` | `"kingpin"` | Optional; any other value is refused. Overlay units are game units. |
| `fog` | `"off"`, or `{"color": [r, g, b], "density": d}` | The fog while the map is loaded, in place of the map's own. Colour 0 to 1 each (display space); density 0 to 1 per unit of distance. Both members are required. `gl_fog 0` still turns fog off. |
| `bloom` | `{"strength": s, "threshold": t, "radius": r, "emissive": e}` | The map's bloom while `r_bloom` is 1. All members optional (missing ones take the cvar's value): strength 0 to 4, threshold 0 to 1, radius 0.5 to 25, emissive 0 to 16. |

### Pieces: mesh nodes, `extras.kingpin`

Every mesh node is a piece. Its triangles become world surfaces, lit and drawn like the map's own faces.

| Key | Value | Meaning |
|---|---|---|
| `hide_faces` | array of face numbers | The map faces this piece replaces; they are hidden while the overlay is drawn. Faces must be in range, belong to the world (not doors or lifts), and not be sky. Water and translucent faces may only be hidden by a piece with a water material. |
| `lightmap` | game path of a Radiance `.hdr` file | The piece's lightmap, mapped by TEXCOORD_1. Values are the game's lightmap bytes (0 to 255); higher values are refused. At most 2048 x 2048. |
| `lightmap_styles` | array of up to 4 `{"style": 0..254, "path": "..."}` | Light-style slots; the first `path` must be the `lightmap`. No style twice. |
| `free` | `true` / `false` | Accepted. |

`bmodel` (pieces on doors and lifts) is not supported: an overlay that uses it is refused.

Every primitive needs a material, POSITION and TEXCOORD_0, and must be a triangle list. A lit piece needs TEXCOORD_1 and
`lightmap` on every primitive whose material is not unlit; TEXCOORD_1 without `lightmap` is refused. Skins, morph targets,
Draco compression and vertices beyond +-65536 units are refused.

### Materials: `extras.kingpin`

| Key | Value | Meaning |
|---|---|---|
| `texture` | a game texture name, e.g. `"bricks/b_rc_v16a"` | Draw the game texture `textures/NAME.tga` (with its world material) instead of the glTF image. The base colour factor must then be white. |
| `unlit` | `true` / `false` | Drawn without a lightmap at full intensity. An emission of 1 or more (`emissiveFactor` x `KHR_materials_emissive_strength`) also makes a material unlit, drawn in its emissive colour; a weaker emission is not drawn (listed). |
| `water` | `true`, or `{"flow": f, "warp": b, "specular": s, "ripple": {...}}` | A translucent water surface lit by the piece's lightmap. Needs `alphaMode` BLEND; the opacity is the base colour factor's alpha. `flow` -4096 to 4096 texels per second; `warp` the game water's turbulence. With a `normalTexture` it gets ripples with lamp highlights: `specular` (a number or [r, g, b], 0 to 10000), `ripple.scroll` (`[[u, v], [u, v]]`, -64 to 64 TEXCOORD_0 units per second), `ripple.tiling` (`[a, b]`, 0.001 to 1024). Water cannot be unlit. |
| `relief` | `{"direct": 0..4, "specular": number or [r, g, b] 0..10000}` | A lit opaque or MASK material with a `normalTexture` (or a detail normal) is drawn with relief: its lightmap redistributed by the overlay's lamps. `direct` is the share of the lightmap that is the lamps' direct light. |
| `detail` | `{"texture": {"index": n}, "normal": {"index": n, "scale": 0..10}, "tiling": a or [s, t], "strength": s or [colour, normal], "fade": [start, end]}` | A detail texture and/or detail normal map tiled over a lit opaque or MASK material. `tiling` 0.01 to 4096; `strength` 0 to 4; `fade` 0 <= start < end <= 65536 units from the eye (default 96 to 256). At least one of `texture` and `normal`. |

Material rules:

- `alphaMode` OPAQUE or MASK; BLEND only with `water`. MASK is refused on an emissive material.
- `baseColorFactor` and `emissiveFactor` 0 to 1. Textures must use TEXCOORD_0. `normalTexture.scale` 0 to 10 (0 to 100
  on water); `roughnessFactor` 0 to 1.
- Images: PNG or JPEG, embedded in the `.glb` or a file named relative to `maps/`.
- A `normalTexture` on an opaque or MASK lit material draws relief. A normal map on an unlit material,
  metallicRoughness and occlusion textures on relief materials, and a metallicRoughness texture on water are ignored
  and listed on the summary line.

### Lights and drips

- `KHR_lights_punctual` lights (point, spot, directional) light the highlights of rippled water and relief materials.
- An empty node (no mesh) may carry `extras.kingpin.drip`, a drip emitter at the node's position. Every member is
  optional:

| Member | Range | Default |
|---|---|---|
| `rate` | 0.01 to 20 drops per second | 1 |
| `jitter` | 0 to 1 of the interval | 0.5 |
| `size` | 0.05 to 8 units | 0.5 |
| `color` | [r, g, b] 0 to 1 | [0.55, 0.6, 0.6] |
| `alpha` | 0 to 1 | 0.6 |
| `streak` | 0 to 64 units at impact | 4 |
| `gravity` | 1 to 10000 units/s^2 | the server's `sv_gravity` |
| `fall` | 1 to 4096 units | down to the first surface |
| `splash` | whole number 0 to 32 droplets | 6 |
| `splash_speed` | 0 to 4 | 1 |
| `ring` | `true` / `false` (rings on water) | `true` |
| `lit` | `true` / `false` (lit by the light at the landing point) | `true` |
| `brightness` | 0 to 16 (with `lit`) | 4 |

An overlay may hold only drip emitters.

### Extensions and limits

- Required extensions allowed: `KHR_lights_punctual`, `KHR_materials_emissive_strength`. Any other required extension,
  and `EXT_mesh_gpu_instancing`, refuse the overlay; other used extensions are ignored (listed on the summary line).
- File size at most 256 MB; at most 1048576 triangles; at most 256 lightmap files (64 pages of 4 style slots); at most
  64 drip emitters; at most 256 drops in the air at once (more are not drawn).

### Cvars

| Cvar | Default | Meaning |
|---|---|---|
| `r_overlay_relief` | `1` | `0` draws no relief. |
| `r_overlay_reliefmax` | `2048` | The largest side of a relief normal map's upload (read at load). |
| `r_overlay_detail` | `1` | `0` draws no detail textures (relief stays). |
| `r_overlay_diag` | `0` | Diagnostics. `1`: the hidden faces stay hidden and the overlay is not drawn (the holes show where it draws). |

## Texture replacements

### PNG / JPEG beside the original

For a requested `X.tga` or `X.pcx`, the renderer first looks for `X.png`, then `X.jpg`, in the same folder.

- The replacement reports the original's size to the game, so texture coordinates and HUD layout stay aligned. With
  the default `gl_pow2 0` it is uploaded at its own size; with `gl_pow2 1` it is rescaled to a power of two first, as
  every image is. Either way it is not limited by `gl_maxtexsize` (see [Sizes](#sizes)).
- A JPEG never replaces an original that has alpha.
- It follows the game-directory rule.
- With `developer 1` the console reports each replacement, and warns when the replacement's alpha differs from the
  original's.

### The hires/ folder

If there is no PNG / JPEG beside the original and `r_hires` is 1 (the default), the renderer looks in the hires/ folder:
`hires/X.tga`, then `hires/X.png`, then `hires/X.jpg` (X is the full original path, e.g. `hires/textures/a/b.tga`). The same
rules apply (reported size, the JPEG rule, the game-directory rule). Then the original is loaded. `r_hires` takes effect
for images loaded afterwards (`vid_restart`).

### Sizes

| Rule | Value |
|---|---|
| Decoded PNG / JPEG | at most 8192 pixels per side; 16-bit PNG is reduced to 8 bits, gamma chunks and colour profiles are ignored |
| Upload cap for replacements, hires/ and most images | the driver's maximum texture size, but at most 4096 |
| The game's own 2D pictures (at their original names) | rescaled to a power of two and capped at 256, as the game did |
| `gl_maxtexsize` (default `256`, as in the original game; archived) | limits mipmapped images loaded from TGA / PCX originals, keeping the aspect ratio; it does not apply to PNG / JPEG replacements or hires/ images. A player can raise it (up to 4096) to load large originals at more of their size |
| `gl_pow2` (default `0`, archived) | `0`: images are uploaded at their own size (the game's own 2D pictures excepted, above); `1` rescales every image to a power of two, as the original renderer did (`vid_restart`) |
| `gl_picmip` (default `0`) | halves mipmapped images this many times |
| `texture max size` in the image's `.props` | 16 to 16384: that image's own cap |

## Texture clarity

Texture clarity raises local contrast (stains, mortar, grime) and adds a light sharpen, once, when a texture is uploaded,
so the mipmaps are built from the filtered image. It works on brightness only (no colour fringes), never pushes past
black or white, leaves alpha alone and does not bleed across transparent edges.

| Cvar | Default | Range | Meaning |
|---|---|---|---|
| `gl_tex_clarity` | `0` (off) | 0 to 4 | Strength of the local contrast; 1.4 is the preset. |
| `gl_tex_clarity_radius` | `2` | 0.5 to 8 | Blur radius, in 1/32 of the texture size. |
| `gl_tex_sharpen` | `0.5` | 0 to 4 | Strength of the light sharpen. |
| `gl_tex_clarity_limit` | `0.06` | 0.01 to 1 | Local contrast above which the boost is reduced. |

All four are archived. A bad value is refused with one console line and the last good value is kept. The values are
taken when the renderer starts, so use `vid_restart` after changing them.

**Which textures.** With `gl_tex_clarity` above 0, clarity applies to map (wall) textures in the original TGA / PCX format,
not to PNG / JPEG replacements or hires/ images. An image's own `.props` can opt any image in or out:
`texture clarity`, `texture clarity radius` and `texture sharpen` override the cvars for that image; `texture clarity = 0`
opts it out. A `.props` that sets only the radius or the sharpen while `gl_tex_clarity` is 0 gets the preset strength 1.4.

## Turning the extras off

To check your work against the stock look, these cvars switch the replacement features off: `r_gltf 0` (no glTF models;
glTF-only models then fail to load), `r_md3 0` (no MD3 models), `r_hires 0` (no hires/ textures or models), `r_pbr 0` (PBR materials drawn with the
retail shading) and `gl_tex_clarity 0` (no clarity). Use `vid_restart` after changing `r_hires` and the clarity cvars.

## Retail engine or extended engine

| Feature | Retail `kingpin.exe` 1.21 (`GetRefAPI`) | Engine with `GetRefAPIEx` |
|---|---|---|
| glTF replacements and glTF-only models | yes | yes |
| MD3 replacements and MD3-only models | yes | yes |
| hires/ models | yes | yes |
| `.props` for models, textures, world surfaces and effects | yes | yes |
| PNG / JPEG and hires/ texture replacements | yes | yes |
| Texture clarity | yes | yes |
| Map overlays (`maps/NAME.overlay.glb`), including fog, bloom and drips | yes | yes |
| `.frames` `range` lines (glTF and MD3 frame mapping) | yes | yes |
| Game-directory priority (a mod's own file beats `main`'s replacement) | no: every file has the same rank | yes (`FS_FileGamedir`) |
| `vid_size` (a window size in place of the `gl_mode` size) | no: the retail engine ignores it | yes (read by the engine) |
| A separate field of view for the view weapon | no: the weapon uses the view's field of view | yes, when the engine passes one (`refdef_t.gun_fov_y`) |
| Animation layer: `state`, `blend`, `layer` lines (`ModelAnimDef`, `SetEntityAnims`, `entity_t.anim`) | no: parsed, no effect | yes, when the engine declares `REFEX_HOST_ENTITY_ANIM` |
| Animation events, `mute sound`, eject events | no | yes (played by the engine from `ModelAnimDef`; the engine reads `X.eject`) |
| Scaled 2D drawing (`Set2DScale`) | no | yes |
| Coloured console text (`DrawCharColor`) | no | yes |
| Structured logging (`Log_Event`, `LogFields`) | no: plain console lines | yes |
