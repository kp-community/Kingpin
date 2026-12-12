# Credits

The Community Kingpin renderer (`ref_gl.dll`) is free software under the GNU General Public License, version 2 or later
(see `LICENSE`).
Copyright (C) 2026 The Community Kingpin contributors.

The Community Kingpin contributors are the people whose work is in this repository and its history. The code first
released in the kp-engine and kp-refgl repositories is part of this work.

## Based on

- **Quake II 3.19** by id Software. The renderer is based on id Software's Quake II 3.19 OpenGL renderer (`ref_gl`); the
  Kingpin-specific rendering is written to match the original game's behaviour. The Quake II source was released by
  id Software under the GNU General Public License, version 2 or (at your option) any later version. Copyright (C)
  1997-2001 Id Software, Inc.

## Thanks

- **The Kingpin community patch**, for the `hires/` folder convention for high-resolution textures and models, which
  this renderer follows.
- **hypov8**, for the HD MD2 / MDX frame format and the player model de-wobble (seam normals and time smoothing, with
  sequence smoothing by **MH**), which `gl_rmhd.c` follows.

## Third-party code

These files are included unchanged and keep their own licences, which are compatible with the GPL:

| File | Project | Licence |
|---|---|---|
| `ref_gl/cgltf.h` | cgltf 1.15, a glTF 2.0 parser. Copyright (c) 2018-2021 Johannes Kuhlmann; includes jsmn, Copyright (c) 2010 Serge A. Zaitsev | MIT |
| `ref_gl/stb_image.h` | stb_image 2.34 by Sean Barrett and contributors | MIT or public domain (your choice) |
| `ref_gl/stb_image_write.h` | stb_image_write 1.19 by Sean Barrett and contributors | MIT or public domain (your choice) |
| `ref_gl/mikktspace.c`, `mikktspace.h` | MikkTSpace tangent space generator. Copyright (C) 2011 Morten S. Mikkelsen | zlib |

The full licence text of each is at the top or the end of the file.

## Trademarks

Kingpin: Life of Crime is a trademark of its owners (Interplay Entertainment and Xatrix Entertainment). Quake is a
trademark of id Software. This project is not affiliated with or endorsed by Interplay, Xatrix or id Software. You need
your own copy of the game to use it.
