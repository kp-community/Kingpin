# kp-refgl user guide

kp-refgl is a replacement `ref_gl.dll` for *Kingpin: Life of Crime*. It is an OpenGL renderer based on the Quake II 3.19
renderer, released under the GNU General Public License, version 2 or later. It loads in the retail `kingpin.exe` 1.21
like the renderer that ships with the game, and adds optional modern features: PNG/JPEG and hi-res texture
replacements, glTF and MD3 model replacements, map overlays, texture clarity, per-pixel world lighting, bloom and
multisample anti-aliasing. This guide covers installing it, what your graphics
driver needs, every setting it adds, how to turn the modern features on, and where to look when something goes wrong.

## Install

1. Find your Kingpin folder: the one that holds `kingpin.exe`.
2. Back up the game's own renderer: rename `ref_gl.dll` to `ref_gl.dll.orig`.
3. Copy the new `ref_gl.dll` and `ref_gl.pdb` into that folder, next to `kingpin.exe`. The `.pdb` file is optional, but
   with it a problem report names the renderer's functions (see Reporting a problem).
4. Start the game as usual. The renderer is chosen by `vid_ref`, whose default is `gl`, so nothing else needs to change.

### Uninstall

1. Delete (or rename) our `ref_gl.dll` and `ref_gl.pdb`.
2. Rename `ref_gl.dll.orig` back to `ref_gl.dll`.

## Requirements

- **Windows.** The renderer is a 32-bit Windows DLL.
- **Kingpin: Life of Crime 1.21.** It plugs into the retail `kingpin.exe` 1.21. You need your own copy of the game.
- **An OpenGL 2.1 driver with GLSL 1.20.** This is the one hard requirement.

### What is required

At startup the renderer reads the driver's OpenGL and GLSL versions and loads the OpenGL 2.1 buffer, shader and
vertex-attribute functions by their core names. If the driver reports less than OpenGL 2.1, less than GLSL 1.20, or
one of those functions is missing, the game stops with:

```
OpenGL 2.1 with GLSL 1.20 is required; driver reports OpenGL X.Y, GLSL X.YY
```

Windows' own fallback OpenGL ("GDI Generic", OpenGL 1.1) does not meet this: install the graphics card maker's driver.

### What is optional

Everything else is detected and used when present. Without it, the renderer falls back as listed. The console shows
what was found at startup (lines beginning with `...`).

| Feature | Needs | Without it |
|---|---|---|
| Bloom and the post-processing frame (`r_post`, `r_bloom`) | OpenGL 3.0 or `GL_ARB_framebuffer_object` | Bloom is off, the frame is drawn as before. Console: `post effects: no framebuffer objects ...` |
| Smooth bloom levels | OpenGL 3.0 or `GL_ARB_texture_float` | Bloom uses 8-bit levels; faint glow may band. |
| Soft edges on effects | OpenGL 3.0 or `GL_ARB_framebuffer_object` | Soft effects are drawn with hard edges. Console: `soft effects: no framebuffer objects ...` |
| Anisotropic filtering (`gl_anisotropy`) | `GL_EXT_texture_filter_anisotropic` | The setting has no effect. |
| Multisample anti-aliasing (`gl_multisample`) | `WGL_ARB_multisample` | The ordinary pixel format is used; a warning is printed. |
| Vertical sync control (`gl_swapinterval`) | `WGL_EXT_swap_control` | The driver's own setting applies. |
| PBR materials on replacement models (`r_pbr`) | At least 6 texture image units, 268 fragment uniform components, 14 varying floats and 15 vertex attributes | Those models are drawn with the classic shading. |
| Faster buffer uploads | OpenGL 3.0 or `GL_ARB_map_buffer_range` | Uploads use `glBufferSubData`; the picture is the same. |
| Multitexturing (`gl_ext_multitexture`) | `GL_ARB_multitexture` | The world is drawn with a separate lightmap pass. Map overlays, per-pixel world lighting (`r_worldshader`) and bloom are not available, and replacement models lose their metallic-roughness, emissive and custom environment images. The same happens with `gl_ext_multitexture 0`. |
| Point parameters (`gl_ext_pointparameters`) | `GL_EXT_point_parameters` | The `gl_particle_*` point-size settings are not applied. |
| Compiled vertex arrays | `GL_EXT_compiled_vertex_array` | Not needed. |

