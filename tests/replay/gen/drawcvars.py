# Copyright (C) 2026 The Community Kingpin contributors
#
# This program is free software; you can redistribute it and/or
# modify it under the terms of the GNU General Public License
# as published by the Free Software Foundation; either version 2
# of the License, or (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
#
# See the GNU General Public License for more details.
"""drawcvars.py: a row for every cvar the renderer registers, with its role in the draw-path map:
- picture: changes what a frame draws; a shot or a scene proves it
- setting: a row of drawpaths.SETTINGS
- load: read only when a map, model or image loads or the video restarts; not asserted
- outside: changes the picture only with content the generated maps lack; not asserted
- output: the window, screenshots and files written after a frame
- diagnostic: a development aid (prints, logs, test lights, swatches), or a switch that leaves the picture the same
- unused: registered, read nowhere
- engine: the engine's cvar, which the renderer registers or reads"""

from dataclasses import dataclass
from typing import Literal

from gen import kindwall
from gen.drawpaths import SwitchShot

Role = Literal["picture", "setting", "load", "outside", "output", "diagnostic", "unused", "engine"]


# A picture cvar's proof: a SwitchShot (drawpaths_switches plays its base with the cvar at its value, and the shot
# must differ from the base's), or a SceneProof.
@dataclass(frozen=True)
class SceneProof:
    """a scene that sets the cvar and has a differ pair"""

    scene: str


CvarProof = SwitchShot | SceneProof | None


@dataclass(frozen=True)
class CvarRow:
    role: Role
    default: str
    effect: str  # what the cvar's value does (or why it changes no frame here)
    proof: CvarProof = None