The renderer also checks for `GL_ARB_vertex_array_object`, `GL_ARB_draw_elements_base_vertex` and
`GL_ARB_instanced_arrays` (or the OpenGL version that includes them) and reports them, but the picture does not depend
on them.

Images are uploaded at their own size (not rescaled to a power of two), which OpenGL 2.x supports; `gl_pow2 1`
rescales them as the original renderer did. Replacement images are uploaded up to the driver's maximum texture size,
but never above 4096 pixels on a side.

## Community wsock32.dll patch

- **What you see:** with the community patch's `wsock32.dll` in the game folder, the game reports an unrecognised
  `ref_gl.dll` and closes.
- **Why:** the patch only accepts the original renderer.
- **What to do:** to use this renderer, remove or rename the patch's `wsock32.dll` (you lose the patch's own features
  while it is out). To keep the patch, keep the original renderer (see Uninstall). Whether the patch will accept this
  renderer is up to the patch's author.

## Settings

Type a setting's name in the console to see its value, or `name value` to change it. Settings marked **saved** have the
`CVAR_ARCHIVE` flag: the game writes them to your config and they survive a restart. The others go back to their
default each time unless you set them in `autoexec.cfg`.

Some settings only apply to things loaded after the change. Where the table says **vid_restart**, type `vid_restart`
in the console (or restart the game) to see the change. Where it says **next map**, load a map again.

### Video mode

Changing any of `gl_mode`, `vid_fullscreen`, `vid_size`, `vid_nativefs` or `gl_multisample` makes
the renderer restart the video system by itself at the next frame.

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `vid_fullscreen` | `0` | saved | 1 = fullscreen, 0 = a window. Fullscreen is a topmost window at the top left corner, the size of the chosen mode. When it loses focus (Alt-Tab) it minimises, and it comes back to the front when you return. If fullscreen is not possible in the chosen mode, the renderer falls back to a window. |
| `gl_mode` | `3` | saved | The video mode number from the game's mode list. An invalid mode is refused and the previous one is kept. |
| `vid_size` | (empty) | saved | A window size written as `WxH`, in place of the `gl_mode` size. Only an engine with the extended interface reads it; the retail `kingpin.exe` 1.21 ignores it. With `vid_nativefs 1` the renderer writes the window's size here when you resize the window. |
| `vid_nativefs` | `0` | saved | With `vid_fullscreen 1`: `1` ("desktop") = fullscreen at the desktop's own resolution; the Windows display mode is never changed or touched. `0` ("same") = the `vid_size` / `gl_mode` size, with a display mode change; this is the only case where the Windows resolution changes, and it is restored when the game exits or loses focus. In a window: with `1` the window gets a normal frame and can be resized by dragging; the picture follows the window size (at least 320x240). |
| `vid_xpos`, `vid_ypos` | `0`, `0` | no | The window's position on the desktop, in windowed mode. |
| `gl_bitdepth` | `0` | no | Colour depth for a fullscreen mode change; 0 = the desktop's. |
| `gl_multisample` | `0` | saved | Multisample anti-aliasing: 0 = off, 2 or more = that many samples (at most 16), if the driver offers them. |
| `gl_swapinterval` | `0` | saved | Vertical sync: 1 = wait for the display's refresh, 0 = do not. Applies at once. |
| `vid_gamma` | `1.0` | saved | Brightness curve applied to textures as they load. Lower values are brighter. **vid_restart** |
| `vid_ref` | `gl` | saved | Which renderer the game loads. Leave it at `gl`. |
| `gl_driver` | `opengl32` | saved | The OpenGL library to load. Leave it at `opengl32`. |
| `gl_drawbuffer` | `GL_BACK` | no | Draw into `GL_BACK` (normal) or `GL_FRONT`. |
| `gl_allow_software` | `0` | no | 1 = accept a pixel format the driver does not accelerate. |
| `gl_3dlabs_broken` | `1` | saved | On 3Dlabs cards: 1 = do not change the display mode. Has no effect on other cards. |
| `cl_stereo` | `0` | no | Stereo rendering, on drivers with a stereo pixel format. Turned off if the driver has none. |