CVARS: dict[str, CvarRow] = {
    "gl_ext_multitexture": CvarRow("unused", "1", "nothing reads it: the world always draws with two texture units"),
    "r_worldshader": CvarRow("setting", "0", "1: the world lighting shader", SceneProof("drawpaths_worldshader")),
    "r_bloom": CvarRow("setting", "0", "2: bloom on every map (1: only where the map's overlay asks)"),
    "gl_fog": CvarRow("picture", "1", "0: no fog", SceneProof("drawpaths_fog")),
    "r_overlay_relief": CvarRow("picture", "1", "0: the overlay's relief off", SceneProof("drawpaths_overlay")),
    "r_alphalightmaps": CvarRow("unused", "1", "nothing reads it: the renderer has no separate lightmap pass to blend"),
    "gl_reflections": CvarRow(
        "picture",
        "1",
        "0: no fake reflection on fake-reflection faces",
        SwitchShot("0", "world", "reflect_fake", "#648"),
    ),
    "gl_specular": CvarRow(
        "picture", "1", "0: a specular face takes dynamic light", SwitchShot("0", "world", "specular", "")
    ),
    "gl_showtris": CvarRow(
        "picture", "0", "1: the triangles' outlines over the frame", SwitchShot("1", "world", None, "")
    ),
    "gl_modulate": CvarRow(
        "picture", "1", "the lightmaps' and lights' brightness factor", SwitchShot("2", "world", None, "")
    ),
    "gl_dynamic": CvarRow("picture", "1", "0: no dynamic lights on the world", SwitchShot("0", "world", None, "")),
    "gl_lightmap": CvarRow(
        "picture", "0", "1: the lightmaps alone, without the textures", SwitchShot("1", "world", None, "")
    ),
    "gl_flashblend": CvarRow(
        "picture",
        "0",
        "1: a dynamic light is a corona and does not light the world",
        SwitchShot("1", "world", None, ""),
    ),
    "r_fullbright": CvarRow("picture", "0", "1: the world without its lightmaps", SwitchShot("1", "world", None, "")),
    "gl_saturatelighting": CvarRow(
        "picture", "0", "1: the lightmaps add to the textures", SwitchShot("1", "world", None, "")
    ),
    "gl_monolightmap": CvarRow(
        "setting",
        "0",
        "L or I: lightmap pages of one channel; A or C: pages of four channels; upper or lower case; read at map load",
    ),
    "r_drawworld": CvarRow("picture", "1", "0: no world", SwitchShot("0", "world_clear", None, "")),
    "gl_nobind": CvarRow("picture", "0", "1: every texture is the console font's", SwitchShot("1", "world", None, "")),
    "r_norefresh": CvarRow("picture", "0", "1: no 3D view is drawn", SwitchShot("1", "world_clear", None, "")),
    "r_drawentities": CvarRow("picture", "1", "0: no entities", SwitchShot("0", "alias", None, "")),
    "gl_shadows": CvarRow("picture", "2", "0: no model shadows", SwitchShot("0", "alias", None, "")),
    "gl_shadowstyle": CvarRow(
        "picture", "1", "0: the opaque shadow of Kingpin 1.21", SwitchShot("0", "alias", None, "")
    ),
    "r_lerpmodels": CvarRow(
        "picture",
        "1",
        "0: a model is drawn at its frame, not blended with the one before",
        SwitchShot("0", "alias", "alias_lerp", ""),
    ),
    "r_debug_lighting": CvarRow("picture", "0", "1: models without their textures", SwitchShot("1", "alias", None, "")),
    "r_showbbox": CvarRow(
        "picture",
        "0",
        "1: a grey box at each MDX object's bounds, or at a posed entity's",
        SceneProof("models_debug_draws"),
    ),
    "gl_clear": CvarRow("diagnostic", "0", "1: clears the colour buffer first; the backing wall covers all of it"),
    "gl_cull": CvarRow(
        "picture",
        "1",
        "0: no GL face culling: a translucent model shows its back faces",
        SwitchShot("0", "alias", "alias_translucent", ""),
    ),
    "r_lights": CvarRow("picture", "1", "0: the scene lights are not drawn", SceneProof("lights_models")),
    "r_light_shadows": CvarRow("picture", "1", "0: the scene lights cast no shadows", SceneProof("lights_shadows")),
    "r_light_shadowsize": CvarRow(
        "picture",
        "1024",
        "a shadow cell's side in texels: smaller, coarser shadows",
        SceneProof("lights_many"),
    ),
    "r_light_shadowcells": CvarRow(
        "picture",
        "8",
        "the most shadow cells a frame draws; the lights beyond them cast none",
        SceneProof("lights_many"),
    ),
    "r_light_beams": CvarRow("picture", "1", "the beams' brightness; 0: no beams", SceneProof("lights_beams_flares")),
    "r_light_flares": CvarRow("picture", "1", "0: no flares", SceneProof("lights_beams_flares")),
    "gl_ztrick": CvarRow(
        "diagnostic", "0", "1: the depth range flips every frame; the picture is the same, but post effects are off"
    ),
    "gl_lockpvs": CvarRow("diagnostic", "0", "1: keeps the visible set of the last frame; the wall is all in view"),
    "r_novis": CvarRow("diagnostic", "0", "1: draws every leaf; the picture is the same"),
    "r_nocull": CvarRow("diagnostic", "0", "1: no frustum culling; the picture is the same"),
    "r_hidefaces": CvarRow(
        "picture",
        "",
        "face numbers: those world faces are not drawn",
        SwitchShot(str(kindwall.panel_face("lightmapped")), "world", "lightmapped", ""),
    ),
    "burn_enabled": CvarRow(
        "diagnostic", "0", "1: a colour swatch in the corner, for picking a light-paint colour (a developer aid)"
    ),
    "burn_r": CvarRow("diagnostic", "1.0", "the swatch's red; the renderer sets it from the light under the view"),
    "burn_g": CvarRow("diagnostic", "1.0", "the swatch's green; the renderer sets it from the light under the view"),
    "burn_b": CvarRow("diagnostic", "1.0", "the swatch's blue; the renderer sets it from the light under the view"),
    "r_testdl": CvarRow("diagnostic", "", "a test light added to every frame (a development hook)"),
    "r_testdl2": CvarRow("diagnostic", "", "a second test light added to every frame (a development hook)"),
    "r_testlp": CvarRow("diagnostic", "", "one test light-paint spot, then the cvar clears (a development hook)"),
    "r_pbrlightalt": CvarRow("diagnostic", "0", "1: a development variant of the pbr model lighting"),
    "r_sfx_gametime": CvarRow("diagnostic", "0", "1: the effects' clock is the game time, for timedemos"),
    "r_async": CvarRow("diagnostic", "1", "0: images load on the main thread; the picture is the same"),
    "r_speeds": CvarRow("diagnostic", "0", "1: prints the frame's counts"),
    "r_dripstats": CvarRow("diagnostic", "0", "prints the drip effect's counts"),
    "r_animdebug": CvarRow("diagnostic", "0", "logs animated models' draws"),
    "r_overlay_diag": CvarRow("diagnostic", "0", "development: hides overlay faces or prints what the overlay did"),
    "r_profile": CvarRow("diagnostic", "0", "1: counts and prints the frame's timings"),
    "r_sample": CvarRow("diagnostic", "0", "1: samples where the time goes, into a file"),
    "r_shot": CvarRow("output", "", "the frames whose pictures are written to files"),
    "r_frametrace": CvarRow("diagnostic", "0", "1: logs the frame's counters"),
    "gl_debug": CvarRow("diagnostic", "0", "1 or 2: the driver's own messages go to the log; read at a video restart"),
    "gl_nosubimage": CvarRow("unused", "0", "nothing reads it"),
    "gl_vertex_arrays": CvarRow("unused", "0", "nothing reads it"),
    "gl_ext_swapinterval": CvarRow("unused", "1", "nothing reads it; gl_swapinterval is the switch"),
    "gl_ext_palettedtexture": CvarRow("unused", "0", "nothing reads it"),
    "gl_ext_compiled_vertex_array": CvarRow("unused", "1", "nothing reads it"),
    "gl_3dlabs_broken": CvarRow("unused", "1", "nothing reads it"),
    "gl_finish": CvarRow("unused", "0", "nothing reads it"),
    "gl_playermip": CvarRow("unused", "0", "nothing reads it"),
    "gl_skymip": CvarRow("unused", "0", "nothing reads it"),
    "gl_particle_size": CvarRow("unused", "40", "nothing reads it"),
    "r_detail_alpha": CvarRow(
        "diagnostic", "0.2", "only the r_speeds print reads it: there is no detail texture on the world"
    ),
    "r_detail_scale": CvarRow("unused", "8.0", "nothing reads it"),
    "r_detail_dist": CvarRow("unused", "256", "nothing reads it"),
    "gl_mode": CvarRow("output", "3", "the video mode; a change restarts the video"),
    "gl_bitdepth": CvarRow("output", "0", "the window's colour depth, in a video restart"),
    "gl_multisample": CvarRow("output", "0", "the window's antialiasing samples, in a video restart"),
    "gl_driver": CvarRow("output", "opengl32", "the OpenGL library the window loads"),
    "gl_allow_software": CvarRow("output", "0", "1: a software OpenGL window is accepted"),
    "gl_swapinterval": CvarRow("output", "0", "the swap interval: how many refreshes a frame waits for"),
    "gl_drawbuffer": CvarRow("output", "GL_BACK", "the buffer the window draws into"),
    "vid_ref": CvarRow("output", "gl", "the video library; the renderer only marks a restart"),
    "vid_fullscreen": CvarRow("output", "0", "1: a full-screen window"),
    "vid_size": CvarRow("output", "", "the window's size in pixels"),
    "vid_nativefs": CvarRow("output", "0", "1: full screen at the desktop's size, and a window that can be resized"),
    "vid_xpos": CvarRow("output", "0", "the window's left edge"),
    "vid_ypos": CvarRow("output", "0", "the window's top edge"),
    "cl_stereo": CvarRow("output", "0", "1: a stereo window"),
    "screenshot_format": CvarRow("output", "png", "the screenshot file's format"),
    "screenshot_name": CvarRow("output", "0", "1: a screenshot's file name starts with the map's"),
    "screenshot_quality": CvarRow("output", "95", "the JPEG screenshot's quality"),
    "r_framecap": CvarRow("output", "0", "the number of frames to write to files"),
    "r_framecap_pics": CvarRow("output", "1", "0 or -1: the frame capture's log without the picture files"),
    "r_framecap_gap": CvarRow("output", "0", "the frame capture's gap between frames"),
    "r_framecap_from": CvarRow("output", "0", "the frame the frame capture starts at"),
    "r_fxdigest": CvarRow("output", "", "a file that lists every draw of the effect paths"),
    "r_fxdigest_range": CvarRow("output", "", "the world frames r_fxdigest records"),
    "r_lightlevel": CvarRow("output", "0", "set by the renderer to the weapon's light, for the client to send"),
    "r_lightlevel_log": CvarRow("output", "", "a file the weapon's light level is appended to"),
    "developer": CvarRow("engine", "0", "the engine's developer level: more console output"),
    "intensity": CvarRow("engine", "2", "the engine's texture brightening, applied when an image is loaded"),
    "hand": CvarRow("engine", "0", "the engine's weapon side: the view weapon is drawn on that side"),
    "sv_gravity": CvarRow("engine", "800", "the server's gravity, which the overlay's falling drops follow"),
    "flushmap": CvarRow("engine", "0", "the engine's map loader flushes the cache; the renderer only registers it"),
    "r_gltf": CvarRow("load", "1", "0: no glTF replacement for a model, at its load"),
    "r_md3": CvarRow("load", "1", "0: no MD3 replacement for a model, at its load"),
    "r_dewobble": CvarRow("load", "1", "0: no smoothing of a model's positions, at its load"),
    "r_pbr": CvarRow("load", "1", "0: pbr materials drawn as the original's, at a model's load"),
    "r_painskins": CvarRow("load", "1", "the pain skins a player model gets, at its load"),
    "r_finelightmaps": CvarRow("load", "1", "0: a map's 16-unit lightmaps, at the map's load"),
    "r_hires": CvarRow("load", "1", "0: no hires overlay of images and models, at their load"),
    "gl_picmip": CvarRow("load", "0", "images load at a smaller size, at their load"),
    "gl_round_down": CvarRow("load", "0", "1: images round down to a power of two, at their load"),
    "gl_maxtexsize": CvarRow("load", "256", "the largest side of a loaded image"),
    "gl_pow2": CvarRow("load", "0", "1: images rescale to a power of two, at a video restart"),
    "gl_test_specular": CvarRow("load", "0", "1 to 3: the map's textures get the specular flag, at the map's load"),
    "gl_tex_clarity": CvarRow("load", "0", "the strength of the local contrast of images, at their load"),
    "gl_tex_clarity_radius": CvarRow("load", "2", "the blur radius of the local contrast, at an image's load"),
    "gl_tex_clarity_limit": CvarRow(
        "load", "0.06", "the contrast above which the boost is reduced, at an image's load"
    ),
    "gl_tex_sharpen": CvarRow("load", "0.5", "the strength of the light sharpen of images, at their load"),
    "vid_gamma": CvarRow("load", "1.0", "the gamma table the images take, at their load"),
    "r_overlay_reliefmax": CvarRow("load", "2048", "the largest side of a relief map, at the overlay's load"),
    "r_overlay_detail": CvarRow("outside", "1", "0: no detail texture on an overlay; needs the overlay map"),
    "r_bloom_strength": CvarRow("picture", "1", "0: no glow", SwitchShot("0", "world_bloom", None, "")),
    "r_bloom_threshold": CvarRow("picture", "0.65", "0: every pixel glows", SwitchShot("0", "world_bloom", None, "")),
    "r_bloom_radius": CvarRow("picture", "4", "25: the glow reaches far", SwitchShot("25", "world_bloom", None, "")),
    "r_bloom_emissive": CvarRow("outside", "1", "the glow of an overlay's emissive surfaces; needs the overlay map"),
    "r_post": CvarRow("setting", "0", "1: post-processing when an effect needs it; bloom does"),
    "r_post_frame": CvarRow(
        "picture", "0", "1: the view is drawn offscreen and composited", SwitchShot("1", "world_bloom", None, "")
    ),
    "r_post_resolve": CvarRow(
        "outside", "1", "0: antialiasing samples averaged as stored; needs a multisampled window"
    ),
    "r_picblend": CvarRow(
        "picture", "1", "0: a 2D picture's see-through edges are cut, not blended", SwitchShot("0", "screen", None, "")
    ),
    "gl_polyblend": CvarRow("picture", "1", "0: no full-screen colour blend", SwitchShot("0", "screen", None, "")),
    "gl_texturemode": CvarRow(
        "picture",
        "GL_LINEAR_MIPMAP_NEAREST",
        "the texture filter: the models' skins and the floor are magnified",
        SwitchShot("GL_NEAREST", "alias", None, ""),
    ),
    "gl_anisotropy": CvarRow(
        "picture", "16", "the anisotropic level: the floor is seen at a slant", SwitchShot("1", "alias", None, "")
    ),
    "gl_ext_pointparameters": CvarRow(
        "load", "1", "0: no point-size attenuation for particles; read when the video starts"
    ),
    "gl_particle_min_size": CvarRow("load", "2", "the smallest a particle point gets; set when the video starts"),
    "gl_particle_max_size": CvarRow("load", "40", "the largest a particle point gets; set when the video starts"),
    "gl_particle_att_a": CvarRow(
        "load", "0.01", "a particle point's size falloff with distance, the constant term; set when the video starts"
    ),
    "gl_particle_att_b": CvarRow(
        "load", "0.0", "a particle point's size falloff with distance, the linear term; set when the video starts"
    ),
    "gl_particle_att_c": CvarRow(
        "load", "0.01", "a particle point's size falloff with distance, the squared term; set when the video starts"
    ),
    "r_directional_lighting": CvarRow(
        "picture", "2", "0: no directional lighting on a model that asks for it", SwitchShot("0", "alias_lit", None, "")
    ),
    "r_gunflashlight": CvarRow(
        "picture",
        "1",
        "0: a light on the model's own point (the muzzle flash) does not light it",
        SwitchShot("0", "alias_lit", "alias_opaque", ""),
    ),
    "r_lightkeephue": CvarRow(
        "picture",
        "1",
        "0: a model's light over 1 is clipped, not scaled to keep its hue",
        SwitchShot("0", "alias_lit", "alias_opaque", ""),
    ),
    "r_glowpulse": CvarRow("picture", "1", "0: a glowing model does not pulse", SwitchShot("0", "alias_lit", None, "")),
    "r_gunnear": CvarRow("outside", "4", "the view weapon's near plane; shows only on a weapon nearer than 4 units"),
    "r_sfx_pause": CvarRow("outside", "0", "1: effect emitters stop ageing; needs a model with emitters"),
}


def switch_rows() -> dict[str, SwitchShot]:
    """the cvars whose proof is a shot of drawpaths_switches, and their shots, in CVARS' order (the order of each base's
    shots)"""
    return {name: row.proof for name, row in CVARS.items() if isinstance(row.proof, SwitchShot)}