### Textures

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `gl_texturemode` | `GL_LINEAR_MIPMAP_NEAREST` | saved | Texture filtering. One of `GL_NEAREST`, `GL_LINEAR`, `GL_NEAREST_MIPMAP_NEAREST`, `GL_LINEAR_MIPMAP_NEAREST`, `GL_NEAREST_MIPMAP_LINEAR`, `GL_LINEAR_MIPMAP_LINEAR`. Applies at once. |
| `gl_anisotropy` | `16` | saved | Anisotropic filtering level for world and model textures. 1 = off; higher values (a value above what the driver allows is lowered to that maximum) keep textures sharp at grazing angles. Applies at once. |
| `r_hires` | `1` | saved | 1 = use images from the `hires/` folder when they exist; 0 = skip it. **vid_restart** |
| `gl_pow2` | `0` | saved | 0 = upload images at their own size, as the 1.2 community patch does (the game's own 2D pictures are still rescaled to a power of two, as in the original). 1 = rescale every image to a power of two, as the original renderer did. **vid_restart** |
| `gl_maxtexsize` | `256` | saved | Largest side, in pixels, of a mipmapped texture loaded from an original TGA or PCX file. The aspect ratio is kept. 256 is what the original game used. Larger values (512 up to 4096) let large original textures load at more of their own size. PNG/JPEG replacements and `hires/` images are not limited by it. **vid_restart** |
| `gl_picmip` | `0` | no | Halve texture sizes this many times (saves memory, looks blurrier). |
| `gl_round_down` | `0` | no | When an image must be rescaled to a power of two, round its size down (1) or up (0). The original game used 1; this default matches the 1.2 community patch. |
| `intensity` | `2` | no | Multiplies texture colours as they load. The minimum is 1. Higher is brighter. **vid_restart** |
| `gl_tex_clarity` | `0` | saved | Texture clarity: stronger local contrast (stains, mortar, grime) and a light sharpen on the original world textures, applied once when they load. 0 = off, up to 4. A texture's own `.props` file can also ask for it. **vid_restart** |
| `gl_tex_clarity_radius` | `2` | saved | Clarity blur radius, in 1/32 of the texture size (0.5 to 8). **vid_restart** |
| `gl_tex_sharpen` | `0.5` | saved | Strength of the light sharpen that comes with clarity (0 to 4). **vid_restart** |
| `gl_tex_clarity_limit` | `0.06` | saved | Local contrast above which the clarity boost is reduced (0.01 to 1). **vid_restart** |
| `gl_ext_palettedtexture` | `0` | saved | Use 8-bit paletted textures, on old drivers that have `GL_EXT_shared_texture_palette`. |

The four clarity settings refuse values outside their range: the console prints a line and keeps the last good value.

**Where replacement images come from.** When the game asks for `X.tga` or `X.pcx`, the renderer looks, in this order,
for `X.png` and `X.jpg` beside it, then `hires/X.tga`, `hires/X.png`, `hires/X.jpg`, then the original. A replacement
is only used when it comes from the same or a higher-priority game directory than the original, so a mod's own
texture wins over a replacement in `main`. This directory check needs an engine with the extended interface; the
retail `kingpin.exe` 1.21 gives every existing file the same rank, so there a replacement is used wherever it is. A JPEG never replaces an original that has transparency. A replacement
keeps the original's logical size, so texture alignment and HUD layout do not change.

### Lighting

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `gl_modulate` | `1` | saved | Scales lightmap brightness on the world and on models. |
| `gl_dynamic` | `1` | no | 1 = dynamic lights (muzzle flashes, explosions) light the world. |
| `gl_flashblend` | `0` | no | 1 = draw dynamic lights as glowing balls instead of lighting surfaces. |
| `r_worldshader` | `0` | saved | 1 = light the world per pixel in a shader (light styles and dynamic lights computed per pixel instead of in the lightmap): smoother dynamic lights, a different look from the original. A map with its own overlay uses the shader whatever this says, because the overlay is drawn only there. Needs `gl_dynamic 1`, `gl_lightmap 0`, `gl_saturatelighting 0`, `gl_monolightmap 0`. |
| `r_directional_lighting` | `2` | saved | Directional lighting on models that ask for it: lit from the side the light comes from, rather than evenly. 0 = off, 1 = directional only (the original game's look), 2 = directional plus an ambient floor: a model is never darker than a share of the world light under it (faces pointing sideways or down at least 0.6 of it, faces pointing up at least 1.1 of it). Full-bright models get a stronger floor. Set to `1` for the original look. |
| `r_gunflashlight` | `1` | saved | 1 = dynamic lights at a model's own position (and the player's muzzle flash close to the view weapon) light the whole model. Set to `0` for the original look. |
| `r_lightkeephue` | `1` | saved | 1 = a model lit brighter than full keeps the colour of its light (all channels scaled down together). 0 = each channel is cut off at full separately, as in the original game; set to `0` for the original look. |
| `r_glowpulse` | `1` | saved | 1 = items that glow (bonus items) pulse in brightness under directional lighting. Set to `0` for the original look. |
| `r_alphalightmaps` | `1` | saved | 1 = the map's lightmap pass runs after every brush entity (doors, bars, grates), also those marked masked or translucent, which the original game skipped. 0 = the original behaviour. Set to `0` for the original look. |
| `r_picblend` | `1` | saved | 1 = pictures (HUD, menus) are drawn blended, so see-through edges are smooth. 0 = hard alpha-tested edges, as in the original game. Set to `0` for the original look. |
| `gl_shadows` | `2` | saved | Model shadows on the ground. 0 = off, 1 = always, 2 = only while the frame rate allows (they switch on above 40 fps and off at 20 fps or below). |
| `gl_specular` | `1` | no | 1 = dynamic lights do not light surfaces flagged as shiny (unless the texture's `.props` file says otherwise). |
| `gl_saturatelighting` | `0` | no | 1 = draw lightmaps fully bright. Switches the world to the older drawing path. |
| `gl_monolightmap` | `0` | no | Grey lightmaps for very old cards. Anything other than `0` switches the world to the older drawing path. Set automatically on Permedia 2 cards. |
| `r_fullbright` | `0` | no | 1 = no lightmaps: the world is drawn fully bright. |
| `gl_lightmap` | `0` | no | 1 = draw only the lightmaps (no textures). |

When the world is drawn through the older path (`gl_lightmap`, `gl_saturatelighting`, `gl_monolightmap` or
`gl_dynamic 0`), map overlays are not drawn and the map looks as it did in 1999.

### World and effects

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `gl_fog` | `1` | saved | Map fog. A map overlay can also turn fog off for its map. |
| `gl_reflections` | `1` | no | Surfaces flagged as reflective get their extra reflection pass. |
| `gl_polyblend` | `1` | no | Full-screen colour tints (damage flash, underwater). |
| `gl_ext_pointparameters` | `1` | saved | Size particles by distance using `GL_EXT_point_parameters`. |
| `gl_particle_min_size` | `2` | no | Smallest particle size, in pixels, with point parameters. |
| `gl_particle_max_size` | `40` | no | Largest particle size, in pixels, with point parameters. |
| `gl_particle_att_a`, `gl_particle_att_b`, `gl_particle_att_c` | `0.01`, `0.0`, `0.01` | no | Particle distance attenuation (constant, linear, quadratic terms). |
| `r_sfx_pause` | `0` | no | 1 = freeze sprite effects and model emitters (smoke, sparks). |
| `r_sfx_gametime` | `0` | no | Clock for effects: 0 = the wall clock, 1 = the game's time (useful for timedemos). |
| `r_overlay_relief` | `1` | no | Map overlays: 0 = do not draw the relief (surface detail lighting). |
| `r_overlay_detail` | `1` | no | Map overlays: 0 = do not draw the detail tiles (relief stays). |
| `r_overlay_reliefmax` | `2048` | no | Map overlays: largest side of a relief normal map when it loads. **next map** |

**Map overlays** are optional files named `maps/NAME.overlay.glb` that add or replace geometry and lighting for a
map. If one is broken it is refused as a whole with one console line, and the map draws as in 1999.

### Models

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `r_gltf` | `1` | no | 1 = when the game loads `X.mdx` or `X.md2`, use `X.glb` (or `X.gltf`) instead if it exists. **next map** |
| `r_md3` | `1` | no | 1 = when the game loads `X.mdx` or `X.md2`, use `X.md3` (a Quake III model) instead if it exists. **next map** |
| `r_pbr` | `1` | saved | 1 = PBR materials on replacement models, when the driver can do them. 0 = draw them with the classic shading. **next map** |
| `r_painskins` | `1` | saved | Damage skins on characters: 0 = never, 1 = only the heavier one, 2 = both. |
| `r_lerpmodels` | `1` | no | 1 = smooth animation between model frames. |
| `r_dewobble` | `1` | saved | 1 = take the step-by-step jitter out of slowly moving model parts and the shading seams of player models. 0 = the models as stored. **vid_restart** |
| `hand` | `0` | saved | Weapon hand: 0 = right, 1 = left, 2 = hide the view weapon. Also sent to the server. |
| `r_gunnear` | `4` | saved | Near clipping distance of the view weapon, from 0.1 to 4 units. 4 is what the original game used. Lower values (for example 1) keep parts of the weapon that come close to the eye from being cut off. Other values are refused. |

### Post-processing

These settings check their values: a value outside the range is refused with a console line and the last good value
is kept. They apply at once.

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `r_post` | `0` | no | 0 = never use the post-processing frame; 1 = only when an effect needs it; 2 = always (a test: the picture should not change). |
| `r_post_frame` | `0` | no | 0 = draw the view into the window and add the bloom onto it; 1 = draw it into an offscreen frame and composite it. |
| `r_post_resolve` | `1` | no | With multisampling: 0 = average the samples as stored; 1 = average them in linear light (gamma-correct). |
| `r_bloom` | `0` | saved | 0 = off; 1 = only on maps whose overlay asks for bloom (with the overlay's values); 2 = on every map, with the `r_bloom_*` values below. |
| `r_bloom_strength` | `1` | saved | Share of the bright light spread as glow (0 to 4). |
| `r_bloom_threshold` | `0.65` | saved | Brightness above which a pixel glows (0 to 1). |
| `r_bloom_radius` | `4` | saved | Reach of the glow, in percent of the view height (0.5 to 25). |
| `r_bloom_emissive` | `1` | saved | Glow of a map overlay's emissive surfaces (lamps, bulbs) per unit of emission (0 to 16). |

Post-processing is off while `gl_ztrick` is set and in stereo mode.

### Kingpin colour picker

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `burn_enabled` | `0` | no | 1 = draw a colour swatch in the top-left corner, in the colour `burn_r`, `burn_g`, `burn_b`. |
| `burn_r`, `burn_g`, `burn_b` | `1.0` | no | The swatch colour (0 to 1). Set by the `burn_pickcolor` command. |

### Screenshots

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `screenshot_format` | `png` | saved | `png` or `tga`. |
| `screenshot_quality` | `95` | saved | Above 0: save JPEG at this quality (1 to 100), whatever `screenshot_format` says. 0 = no JPEG: PNG, or TGA with `screenshot_format tga`. |
| `screenshot_name` | `0` | saved | 0 = files are named `kingpinNNN`; 1 = named after the current map. |

### Diagnostics (for testing; leave at their defaults)

These are for finding problems and comparing builds. They can change the picture, slow the game down or write files.

| Setting | Default | Saved | What it does |
|---|---|---|---|
| `r_speeds` | `0` | no | 1 = print polygon, texture, lightmap and fps counts every frame (only while `r_detail_alpha` is above 0). |
| `r_norefresh` | `0` | no | 1 = do not draw the 3D view. |
| `r_drawworld` | `1` | no | 0 = do not draw the world. |
| `r_drawentities` | `1` | no | 0 = do not draw entities. |
| `r_novis` | `0` | no | 1 = ignore the map's visibility data. |
| `r_nocull` | `0` | no | 1 = do not cull hidden surfaces. |
| `gl_lockpvs` | `0` | no | 1 = freeze the visible set where you are. |
| `gl_cull` | `1` | no | 0 = do not cull back faces. |
| `gl_showtris` | `0` | no | 1 = draw polygon outlines. |
| `gl_clear` | `0` | no | 1 = clear the screen every frame. |
| `gl_ztrick` | `0` | no | Old depth-buffer trick that avoids clearing it. Turns post-processing off. |
| `gl_finish` | `0` | saved | Wait for the card to finish each frame. Only acts with a 3dfx driver. The original game used 1; this default matches the 1.2 community patch. |
| `gl_nobind` | `0` | no | 1 = do not bind textures (performance test). |
| `gl_log` | `0` | no | 1 = log every OpenGL call to `gl.log` in the game directory. Very slow. |
| `r_showbbox` | `0` | no | 1 = draw model bounding boxes. |
| `r_debug_lighting` | `0` | no | 1 = draw models without textures, to show their lighting. |
| `gl_test_specular` | `0` | no | Marks textures as shiny for testing (1, 2 or 3 pick different sets). |
| `r_hidefaces` | (empty) | no | A list of world face numbers to hide. |
| `r_overlay_diag` | `0` | no | Map overlay checks (1, 2 or 5). |
| `r_profile` | `0` | no | 1 = time the renderer's stages; `r_profreport` prints the report. |
| `r_sample` | `0` | no | 1 = sampling profiler; writes `kpsample.txt` in the game directory with each `r_profile` report. |
| `r_frametrace` | `0` | no | N = record N frames of timings and write `kplag_ref.csv` and `kplag_ref_events.csv` in the game directory; clears itself. |
| `r_shot` | (empty) | no | Frame numbers (e.g. `100,200,300-310`) counted from the map load; writes `kpshot_N.tga` in the game directory for each. |
| `r_framecap` | `0` | no | N = capture the next N frames into `framecap/` in the game directory; clears itself. |
| `r_framecap_pics`, `r_framecap_gap`, `r_framecap_from` | `1`, `0`, `0` | no | Options of `r_framecap` (pictures or log only; start time). |
| `r_fxdigest`, `r_fxdigest_range` | (empty) | no | A file name: write a per-frame digest of the effect draws to it. |
| `r_dripstats` | `0` | no | Count drip effects drawn and culled. |
| `r_animdebug` | `0` | no | 1 = log animation requests of entities. |
| `r_pbrlightalt` | `0` | no | Alternative PBR light sum, for comparison. |
| `r_lightlevel_log` | (empty) | no | A file name: append the view weapon's light level on each draw. |
| `r_testdl`, `r_testdl2`, `r_testlp` | (empty) | no | Place test lights in front of the view. |
| `r_lightlevel` | `0` | no | Not a setting: the renderer writes the light level at the view here for the game. |

### Kept for old configs

These are registered so that existing configs load cleanly, but this renderer does not use them: `gl_vertex_arrays`,
`gl_ext_swapinterval`, `gl_ext_compiled_vertex_array`, `gl_nosubimage`, `gl_playermip`, `gl_skymip`,
`gl_particle_size`, `r_detail_scale`, `r_detail_dist`. `r_detail_alpha` (default `0.2`) only gates the `r_speeds`
output. `gl_ext_multitexture` (default `1`, saved) should stay at 1: at 0, map overlays, per-pixel world lighting,
bloom and some replacement-model images are not available (see What is optional).

### Console commands

| Command | What it does |
|---|---|
| `screenshot` | Save a screenshot (see Logs and troubleshooting). |
| `r_bugreport` | Write a problem report folder now, with an optional note (see Reporting a problem). |
| `r_crashtest` | End the game on purpose to check that problem reports work (see Reporting a problem). |
| `gl_strings` | Print the driver's vendor, renderer, version and extension list. |
| `imagelist` | List the loaded textures. |
| `modellist` | List the loaded models. |
| `burn_pickcolor` | Take the light colour of the surface you are looking at into `burn_r`, `burn_g`, `burn_b`. |
| `gl_selftest` | Run a quick check of the OpenGL buffer and shader layer and print PASS / FAIL per step. |
| `r_profreport` | Print the `r_profile` report. |
| `r_lagdump` | Write the `r_frametrace` recording now. |
| `r_fxtest`, `r_modeltest`, `r_pbrtest`, `r_modeldigest` | Development tests that draw or hash effects and models and write files for comparing builds. Models are drawn with `r_dewobble` as it is set: use `r_dewobble 0` to compare with records made before it existed. |

## The classic look and the modern features

The defaults stay close to the look of the original renderer: the larger modern features (per-pixel world lighting,
bloom, texture clarity, multisampling, large original textures) start off. Features that only act on content files you
add (PNG/JPEG and hi-res textures, glTF and MD3 models, `.props` files, map overlays) stay on, because without those
files they do nothing. These settings that change the picture are on by default; each one's original value is given:

| Setting | Default | Original | What the default changes |
|---|---|---|---|
| `gl_anisotropy` | `16` | `1` | Textures stay sharp at grazing angles. |
| `gl_pow2` | `0` | `1` | Images are uploaded at their own size, as with the 1.2 community patch. |
| `gl_round_down` | `0` | `1` | An image rescaled to a power of two is rounded up, as with the 1.2 community patch. |
| `r_directional_lighting` | `2` | `1` | Models that ask for directional lighting get an ambient floor. |
| `r_gunflashlight` | `1` | `0` | A dynamic light at a model's own position lights the whole model. |
| `r_lightkeephue` | `1` | `0` | A model lit brighter than full keeps the colour of its light. |
| `r_glowpulse` | `1` | `0` | Glowing items pulse under directional lighting. |
| `r_alphalightmaps` | `1` | `0` | Masked and translucent brush entities get the lightmap pass. |
| `r_picblend` | `1` | `0` | Pictures (HUD, menus) have smooth see-through edges. |

The block at the end of this section sets all of them, and the rest, back to the original look.

To use a modern feature, set its cvar, for example in the console or in `autoexec.cfg` in the game's `main` folder:

| To get | Set |
|---|---|
| Per-pixel world lighting | `r_worldshader 1` |
| Large original textures above 256 pixels | `gl_maxtexsize 4096` (or 512, 1024, 2048), then `vid_restart` |
| Less of the view weapon cut off close to the eye | `r_gunnear 1` (any value from 0.1 to 4) |
| Smoothed edges | `gl_multisample 4` (or 2, 8, 16), then `vid_restart` |
| Texture clarity | `gl_tex_clarity 1` (see the texture settings above), then `vid_restart` |
| Bloom on every map | `r_bloom 2` |

**A config saved by an older version keeps its values.** Kingpin saves most of these settings in `main/config.cfg`. If
an older version of this renderer saved, for example, `r_gunnear 1` or `gl_maxtexsize 4096` there (older versions
used those as defaults), those values stay in force. In the same
way a config saved by a version before 1.2.0 holds `gl_pow2 1` (the default then); `set gl_pow2 0` and `vid_restart`
give images at their own size. To get the original look, whatever the config holds, paste this into the console:

```
set vid_nativefs 0
set gl_pow2 1
set gl_round_down 1
set gl_maxtexsize 256
set r_gunnear 4
set r_post 0
set r_bloom 0
set r_worldshader 0
set gl_tex_clarity 0
set gl_anisotropy 1
set r_directional_lighting 1
set r_gunflashlight 0
set r_lightkeephue 0
set r_glowpulse 0
set r_alphalightmaps 0
set r_picblend 0
set gl_multisample 0
vid_restart
```

## Logs and troubleshooting

### Reporting a problem

The renderer writes a report folder whenever something goes wrong, so you do not have to have logging switched on
beforehand. The folders are in `kp-refgl-reports` in the game directory (for example `main/kp-refgl-reports/`), or in
`%LOCALAPPDATA%\kp-refgl\reports` when the game directory cannot be written to. One folder per problem, named after the
date and time and the kind of problem:

- `...-crash`: the game crashed in the renderer or in the graphics driver. Holds `report.txt` and `crash.dmp`.
- `...-error`: the renderer stopped the game with an error message.
- `...-exit`: the game ended without closing down normally and without a crash the renderer could see (for example it
  was ended from Task Manager, or it closed by itself). Written when the game starts the next time.
- `...-bug`: made by you with the console command `r_bugreport` (add a short note after it if you like:
  `r_bugreport the barrel is missing`). Use it for anything that looks wrong; it saves a screenshot, the renderer's
  settings and the loaded models and images.

When the game starts after a crash or an unexpected exit, the console says so and names the folder.

**To report a problem:** zip the folder and attach it to your bug report, together with what you were doing, the map,
your graphics card and driver version, any other mods or patches you use, and whether it still happens with the modern
features off (see "The classic look and the modern features").

**What is in a report.** `report.txt` is plain text: open it and read it before you send it. It holds the renderer
version, the Windows version, the graphics card and driver names, what the renderer was doing (map, the model or image
being loaded, console command), the renderer's recent console lines and, for a crash, the processor registers and the code
addresses on the stack. `symbols.txt` (added when the game starts again) names those addresses. `crash.dmp` is a
minidump: the state of the game's threads and the memory of their stacks at the moment of the crash. It does not hold
your files or the game's whole memory, and folder names (which can contain your user name) are removed from its list of
loaded files, but a stack can hold any text the game was working with at that moment. Nothing is sent anywhere by the
renderer; the folder stays on your computer until you delete it.

`r_crashtest null|driver|stack|exit|kill|error` ends the game on purpose in each of the ways above, to check that
reports work on your computer.

The renderer's version line at startup (`ref_gl: kp-refgl 1.2.0 (abcdef123456, ...)`) names the exact build; the
`ref_gl.pdb` file beside `ref_gl.dll` is what lets the report name functions. Keep it with the DLL.

### Logs

- **Console log.** Set `logfile 1` in the console (or in `autoexec.cfg`) and the game writes everything the console
  shows to `qconsole.log` in the game directory. The renderer's startup lines are there: the window size, which OpenGL
  extensions were found (`...using`, `...not found`), the limits line, and any warning.
- **Driver details.** `gl_strings` prints the driver's name, version and extensions. Lines printed only with
  `developer 1` include the OpenGL and GLSL versions and whether PBR materials are available (and, if not, why).
- **OpenGL call log.** `gl_log 1` writes every OpenGL call to `gl.log` in the game directory. Use it only for a few
  frames.
- **Structured log (newer engines only).** An engine that uses the extended interface collects the renderer's messages
  in log areas (`video`, `render`, `model`, `map`, `perf`) with levels (error, warn, info, debug, trace). That engine's
  `log_file`, `log_level` and `con_loglevel` settings choose what goes to a file and to the console. The retail
  `kingpin.exe` does not have this; there, everything goes to the console.

### Screenshots

`screenshot` saves the whole window to `scrnshot/` in the game directory (for example `main/scrnshot/`). Files are
named `kingpin000.jpg`, `kingpin001.jpg`, ... (or after the map with `screenshot_name 1`), up to 999. The format is JPEG at quality 95 by
default (`screenshot_quality`); with `screenshot_quality 0` it is PNG, or TGA with `screenshot_format tga`. A screenshot that succeeds
prints nothing; only a failure is reported.

### Common problems

**The game quits at startup with "OpenGL 2.1 with GLSL 1.20 is required".** The driver is too old or is the Windows
fallback driver. Install your graphics card maker's driver. If you cannot, put the original `ref_gl.dll` back (see
Uninstall).

**The game starts in a window.** `vid_fullscreen` defaults to `0`. Set `vid_fullscreen 1`.

**Fullscreen covers the whole desktop at desktop resolution, ignoring the video mode.** That is `vid_nativefs 1`. For a display mode change at the menu's resolution, set `vid_nativefs 0`.

**Alt-Tab is awkward or another window cannot go on top.** Fullscreen is kept on top and minimises when it loses focus. If you prefer a
window that stays put, use `vid_fullscreen 0` (a framed window).

**"fullscreen unavailable in this mode" or "invalid mode".** The renderer fell back to a window or to the previous
mode. Pick another `gl_mode`, or use `vid_nativefs 1`.

**Black or wrong picture after changing settings.** Try `vid_restart`. If bloom is the cause, set `r_post 0`. Make
sure `gl_ztrick` is 0 and the diagnostics settings are at their defaults.

**Too dark or too bright.** `vid_gamma` (lower is brighter) and `intensity` (higher is brighter, at least 1) change the
textures as they load, so type `vid_restart` after changing them. `gl_modulate` changes the brightness of lighting.

**Hi-res textures do not show.** Check that `r_hires` is `1`, that the files are in `hires/` with the same path and name
as the original (for example `hires/textures/.../name.png`), then `vid_restart`. With an engine that has the extended
interface, a replacement in `main` does not override an original that a mod ships in its own directory. A JPEG cannot replace an image with transparency. With
`developer 1` the console says why a replacement was skipped.

**Replacement models or PBR materials do not show.** Check `r_gltf 1` (glTF models), `r_md3 1` (MD3 models) and
`r_pbr 1`, then load the map again. A rejected replacement prints one console line with the reason, and the original
model is drawn. If the driver lacks what PBR needs, those models are drawn with classic shading; `developer 1` shows the
reason.

**The game says `ref_gl.dll` is unrecognised and closes.** The community patch's `wsock32.dll` is in the game folder,
and it only accepts the original renderer. Remove or rename the patch's `wsock32.dll` to use this renderer (the patch's
own features are then gone), or keep the patch and put the original `ref_gl.dll` back (see Uninstall). Support for
this renderer in the patch depends on the patch's author. See [Community wsock32.dll patch](#community-wsock32dll-patch).
